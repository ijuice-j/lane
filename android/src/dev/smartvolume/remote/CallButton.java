package dev.smartvolume.remote;

import android.animation.ArgbEvaluator;
import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;
import android.view.MotionEvent;
import android.view.View;
import android.view.animation.LinearInterpolator;

/** The big round call button: red with a white handset when idle (black page), white with a red hung-up handset on a call (red page). */
final class CallButton extends View {
    static final int RED = 0xFFDA2020, WHITE = 0xFFFFFFFF, BLACK = 0xFF0A0A0A;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint halo = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint ring = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF arc = new RectF();
    private final Drawable icon;
    private final ValueAnimator spin = ValueAnimator.ofFloat(0f, 360f);
    private final ValueAnimator pulse = ValueAnimator.ofFloat(0f, 1f);
    private ValueAnimator colorAnim;

    private int color = RED;
    private float iconAngle = 0f;      // 0 = handset ready, 135 = handset hung up
    private boolean busy, onCall;

    CallButton(Context c) {
        super(c);
        icon = c.getDrawable(R.drawable.ic_call).mutate();
        ring.setStyle(Paint.Style.STROKE);
        ring.setStrokeCap(Paint.Cap.ROUND);
        ring.setStrokeWidth(dp(4));
        spin.setDuration(900);
        spin.setRepeatCount(ValueAnimator.INFINITE);
        spin.setInterpolator(new LinearInterpolator());
        spin.addUpdateListener(a -> invalidate());
        pulse.setDuration(2200);
        pulse.setRepeatCount(ValueAnimator.INFINITE);
        pulse.addUpdateListener(a -> invalidate());
        setClickable(true);
        setFocusable(true);
        setContentDescription("Start call");
    }

    void setState(boolean onCall, boolean animate) {
        boolean changed = this.onCall != onCall;
        this.onCall = onCall;
        setContentDescription(onCall ? "End call" : "Start call");
        int target = onCall ? WHITE : RED;
        float targetAngle = onCall ? 135f : 0f;
        if (colorAnim != null) colorAnim.cancel();
        if (animate && changed) {
            int from = color; float fromAngle = iconAngle;
            colorAnim = ValueAnimator.ofFloat(0f, 1f);
            colorAnim.setDuration(320);
            ArgbEvaluator ev = new ArgbEvaluator();
            colorAnim.addUpdateListener(a -> {
                float f = (float) a.getAnimatedValue();
                color = (int) ev.evaluate(f, from, target);
                iconAngle = fromAngle + (targetAngle - fromAngle) * f;
                invalidate();
            });
            colorAnim.start();
        } else {
            color = target; iconAngle = targetAngle; invalidate();
        }
        if (onCall && !pulse.isStarted()) pulse.start();
        if (!onCall) pulse.cancel();
    }

    void setBusy(boolean b) {
        busy = b;
        setEnabled(!b);
        if (b) spin.start(); else spin.cancel();
        invalidate();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!isEnabled()) return false;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: animate().scaleX(0.95f).scaleY(0.95f).setDuration(90).start(); break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL: animate().scaleX(1f).scaleY(1f).setDuration(160).start(); break;
        }
        return super.onTouchEvent(e);
    }

    @Override
    protected void onDetachedFromWindow() {
        spin.cancel(); pulse.cancel();
        if (colorAnim != null) colorAnim.cancel();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onDraw(Canvas c) {
        float cx = getWidth() / 2f, cy = getHeight() / 2f;
        float r = Math.min(cx, cy) - dp(14);

        // soft breathing halo while on a call
        if (onCall && !busy) {
            float p = (float) pulse.getAnimatedValue();
            halo.setColor(WHITE);
            halo.setAlpha((int) (90 * (1f - p)));
            c.drawCircle(cx, cy, r + dp(4) + dp(10) * p, halo);
        }

        if (!onCall) { halo.setColor(RED); halo.setAlpha(70); c.drawCircle(cx, cy, r + dp(10), halo); }
        fill.setColor(color);
        fill.setAlpha(busy ? 150 : 255);
        c.drawCircle(cx, cy, r, fill);

        // handset
        int s = (int) (r * 0.62f);
        icon.setBounds((int) cx - s / 2, (int) cy - s / 2, (int) cx + s / 2, (int) cy + s / 2);
        icon.setTint(onCall ? RED : WHITE);
        icon.setAlpha(busy ? 140 : 255);
        c.save();
        c.rotate(iconAngle, cx, cy);
        icon.draw(c);
        c.restore();

        // spinning ring while waiting for the PC
        if (busy) {
            ring.setColor(WHITE);
            float rr = r + dp(8);
            arc.set(cx - rr, cy - rr, cx + rr, cy + rr);
            c.drawArc(arc, (float) spin.getAnimatedValue() - 90f, 100f, false, ring);
        }
    }

    private float dp(float v) {
        return v * getResources().getDisplayMetrics().density;
    }
}
