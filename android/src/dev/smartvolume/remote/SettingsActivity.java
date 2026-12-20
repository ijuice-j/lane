package dev.smartvolume.remote;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import java.util.function.Consumer;

/**
 * Lane settings: a white page. The phone-as-PC-microphone feature (Lane Cable) lives here,
 * along with the PC connection details for the call remote and for the mic.
 */
public class SettingsActivity extends Activity implements MicService.Listener {
    private static final int RED = CallButton.RED, PAGE = 0xFFFFFFFF, CARD = 0xFFF4F4F5, LINE = 0xFFE6E6E8,
            INK = 0xFF0A0A0A, SOFT = 0xFF6B6B70, FAINT = 0xFF9A9AA0;

    private Switch micSwitch, muteSwitch;
    private TextView micState, cableHostValue, cableKeyValue, laneHostValue, laneKeyValue;
    private LinearLayout muteRow;
    private View levelTrack;
    private View levelFill;
    private boolean updating;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().setStatusBarColor(PAGE);
        getWindow().setNavigationBarColor(PAGE);
        getWindow().setBackgroundDrawable(new ColorDrawable(PAGE));
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        setContentView(buildUi());
        refreshValues();
    }

    @Override protected void onResume() { super.onResume(); MicService.setListener(this); }
    @Override protected void onPause() { MicService.clearListener(this); super.onPause(); }

    // ---------- layout ----------

    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(PAGE);
        scroll.setFillViewport(true);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(16), dp(12), dp(16), dp(32));
        scroll.addView(col);

        // top bar: back + title
        LinearLayout bar = new LinearLayout(this);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        TextView back = text("‹", 34, INK, false);
        back.setGravity(Gravity.CENTER);
        back.setPadding(0, 0, 0, dp(4));
        back.setBackground(ripple(0, dp(22)));
        back.setContentDescription("Back");
        back.setOnClickListener(v -> finish());
        bar.addView(back, new LinearLayout.LayoutParams(dp(44), dp(44)));
        TextView title = text("Settings", 26, INK, true);
        title.setPadding(dp(6), 0, 0, 0);
        bar.addView(title);
        col.addView(bar);

        // ---- phone microphone ----
        section(col, "Phone microphone");
        LinearLayout mic = card(col);

        LinearLayout micRow = row();
        LinearLayout micText = new LinearLayout(this);
        micText.setOrientation(LinearLayout.VERTICAL);
        micText.addView(text("Use phone as PC mic", 16, INK, true));
        micState = text("", 13, SOFT, false);
        micState.setPadding(0, dp(3), 0, 0);
        micText.addView(micState);
        micRow.addView(micText, new LinearLayout.LayoutParams(0, -2, 1f));
        micSwitch = redSwitch();
        micSwitch.setOnCheckedChangeListener((s, on) -> { if (!updating) setMic(on); });
        micRow.addView(micSwitch);
        micRow.setOnClickListener(v -> micSwitch.toggle());
        mic.addView(micRow);

        // live voice level
        FrameLayout track = new FrameLayout(this);
        track.setBackground(rounded(LINE, dp(2)));
        levelFill = new View(this);
        levelFill.setBackground(rounded(RED, dp(2)));
        track.addView(levelFill, new FrameLayout.LayoutParams(0, -1));
        levelTrack = track;
        LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(-1, dp(4));
        tp.setMargins(dp(16), 0, dp(16), dp(14));
        mic.addView(track, tp);

        divider(mic);
        muteRow = row();
        LinearLayout muteText = new LinearLayout(this);
        muteText.setOrientation(LinearLayout.VERTICAL);
        muteText.addView(text("Mute phone mic", 16, INK, false));
        TextView mt = text("Sends silence without disconnecting", 13, SOFT, false);
        mt.setPadding(0, dp(3), 0, 0);
        muteText.addView(mt);
        muteRow.addView(muteText, new LinearLayout.LayoutParams(0, -2, 1f));
        muteSwitch = redSwitch();
        muteSwitch.setOnCheckedChangeListener((s, on) -> { if (!updating) { MicService.muted = on; onState(MicService.state, MicService.detail, MicService.level); } });
        muteRow.addView(muteSwitch);
        muteRow.setOnClickListener(v -> muteSwitch.toggle());
        mic.addView(muteRow);

        // auto-connect
        LinearLayout autoCard = card(col);
        LinearLayout.LayoutParams acp = (LinearLayout.LayoutParams) autoCard.getLayoutParams();
        acp.topMargin = dp(10);
        LinearLayout autoRow = row();
        LinearLayout autoText = new LinearLayout(this);
        autoText.setOrientation(LinearLayout.VERTICAL);
        autoText.addView(text("Connect when Lane opens", 16, INK, false));
        TextView at = text("Turns the phone mic on by itself", 13, SOFT, false);
        at.setPadding(0, dp(3), 0, 0);
        autoText.addView(at);
        autoRow.addView(autoText, new LinearLayout.LayoutParams(0, -2, 1f));
        Switch autoSwitch = redSwitch();
        autoSwitch.setChecked(MicService.auto(this));
        autoSwitch.setOnCheckedChangeListener((sw, on) -> MicService.setAuto(this, on));
        autoRow.addView(autoSwitch);
        autoRow.setOnClickListener(v -> autoSwitch.toggle());
        autoCard.addView(autoRow);

        note(col, "On your PC, pick \u201cLane Cable\u201d as the microphone in Claude. Lane must be running on the PC.");

        // ---- mic connection ----
        section(col, "Phone mic connection");
        LinearLayout cc = card(col);
        cableHostValue = valueRow(cc, "PC addresses", v -> edit("PC addresses",
                "Tailscale and Wi-Fi, comma separated", MicService.host(this), false,
                s -> { MicService.save(this, s, MicService.key(this)); refreshValues(); }));
        divider(cc);
        cableKeyValue = valueRow(cc, "Key", v -> edit("Phone mic key", "From LaneCable.key on your PC",
                MicService.key(this), true, s -> { MicService.save(this, MicService.host(this), s); refreshValues(); }));

        // ---- call remote connection ----
        section(col, "Call remote connection");
        LinearLayout rc = card(col);
        laneHostValue = valueRow(rc, "PC address", v -> edit("PC address", "Tailscale address, 100.x.x.x",
                Remote.host(this), false, s -> { Remote.save(this, s, Remote.key(this)); refreshValues(); }));
        divider(rc);
        laneKeyValue = valueRow(rc, "Key", v -> edit("Call remote key", "From Lane.key on your PC",
                Remote.key(this), true, s -> { Remote.save(this, Remote.host(this), s); refreshValues(); }));

        // ---- about ----
        section(col, "About");
        LinearLayout ab = card(col);
        String ver = "";
        try { ver = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (Exception ignored) { }
        LinearLayout vr = row();
        vr.addView(text("Lane", 16, INK, false), new LinearLayout.LayoutParams(0, -2, 1f));
        vr.addView(text("Version " + ver, 14, SOFT, false));
        ab.addView(vr);
        return scroll;
    }

    // ---------- mic ----------

    private void setMic(boolean on) {
        micSwitch.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        if (!on) {
            startService(new Intent(this, MicService.class).setAction(MicService.ACTION_STOP));
            return;
        }
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED
                || (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)) {
            requestPermissions(Build.VERSION.SDK_INT >= 33
                    ? new String[]{Manifest.permission.RECORD_AUDIO, Manifest.permission.POST_NOTIFICATIONS}
                    : new String[]{Manifest.permission.RECORD_AUDIO}, 1);
            return;
        }
        startMic();
    }

    private void startMic() {
        MicService.muted = false;
        startForegroundService(new Intent(this, MicService.class));
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] perms, int[] res) {
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) startMic();
        else {
            setChecked(micSwitch, false);
            micState.setText("Lane needs microphone access to send your voice");
        }
    }

    @Override
    public void onState(MicService.State s, String detail, float level) {
        boolean on = s != MicService.State.OFF;
        setChecked(micSwitch, on);
        setChecked(muteSwitch, MicService.muted);
        muteRow.setEnabled(on);
        muteSwitch.setEnabled(on);
        muteRow.setAlpha(on ? 1f : 0.4f);
        switch (s) {
            case OFF:        micState.setText("Off"); micState.setTextColor(SOFT); break;
            case CONNECTING: micState.setText("Connecting to your PC…"); micState.setTextColor(SOFT); break;
            case LIVE:       micState.setText(MicService.muted ? "Live · muted" : "Live · your voice is going to the PC"); micState.setTextColor(RED); break;
            case ERROR:      micState.setText(detail); micState.setTextColor(RED); break;
        }
        boolean live = s == MicService.State.LIVE && !MicService.muted;
        levelTrack.setVisibility(on ? View.VISIBLE : View.GONE);
        int w = levelTrack.getWidth();
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) levelFill.getLayoutParams();
        lp.width = live ? (int) (w * Math.min(1f, level * 3f)) : 0;
        levelFill.setLayoutParams(lp);
    }

    private void setChecked(Switch sw, boolean v) {
        if (sw.isChecked() == v) return;
        updating = true; sw.setChecked(v); updating = false;
    }

    private void refreshValues() {
        String ch = MicService.host(this);
        cableHostValue.setText(ch.isEmpty() ? "Not set" : ch.replace(",", " · "));
        cableKeyValue.setText(MicService.key(this).isEmpty() ? "Not set" : "••••••••");
        String lh = Remote.host(this);
        laneHostValue.setText(lh.isEmpty() ? "Not set" : lh);
        laneKeyValue.setText(Remote.key(this).isEmpty() ? "Not set" : "••••••••");
    }

    // ---------- pieces ----------

    private void section(LinearLayout col, String s) {
        TextView t = text(s.toUpperCase(), 12, FAINT, true);
        t.setLetterSpacing(0.08f);
        t.setPadding(dp(6), dp(26), 0, dp(8));
        col.addView(t);
    }

    private LinearLayout card(LinearLayout col) {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setBackground(rounded(CARD, dp(18)));
        c.setClipToOutline(true);
        col.addView(c);
        return c;
    }

    private void note(LinearLayout col, String s) {
        TextView t = text(s, 13, SOFT, false);
        t.setPadding(dp(6), dp(10), dp(6), 0);
        t.setLineSpacing(0, 1.15f);
        col.addView(t);
    }

    private LinearLayout row() {
        LinearLayout r = new LinearLayout(this);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(dp(60));
        r.setPadding(dp(16), dp(12), dp(14), dp(12));
        r.setBackground(ripple(0, 0));
        return r;
    }

    private TextView valueRow(LinearLayout card, String label, View.OnClickListener click) {
        LinearLayout r = row();
        r.addView(text(label, 16, INK, false), new LinearLayout.LayoutParams(0, -2, 1f));
        TextView v = text("", 14, SOFT, false);
        v.setSingleLine(true);
        v.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        v.setMaxWidth(dp(200));
        r.addView(v);
        TextView chev = text("›", 22, FAINT, false);
        chev.setPadding(dp(10), 0, 0, dp(2));
        r.addView(chev);
        r.setOnClickListener(click);
        card.addView(r);
        return v;
    }

    private void divider(LinearLayout card) {
        View d = new View(this);
        d.setBackgroundColor(LINE);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, Math.max(1, dp(1) / 2 + 1));
        p.leftMargin = dp(16);
        card.addView(d, p);
    }

    private Switch redSwitch() {
        Switch s = new Switch(this);
        int[][] st = {{android.R.attr.state_checked}, {}};
        s.setThumbTintList(new ColorStateList(st, new int[]{RED, 0xFFFFFFFF}));
        s.setTrackTintList(new ColorStateList(st, new int[]{0x66DA2020, 0xFFCFCFD4}));
        return s;
    }

    private void edit(String title, String hint, String value, boolean secret, Consumer<String> save) {
        EditText e = new EditText(this);
        e.setHint(hint);
        e.setText(value);
        e.setSingleLine(true);
        e.setTextColor(INK);
        e.setHintTextColor(FAINT);
        e.setBackgroundTintList(ColorStateList.valueOf(RED));
        e.setInputType(secret ? InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD
                              : InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        FrameLayout box = new FrameLayout(this);
        box.setPadding(dp(22), dp(8), dp(22), 0);
        box.addView(e);
        AlertDialog d = new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Light_Dialog_Alert)
                .setTitle(title)
                .setView(box)
                .setPositiveButton("Save", (x, w) -> save.accept(e.getText().toString()))
                .setNegativeButton("Cancel", null)
                .show();
        d.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(RED);
        d.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(SOFT);
        if (d.getWindow() != null) d.getWindow().setBackgroundDrawable(rounded(PAGE, dp(20)));
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setTypeface(Typeface.create(bold ? "sans-serif-medium" : "sans-serif", Typeface.NORMAL));
        return t;
    }

    private GradientDrawable rounded(int fill, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(radius);
        return d;
    }

    private Drawable ripple(int fill, int radius) {
        GradientDrawable mask = rounded(0xFFFFFFFF, Math.max(radius, 1));
        return new RippleDrawable(ColorStateList.valueOf(0x14000000), fill == 0 ? null : rounded(fill, radius), mask);
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }
}
