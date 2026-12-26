package com.nassar.car;

import android.Manifest;
import android.annotation.SuppressLint;
import android.annotation.TargetApi;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Insets;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.provider.Settings;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.webkit.ConsoleMessage;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.TextView;
import android.widget.Toast;
import android.window.OnBackInvokedDispatcher;

import java.io.File;
import java.util.Locale;

/**
 * The robot's own control page (served by the ESP32 at http://192.168.4.1/) as a full-screen app.
 *
 * The page is not copied into the app: the app always shows the page the robot carries, so the page
 * and the robot's programs always match, and editing app/src plus uploading the ESP32 program is
 * still the only step needed to change the page. Until the robot answers, a native screen explains
 * how to connect.
 */
public final class MainActivity extends Activity implements CarNetwork.Listener {

    private static final String TAG = "NassarCar";
    private static final int PICK_FILE = 7;
    private static final int ASK_STORAGE = 8;
    private static final int ASK_LOCAL = 9;
    private static final int TAKE_PHOTO = 10;
    private static final long SEARCH_EVERY_MS = 2500;
    private static final long HELP_AFTER_MS = 4000;
    private static final long EXIT_WINDOW_MS = 2000;
    /** The page's own full-screen button is not needed: the app is always full screen. */
    private static final String PAGE_TWEAKS =
            "(function(){var b=document.getElementById('btnFs');if(b)b.hidden=true;})();";

    private enum Page { NONE, LOADING, SHOWN, FAILED }

    private final Handler main = new Handler(Looper.getMainLooper());
    private CarNetwork net;
    private WebView web;
    private View offline;
    private View actions;
    private TextView title;
    private TextView message;
    private TextView status;
    private Button connect;
    private Button allow;
    private boolean canJoin;
    /** Android 17+: the local network permission was asked for since the app came on screen. */
    private boolean askedLocal;
    /** Android 17+: refused, and Android no longer shows its window, so only the app's settings can turn it on. */
    private boolean localRefused;

    private String host;
    private String pageUrl;
    private Page page = Page.NONE;
    private boolean mainFrameFailed;
    private boolean started;
    private long lookingSince;
    private long backAt;
    private ValueCallback<Uri[]> pickCallback;
    /** The photo the camera app is taking for "Family → Take a photo", until it comes back. */
    private File shotFile;
    private WifiManager.WifiLock fastWifi;
    private MediaSaver media;
    /** Read by the page's bridge on another thread: true while the robot's own page is in the WebView. */
    private volatile boolean robotPage;

    private final Runnable searchTick = new Runnable() {
        @Override
        public void run() {
            if (!started || page == Page.SHOWN || page == Page.LOADING || needsLocalNetwork()) return;
            net.search();
            main.postDelayed(this, SEARCH_EVERY_MS);
        }
    };
    private final Runnable showHelp = this::renderOffline;

