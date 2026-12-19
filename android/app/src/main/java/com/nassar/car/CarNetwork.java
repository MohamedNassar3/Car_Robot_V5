package com.nassar.car;

import android.annotation.TargetApi;
import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.wifi.WifiNetworkSpecifier;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Finds the robot and sends this app's traffic through the robot's Wi-Fi.
 *
 * The robot's Wi-Fi has no internet, so Android often keeps mobile data as the default network and a
 * normal browser then sends the page's requests to the internet instead of the robot. This class
 * binds the whole app (including the WebView) to the Wi-Fi network on which the robot answers, so
 * mobile data can stay on.
 *
 * All public methods and listener calls run on the main thread.
 */
final class CarNetwork {

    interface Listener {
        /** The result of one search: the robot answered on some network, or nowhere. */
        void onCarSearch(boolean found);

        /** The phone did not join the robot's Wi-Fi after {@link #join} (cancelled, or robot not seen). */
        void onJoinFailed();
    }

    private static final int PROBE_TIMEOUT_MS = 1500;
    private static final int STOP_TIMEOUT_MS = 1000;
    /** Every bridge reply starts with its header line {"q":...} (bridge_core.h). */
    private static final String BRIDGE_REPLY = "{\"q\":";
    /** Same "soft stop" as the page: manual driving stops, self-driving modes carry on. */
    private static final byte[] SOFT_STOP = "{\"N\":101}".getBytes(StandardCharsets.US_ASCII);

    private final ConnectivityManager cm;
    private final String host;
    private final Listener listener;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService searchIo = Executors.newSingleThreadExecutor();
    private final ExecutorService stopIo = Executors.newSingleThreadExecutor();
    private final List<Network> wifi = new ArrayList<>();
    private Network bound;
    private boolean searching;
    private boolean searchAgain;
    private boolean closed;
    private ConnectivityManager.NetworkCallback wifiWatch;
    private ConnectivityManager.NetworkCallback joinRequest;

