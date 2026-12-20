package dev.smartvolume.remote;

import android.animation.ArgbEvaluator;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.content.res.ColorStateList;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Lane: remote for the Claude voice call on the PC: start/end, mute, connection state. */
public class MainActivity extends Activity implements MicService.Listener {
    // Lane palette: the icon's red, plus white and black.
    // The page is black while idle and fades to Lane red while on a call. Controls are white,
    // on translucent white surfaces that read on both backgrounds.
    private static final int RED = CallButton.RED, BLACK = CallButton.BLACK,
            SURFACE = 0x1AFFFFFF, STROKE = 0x33FFFFFF,
            TEXT = 0xFFFFFFFF, MUTED = 0xD9FFFFFF, ERROR = 0xFFFFFFFF,
            DLG = 0xFF161616, DLG_STROKE = 0xFF2A2A2A, DLG_MUTED = 0xFF8C8C8C;
    private static final long POLL_MS = 3000;

    private final ExecutorService net = Executors.newSingleThreadExecutor();
    private final Handler ui = new Handler(Looper.getMainLooper());

    private CallButton call;
    private TextView title, subtitle, pillText, micPillText, error, muteLabel;
    private View pillDot, micPillDot, micPill;
    private FrameLayout muteBtn;
    private ImageView muteIcon;