    // ═══ life cycle ═══

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.activity_main);
        host = chooseHost(getIntent());
        pageUrl = "http://" + host + "/";

        web = findViewById(R.id.web);
        offline = findViewById(R.id.offline);
        actions = findViewById(R.id.actions);
        title = findViewById(R.id.title);
        message = findViewById(R.id.message);
        status = findViewById(R.id.status);
        connect = findViewById(R.id.connect);
        allow = findViewById(R.id.allow);

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        fitInsideScreen(findViewById(R.id.root));
        hideSystemBars();
        setUpWebView();
        setUpOfflineScreen();
        if (Build.VERSION.SDK_INT >= 33) registerBack();

        net = new CarNetwork(this, host, this);
        net.open();
        fastWifi = createFastWifiLock();
    }

    @Override
    protected void onStart() {
        super.onStart();
        started = true;
        web.onResume();
        holdFastWifi(true);
        if (page == Page.NONE || page == Page.FAILED) startLooking();
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }

    @Override
    protected void onStop() {
        started = false;
        askedLocal = false;   // coming back (for example from the app's settings) checks again
        main.removeCallbacks(searchTick);
        main.removeCallbacks(showHelp);
        // The page stops manual driving by itself when it is hidden; this is a second, native safety net.
        if (page == Page.SHOWN) net.softStop();
        web.onPause();
        holdFastWifi(false);
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        main.removeCallbacksAndMessages(null);
        net.close();
        media.finishAll();   // a video still recording keeps what it already has
        if (pickCallback != null) {
            pickCallback.onReceiveValue(null);
            pickCallback = null;
        }
        ViewGroup parent = (ViewGroup) web.getParent();
        if (parent != null) parent.removeView(web);
        web.destroy();
        PhotoProvider.clear(this);   // the page that read the children's photos is gone: they leave the phone's cache too
        super.onDestroy();
    }

    /**
     * Phones put Wi-Fi to sleep between packets to save battery, which delays every command by tens of
     * milliseconds. While the app is on screen this lock keeps Wi-Fi awake (low-latency mode on Android 10+).
     */
    @SuppressWarnings("deprecation")
    private WifiManager.WifiLock createFastWifiLock() {
        try {
            WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wm == null) return null;
            int mode = Build.VERSION.SDK_INT >= 29
                    ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                    : WifiManager.WIFI_MODE_FULL_HIGH_PERF;
            WifiManager.WifiLock lock = wm.createWifiLock(mode, "NassarCar:drive");
            lock.setReferenceCounted(false);
            return lock;
        } catch (RuntimeException e) {
            return null;
        }
    }

    private void holdFastWifi(boolean on) {
        if (fastWifi == null) return;
        try {
            if (on) fastWifi.acquire();
            else if (fastWifi.isHeld()) fastWifi.release();
        } catch (RuntimeException ignored) {
            // the phone refused: the app works the same, only without the latency gain
        }
    }

    /**
     * The robot's address. Debug builds accept another one for tests on a computer, for example:
     * adb shell am start -n com.nassar.car/.MainActivity --es car 10.0.2.2:8080
     */
    private static String chooseHost(Intent intent) {
        if (BuildConfig.DEBUG && intent != null) {
            String other = intent.getStringExtra("car");
            if (other != null && other.matches("[A-Za-z0-9.-]+(:[0-9]{1,5})?")) return other;
        }
        return BuildConfig.CAR_HOST;
    }

    // ═══ finding the robot ═══

    @Override
    public void onCarSearch(boolean found) {
        if (!found) {
            renderOffline();
            return;
        }
        if (page == Page.NONE || page == Page.FAILED) {
            page = Page.LOADING;
            web.loadUrl(pageUrl);
        }
    }

    @Override
    public void onJoinFailed() {
        showStatus(getString(R.string.join_failed, BuildConfig.CAR_SSID));
    }

    private void startLooking() {
        if (needsLocalNetwork()) {
            main.removeCallbacks(searchTick);
            main.removeCallbacks(showHelp);
            renderLocalAsk();
            if (started && !askedLocal) askLocalNetwork();
            return;
        }
        if (lookingSince == 0) lookingSince = SystemClock.uptimeMillis();
        renderOffline();
        if (!started) return;
        main.removeCallbacks(searchTick);
        main.post(searchTick);
        main.removeCallbacks(showHelp);
        long wait = HELP_AFTER_MS - (SystemClock.uptimeMillis() - lookingSince);
        if (wait > 0) main.postDelayed(showHelp, wait);
    }

    /** First "looking for the robot…", then after a few seconds the steps and buttons to connect. */
    private void renderOffline() {
        if (page == Page.SHOWN) return;
        if (needsLocalNetwork()) {
            renderLocalAsk();
            return;
        }
        allow.setVisibility(View.GONE);
        connect.setVisibility(canJoin ? View.VISIBLE : View.GONE);
        findViewById(R.id.wifi).setVisibility(View.VISIBLE);
        findViewById(R.id.retry).setVisibility(View.VISIBLE);
        boolean help = lookingSince != 0 && SystemClock.uptimeMillis() - lookingSince >= HELP_AFTER_MS;
        title.setText(help ? R.string.offline_title : R.string.looking_title);
        message.setText(help ? getString(R.string.offline_msg, BuildConfig.CAR_SSID) : getString(R.string.looking_msg));
        actions.setVisibility(help ? View.VISIBLE : View.GONE);
        status.setVisibility(help && status.length() > 0 ? View.VISIBLE : View.GONE);
    }

    // ═══ Android 17+: the local network permission ═══

    /**
     * From Android 17 an app needs "Nearby devices" (ACCESS_LOCAL_NETWORK) to talk to an address such as
     * 192.168.4.1, and the WebView inherits the app's answer. Without it every request just times out.
     */
    private boolean needsLocalNetwork() {
        return Build.VERSION.SDK_INT >= 37
                && checkSelfPermission(Manifest.permission.ACCESS_LOCAL_NETWORK) != PackageManager.PERMISSION_GRANTED;
    }

    private void askLocalNetwork() {
        if (Build.VERSION.SDK_INT < 37 || isFinishing()) return;
        askedLocal = true;
        requestPermissions(new String[]{Manifest.permission.ACCESS_LOCAL_NETWORK}, ASK_LOCAL);
    }

    /** The offline screen with one button: Allow, or the app's settings once Android stops asking. */
    private void renderLocalAsk() {
        title.setText(R.string.local_title);
        message.setText(localRefused ? R.string.local_refused : R.string.local_msg);
        allow.setText(localRefused ? R.string.local_settings : R.string.local_allow);
        allow.setVisibility(View.VISIBLE);
        connect.setVisibility(View.GONE);
        findViewById(R.id.wifi).setVisibility(View.GONE);
        findViewById(R.id.retry).setVisibility(View.GONE);
        status.setVisibility(View.GONE);
        actions.setVisibility(View.VISIBLE);
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != ASK_LOCAL || Build.VERSION.SDK_INT < 37) return;
        if (!needsLocalNetwork()) {
            localRefused = false;
            startLooking();
            return;
        }
        // An empty answer means the window was closed without a choice: Android will ask again.
        localRefused = grantResults.length > 0
                && !shouldShowRequestPermissionRationale(Manifest.permission.ACCESS_LOCAL_NETWORK);
        renderLocalAsk();
    }

    private void openAppSettings() {
        try {
            startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Uri.fromParts("package", getPackageName(), null)));
        } catch (ActivityNotFoundException ignored) {
            // no settings screen on this device
        }
    }

    private void showStatus(String text) {
        status.setText(text);
        renderOffline();
    }

    private void showPage() {
        page = Page.SHOWN;
        lookingSince = 0;
        status.setText("");
        main.removeCallbacks(searchTick);
        main.removeCallbacks(showHelp);
        web.clearHistory();   // no way "back" into an earlier failed attempt
        web.setVisibility(View.VISIBLE);
        offline.setVisibility(View.GONE);
        web.requestFocus();
    }

    private void pageFailed() {
        mainFrameFailed = true;
        page = Page.FAILED;
        web.setVisibility(View.INVISIBLE);
        offline.setVisibility(View.VISIBLE);
        startLooking();
    }

    private void setUpOfflineScreen() {
        final String ssid = BuildConfig.CAR_SSID;
        ((TextView) findViewById(R.id.hint)).setText(getString(R.string.hint, host));
        allow.setOnClickListener(v -> {
            if (localRefused) openAppSettings();
            else askLocalNetwork();
        });
        canJoin = CarNetwork.canJoin(ssid);
        if (canJoin) {
            connect.setText(getString(R.string.connect, ssid));
            connect.setOnClickListener(v -> {
                if (net.join(ssid, BuildConfig.CAR_PASS)) showStatus(getString(R.string.join_wait, ssid));
                else openWifiSettings();
            });
        } else {
            connect.setVisibility(View.GONE);
        }
        findViewById(R.id.wifi).setOnClickListener(v -> openWifiSettings());
        findViewById(R.id.retry).setOnClickListener(v -> net.search());
    }

    private void openWifiSettings() {
        Intent panel = Build.VERSION.SDK_INT >= 29
                ? new Intent(Settings.Panel.ACTION_WIFI)
                : new Intent(Settings.ACTION_WIFI_SETTINGS);
        try {
            startActivity(panel);
        } catch (ActivityNotFoundException e) {
            try {
                startActivity(new Intent(Settings.ACTION_WIFI_SETTINGS));
            } catch (ActivityNotFoundException ignored) {
                // no Wi-Fi settings on this device
            }
        }
    }

    // ═══ the page ═══

    private void setUpWebView() {
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);                  // the page keeps this phone's choices in localStorage
        s.setMediaPlaybackRequiresUserGesture(false);  // dance music
        s.setUseWideViewPort(true);                    // honour the page's viewport tag
        s.setLoadWithOverviewMode(false);
        s.setSupportZoom(false);
        s.setBuiltInZoomControls(false);
        s.setDisplayZoomControls(false);
        s.setTextZoom(100);                            // the page layout was checked at this text size
        s.setAllowFileAccess(false);                 // no file:// pages (photos come as content:// links)
        s.setUserAgentString(s.getUserAgentString() + " NassarCarApp/" + BuildConfig.VERSION_NAME);
        web.setBackgroundColor(getColor(R.color.ink));
        web.setOverScrollMode(View.OVER_SCROLL_NEVER);
        web.setHapticFeedbackEnabled(false);           // the page gives its own short vibrations
        web.setWebViewClient(new PageClient());
        web.setWebChromeClient(new PageChrome());
        // Photos and videos from the camera go to the phone's gallery (the page's camera and record buttons)
        media = new MediaSaver(this, new MediaSaver.Host() {
            @Override
            public boolean robotPageShown() {
                return robotPage;
            }

            @Override
            public void askStoragePermission() {
                main.post(MainActivity.this::askStorage);
            }
        });
        web.addJavascriptInterface(media, "NassarApp");
        WebView.setWebContentsDebuggingEnabled(BuildConfig.DEBUG);
    }

    private final class PageClient extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            Uri u = request.getUrl();
            if (isRobot(u)) return false;
            openOutside(u);   // any link that leaves the robot opens in the phone's browser
            return true;
        }

        @Override
        public void onPageStarted(WebView view, String url, Bitmap favicon) {
            mainFrameFailed = false;
            robotPage = url != null && isRobot(Uri.parse(url));
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            if (mainFrameFailed) return;
            view.evaluateJavascript(PAGE_TWEAKS, null);
            if (page != Page.SHOWN) showPage();
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            if (request.isForMainFrame()) pageFailed();
        }

        @Override
        public void onReceivedHttpError(WebView view, WebResourceRequest request, WebResourceResponse response) {
            if (request.isForMainFrame()) pageFailed();
        }

        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            main.post(MainActivity.this::recreate);   // a crashed WebView cannot be used again
            return true;
        }
    }

    private final class PageChrome extends WebChromeClient {
        /** "Settings → Family" asks for a photo of each child (from the gallery or the camera), and for a sticker. */
        @Override
        public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback, FileChooserParams params) {
            if (pickCallback != null) pickCallback.onReceiveValue(null);
            pickCallback = callback;
            if (params.isCaptureEnabled() && takePhoto()) return true;   // "Take a photo"; with no camera app the gallery opens instead
            Intent pick = new Intent(Intent.ACTION_GET_CONTENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType(onlyImages(params.getAcceptTypes()) ? "image/*" : "*/*");
            if (params.getMode() == FileChooserParams.MODE_OPEN_MULTIPLE) {
                pick.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            }
            try {
                startActivityForResult(Intent.createChooser(pick, getString(R.string.pick_photo)), PICK_FILE);
                return true;
            } catch (ActivityNotFoundException e) {
                pickCallback = null;
                Toast.makeText(MainActivity.this, R.string.no_picker, Toast.LENGTH_LONG).show();
                return false;
            }
        }

        @Override
        public boolean onConsoleMessage(ConsoleMessage m) {
            if (BuildConfig.DEBUG) Log.d(TAG, m.message() + " (" + m.sourceId() + ":" + m.lineNumber() + ")");
            return true;
        }
    }

    /**
     * "Family → Take a photo" (an input with capture): the phone's camera app takes the photo straight away and
     * writes it into the app's cache through PhotoProvider. No camera permission: the camera app takes the picture.
     */
    private boolean takePhoto() {
        PhotoProvider.clear(this);
        File f = new File(PhotoProvider.dir(this), "kid_" + System.currentTimeMillis() + ".jpg");
        Uri out = PhotoProvider.uri(this, f.getName());
        Intent cam = new Intent(MediaStore.ACTION_IMAGE_CAPTURE);
        cam.putExtra(MediaStore.EXTRA_OUTPUT, out);
        cam.setClipData(ClipData.newRawUri("", out));   // lends the camera app this one file, nothing more
        cam.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            startActivityForResult(cam, TAKE_PHOTO);
            shotFile = f;
            return true;
        } catch (ActivityNotFoundException | SecurityException e) {
            return false;
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == PICK_FILE) {
            ValueCallback<Uri[]> cb = pickCallback;
            pickCallback = null;
            if (cb != null) cb.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(resultCode, data));
            return;
        }
        if (requestCode == TAKE_PHOTO) {
            ValueCallback<Uri[]> cb = pickCallback;
            File f = shotFile;
            pickCallback = null;
            shotFile = null;
            boolean took = resultCode == RESULT_OK && f != null && f.length() > 0;   // cancelled, or a camera app that wrote nothing
            if (!took && f != null) {
                //noinspection ResultOfMethodCallIgnored
                f.delete();
            }
            if (cb != null) cb.onReceiveValue(took ? new Uri[] { PhotoProvider.uri(this, f.getName()) } : null);
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    private static boolean onlyImages(String[] accept) {
        boolean any = false;
        if (accept == null) return false;
        for (String group : accept) {
            if (group == null) continue;
            for (String part : group.split(",")) {
                String type = part.trim().toLowerCase(Locale.ROOT);
                if (type.isEmpty()) continue;
                if (!type.startsWith("image/")) return false;
                any = true;
            }
        }
        return any;
    }

    private boolean isRobot(Uri u) {
        return "http".equals(u.getScheme()) && host.equalsIgnoreCase(u.getAuthority());
    }

    /** Android 9 and older keep the gallery behind the storage permission; Android 10+ never gets here. */
    private void askStorage() {
        if (Build.VERSION.SDK_INT >= 29 || isFinishing()) return;
        requestPermissions(new String[]{android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, ASK_STORAGE);
    }

    private void openOutside(Uri u) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, u));
        } catch (ActivityNotFoundException ignored) {
            // nothing can open it
        }
    }

    // ═══ Back button: closes the page's open panel first, then needs a second press to leave ═══

    @TargetApi(33)
    private void registerBack() {
        getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::goBack);
    }

    /** Android 12 and older. Android 13 and newer use {@link #registerBack}. */
    @Override
    @SuppressWarnings("deprecation")
    @SuppressLint("GestureBackNavigation")   // only reached below Android 13, where back gestures still call it
    public void onBackPressed() {
        goBack();
    }

    private void goBack() {
        if (page == Page.SHOWN && web.canGoBack()) {
            web.goBack();   // the page opens its panels with history.pushState and closes them on "back"
            return;
        }
        long t = SystemClock.uptimeMillis();
        if (backAt != 0 && t - backAt <= EXIT_WINDOW_MS) {
            finish();
            return;
        }
        backAt = t;
        Toast.makeText(this, R.string.exit_again, Toast.LENGTH_SHORT).show();
    }

    // ═══ full screen ═══

    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        Window w = getWindow();
        if (Build.VERSION.SDK_INT >= 30) {
            w.setDecorFitsSystemWindows(false);
            WindowInsetsController c = w.getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    /** Keeps the page clear of the camera notch, of system bars that stay visible, and of the keyboard. */
    @SuppressWarnings("deprecation")
    private void fitInsideScreen(View root) {
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            int l, t, r, b;
            if (Build.VERSION.SDK_INT >= 30) {
                Insets i = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout()
                        | WindowInsets.Type.ime());
                l = i.left;
                t = i.top;
                r = i.right;
                b = i.bottom;
            } else {
                l = insets.getSystemWindowInsetLeft();
                t = insets.getSystemWindowInsetTop();
                r = insets.getSystemWindowInsetRight();
                b = insets.getSystemWindowInsetBottom();
                if (Build.VERSION.SDK_INT >= 28) {
                    DisplayCutout cut = insets.getDisplayCutout();
                    if (cut != null) {
                        l = Math.max(l, cut.getSafeInsetLeft());
                        t = Math.max(t, cut.getSafeInsetTop());
                        r = Math.max(r, cut.getSafeInsetRight());
                        b = Math.max(b, cut.getSafeInsetBottom());
                    }
                }
            }
            v.setPadding(l, t, r, b);
            if (Build.VERSION.SDK_INT >= 30) return WindowInsets.CONSUMED;
            WindowInsets rest = insets.consumeSystemWindowInsets();
            return Build.VERSION.SDK_INT >= 28 ? rest.consumeDisplayCutout() : rest;
        });
    }
}
