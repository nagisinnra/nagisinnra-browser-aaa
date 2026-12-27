package com.nagisinnra.browser;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.Charset;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

/** JNI bridge and the platform services the C engine asks for. Native calls run on the engine thread only. */
final class Engine {
    static final int GO = 0, BACK = 1, FORWARD = 2, RELOAD = 3, STOP = 4, TAB_NEW = 5, TAB_SWITCH = 6, TAB_CLOSE = 7,
            TAB_REOPEN = 8, TAP = 9, SCROLL = 10, LINK_AT = 11, TEXT = 12, KEY = 13, JS = 14, SOURCE = 15,
            CONSOLE = 16, SAVE = 17, LOAD = 18, TAB_BG = 19, BLUR = 20;
    static final Charset UTF8 = Charset.forName("UTF-8");

    interface Host { void onDownload(String url, String type); void onExternal(String url); }
    static Host host;
    static Context app;

    static void load() { System.loadLibrary("nagi"); }
    static native void init(android.content.res.AssetManager assets);
    static native void viewport(int width, int height, int scale256);
    static native int tick();   // bit 0: repaint, bit 1: loading
    static native void render(Bitmap b);
    static native byte[] cmd(int op, int a, int b, byte[] s);
    static native byte[] state();

    /* ---------- networking: system TLS and certificate store ---------- */
    private static final class Req {
        volatile Object[] result;
        volatile HttpURLConnection conn;
        volatile boolean cancelled;
    }
    private static final ExecutorService pool = Executors.newFixedThreadPool(6);
    private static final ConcurrentHashMap<Integer, Req> reqs = new ConcurrentHashMap<Integer, Req>();
    private static final AtomicInteger ids = new AtomicInteger();

    static int netStart(final String url, final byte[] raw, final int cap) {
        final int id = ids.incrementAndGet();
        final Req r = new Req();
        reqs.put(id, r);
        pool.execute(new Runnable() {
            public void run() { fetch(r, url, raw, cap); }
        });
        return id;
    }

    static Object[] netPoll(int id) {
        Req r = reqs.get(id);
        if (r == null) return result(0, false, false, "", "", "cancelled", null);
        Object[] o = r.result;
        if (o != null) reqs.remove(id);
        return o;
    }

    static void netCancel(int id) {
        final Req r = reqs.remove(id);
        if (r == null) return;
        r.cancelled = true;
        pool.execute(new Runnable() {
            public void run() { HttpURLConnection c = r.conn; if (c != null) c.disconnect(); }
        });
    }

    private static byte[] utf(String s) { return s == null ? new byte[0] : s.getBytes(UTF8); }

    private static Object[] result(int status, boolean cut, boolean cors, String type, String loc, String err, byte[] body) {
        return new Object[]{new int[]{status, cut ? 1 : 0, cors ? 1 : 0}, utf(type), utf(loc), utf(err), body};
    }

    /** Percent-encodes what may not appear raw in a URL (spaces, Japanese ...). */
    static String escape(String url) {
        StringBuilder s = new StringBuilder();
        for (byte b : url.getBytes(UTF8)) {
            int c = b & 255;
            if (c <= 32 || c >= 127 || c == '"' || c == '<' || c == '>') s.append(String.format("%%%02X", c));
            else s.append((char) c);
        }
        return s.toString();
    }

    private static void fetch(Req r, String url, byte[] raw, int cap) {
        if (r.cancelled) return;
        try {
            HttpURLConnection c = (HttpURLConnection) new URL(escape(url)).openConnection();
            r.conn = c;
            c.setConnectTimeout(15000);
            c.setReadTimeout(20000);
            c.setInstanceFollowRedirects(false);   // the engine follows them, so that it knows the final URL
            c.setRequestProperty("User-Agent", "Mozilla/5.0 (Linux; Android; Mobile) NagisinnraBrowser/1.0");
            c.setRequestProperty("Accept", "text/html,application/xhtml+xml,*/*;q=0.8");
            c.setRequestProperty("Accept-Language", "ja,en;q=0.7");
            if (raw != null) {                     // a script's fetch()/XHR: replay the request the engine built
                String q = new String(raw, UTF8);
                int end = q.indexOf("\r\n\r\n");
                String[] lines = q.substring(0, end).split("\r\n");
                String method = lines[0].substring(0, lines[0].indexOf(' '));
                for (int i = 1; i < lines.length; i++) {
                    int k = lines[i].indexOf(':');
                    if (k < 0) continue;
                    String name = lines[i].substring(0, k);
                    if (name.equalsIgnoreCase("Host") || name.equalsIgnoreCase("Connection")
                            || name.equalsIgnoreCase("Content-Length") || name.equalsIgnoreCase("Accept-Encoding")) continue;
                    c.setRequestProperty(name, lines[i].substring(k + 1).trim());
                }
                c.setRequestMethod(method);
                if (!method.equals("GET") && !method.equals("HEAD")) {
                    c.setDoOutput(true);
                    OutputStream out = c.getOutputStream();
                    out.write(q.substring(end + 4).getBytes(UTF8));
                    out.close();
                }
            }
            int status = c.getResponseCode();
            InputStream in = status >= 400 ? c.getErrorStream() : c.getInputStream();
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            boolean cut = false;
            if (in != null) {
                byte[] buf = new byte[16384];
                int n;
                while (!r.cancelled && (n = in.read(buf)) >= 0) {
                    int room = cap - 1 - body.size();
                    body.write(buf, 0, Math.min(n, room));
                    if (n > room) { cut = true; break; }
                }
                in.close();
            }
            r.result = result(status, cut, "*".equals(c.getHeaderField("Access-Control-Allow-Origin")),
                    c.getContentType(), c.getHeaderField("Location"), "", body.toByteArray());
        } catch (Exception e) {
            String m = e.getClass().getSimpleName();
            if (e.getMessage() != null) m += ": " + e.getMessage();
            r.result = result(0, false, false, "", "", m, null);
        }
    }

    /* ---------- glyph fallback, hand-offs ---------- */
    private static final Paint glyphPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private static Bitmap glyphBitmap;

    /** Coverage bitmap of a character the bundled fonts lack, centred, baseline at row px. */
    static byte[] glyph(int cp, int px, int serif, int bold, int box) {
        if (glyphBitmap == null || glyphBitmap.getWidth() != box)
            glyphBitmap = Bitmap.createBitmap(box, box, Bitmap.Config.ALPHA_8);
        glyphBitmap.eraseColor(0);
        glyphPaint.setTextSize(px);
        glyphPaint.setTypeface(Typeface.create(serif != 0 ? Typeface.SERIF : Typeface.DEFAULT,
                bold != 0 ? Typeface.BOLD : Typeface.NORMAL));
        glyphPaint.setTextAlign(Paint.Align.CENTER);
        glyphPaint.setColor(0xFF000000);
        new Canvas(glyphBitmap).drawText(new String(Character.toChars(cp)), box / 2f, px, glyphPaint);
        int stride = glyphBitmap.getRowBytes();
        java.nio.ByteBuffer bb = java.nio.ByteBuffer.allocate(stride * box);
        glyphBitmap.copyPixelsToBuffer(bb);
        byte[] out = new byte[box * box];
        for (int y = 0; y < box; y++) System.arraycopy(bb.array(), y * stride, out, y * box, box);
        return out;
    }

    static void download(String url, String type) { if (host != null) host.onDownload(url, type); }
    static void external(String url) { if (host != null) host.onExternal(url); }
}
