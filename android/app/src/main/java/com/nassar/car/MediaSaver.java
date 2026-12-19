package com.nassar.car;

import android.Manifest;
import android.annotation.SuppressLint;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.pm.PackageManager;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Base64;
import android.util.Log;
import android.webkit.JavascriptInterface;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * Saves photos and video clips taken from the robot's camera into the phone's gallery, in an album
 * called NASSAR_CAR (Pictures/NASSAR_CAR and Movies/NASSAR_CAR).
 *
 * The page calls it as {@code window.NassarApp}. Every method answers with a short word the page turns
 * into a message: {@code ok}, {@code perm} (Android 9 and older: storage permission needed, now asked),
 * {@code full} (no space left) or {@code err}. A video arrives in pieces about once a second and is
 * written straight to its file, so a long clip never has to fit in memory.
 *
 * Methods run on the WebView's own background thread, never on the UI thread.
 */
final class MediaSaver {

    interface Host {
        /** True only while the robot's own page is shown (the bridge is not offered to other pages). */
        boolean robotPageShown();

        /** Android 9 and older: ask for the storage permission (called on a background thread). */
        void askStoragePermission();
    }

    static final String ALBUM = "NASSAR_CAR";
    private static final String TAG = "NassarCar";
    private static final Pattern SAFE_NAME = Pattern.compile("[A-Za-z0-9_.-]{1,80}\\.(jpg|mp4|webm)");
    private static final int MAX_PHOTO_BYTES = 16 * 1024 * 1024;
    private static final int MAX_PIECE_BYTES = 16 * 1024 * 1024;
    private static final long LOW_SPACE_BYTES = 8L * 1024 * 1024;

    private final Context ctx;
    private final Host host;
    private final Map<String, Clip> clips = new HashMap<>();
    private int nextId = 1;

    /** One video being written. */
    private static final class Clip {
        Uri uri;          // Android 10+: the gallery entry, hidden until finished
        File file;        // Android 9 and older: the file itself
        String mime;
        OutputStream out;
        long bytes;
    }

    MediaSaver(Context ctx, Host host) {
        this.ctx = ctx.getApplicationContext();
        this.host = host;
    }

    // ═══ the page's calls ═══

    /**
     * The app's key (BuildConfig.CAR_APP_KEY, derived from the robot's Wi-Fi password exactly as app_key.h does).
     * The robot accepts driving and settings commands only with it; a plain browser is a viewer. Only the robot's
     * own page gets it.
     */
    @JavascriptInterface
    public String appKey() {
        return host.robotPageShown() ? BuildConfig.CAR_APP_KEY : "";
    }

