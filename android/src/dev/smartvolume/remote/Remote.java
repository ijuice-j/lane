package dev.smartvolume.remote;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/** Talks to the smartVolume tray app on the PC over Tailscale. */
final class Remote {
    static final int PORT = 47800;

    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("remote", Context.MODE_PRIVATE);
    }

    static String host(Context c) { return prefs(c).getString("host", ""); }
    static String key(Context c)  { return prefs(c).getString("key", ""); }

    static void save(Context c, String host, String key) {
        prefs(c).edit().putString("host", host.trim()).putString("key", key.trim()).apply();
    }

    /**
     * Sends one request and returns the PC's answer: "on-call", "idle", "done", "no-claude",
     * "no-button", or an error starting with "!". Call it off the main thread.
     */
    static String send(Context c, String path, boolean post) {
        String host = host(c), key = key(c);
        if (host.isEmpty() || key.isEmpty()) return "!setup";
        HttpURLConnection h = null;
        try {
            h = (HttpURLConnection) new URL("http://" + host + ":" + PORT + path).openConnection();
            h.setConnectTimeout(4000);
            h.setReadTimeout(15000);
            h.setUseCaches(false);
            h.setRequestProperty("X-Key", key);
            if (post) {
                h.setRequestMethod("POST");
                h.setDoOutput(true);
                h.setFixedLengthStreamingMode(0);
                h.getOutputStream().close();
            }
            int code = h.getResponseCode();
            String body = read(code < 400 ? h.getInputStream() : h.getErrorStream());
            return code == 200 ? body : "!" + body;
        } catch (IOException e) {
            return "!offline";
        } finally {
            if (h != null) h.disconnect();
        }
    }

    private static String read(InputStream in) throws IOException {
        if (in == null) return "";
        ByteArrayOutputStream out = new ByteArrayOutputStream(64);
        byte[] buf = new byte[256];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        in.close();
        return out.toString("UTF-8").trim();
    }

    static String describe(String r) {
        switch (r) {
            case "on-call":   return "On a call";
            case "on-call-muted": return "On a call (muted)";
            case "idle":      return "Not on a call";
            case "done":      return "Done";
            case "no-claude": return "The Claude app isn't open on the PC";
            case "no-button": return "Couldn't find that button in the Claude app";
            case "!setup":    return "Open PC settings to add the address and key";
            case "!offline":  return "Can't reach the PC. Is Tailscale on, and the PC awake?";
            case "!bad key":  return "The key doesn't match the PC";
            default:          return r;
        }
    }
}
