package dev.smartvolume.remote;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ServiceInfo;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/**
 * Records the phone mic (call-style noise and echo cleanup) and streams it to the Lane Cable tray
 * app on the PC: key + '\n', then raw 48 kHz mono 16-bit PCM. Reconnects by itself if the
 * network drops, until the user stops it.
 */
public class MicService extends Service {
    static final int PORT = 47810, RATE = 48000;
    static final String ACTION_STOP = "dev.smartvolume.remote.MIC_STOP";

    /** What the screen shows. */
    enum State { OFF, CONNECTING, LIVE, ERROR }
    interface Listener { void onState(State s, String detail, float level); }

    static volatile State state = State.OFF;
    static volatile String detail = "";
    static volatile float level;
    static volatile boolean muted;
    private static Listener listener;
    private static final Handler ui = new Handler(Looper.getMainLooper());

    static void setListener(Listener l) { listener = l; if (l != null) l.onState(state, detail, level); }
    /** Only clears the listener if it is still the caller's (screens hand over in onPause/onResume). */
    static void clearListener(Listener l) { if (listener == l) listener = null; }

    private static void post(State s, String d) {
        state = s; detail = d;
        ui.post(() -> { if (listener != null) listener.onState(state, detail, level); });
    }

    static SharedPreferences prefs(Context c) { return c.getSharedPreferences("cable", MODE_PRIVATE); }
    static String host(Context c) { return prefs(c).getString("host", ""); }
    /** Turn the phone mic on by itself whenever Lane is opened (Settings switch, on by default). */
    static boolean auto(Context c) { return prefs(c).getBoolean("auto", true); }
    static void setAuto(Context c, boolean on) { prefs(c).edit().putBoolean("auto", on).apply(); }

    /** Starts the mic if auto-connect is on, it's set up, it isn't running and permission was given. */
    static void autoStart(android.app.Activity a) {
        if (!auto(a) || state != State.OFF || host(a).isEmpty() || key(a).length() != 32) return;
        if (a.checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) != android.content.pm.PackageManager.PERMISSION_GRANTED) return;
        muted = false;
        try { a.startForegroundService(new Intent(a, MicService.class)); } catch (Exception ignored) { }
    }
    static String key(Context c) { return prefs(c).getString("key", ""); }
    static void save(Context c, String host, String key) {
        prefs(c).edit().putString("host", host.trim()).putString("key", key.trim()).apply();
    }

    private volatile boolean running;
    private Thread worker;
    private PowerManager.WakeLock wake;
    private WifiManager.WifiLock wifi;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) { stopSelf(); return START_NOT_STICKY; }
        if (Build.VERSION.SDK_INT >= 29) startForeground(1, notification(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE);
        else startForeground(1, notification());
        if (!running) {
            running = true;
            PowerManager pm = (PowerManager) getSystemService(POWER_SERVICE);
            wake = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Lane:mic");
            wake.acquire();
            WifiManager wm = (WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
            wifi = wm.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "Lane:wifi");
            wifi.acquire();
            worker = new Thread(this::loop, "lane-mic");
            worker.start();
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        running = false;
        if (worker != null) worker.interrupt();
        if (wake != null && wake.isHeld()) wake.release();
        if (wifi != null && wifi.isHeld()) wifi.release();
        level = 0;
        post(State.OFF, "");
        super.onDestroy();
    }

    private void loop() {
        int frame = RATE / 50;   // 20 ms
        int min = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        AudioRecord rec;
        try {
            rec = new AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION, RATE,
                    AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, Math.max(min, frame * 2 * 4));
        } catch (SecurityException e) {
            post(State.ERROR, "Microphone permission is off");
            return;
        }
        if (rec.getState() != AudioRecord.STATE_INITIALIZED) { post(State.ERROR, "Couldn't open the microphone"); return; }
        rec.startRecording();
        short[] pcm = new short[frame];
        byte[] out = new byte[frame * 2];
        try {
            while (running) {
                String h = host(this), k = key(this);
                if (h.isEmpty() || k.length() != 32) { post(State.ERROR, "Add the PC address and key in settings"); sleep(1500); continue; }
                post(State.CONNECTING, "Connecting to your PC…");
                Socket s = connectAny(h);
                if (s == null) { post(State.ERROR, "Can't reach the PC on Tailscale or Wi-Fi. Is Lane Cable running there?"); sleep(2000); continue; }
                try {
                    s.setSoTimeout(4000);
                    OutputStream os = s.getOutputStream();
                    os.write((k + "\n").getBytes(StandardCharsets.US_ASCII));
                    os.flush();
                    byte[] reply = new byte[8];
                    InputStream is = s.getInputStream();
                    int n = is.read(reply);
                    String r = n > 0 ? new String(reply, 0, n, StandardCharsets.US_ASCII).trim() : "";
                    if (!r.equals("OK")) { post(State.ERROR, r.equals("BADKEY") ? "The key doesn't match the PC" : "The PC refused the connection"); sleep(3000); continue; }
                    post(State.LIVE, "Your voice is going to the PC");
                    while (running) {
                        int got = rec.read(pcm, 0, frame);
                        if (got <= 0) continue;
                        int peak = 0;
                        for (int i = 0; i < got; i++) {
                            short v = muted ? 0 : pcm[i];
                            int a = Math.abs((int) pcm[i]); if (a > peak) peak = a;
                            out[2 * i] = (byte) v; out[2 * i + 1] = (byte) (v >> 8);
                        }
                        os.write(out, 0, got * 2);
                        level = muted ? 0 : peak / 32768f;
                        ui.post(() -> { if (listener != null) listener.onState(state, detail, level); });
                    }
                } catch (Exception e) {
                    try { s.close(); } catch (Exception ignored) { }
                    if (!running) break;
                    post(State.ERROR, "Can't reach the PC. Is Lane Cable running there?");
                    level = 0;
                    sleep(2000);
                }
            }
        } finally {
            rec.stop();
            rec.release();
        }
    }

    /** The PC address setting may list several addresses (Tailscale, home Wi-Fi), comma separated: try each. */
    private static Socket connectAny(String hosts) {
        for (String h : hosts.split("[,\\s]+")) {
            if (h.isEmpty()) continue;
            Socket s = new Socket();
            try {
                s.setTcpNoDelay(true);
                s.connect(new InetSocketAddress(h, PORT), 2500);
                return s;
            } catch (Exception e) {
                try { s.close(); } catch (Exception ignored) { }
            }
        }
        return null;
    }

    private static void sleep(long ms) { try { Thread.sleep(ms); } catch (InterruptedException ignored) { } }

    private Notification notification() {
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        nm.createNotificationChannel(new NotificationChannel("mic", "Microphone", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, SettingsActivity.class),
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, MicService.class).setAction(ACTION_STOP),
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this, "mic")
                .setSmallIcon(R.drawable.ic_mic)
                .setContentTitle("Lane · phone mic")
                .setContentText("Your phone is the PC's microphone")
                .setContentIntent(open)
                .setOngoing(true)
                .addAction(new Notification.Action.Builder(null, "Stop", stop).build())
                .build();
    }
}