    @JavascriptInterface
    public String savePhoto(String name, String base64) {
        if (!host.robotPageShown() || !validName(name, "jpg")) return "err";
        String perm = checkPermission();
        if (perm != null) return perm;
        byte[] data;
        try {
            data = Base64.decode(base64, Base64.DEFAULT);
        } catch (IllegalArgumentException e) {
            return "err";
        }
        if (data.length == 0 || data.length > MAX_PHOTO_BYTES) return "err";
        Clip c = new Clip();
        c.mime = "image/jpeg";
        try {
            open(c, name, false);
            c.out.write(data);
            c.out.close();
            c.out = null;
            publish(c);
            return "ok";
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "photo not saved", e);
            discard(c);
            return failure();
        }
    }

    /** Starts a video. Answers with its id ("r1", "r2"…) or with perm / full / err. */
    @JavascriptInterface
    public synchronized String recStart(String name, String mime) {
        if (!host.robotPageShown()) return "err";
        boolean mp4 = "video/mp4".equals(mime), webm = "video/webm".equals(mime);
        if (!(mp4 || webm) || !validName(name, mp4 ? "mp4" : "webm")) return "err";
        String perm = checkPermission();
        if (perm != null) return perm;
        finishAll();   // one recording at a time: keep anything left over from an earlier one
        Clip c = new Clip();
        c.mime = mime;
        try {
            open(c, name, true);
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "video not started", e);
            discard(c);
            return failure();
        }
        String id = "r" + (nextId++);
        clips.put(id, c);
        return id;
    }

    @JavascriptInterface
    public synchronized String recChunk(String id, String base64) {
        Clip c = clips.get(id);
        if (c == null || c.out == null) return "err";
        try {
            byte[] data = Base64.decode(base64, Base64.DEFAULT);
            if (data.length > MAX_PIECE_BYTES) return "err";
            c.out.write(data);
            c.bytes += data.length;
            return "ok";
        } catch (IOException | IllegalArgumentException e) {
            Log.w(TAG, "video piece not written", e);
            return failure();
        }
    }

    /** Ends a video: keep = 1 puts it in the gallery, keep = 0 throws it away. */
    @JavascriptInterface
    public synchronized String recEnd(String id, int keep) {
        Clip c = clips.remove(id);
        if (c == null) return "err";
        if (keep == 0 || c.bytes == 0) {
            discard(c);
            return keep == 0 ? "ok" : "err";
        }
        try {
            c.out.close();
            c.out = null;
            publish(c);
            return "ok";
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "video not finished", e);
            discard(c);
            return failure();
        }
    }

    /** The app is closing: keep what each unfinished video already has. */
    synchronized void finishAll() {
        for (String id : new ArrayList<>(clips.keySet())) recEnd(id, 1);
    }

    // ═══ storage ═══

    private static boolean validName(String name, String ext) {
        return name != null && SAFE_NAME.matcher(name).matches() && name.endsWith("." + ext);
    }

    /** null when saving may go ahead. */
    private String checkPermission() {
        if (Build.VERSION.SDK_INT >= 29) return null;   // the gallery needs no permission on Android 10+
        if (ctx.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED) {
            return null;
        }
        host.askStoragePermission();
        return "perm";
    }

    private void open(Clip c, String name, boolean video) throws IOException {
        if (Build.VERSION.SDK_INT >= 29) {
            ContentResolver cr = ctx.getContentResolver();
            ContentValues v = new ContentValues();
            v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
            v.put(MediaStore.MediaColumns.MIME_TYPE, c.mime);
            v.put(MediaStore.MediaColumns.RELATIVE_PATH,
                    (video ? Environment.DIRECTORY_MOVIES : Environment.DIRECTORY_PICTURES) + "/" + ALBUM);
            v.put(MediaStore.MediaColumns.IS_PENDING, 1);
            Uri table = video
                    ? MediaStore.Video.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY)
                    : MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
            c.uri = cr.insert(table, v);
            if (c.uri == null) throw new IOException("gallery refused the new item");
            c.out = cr.openOutputStream(c.uri, "w");
            if (c.out == null) throw new IOException("gallery item cannot be written");
        } else {
            File dir = new File(legacyRoot(video), ALBUM);
            if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot create " + dir);
            File f = new File(dir, name);
            int dot = name.lastIndexOf('.');
            for (int n = 1; f.exists() && n < 1000; n++) {
                f = new File(dir, name.substring(0, dot) + "_" + n + name.substring(dot));
            }
            c.file = f;
            c.out = new FileOutputStream(f);
        }
    }

    @SuppressWarnings("deprecation")
    private static File legacyRoot(boolean video) {
        return Environment.getExternalStoragePublicDirectory(
                video ? Environment.DIRECTORY_MOVIES : Environment.DIRECTORY_PICTURES);
    }

    /** Makes a finished file visible in the gallery. */
    private void publish(Clip c) {
        if (c.uri != null) {
            ContentValues done = new ContentValues();
            done.put(MediaStore.MediaColumns.IS_PENDING, 0);
            ctx.getContentResolver().update(c.uri, done, null, null);
        } else if (c.file != null) {
            MediaScannerConnection.scanFile(ctx, new String[]{c.file.getAbsolutePath()}, new String[]{c.mime}, null);
        }
    }

    private void discard(Clip c) {
        try {
            if (c.out != null) c.out.close();
        } catch (IOException ignored) {
            // already broken
        }
        c.out = null;
        try {
            if (c.uri != null) ctx.getContentResolver().delete(c.uri, null, null);
        } catch (RuntimeException ignored) {
            // nothing more to clean
        }
        if (c.file != null && c.file.exists() && !c.file.delete()) Log.w(TAG, "left behind " + c.file);
    }

    /** full when the phone has run out of space, otherwise err (only tells the two apart; frees nothing). */
    @SuppressLint("UsableSpace")
    private String failure() {
        try {
            File root = Build.VERSION.SDK_INT >= 29 ? ctx.getExternalFilesDir(null) : legacyRoot(false);
            if (root != null && root.getUsableSpace() < LOW_SPACE_BYTES) return "full";
        } catch (RuntimeException ignored) {
            // unknown: report a plain error
        }
        return "err";
    }
}
