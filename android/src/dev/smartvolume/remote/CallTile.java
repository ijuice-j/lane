package dev.smartvolume.remote;

import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;

/** Quick Settings tile: tap to start or end the Claude call without opening the app. */
public class CallTile extends TileService {
    private final Handler ui = new Handler(Looper.getMainLooper());

    @Override
    public void onStartListening() {
        refresh();
    }

    @Override
    public void onClick() {
        Tile cur = getQsTile();
        boolean wasOn = cur != null && cur.getState() == Tile.STATE_ACTIVE;
        show(Tile.STATE_UNAVAILABLE, wasOn ? "Ending…" : "Starting…");
        new Thread(() -> {
            String r = Remote.send(this, "/toggle", true);
            ui.post(() -> {
                if (r.startsWith("!") || r.startsWith("no-")) show(Tile.STATE_INACTIVE, Remote.describe(r));
                else refresh();
            });
        }).start();
    }

    private void refresh() {
        new Thread(() -> {
            String r = Remote.send(this, "/status", false);
            ui.post(() -> {
                if (r.startsWith("on-call")) show(Tile.STATE_ACTIVE, r.endsWith("muted") ? "On a call · muted" : "On a call");
                else if ("idle".equals(r)) show(Tile.STATE_INACTIVE, "Tap to start");
                else show(Tile.STATE_INACTIVE, Remote.describe(r));
            });
        }).start();
    }

    private void show(int state, String sub) {
        Tile t = getQsTile();
        if (t == null) return;
        t.setState(state);
        t.setLabel("Lane");
        if (Build.VERSION.SDK_INT >= 29) t.setSubtitle(sub);
        t.updateTile();
    }
}