    CarNetwork(Context context, String host, Listener listener) {
        this.cm = (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
        this.host = host;
        this.listener = listener;
    }

    /** Starts watching Wi-Fi networks, with or without internet. */
    void open() {
        NetworkRequest anyWifi = new NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .build();
        WifiCallback cb = new WifiCallback(false);
        try {
            cm.registerNetworkCallback(anyWifi, cb);
            wifiWatch = cb;
        } catch (RuntimeException e) {
            wifiWatch = null;   // the periodic search still tries the default network
        }
    }

    void close() {
        closed = true;
        unregister(wifiWatch);
        wifiWatch = null;
        releaseJoin();
        bind(null);
        searchIo.shutdownNow();
        stopIo.shutdown();
    }

    /** Looks for the robot on every known network. A search already running is followed by a new one. */
    void search() {
        if (closed) return;
        if (searching) {
            searchAgain = true;
            return;
        }
        searching = true;
        searchAgain = false;
        final List<Network> candidates = new ArrayList<>(wifi);
        Network active = cm.getActiveNetwork();
        if (active != null && !candidates.contains(active)) candidates.add(active);
        searchIo.execute(() -> {
            Network found = null;
            for (Network n : candidates) {
                if (answers(n)) {
                    found = n;
                    break;
                }
            }
            final Network result = found;
            main.post(() -> searchDone(result));
        });
    }

    /** Fire-and-forget soft stop, for when the app leaves the screen. */
    void softStop() {
        if (closed) return;
        final Network n = bound;
        stopIo.execute(() -> {
            HttpURLConnection c = null;
            try {
                URL url = new URL("http://" + host + "/api/x?s=0");
                c = (HttpURLConnection) (n != null ? n.openConnection(url) : url.openConnection());
                c.setConnectTimeout(STOP_TIMEOUT_MS);
                c.setReadTimeout(STOP_TIMEOUT_MS);
                c.setUseCaches(false);
                c.setDoOutput(true);
                c.setRequestMethod("POST");
                c.setRequestProperty("Content-Type", "text/plain");
                c.setFixedLengthStreamingMode(SOFT_STOP.length);
                try (OutputStream out = c.getOutputStream()) {
                    out.write(SOFT_STOP);
                }
                c.getResponseCode();
            } catch (IOException | RuntimeException ignored) {
                // the bridge stops manual driving by itself after 2 s without the app
            } finally {
                if (c != null) c.disconnect();
            }
        });
    }

    /** Android 10 and newer can join a named Wi-Fi network for this app after one tap. */
    static boolean canJoin(String ssid) {
        return Build.VERSION.SDK_INT >= 29 && ssid != null && !ssid.isEmpty();
    }

    /** Asks Android to join the robot's Wi-Fi. Returns false if this phone cannot do it from the app. */
    boolean join(String ssid, String password) {
        if (closed || !canJoin(ssid)) return false;
        return requestJoin(ssid, password);
    }

    @TargetApi(29)
    private boolean requestJoin(String ssid, String password) {
        WifiNetworkSpecifier.Builder spec = new WifiNetworkSpecifier.Builder().setSsid(ssid);
        if (password != null && !password.isEmpty()) spec.setWpa2Passphrase(password);
        NetworkRequest request = new NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .setNetworkSpecifier(spec.build())
                .build();
        releaseJoin();
        WifiCallback cb = new WifiCallback(true);
        try {
            cm.requestNetwork(request, cb);
            joinRequest = cb;
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    // ═══ internals ═══

    private final class WifiCallback extends ConnectivityManager.NetworkCallback {
        private final boolean join;

        WifiCallback(boolean join) {
            this.join = join;
        }

        @Override
        public void onAvailable(Network network) {
            main.post(() -> wifiUp(network));
        }

        @Override
        public void onLost(Network network) {
            main.post(() -> wifiDown(network));
        }

        @Override
        public void onUnavailable() {
            if (join) main.post(() -> joinFailed(this));
        }
    }

    private void wifiUp(Network n) {
        if (closed) return;
        if (!wifi.contains(n)) wifi.add(0, n);   // newest first
        search();
    }

    private void wifiDown(Network n) {
        if (closed) return;
        wifi.remove(n);
        if (n.equals(bound)) bind(null);
    }

    private void joinFailed(WifiCallback cb) {
        if (closed || cb != joinRequest) return;
        joinRequest = null;   // Android has already released a request that ends with onUnavailable
        listener.onJoinFailed();
    }

    private void searchDone(Network found) {
        searching = false;
        if (closed) return;
        if (found != null && !found.equals(bound)) bind(found);
        listener.onCarSearch(found != null);
        if (searchAgain) search();
    }

    private void bind(Network n) {
        bound = n;
        try {
            cm.bindProcessToNetwork(n);
        } catch (RuntimeException ignored) {
            // the network vanished in the meantime: the next search binds again
        }
    }

    private void releaseJoin() {
        unregister(joinRequest);
        joinRequest = null;
    }

    private void unregister(ConnectivityManager.NetworkCallback cb) {
        if (cb == null) return;
        try {
            cm.unregisterNetworkCallback(cb);
        } catch (RuntimeException ignored) {
            // already released by Android
        }
    }

    /** True if the robot's bridge answers on this network (GET /api/x has no side effects). */
    private boolean answers(Network n) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) n.openConnection(new URL("http://" + host + "/api/x?s=0"));
            c.setConnectTimeout(PROBE_TIMEOUT_MS);
            c.setReadTimeout(PROBE_TIMEOUT_MS);
            c.setUseCaches(false);
            c.setInstanceFollowRedirects(false);
            if (c.getResponseCode() != HttpURLConnection.HTTP_OK) return false;
            byte[] head = new byte[BRIDGE_REPLY.length()];
            int got = 0;
            try (InputStream in = c.getInputStream()) {
                while (got < head.length) {
                    int r = in.read(head, got, head.length - got);
                    if (r < 0) break;
                    got += r;
                }
            }
            return BRIDGE_REPLY.equals(new String(head, 0, got, StandardCharsets.US_ASCII));
        } catch (IOException | RuntimeException e) {
            return false;
        } finally {
            if (c != null) c.disconnect();
        }
    }
}