    private boolean busy, onCall, muted, resumed;
    private int page = BLACK;                     // current page colour (animated)
    private boolean pageRed;                      // where the page is heading
    private ValueAnimator pageAnim;
    private android.graphics.drawable.ColorDrawable pageFill;
    private GradientDrawable pageGlow;
    private boolean sawIdle;  // the timer only runs for calls we saw start, so it is never wrong
    private long callSince;   // elapsed-realtime when we saw the call start, 0 if unknown

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (!busy) refresh();
            if (resumed) ui.postDelayed(this, POLL_MS);
        }
    };
    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (onCall && !busy) subtitle.setText(callSince > 0 ? clock() : "Tap to hang up");
            if (resumed && onCall) ui.postDelayed(this, 1000);
        }
    };

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        takeSetupExtras(getIntent());
        getWindow().setStatusBarColor(BLACK);
        getWindow().setNavigationBarColor(BLACK);
        setContentView(buildUi());
        showIdle(false);
        sawIdle = false;          // not known yet: wait for the PC's first answer
        setPill(MUTED, "Connecting to your PC…");
        if (Remote.host(this).isEmpty()) ui.post(this::openSettings);
        onState(MicService.state, MicService.detail, MicService.level);
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); takeSetupExtras(i); }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        MicService.autoStart(this);    // phone mic connects by itself when Lane opens
        MicService.setListener(this);
        ui.removeCallbacks(poll);
        ui.post(poll);
    }

    @Override protected void onPause() {
        resumed = false;
        MicService.clearListener(this);
        ui.removeCallbacks(poll);
        ui.removeCallbacks(tick);
        super.onPause();
    }

    @Override protected void onDestroy() { net.shutdownNow(); super.onDestroy(); }

    // ---------- layout ----------

    private View buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        pageFill = new android.graphics.drawable.ColorDrawable(BLACK);
        pageGlow = new GradientDrawable();
        pageGlow.setGradientType(GradientDrawable.RADIAL_GRADIENT);
        pageGlow.setGradientRadius(dp(260));
        pageGlow.setGradientCenter(0.5f, 0.47f);
        root.setBackground(new android.graphics.drawable.LayerDrawable(new Drawable[]{pageFill, pageGlow}));
        root.setPadding(dp(24), dp(20), dp(24), dp(28));

        // header: name + settings
        LinearLayout header = new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        ImageView logo = new ImageView(this);
        logo.setImageResource(R.mipmap.ic_launcher);
        logo.setScaleType(ImageView.ScaleType.CENTER_CROP);
        logo.setBackground(rounded(RED, 0, dp(10)));
        // white stroke drawn on top of the artwork so the icon stands out on the red page
        GradientDrawable stroke = new GradientDrawable();
        stroke.setCornerRadius(dp(10));
        stroke.setStroke(dp(2), TEXT);
        logo.setForeground(stroke);
        logo.setClipToOutline(true);
        header.addView(logo, new LinearLayout.LayoutParams(dp(34), dp(34)));
        TextView name = text("Lane", 22, TEXT, true);
        name.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        name.setPadding(dp(12), 0, 0, 0);
        header.addView(name, new LinearLayout.LayoutParams(0, -2, 1f));
        ImageView gear = new ImageView(this);
        gear.setImageResource(R.drawable.ic_settings);
        gear.setColorFilter(TEXT);
        gear.setPadding(dp(10), dp(10), dp(10), dp(10));
        gear.setBackground(ripple(SURFACE, dp(22), STROKE));
        gear.setContentDescription("Settings");
        gear.setOnClickListener(v -> openSettings());
        header.addView(gear, new LinearLayout.LayoutParams(dp(44), dp(44)));
        root.addView(header);

        // connection pill
        LinearLayout pill = new LinearLayout(this);
        pill.setGravity(Gravity.CENTER_VERTICAL);
        pill.setPadding(dp(12), dp(7), dp(14), dp(7));
        pill.setBackground(rounded(SURFACE, STROKE, dp(16)));
        pillDot = new View(this);
        pill.addView(pillDot, new LinearLayout.LayoutParams(dp(8), dp(8)));
        pillText = text("", 13, MUTED, false);
        pillText.setPadding(dp(8), 0, 0, 0);
        pill.addView(pillText);
        LinearLayout pills = new LinearLayout(this);
        pills.setOrientation(LinearLayout.VERTICAL);
        pills.addView(pill, new LinearLayout.LayoutParams(-2, -2));

        // phone mic (Lane Cable) status; tap to open its settings
        LinearLayout mp0 = new LinearLayout(this);
        mp0.setGravity(Gravity.CENTER_VERTICAL);
        mp0.setPadding(dp(12), dp(7), dp(14), dp(7));
        mp0.setBackground(ripple(SURFACE, dp(16), STROKE));
        micPillDot = new View(this);
        mp0.addView(micPillDot, new LinearLayout.LayoutParams(dp(8), dp(8)));
        micPillText = text("", 13, MUTED, false);
        micPillText.setPadding(dp(8), 0, 0, 0);
        mp0.addView(micPillText);
        mp0.setOnClickListener(v -> openSettings());
        micPill = mp0;
        LinearLayout.LayoutParams mpp = new LinearLayout.LayoutParams(-2, -2);
        mpp.topMargin = dp(8);
        pills.addView(mp0, mpp);

        LinearLayout.LayoutParams pp = new LinearLayout.LayoutParams(-2, -2);
        pp.topMargin = dp(10);
        root.addView(pills, pp);

        error = text("", 13, ERROR, true);
        error.setGravity(Gravity.START);
        error.setPadding(dp(2), dp(10), 0, 0);
        error.setVisibility(View.GONE);
        root.addView(error);

        root.addView(new View(this), new LinearLayout.LayoutParams(1, 0, 1f));

        // big button + labels
        call = new CallButton(this);
        call.setOnClickListener(v -> act(onCall ? "/end" : "/start"));
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(dp(260), dp(260));
        cp.gravity = Gravity.CENTER_HORIZONTAL;
        root.addView(call, cp);

        title = text("", 26, TEXT, true);
        title.setPadding(0, dp(18), 0, 0);
        root.addView(title, new LinearLayout.LayoutParams(-1, -2));
        subtitle = text("", 15, MUTED, false);
        subtitle.setPadding(0, dp(6), 0, 0);
        root.addView(subtitle, new LinearLayout.LayoutParams(-1, -2));

        root.addView(new View(this), new LinearLayout.LayoutParams(1, 0, 1f));

        // mute
        muteBtn = new FrameLayout(this);
        muteIcon = new ImageView(this);
        muteIcon.setImageResource(R.drawable.ic_mic);
        FrameLayout.LayoutParams ip = new FrameLayout.LayoutParams(dp(28), dp(28), Gravity.CENTER);
        muteBtn.addView(muteIcon, ip);
        muteBtn.setOnClickListener(v -> act("/mute"));
        muteBtn.setContentDescription("Mute microphone");
        LinearLayout.LayoutParams mp = new LinearLayout.LayoutParams(dp(68), dp(68));
        mp.gravity = Gravity.CENTER_HORIZONTAL;
        root.addView(muteBtn, mp);
        muteLabel = text("Mute", 13, MUTED, false);
        muteLabel.setPadding(0, dp(8), 0, 0);
        root.addView(muteLabel, new LinearLayout.LayoutParams(-1, -2));
        paintPage(0f);
        paintMute();
        return root;
    }

    // ---------- states ----------

    private void showIdle(boolean animate) {
        onCall = false; muted = false; callSince = 0; sawIdle = true;
        call.setState(false, animate);
        setPage(false, animate);
        title.setText("Ready");
        subtitle.setText("Tap to talk to Claude");
        paintMute();
    }

    private void showOnCall(boolean isMuted, boolean animate) {
        if (!onCall && sawIdle) callSince = SystemClock.elapsedRealtime();
        onCall = true; muted = isMuted;
        call.setState(true, animate);
        setPage(true, animate);
        title.setText(muted ? "On a call · muted" : "On a call");
        subtitle.setText(callSince > 0 ? clock() : "Tap to hang up");
        paintMute();
        ui.removeCallbacks(tick);
        ui.post(tick);
    }

    private void showBusy(String what) {
        busy = true;
        call.setBusy(true);
        title.setText(what);
        subtitle.setText("Waiting for the Claude app on your PC…");
        muteBtn.setEnabled(false);
        muteBtn.setAlpha(0.35f);
        error.setVisibility(View.GONE);
    }

    private void endBusy() {
        busy = false;
        call.setBusy(false);
        paintMute();
    }

    /** Applies an answer from the PC ("idle", "on-call", "on-call-muted" or an error). */
    private void apply(String r, boolean animate) {
        switch (r) {
            case "idle":          setPill(TEXT, "Connected to your PC"); showIdle(animate); break;
            case "on-call":       setPill(TEXT, "Connected to your PC"); showOnCall(false, animate); break;
            case "on-call-muted": setPill(TEXT, "Connected to your PC"); showOnCall(true, animate); break;
            case "no-claude":     setPill(MUTED, "PC connected · Claude app not open"); showIdle(animate); break;
            case "!offline":      setPill(MUTED, "Can't reach your PC"); break;
            case "!setup":        setPill(MUTED, "Not set up"); break;
            default:              if (r.startsWith("!")) setPill(pageRed ? BLACK : RED, Remote.describe(r));
        }
    }

    private void paintMute() {
        boolean enabled = onCall && !busy;
        muteBtn.setEnabled(enabled);
        muteBtn.setAlpha(enabled ? 1f : 0.35f);
        muteBtn.setBackground(muted ? ripple(TEXT, dp(34)) : ripple(SURFACE, dp(34), STROKE));
        muteIcon.setImageResource(muted ? R.drawable.ic_mic_off : R.drawable.ic_mic);
        muteIcon.setColorFilter(muted ? (pageRed ? RED : BLACK) : TEXT);
        muteLabel.setText(muted ? "Unmute" : "Mute");
        muteBtn.setContentDescription(muted ? "Unmute microphone" : "Mute microphone");
    }

    /** Fades the page between black (idle) and red (on a call). */
    private void setPage(boolean red, boolean animate) {
        if (red == pageRed && pageAnim == null) return;
        pageRed = red;
        if (pageAnim != null) pageAnim.cancel();
        float from = pageRed ? 0f : 1f, to = pageRed ? 1f : 0f;
        if (!animate) { pageAnim = null; paintPage(to); paintMute(); return; }
        pageAnim = ValueAnimator.ofFloat(from, to);
        pageAnim.setDuration(450);
        pageAnim.addUpdateListener(a -> paintPage((float) a.getAnimatedValue()));
        pageAnim.addListener(new android.animation.AnimatorListenerAdapter() {
            @Override public void onAnimationEnd(android.animation.Animator a) { pageAnim = null; }
        });
        pageAnim.start();
        paintMute();
    }

    /** f = 0 is the black idle page, 1 the red on-call page. */
    private void paintPage(float f) {
        ArgbEvaluator ev = new ArgbEvaluator();
        page = (int) ev.evaluate(f, BLACK, RED);
        pageFill.setColor(page);
        // red glow behind the button on black; a soft white glow on red
        int glowIn = (int) ev.evaluate(f, 0x47DA2020, 0x2EFFFFFF);
        pageGlow.setColors(new int[]{glowIn, glowIn & 0x00FFFFFF});
        getWindow().setStatusBarColor(page);
        getWindow().setNavigationBarColor(page);
    }

    private void setPill(int color, String s) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(color);
        pillDot.setBackground(d);
        pillText.setText(s);
    }

    private void showError(String s) {
        error.setText(s);
        error.setVisibility(View.VISIBLE);
        ui.postDelayed(() -> error.setVisibility(View.GONE), 4000);
    }

    // ---------- network ----------

    private void act(String path) {
        if (busy) return;
        boolean muting = path.equals("/mute");
        call.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        if (muting) {
            muteBtn.setEnabled(false);
            muteBtn.setAlpha(0.6f);
            busy = true;
        } else {
            showBusy(onCall ? "Ending call…" : "Starting call…");
        }
        net.execute(() -> {
            String r = Remote.send(this, path, true);
            ui.post(() -> {
                if (isFinishing()) return;
                endBusy();
                if (r.startsWith("!") || r.equals("no-button") || r.equals("no-claude")) {
                    call.performHapticFeedback(HapticFeedbackConstants.REJECT);
                    showError(Remote.describe(r));
                    apply(r, false);
                    if (onCall) showOnCall(muted, false); else showIdle(false);
                } else {
                    call.performHapticFeedback(HapticFeedbackConstants.CONFIRM);
                    apply(r, true);
                }
            });
        });
    }

    private void refresh() {
        net.execute(() -> {
            String r = Remote.send(this, "/status", false);
            ui.post(() -> { if (!isFinishing() && !busy) apply(r, true); });
        });
    }

    // ---------- settings ----------

    private void openSettings() {
        startActivity(new Intent(this, SettingsActivity.class));
    }

    /** Phone mic (Lane Cable) state, shown as the second pill. */
    @Override
    public void onState(MicService.State st, String detail, float level) {
        if (micPillText == null) return;
        switch (st) {
            case LIVE:       setDot(micPillDot, TEXT); micPillText.setText(MicService.muted ? "Lane Cable connected · muted" : "Lane Cable connected"); break;
            case CONNECTING: setDot(micPillDot, MUTED); micPillText.setText("Lane Cable connecting…"); break;
            case ERROR:      setDot(micPillDot, pageRed ? BLACK : RED); micPillText.setText("Lane Cable can't reach your PC"); break;
            default:         setDot(micPillDot, 0x66FFFFFF); micPillText.setText("Lane Cable off"); break;
        }
    }

    private void setDot(View dot, int color) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(color);
        dot.setBackground(d);
    }

    /** Lets the PC set the address and key once over adb: am start ... --es host X --es key Y */
    private void takeSetupExtras(Intent i) {
        if (i == null) return;
        String h = i.getStringExtra("host"), k = i.getStringExtra("key");
        if (h != null && k != null) Remote.save(this, h, k);
        String ch = i.getStringExtra("cable_host"), ck = i.getStringExtra("cable_key");
        if (ch != null && ck != null) MicService.save(this, ch, ck);
    }

    // ---------- helpers ----------

    private void dlgButtons(AlertDialog d) {
        d.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(RED);
        d.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(DLG_MUTED);
        if (d.getWindow() != null) d.getWindow().setBackgroundDrawable(rounded(DLG, DLG_STROKE, dp(20)));
    }

    private String clock() {
        long s = (SystemClock.elapsedRealtime() - callSince) / 1000;
        return String.format(Locale.US, "%02d:%02d", s / 60, s % 60);
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setGravity(Gravity.CENTER);
        t.setTypeface(Typeface.create(bold ? "sans-serif-medium" : "sans-serif", Typeface.NORMAL));
        t.setLetterSpacing(bold ? -0.01f : 0f);
        return t;
    }

    private EditText field(String hint, String value, boolean secret) {
        EditText e = new EditText(this);
        e.setTextColor(TEXT);
        e.setHintTextColor(DLG_MUTED);
        e.setBackgroundTintList(ColorStateList.valueOf(RED));
        e.setHint(hint);
        e.setText(value);
        e.setSingleLine(true);
        e.setInputType(secret ? InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD
                              : InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        return e;
    }

    private GradientDrawable rounded(int fill, int stroke, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(radius);
        if (stroke != 0) d.setStroke(dp(1), stroke);
        return d;
    }

    private Drawable ripple(int fill, int radius) { return ripple(fill, radius, 0); }

    private Drawable ripple(int fill, int radius, int stroke) {
        GradientDrawable shape = rounded(fill == 0 ? Color.TRANSPARENT : fill, stroke, radius);
        GradientDrawable mask = rounded(Color.WHITE, 0, radius);
        return new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), shape, mask);
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }
}
