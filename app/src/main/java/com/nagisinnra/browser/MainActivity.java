package com.nagisinnra.browser;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.app.DownloadManager;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;

public class MainActivity extends Activity implements PageView.Listener, Engine.Host {
    private static final int BG = 0xFFF2F2F7, INK = 0xFF1C1C1E, DIM = 0xFF8E8E93, ACCENT = 0xFF007AFF;
    private static final String[] SEARCH_NAMES = {"Google", "Bing", "FrogFind(軽量)"};
    private static final String[] SEARCH_URLS = {"https://www.google.com/search?q=", "https://www.bing.com/search?q=",
            "http://frogfind.com/?q="};
    private static final int[] ZOOMS = {75, 90, 100, 115, 130, 150};

    /* the engine and everything it owns live on one thread with a large stack (deep layout recursion) */
    private static Handler engine;
    private static int sharedScale = 256;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private SharedPreferences prefs;
    private PageView page;
    private View progress, toolbar, pill;
    private LinearLayout chrome;
    private TextView label, zoomButton;
    private EditText input;
    private Icon back, forward, tabsButton, lock, reload;
    private FrameLayout root;
    private View overlay;
    private JSONObject state = new JSONObject();
    private final Bitmap[] frames = new Bitmap[3];
    private int frame, viewW, viewH, pendingScroll = -1;
    private boolean editing, keyboardForPage;
    private volatile boolean resumed, busy;

    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        prefs = getSharedPreferences("browser", MODE_PRIVATE);
        Engine.app = getApplicationContext();
        Engine.host = this;
        buildUi();
        if (engine == null) startEngine();
        Uri link = getIntent() == null ? null : getIntent().getData();
        restore(link == null ? null : link.toString());
    }

    private void startEngine() {
        final Object ready = new Object();
        Thread t = new Thread(null, new Runnable() {
            public void run() {
                Looper.prepare();
                synchronized (ready) {
                    engine = new Handler();
                    ready.notifyAll();
                }
                Looper.loop();
            }
        }, "engine", 8 << 20);
        synchronized (ready) {
            t.start();
            while (engine == null) {
                try { ready.wait(); } catch (InterruptedException ignored) { }
            }
        }
        engine.post(new Runnable() {
            public void run() {
                Engine.load();
                Engine.init(Engine.app.getAssets());
                run1(Engine.LOAD, 0, 0, historyPath());
            }
        });
    }

    private String historyPath() { return getFilesDir() + "/history.bin"; }

    /* ---------- engine thread ---------- */
    private static String run1(int op, int a, int b, String s) {
        return new String(Engine.cmd(op, a, b, s.getBytes(Engine.UTF8)), Engine.UTF8);
    }

    private void send(final int op, final int a, final int b, final String s) {
        engine.post(new Runnable() {
            public void run() { run1(op, a, b, s); refresh(); }
        });
    }

    private void send(int op) { send(op, 0, 0, ""); }

    /** Tick, repaint if needed, publish the state. */
    private void refresh() {
        int t = Engine.tick();
        busy = (t & 2) != 0;
        if ((t & 1) == 0 || viewW < 1 || viewH < 1) return;
        frame = (frame + 1) % frames.length;
        if (frames[frame] == null || frames[frame].getWidth() != viewW || frames[frame].getHeight() != viewH)
            frames[frame] = Bitmap.createBitmap(viewW, viewH, Bitmap.Config.RGB_565);
        final Bitmap b = frames[frame];
        Engine.render(b);
        final String json = new String(Engine.state(), Engine.UTF8);
        ui.post(new Runnable() {
            public void run() { apply(b, json); }
        });
    }

    private final Runnable ticker = new Runnable() {
        public void run() {
            refresh();
            if (resumed) engine.postDelayed(this, busy ? 15 : 60);   // idle: just enough for script timers
        }
    };

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        engine.removeCallbacks(ticker);
        engine.post(ticker);
    }

    @Override protected void onPause() {
        resumed = false;
        engine.removeCallbacks(ticker);
        save();
        engine.post(new Runnable() {
            public void run() { run1(Engine.SAVE, 0, 0, historyPath()); }
        });
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (Engine.host == this) Engine.host = null;
        super.onDestroy();
    }

    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        if (i.getData() != null) send(Engine.TAB_NEW, 0, 0, i.getData().toString());
    }

    /* ---------- tabs survive restarts ---------- */
    private void save() {
        JSONArray tabs = state.optJSONArray("tabs");
        if (tabs == null) return;
        JSONArray urls = new JSONArray();
        for (int i = 0; i < tabs.length(); i++) urls.put(tabs.optJSONObject(i).optString("url"));
        prefs.edit().putString("tabs", urls.toString()).putInt("tab", state.optInt("tab")).apply();
    }

    private static boolean restored;

    private void restore(final String link) {
        final boolean first = !restored;
        restored = true;
        final boolean js = prefs.getBoolean("js", true);
        final String list = prefs.getString("tabs", "[]");
        final int current = prefs.getInt("tab", 0);
        engine.post(new Runnable() {
            public void run() {
                run1(Engine.JS, js ? 1 : 0, 0, "");
                if (first) {
                    try {
                        JSONArray a = new JSONArray(list);
                        // add the other tabs as unloaded ones; each goes right after the first, so go backwards
                        String head = a.length() > 0 ? a.getString(0) : "";
                        run1(Engine.GO, 0, 0, head.length() > 0 ? head : "nagisinnra://home");
                        for (int i = a.length() - 1; i >= 1; i--) run1(Engine.TAB_BG, 0, 0, a.getString(i));
                        if (current > 0) run1(Engine.TAB_SWITCH, current, 0, "");
                    } catch (Exception e) {
                        run1(Engine.GO, 0, 0, "nagisinnra://home");
                    }
                }
                if (link != null) run1(Engine.TAB_NEW, 0, 0, link);
                refresh();
            }
        });
    }

    /* ---------- the chrome: a Safari-like search pill over a Chrome-like toolbar ---------- */
    private GradientDrawable round(int color, float radiusDp) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(dp(radiusDp));
        return g;
    }

    private TextView text(String s, float sp, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        return t;
    }

    private Icon button(LinearLayout into, int type, String what, View.OnClickListener l) {
        Icon i = new Icon(this, type, 24);
        i.setContentDescription(what);
        i.setClickable(true);
        i.setOnClickListener(l);
        into.addView(i, new LinearLayout.LayoutParams(0, dp(48), 1));
        return i;
    }

    private void buildUi() {
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        root = new FrameLayout(this);
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setBackgroundColor(0xFFFFFFFF);
        root.addView(column);
        page = new PageView(this, this);
        column.addView(page, new LinearLayout.LayoutParams(-1, 0, 1));

        chrome = new LinearLayout(this);
        chrome.setOrientation(LinearLayout.VERTICAL);
        chrome.setBackgroundColor(0xFFF9F9FB);
        column.addView(chrome, new LinearLayout.LayoutParams(-1, -2));
        View line = new View(this);
        line.setBackgroundColor(0xFFD1D1D6);
        chrome.addView(line, new LinearLayout.LayoutParams(-1, Math.max(1, dp(0.5f))));
        progress = new View(this);
        progress.setBackgroundColor(ACCENT);
        progress.setPivotX(0);
        progress.setVisibility(View.INVISIBLE);
        chrome.addView(progress, new LinearLayout.LayoutParams(-1, dp(2)));

        LinearLayout bar = new LinearLayout(this);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackground(round(0xFFFFFFFF, 14));
        bar.setElevation(dp(3));
        pill = bar;
        LinearLayout.LayoutParams pp = new LinearLayout.LayoutParams(-1, dp(48));
        pp.setMargins(dp(12), dp(6), dp(12), dp(4));
        chrome.addView(bar, pp);

        zoomButton = text("ぁあ", 15, INK);
        zoomButton.setGravity(Gravity.CENTER);
        zoomButton.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { zoomMenu(); }
        });
        bar.addView(zoomButton, new LinearLayout.LayoutParams(dp(48), -1));

        LinearLayout middle = new LinearLayout(this);
        middle.setGravity(Gravity.CENTER);
        lock = new Icon(this, Icon.LOCK, 13);
        lock.color(DIM);
        middle.addView(lock, new LinearLayout.LayoutParams(dp(18), -1));
        label = text("", 16, INK);
        label.setSingleLine();
        label.setEllipsize(TextUtils.TruncateAt.END);
        middle.addView(label);
        bar.addView(middle, new LinearLayout.LayoutParams(0, -1, 1));
        attachPillGestures(middle);

        input = new EditText(this);
        input.setSingleLine();
        input.setTextSize(16);
        input.setTextColor(INK);
        input.setHint("検索 / URL を入力");
        input.setBackground(null);
        input.setSelectAllOnFocus(true);
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        input.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_FULLSCREEN);
        input.setVisibility(View.GONE);
        input.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int action, KeyEvent e) {
                if (e != null && e.getAction() != KeyEvent.ACTION_DOWN) return true;
                String s = input.getText().toString().trim();
                edit(false);
                if (s.length() > 0) send(Engine.GO, 0, 0, toUrl(s));
                return true;
            }
        });
        bar.addView(input, new LinearLayout.LayoutParams(0, -1, 1));

        reload = new Icon(this, Icon.RELOAD, 19);
        reload.setContentDescription("再読み込み");
        reload.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                if (editing) edit(false);
                else send(state.optInt("loading") != 0 ? Engine.STOP : Engine.RELOAD);
            }
        });
        bar.addView(reload, new LinearLayout.LayoutParams(dp(48), -1));

        LinearLayout tools = new LinearLayout(this);
        toolbar = tools;
        chrome.addView(tools, new LinearLayout.LayoutParams(-1, -2));
        back = button(tools, Icon.BACK, "戻る", new View.OnClickListener() {
            public void onClick(View v) { send(Engine.BACK); }
        });
        forward = button(tools, Icon.FORWARD, "進む", new View.OnClickListener() {
            public void onClick(View v) { send(Engine.FORWARD); }
        });
        button(tools, Icon.PLUS, "新しいタブ", new View.OnClickListener() {
            public void onClick(View v) { send(Engine.TAB_NEW); }
        });
        tabsButton = button(tools, Icon.TABS, "タブ", new View.OnClickListener() {
            public void onClick(View v) { showTabs(); }
        });
        button(tools, Icon.MORE, "メニュー", new View.OnClickListener() {
            public void onClick(View v) { mainMenu(); }
        });
        setContentView(root);
    }

    /** Tap: edit the address. Swipe sideways: neighbouring tab (as in Safari). */
    private void attachPillGestures(View v) {
        v.setOnTouchListener(new View.OnTouchListener() {
            float x;
            public boolean onTouch(View view, MotionEvent e) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) x = e.getX();
                else if (e.getAction() == MotionEvent.ACTION_UP) {
                    float d = e.getX() - x;
                    JSONArray tabs = state.optJSONArray("tabs");
                    int i = state.optInt("tab") + (d < 0 ? 1 : -1);
                    if (Math.abs(d) < dp(48)) edit(true);
                    else if (tabs != null && i >= 0 && i < tabs.length()) send(Engine.TAB_SWITCH, i, 0, "");
                }
                return true;
            }
        });
    }

    private InputMethodManager keyboard() { return (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE); }

    private void edit(boolean on) {
        editing = on;
        ((View) label.getParent()).setVisibility(on ? View.GONE : View.VISIBLE);
        input.setVisibility(on ? View.VISIBLE : View.GONE);
        toolbar.setVisibility(on ? View.GONE : View.VISIBLE);
        zoomButton.setVisibility(on ? View.GONE : View.VISIBLE);
        input.setPadding(on ? dp(16) : 0, 0, 0, 0);
        reload.set(on ? Icon.CLOSE : state.optInt("loading") != 0 ? Icon.CLOSE : Icon.RELOAD);
        if (on) {
            String url = state.optString("url");
            input.setText(url.startsWith("nagisinnra:") ? "" : url);
            input.requestFocus();
            input.selectAll();
            keyboard().showSoftInput(input, 0);
        } else {
            keyboard().hideSoftInputFromWindow(input.getWindowToken(), 0);
            page.requestFocus();
        }
    }

    private String toUrl(String s) {
        if (s.matches("(?i)^(https?|nagisinnra|about|mailto|tel):.*")) return s;
        if (!s.contains(" ") && s.matches("(?i)^([a-z0-9-]+\\.)+[a-z]{2,}(:\\d+)?([/?#].*)?$|^localhost.*|^\\d+(\\.\\d+){3}.*"))
            return "https://" + s;
        return SEARCH_URLS[prefs.getInt("search", 0)] + Uri.encode(s);
    }

    private static String shortName(String url) {
        if (url.startsWith("nagisinnra://home") || url.length() == 0) return "";
        if (url.startsWith("nagisinnra://history")) return "履歴";
        if (url.startsWith("nagisinnra:")) return url.substring(13);
        String h = Uri.parse(url).getHost();
        if (h == null) return url;
        return h.startsWith("www.") ? h.substring(4) : h;
    }

    private void apply(Bitmap b, String json) {
        try { state = new JSONObject(json); } catch (Exception e) { return; }
        int scroll = state.optInt("scroll");
        page.syncScroll(scroll);
        page.show(b, scroll, state.optInt("max"));
        back.setEnabled(state.optInt("back") != 0);
        forward.setEnabled(state.optInt("forward") != 0);
        JSONArray tabs = state.optJSONArray("tabs");
        tabsButton.count(tabs == null ? 1 : tabs.length());
        boolean loading = state.optInt("loading") != 0;
        if (!editing) reload.set(loading ? Icon.CLOSE : Icon.RELOAD);
        String name = shortName(state.optString("url"));
        label.setText(name.length() == 0 ? "検索 / URL を入力" : name);
        label.setTextColor(name.length() == 0 ? DIM : INK);
        lock.setVisibility(state.optInt("secure") != 0 ? View.VISIBLE : View.GONE);
        if (loading && progress.getVisibility() != View.VISIBLE) {
            progress.setVisibility(View.VISIBLE);
            progress.setScaleX(0.05f);
            progress.animate().scaleX(0.9f).setDuration(8000);
        } else if (!loading && progress.getVisibility() == View.VISIBLE) {
            progress.animate().cancel();
            progress.setVisibility(View.INVISIBLE);
        }
        boolean wants = state.optInt("text") != 0;
        if (wants != keyboardForPage && !editing) {
            keyboardForPage = wants;
            if (wants) { page.requestFocus(); keyboard().showSoftInput(page, 0); }
            else keyboard().hideSoftInputFromWindow(page.getWindowToken(), 0);
        }
    }

    /* ---------- page view events ---------- */
    public void onSize(final int w, final int h) {
        final int scale = Math.round(getResources().getDisplayMetrics().density * 256 * prefsZoom() / 100f);
        final boolean desktop = prefs.getBoolean("desktop", false);
        final int sc = desktop ? Math.max(64, w * 256 / 980) : scale;
        sharedScale = sc;
        page.setScale(sc / 256f);
        engine.post(new Runnable() {
            public void run() {
                viewW = w;
                viewH = h;
                Engine.viewport(w, h, sc);
                refresh();
            }
        });
    }

    private int prefsZoom() { return prefs.getInt("zoom", 100); }

    private void rescale() { onSize(page.getWidth(), page.getHeight()); }

    public void onTap(float x, float y) {
        if (editing) edit(false);
        else {
            if (state.optInt("text") != 0) keyboard().showSoftInput(page, 0);
            send(Engine.TAP, (int) x, (int) y, "");
        }
    }

    public void onScrollTo(int y) {
        boolean queued;
        synchronized (this) {
            queued = pendingScroll >= 0;
            pendingScroll = y;
        }
        if (queued) return;          // the engine is busy: only the newest position matters
        engine.post(new Runnable() {
            public void run() {
                int to;
                synchronized (MainActivity.this) {
                    to = pendingScroll;
                    pendingScroll = -1;
                }
                run1(Engine.SCROLL, to, 0, "");
                refresh();
            }
        });
    }

    public void onText(String s) { send(Engine.TEXT, 0, 0, s); }

    public void onKey(int ch) { send(Engine.KEY, ch, 0, ""); }

    public void onLongPress(final float x, final float y) {
        engine.post(new Runnable() {
            public void run() {
                final String link = run1(Engine.LINK_AT, (int) x, (int) y, "");
                if (link.length() > 0) ui.post(new Runnable() {
                    public void run() { linkMenu(link); }
                });
            }
        });
    }

    /* ---------- sheets ---------- */
    private static final class Item {
        final String name;
        final Runnable action;
        Item(String name, Runnable action) { this.name = name; this.action = action; }
    }

    private void sheet(String title, ArrayList<Item> items) {
        if (isFinishing()) return;
        final Dialog d = new Dialog(this);
        d.requestWindowFeature(Window.FEATURE_NO_TITLE);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setBackground(round(0xFFFFFFFF, 18));
        box.setPadding(0, dp(8), 0, dp(8));
        if (title != null) {
            TextView t = text(title, 13, DIM);
            t.setMaxLines(2);
            t.setPadding(dp(20), dp(10), dp(20), dp(10));
            box.addView(t);
        }
        for (final Item item : items) {
            TextView t = text(item.name, 16, INK);
            t.setPadding(dp(20), dp(13), dp(20), dp(13));
            t.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { d.dismiss(); item.action.run(); }
            });
            box.addView(t);
        }
        ScrollView s = new ScrollView(this);
        s.addView(box);
        d.setContentView(s);
        Window w = d.getWindow();
        w.setBackgroundDrawable(new ColorDrawable(0));
        w.setGravity(Gravity.BOTTOM);
        w.setLayout(-1, -2);
        w.getDecorView().setPadding(dp(8), 0, dp(8), dp(8));
        d.show();
    }

    private Item item(String name, final int op) {
        return new Item(name, new Runnable() {
            public void run() { send(op); }
        });
    }

    private void copy(String s) {
        ((ClipboardManager) getSystemService(CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("url", s));
        Toast.makeText(this, "コピーしました", Toast.LENGTH_SHORT).show();
    }

    private void linkMenu(final String url) {
        ArrayList<Item> l = new ArrayList<Item>();
        l.add(new Item("開く", new Runnable() { public void run() { send(Engine.GO, 0, 0, url); } }));
        l.add(new Item("新しいタブで開く", new Runnable() { public void run() { send(Engine.TAB_NEW, 0, 0, url); } }));
        l.add(new Item("バックグラウンドのタブで開く", new Runnable() { public void run() { send(Engine.TAB_BG, 0, 0, url); } }));
        l.add(new Item("リンクをコピー", new Runnable() { public void run() { copy(url); } }));
        sheet(url, l);
    }

    private void mainMenu() {
        final String url = state.optString("url");
        final boolean js = prefs.getBoolean("js", true), desktop = prefs.getBoolean("desktop", false);
        ArrayList<Item> l = new ArrayList<Item>();
        l.add(new Item("ホーム", new Runnable() { public void run() { send(Engine.GO, 0, 0, "nagisinnra://home"); } }));
        l.add(new Item("履歴", new Runnable() { public void run() { send(Engine.GO, 0, 0, "nagisinnra://history"); } }));
        l.add(item("閉じたタブを開き直す", Engine.TAB_REOPEN));
        l.add(new Item("共有", new Runnable() {
            public void run() {
                Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, url);
                startActivity(Intent.createChooser(i, "共有"));
            }
        }));
        l.add(new Item("URL をコピー", new Runnable() { public void run() { copy(url); } }));
        l.add(new Item((desktop ? "✓ " : "") + "デスクトップ表示", new Runnable() {
            public void run() {
                prefs.edit().putBoolean("desktop", !desktop).apply();
                rescale();
            }
        }));
        l.add(new Item((js ? "✓ " : "") + "JavaScript", new Runnable() {
            public void run() {
                prefs.edit().putBoolean("js", !js).apply();
                send(Engine.JS, js ? 0 : 1, 0, "");
                send(Engine.RELOAD);
            }
        }));
        l.add(new Item("検索エンジン: " + SEARCH_NAMES[prefs.getInt("search", 0)], new Runnable() {
            public void run() {
                new AlertDialog.Builder(MainActivity.this).setTitle("検索エンジン")
                        .setItems(SEARCH_NAMES, new DialogInterface.OnClickListener() {
                            public void onClick(DialogInterface d, int i) { prefs.edit().putInt("search", i).apply(); }
                        }).show();
            }
        }));
        l.add(item("ソースを表示 / 戻す", Engine.SOURCE));
        l.add(item("JavaScript コンソール", Engine.CONSOLE));
        sheet(null, l);
    }

    private void zoomMenu() {
        ArrayList<Item> l = new ArrayList<Item>();
        for (final int z : ZOOMS) {
            l.add(new Item((z == prefsZoom() ? "✓ " : "") + z + "%", new Runnable() {
                public void run() {
                    prefs.edit().putInt("zoom", z).putBoolean("desktop", false).apply();
                    rescale();
                }
            }));
        }
        sheet("表示サイズ", l);
    }

    /* ---------- tab switcher ---------- */
    private void hideTabs() {
        if (overlay != null) root.removeView(overlay);
        overlay = null;
    }

    private void showTabs() {
        hideTabs();
        JSONArray tabs = state.optJSONArray("tabs");
        if (tabs == null) return;
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setBackgroundColor(BG);
        column.setClickable(true);
        TextView head = text(tabs.length() + " 個のタブ", 22, INK);
        head.setPadding(dp(20), dp(18), dp(20), dp(10));
        column.addView(head);
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(list);
        column.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        for (int i = 0; i < tabs.length(); i++) {
            final int index = i;
            JSONObject t = tabs.optJSONObject(i);
            LinearLayout card = new LinearLayout(this);
            card.setBackground(round(0xFFFFFFFF, 14));
            if (i == state.optInt("tab")) ((GradientDrawable) card.getBackground()).setStroke(dp(2), ACCENT);
            card.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout words = new LinearLayout(this);
            words.setOrientation(LinearLayout.VERTICAL);
            words.setPadding(dp(16), dp(14), dp(8), dp(14));
            String url = t.optString("url"), title = t.optString("title");
            TextView a = text(title.length() > 0 ? title : url.startsWith("nagisinnra://home") ? "ホーム" : url, 16, INK);
            a.setSingleLine();
            a.setEllipsize(TextUtils.TruncateAt.END);
            TextView b = text(shortName(url), 12, DIM);
            b.setSingleLine();
            words.addView(a);
            words.addView(b);
            card.addView(words, new LinearLayout.LayoutParams(0, -2, 1));
            Icon close = new Icon(this, Icon.CLOSE, 16);
            close.color(DIM);
            close.setContentDescription("タブを閉じる");
            close.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) {
                    engine.post(new Runnable() {
                        public void run() {
                            run1(Engine.TAB_CLOSE, index, 0, "");
                            refresh();
                            ui.post(new Runnable() {
                                public void run() { if (overlay != null) showTabs(); }
                            });
                        }
                    });
                }
            });
            card.addView(close, new LinearLayout.LayoutParams(dp(52), dp(52)));
            card.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { hideTabs(); send(Engine.TAB_SWITCH, index, 0, ""); }
            });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2);
            p.setMargins(dp(14), dp(5), dp(14), dp(5));
            list.addView(card, p);
        }
        LinearLayout foot = new LinearLayout(this);
        foot.setBackgroundColor(0xFFF9F9FB);
        button(foot, Icon.PLUS, "新しいタブ", new View.OnClickListener() {
            public void onClick(View v) { hideTabs(); send(Engine.TAB_NEW); }
        });
        TextView done = text("完了", 17, ACCENT);
        done.setGravity(Gravity.CENTER);
        done.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) { hideTabs(); }
        });
        foot.addView(done, new LinearLayout.LayoutParams(0, dp(52), 1));
        column.addView(foot);
        overlay = column;
        root.addView(column, new ViewGroup.LayoutParams(-1, -1));
    }

    @Override public void onBackPressed() {
        if (overlay != null) hideTabs();
        else if (editing) edit(false);
        else if (state.optInt("back") != 0) send(Engine.BACK);
        else super.onBackPressed();
    }

    /* ---------- called by the engine (engine thread) ---------- */
    public void onDownload(final String url, final String type) {
        ui.post(new Runnable() {
            public void run() {
                try {
                    String name = android.webkit.URLUtil.guessFileName(url, null, type);
                    DownloadManager.Request r = new DownloadManager.Request(Uri.parse(Engine.escape(url)));
                    r.setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
                    if (android.os.Build.VERSION.SDK_INT >= 29)
                        r.setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, name);
                    else r.setDestinationInExternalFilesDir(MainActivity.this, Environment.DIRECTORY_DOWNLOADS, name);
                    ((DownloadManager) getSystemService(Context.DOWNLOAD_SERVICE)).enqueue(r);
                    Toast.makeText(MainActivity.this, "ダウンロード: " + name, Toast.LENGTH_SHORT).show();
                } catch (Exception e) {
                    Toast.makeText(MainActivity.this, "ダウンロードできません", Toast.LENGTH_SHORT).show();
                }
            }
        });
    }

    public void onExternal(final String url) {
        ui.post(new Runnable() {
            public void run() {
                // only hand over schemes that are safe to open from a web page
                if (!url.matches("(?i)^(https?|mailto|tel):.*")) return;
                try {
                    Intent i = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                    if (url.matches("(?i)^https?:.*")) i.setDataAndType(Uri.parse(url), "video/*");
                    startActivity(i);
                } catch (Exception e) {
                    Toast.makeText(MainActivity.this, "開けるアプリがありません", Toast.LENGTH_SHORT).show();
                }
            }
        });
    }
}
