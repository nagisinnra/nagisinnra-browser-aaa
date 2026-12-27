package com.nagisinnra.browser;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

/** Line icons drawn in code (no image resources). Designed on a 24 x 24 grid. */
final class Icon extends View {
    static final int BACK = 0, FORWARD = 1, PLUS = 2, TABS = 3, MORE = 4, RELOAD = 5, CLOSE = 6, LOCK = 7;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float size;
    private int type, count = 1, color = 0xFF3C3C43;

    Icon(Context c, int type, float sizeDp) {
        super(c);
        this.type = type;
        size = sizeDp * c.getResources().getDisplayMetrics().density;
    }

    void set(int t) { if (t != type) { type = t; invalidate(); } }
    void count(int n) { if (n != count) { count = n; invalidate(); } }
    void color(int c) { color = c; invalidate(); }

    @Override public void setEnabled(boolean on) {
        if (on != isEnabled()) { super.setEnabled(on); invalidate(); }
    }

    @Override protected void onDraw(Canvas c) {
        if (isPressed() && isEnabled()) {
            p.setStyle(Paint.Style.FILL);
            p.setColor(0x14000000);
            c.drawCircle(getWidth() / 2f, getHeight() / 2f, Math.min(getWidth(), getHeight()) / 2.2f, p);
        }
        c.translate((getWidth() - size) / 2, (getHeight() - size) / 2);
        c.scale(size / 24, size / 24);
        p.setColor(isEnabled() ? color : 0xFFC7C7CC);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(2);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setStrokeJoin(Paint.Join.ROUND);
        Path q = new Path();
        switch (type) {
            case BACK:
                q.moveTo(20, 12); q.lineTo(4, 12); q.moveTo(11, 5); q.lineTo(4, 12); q.lineTo(11, 19); break;
            case FORWARD:
                q.moveTo(4, 12); q.lineTo(20, 12); q.moveTo(13, 5); q.lineTo(20, 12); q.lineTo(13, 19); break;
            case PLUS:
                q.moveTo(12, 5); q.lineTo(12, 19); q.moveTo(5, 12); q.lineTo(19, 12); break;
            case TABS:
                c.drawRoundRect(3.5f, 3.5f, 20.5f, 20.5f, 4, 4, p);
                p.setStyle(Paint.Style.FILL);
                p.setTextAlign(Paint.Align.CENTER);
                p.setTextSize(10);
                p.setFakeBoldText(true);
                c.drawText(String.valueOf(count), 12, 15.6f, p);
                return;
            case MORE:
                p.setStyle(Paint.Style.FILL);
                for (int i = 0; i < 3; i++) c.drawCircle(5 + 7 * i, 12, 1.9f, p);
                return;
            case RELOAD:
                q.addArc(4.5f, 4.5f, 19.5f, 19.5f, -30, 310);
                q.moveTo(13.5f, 1.8f); q.lineTo(17, 5.2f); q.lineTo(13.2f, 8.2f); break;
            case CLOSE:
                q.moveTo(6, 6); q.lineTo(18, 18); q.moveTo(18, 6); q.lineTo(6, 18); break;
            case LOCK:
                p.setStyle(Paint.Style.FILL);
                c.drawRoundRect(5, 10.5f, 19, 21, 2.5f, 2.5f, p);
                p.setStyle(Paint.Style.STROKE);
                q.addArc(8, 3, 16, 12, 180, 180);
                q.moveTo(8, 7.5f); q.lineTo(8, 11); q.moveTo(16, 7.5f); q.lineTo(16, 11); break;
        }
        c.drawPath(q, p);
    }

    @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
}
