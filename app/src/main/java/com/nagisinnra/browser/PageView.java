package com.nagisinnra.browser;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.text.InputType;
import android.view.GestureDetector;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.widget.OverScroller;

/** Shows the bitmap the engine paints and turns touches and typing into engine commands. */
final class PageView extends View {
    interface Listener {
        void onTap(float x, float y);
        void onLongPress(float x, float y);
        void onScrollTo(int cssY);
        void onText(String s);
        void onKey(int ch);
        void onSize(int w, int h);
    }

    private final Listener listener;
    private final GestureDetector gestures;
    private final OverScroller scroller;
    private final Paint bar = new Paint(Paint.ANTI_ALIAS_FLAG);
    private Bitmap shown;
    private float scale = 1;
    private float scrollPos;
    private int shownScroll, maxScroll;
    private long barUntil;
    private boolean dragging;

    PageView(Context c, Listener l) {
        super(c);
        listener = l;
        scroller = new OverScroller(c);
        setFocusable(true);
        setFocusableInTouchMode(true);
        gestures = new GestureDetector(c, new GestureDetector.SimpleOnGestureListener() {
            public boolean onDown(MotionEvent e) {
                dragging = !scroller.isFinished();   // a touch that stops a fling is not a tap
                scroller.forceFinished(true);
                return true;
            }
            public boolean onSingleTapUp(MotionEvent e) {
                if (!dragging) { requestFocus(); listener.onTap(e.getX() / scale, e.getY() / scale); }
                return true;
            }
            public void onLongPress(MotionEvent e) { listener.onLongPress(e.getX() / scale, e.getY() / scale); }
            public boolean onScroll(MotionEvent a, MotionEvent b, float dx, float dy) {
                dragging = true;
                move(scrollPos + dy / scale);
                return true;
            }
            public boolean onFling(MotionEvent a, MotionEvent b, float vx, float vy) {
                scroller.fling(0, (int) scrollPos, 0, (int) (-vy / scale), 0, 0, 0, maxScroll);
                postInvalidateOnAnimation();
                return true;
            }
        });
    }

    private void move(float y) {
        y = Math.max(0, Math.min(maxScroll, y));
        if ((int) y != (int) scrollPos) listener.onScrollTo((int) y);
        scrollPos = y;
        barUntil = System.currentTimeMillis() + 900;
        invalidate();
    }

    void setScale(float s) { scale = s; }

    /** A new frame from the engine. */
    void show(Bitmap b, int scroll, int max) {
        shown = b;
        shownScroll = scroll;
        maxScroll = max;
        invalidate();
    }

    /** The engine moved the page itself (new page, anchor, back). */
    void syncScroll(int y) {
        if (!dragging && scroller.isFinished()) scrollPos = y;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        gestures.onTouchEvent(e);
        if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) dragging = false;
        return true;
    }

    @Override public void computeScroll() {
        if (scroller.computeScrollOffset()) {
            move(scroller.getCurrY());
            postInvalidateOnAnimation();
        }
    }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { listener.onSize(w, h); }

    @Override protected void onDraw(Canvas c) {
        c.drawColor(0xFFFFFFFF);
        // until the next frame arrives, slide the old one so that scrolling follows the finger
        if (shown != null) c.drawBitmap(shown, 0, (shownScroll - (int) scrollPos) * scale, null);
        if (maxScroll > 0 && System.currentTimeMillis() < barUntil) {
            float d = getResources().getDisplayMetrics().density;
            float h = getHeight(), total = maxScroll * scale + h;
            float th = Math.max(32 * d, h * h / total), y = (h - th) * scrollPos / maxScroll;
            bar.setColor(0x66000000);
            c.drawRoundRect(getWidth() - 5 * d, y, getWidth() - 2 * d, y + th, 2 * d, 2 * d, bar);
            postInvalidateDelayed(950);
        }
    }

    /* ---------- typing into page fields (Japanese input included) ---------- */
    @Override public boolean onCheckIsTextEditor() { return true; }

    @Override public InputConnection onCreateInputConnection(EditorInfo out) {
        out.inputType = InputType.TYPE_CLASS_TEXT;
        out.imeOptions = EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_FULLSCREEN;
        return new BaseInputConnection(this, false) {
            private int composing;   // characters of the unconfirmed text already sent to the field

            private void replace(CharSequence s) {
                while (composing > 0) { listener.onKey(8); composing--; }
                if (s.length() > 0) listener.onText(s.toString());
            }
            @Override public boolean setComposingText(CharSequence t, int pos) {
                replace(t);
                composing = Character.codePointCount(t, 0, t.length());
                return true;
            }
            @Override public boolean commitText(CharSequence t, int pos) { replace(t); return true; }
            @Override public boolean finishComposingText() { composing = 0; return true; }
            @Override public boolean deleteSurroundingText(int before, int after) {
                for (int i = 0; i < before; i++) listener.onKey(8);
                return true;
            }
            @Override public boolean performEditorAction(int a) { listener.onKey('\n'); return true; }
        };
    }

    @Override public boolean onKeyDown(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_DEL) listener.onKey(8);
        else if (code == KeyEvent.KEYCODE_ENTER) listener.onKey('\n');
        else if (code == KeyEvent.KEYCODE_TAB) listener.onKey('\t');
        else if (e.getUnicodeChar() >= 32) listener.onText(new String(Character.toChars(e.getUnicodeChar())));
        else return super.onKeyDown(code, e);
        return true;
    }
}
