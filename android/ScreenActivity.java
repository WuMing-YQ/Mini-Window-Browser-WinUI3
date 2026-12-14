package io.miniwindow.screen;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.*;
import android.webkit.*;
import android.widget.FrameLayout;
import android.widget.TextView;
import org.json.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.concurrent.*;

public final class ScreenActivity extends Activity {
    private FrameLayout root;
    private final Map<String, Page> pages = new HashMap<>();
    private Page current;
    private Link link;
    private String bridge;
    private boolean desktop = true;
    private String desktopAgent;
    private CookieManager cookies;
    private AlertDialog clearDialog;
    private final ExecutorService storage = Executors.newSingleThreadExecutor();
    private final Runnable persistCookies = () -> storage.execute(() -> cookies.flush());
    private View video;
    private WebChromeClient.CustomViewCallback videoCallback;
    private static final Set<String> MEDIA = new HashSet<>(Arrays.asList(
        "togglePlay","seekBackward","seekForward","holdBackward","holdForward","stopHold","previous","next"));

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        root = new FrameLayout(this);
        root.setOnApplyWindowInsetsListener((v,i) -> {
            v.setPadding(i.getSystemWindowInsetLeft(), i.getSystemWindowInsetTop(),
                         i.getSystemWindowInsetRight(), i.getSystemWindowInsetBottom());
            return i;
        });
        setContentView(root);
        cookies = CookieManager.getInstance();
        cookies.setAcceptCookie(true);
        desktopAgent = WebPolicy.desktopAgent(WebSettings.getDefaultUserAgent(this));
        try (Scanner input = new Scanner(getAssets().open("media.js"), "UTF-8")) {
            bridge = input.useDelimiter("\\A").next();
        } catch (IOException e) { finish(); return; }
        connect(getIntent());
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        connect(intent);
    }

    private void connect(Intent intent) {
        String key = intent.getStringExtra("session");
        if (key == null || !key.matches("[0-9a-f]{32}")) { if (link == null) finish(); return; }
        if (link != null) link.close();
        if (clearDialog != null) clearDialog.dismiss();
        clearPages();
        TextView message = new TextView(this);
        message.setText("正在连接小窗浏览器…");
        message.setGravity(Gravity.CENTER);
        root.addView(message);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        try {
            link = new Link(key);
            new Thread(link, "ADB screen").start();
            Link attempt = link;
            root.postDelayed(() -> {
                if (link == attempt && current == null) { attempt.close(); finish(); }
            }, 30000);
        } catch (IOException e) { finish(); }
    }

    // One connection per launch. Only adbd can open the device-side socket.
    private final class Link implements Runnable {
        final LocalServerSocket server;
        final String key;
        final ExecutorService writer = Executors.newSingleThreadExecutor();
        volatile LocalSocket socket;
        volatile boolean closed;
        Link(String key) throws IOException {
            this.key = key;
            server = new LocalServerSocket("miniwindow." + key);
        }
        void close() {
            closed = true;
            try { server.close(); } catch (IOException ignored) {}
            if (socket != null) try { socket.close(); } catch (IOException ignored) {}
            writer.shutdownNow();
        }
        void send(String data) {
            if (closed) return;
            try {
                writer.execute(() -> {
                    try { socket.getOutputStream().write((data + "\n").getBytes(StandardCharsets.UTF_8)); }
                    catch (IOException e) { close(); }
                });
            } catch (RejectedExecutionException ignored) {}
        }
        public void run() {
            try {
                while (!closed) {
                    socket = server.accept();
                    int uid = socket.getPeerCredentials().getUid();
                    if (uid == 2000 || uid == 0) break;
                    socket.close();
                }
                if (closed) return;
                server.close();
                send(key);
                BufferedReader in = new BufferedReader(new InputStreamReader(socket.getInputStream(), StandardCharsets.UTF_8));
                for (String line; !closed && (line = in.readLine()) != null;) {
                    JSONObject cmd = new JSONObject(line);
                    runOnUiThread(() -> {
                        if (link == this && !closed) {
                            try { command(cmd); } catch (JSONException e) { close(); }
                        }
                    });
                }
            } catch (IOException | JSONException ignored) {
            } finally {
                close();
                runOnUiThread(() -> { if (link == this) { clearPages(); finishAndRemoveTask(); } });
            }
        }
    }

    private static boolean allowed(String url) {
        if (url == null || url.length() > 16384) return false;
        Uri uri = Uri.parse(url);
        return ("http".equalsIgnoreCase(uri.getScheme()) || "https".equalsIgnoreCase(uri.getScheme()))
                && uri.getHost() != null;
    }

    private void confirmClearCookies() {
        if (clearDialog != null && clearDialog.isShowing()) return;
        clearDialog = new AlertDialog.Builder(this)
            .setTitle("清除手机端 Cookie？")
            .setMessage("这会清除小窗第二屏所有网站的 Cookie，可能需要重新登录。电脑浏览器不受影响。")
            .setNegativeButton("取消", null)
            .setPositiveButton("清除", (dialog, which) -> cookies.removeAllCookies(removed -> {
                if (isDestroyed() || isFinishing()) return;
                persistCookies.run();
                if (current != null) current.web.reload();
            })).show();
    }

    private final class Page {
        final WebView web = new WebView(ScreenActivity.this);
        final String id;
        boolean loading;
        long lastRewrite;
        String lastTarget = "";
        String error = "";
        Page(String id) {
            this.id = id;
            WebSettings s = web.getSettings();
            if (desktop) s.setUserAgentString(desktopAgent);
            s.setJavaScriptEnabled(true);
            s.setDomStorageEnabled(true);
            s.setAllowFileAccess(false);
            s.setAllowContentAccess(false);
            s.setMediaPlaybackRequiresUserGesture(false);
            s.setUseWideViewPort(true);
            s.setBuiltInZoomControls(true);
            s.setDisplayZoomControls(false);
            s.setLoadWithOverviewMode(true);
            web.setWebViewClient(new WebViewClient() {
                @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest req) {
                    String url = req.getUrl().toString();
                    if (!req.isForMainFrame()) {
                        String scheme = req.getUrl().getScheme();
                        return "intent".equalsIgnoreCase(scheme) || "bilibili".equalsIgnoreCase(scheme);
                    }
                    if (!allowed(url)) return true;
                    if (!desktop || !"GET".equals(req.getMethod())) return false;
                    String target = WebPolicy.destination(url, true);
                    if (target.equals(url)) return false;
                    // Don't bounce forever if the site insists on redirecting to mobile.
                    long now = SystemClock.elapsedRealtime();
                    if (target.equals(lastTarget) && now - lastRewrite < 5000) return false;
                    lastTarget = target;
                    lastRewrite = now;
                    v.loadUrl(target);
                    return true;
                }
                @Override public void onPageStarted(WebView v, String url, Bitmap icon) {
                    loading = true; error = ""; report();
                }
                @Override public void doUpdateVisitedHistory(WebView v, String url, boolean reload) { report(); }
                @Override public void onPageFinished(WebView v, String url) {
                    if (pages.get(id) != Page.this) return;
                    loading = false;
                    web.evaluateJavascript(bridge, null);
                    root.removeCallbacks(persistCookies);
                    root.postDelayed(persistCookies, 500);
                    report();
                }
                @Override public void onReceivedError(WebView v, WebResourceRequest req, WebResourceError e) {
                    if (req.isForMainFrame()) { error = e.getDescription().toString(); loading = false; report(); }
                }
            });
            web.setWebChromeClient(new WebChromeClient() {
                @Override public boolean onJsConfirm(WebView v, String url, String message, JsResult result) {
                    if (!desktop || !WebPolicy.isLaunchPrompt(url, message)) return false;
                    result.cancel();
                    return true;
                }
                @Override public void onReceivedTitle(WebView v, String title) { report(); }
                @Override public void onShowCustomView(View view, CustomViewCallback cb) {
                    if (current != Page.this || video != null) { cb.onCustomViewHidden(); return; }
                    video = view; videoCallback = cb;
                    root.addView(view); bars();
                }
                @Override public void onHideCustomView() { hideVideo(); }
            });
        }
        void load(String url) {
            if (allowed(url)) {
                lastTarget = WebPolicy.destination(url, desktop);
                lastRewrite = SystemClock.elapsedRealtime();
                web.loadUrl(lastTarget);
            }
            else { error = "手机仅支持 HTTP / HTTPS 网页"; report(); }
        }
        void report() {
            if (pages.get(id) != this || link == null) return;
            JSONObject message = new JSONObject();
            try {
                message.put("supportsDesktop", true).put("id", id).put("loading", loading).put("back", web.canGoBack()).put("error", error);
                String url = web.getUrl(), title = web.getTitle();
                if (allowed(url)) message.put("url", url).put("title", title == null ? "" : title.substring(0, Math.min(title.length(), 2048)));
                link.send(message.toString());
            } catch (JSONException ignored) {}
        }
        void media(String name, int rate) {
            if (!MEDIA.contains(name)) return;
            web.evaluateJavascript(bridge + "\nwindow.__miniWindowBridge.command('" + name + "'," +
                Math.max(2, Math.min(5, rate)) + ");", null);
        }
    }

    private void command(JSONObject cmd) throws JSONException {
        String op = cmd.getString("op");
        if ("finish".equals(op)) {
            Link ending = link;
            root.removeCallbacks(persistCookies);
            storage.execute(() -> {
                try { cookies.flush(); } finally { ending.close(); }
            });
            return;
        }
        if ("desktop".equals(op) || "mobile".equals(op)) {
            boolean next = "desktop".equals(op);
            if (desktop == next) return;
            desktop = next;
            hideVideo();
            for (Page page : pages.values()) {
                String url = page.web.getUrl();
                page.web.getSettings().setUserAgentString(desktop ? desktopAgent : null);
                if (allowed(url)) page.load(url);
            }
            return;
        }
        if ("sync".equals(op)) {
            Set<String> keep = new HashSet<>();
            JSONArray ids = cmd.getJSONArray("ids");
            for (int i = 0; i < ids.length(); i++) keep.add(ids.getString(i));
            String id = cmd.getString("id");
            if (current == null || !current.id.equals(id)) {
                hideVideo();
                if (current != null) {
                    current.media("stopHold", 2);
                    current.web.evaluateJavascript("document.querySelectorAll('video,audio').forEach(m=>m.pause())", null);
                    current.web.onPause();
                }
                root.removeAllViews();
                current = pages.get(id);
                boolean fresh = current == null;
                if (fresh) { current = new Page(id); pages.put(id, current); }
                root.addView(current.web);
                current.web.onResume();
                if (fresh) current.load(cmd.getString("url"));
                else current.report();
            }
            for (String old : new ArrayList<>(pages.keySet()))
                if (!keep.contains(old)) pages.remove(old).web.destroy();
            return;
        }
        if (current == null) return;
        WebView web = current.web;
        switch (op) {
            case "confirmClearCookies": confirmClearCookies(); break;
            case "navigate": hideVideo(); current.load(cmd.getString("url")); break;
            case "back": back(); break;
            case "forward": if (web.canGoForward()) web.goForward(); break;
            case "refresh":
                if (current.loading) { web.stopLoading(); current.loading = false; current.report(); }
                else web.reload();
                break;
            case "media": current.media(cmd.getString("name"), cmd.getInt("rate")); break;
            case "scroll": web.flingScroll(0, cmd.getInt("dy")); break;
            case "touch":
                float x = (float)cmd.getDouble("x") * web.getWidth(), y = (float)cmd.getDouble("y") * web.getHeight();
                long now = SystemClock.uptimeMillis();
                for (int action : new int[]{MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP}) {
                    MotionEvent event = MotionEvent.obtain(now, now, action, x, y, 0);
                    web.dispatchTouchEvent(event); event.recycle();
                }
                break;
        }
    }

    private void bars() {
        getWindow().getDecorView().setSystemUiVisibility(video != null ?
            View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY : 0);
    }
    private void hideVideo() {
        if (video == null) return;
        root.removeView(video); video = null;
        videoCallback.onCustomViewHidden(); bars();
    }
    private void back() {
        if (video != null) hideVideo();
        else if (current != null && current.web.canGoBack()) current.web.goBack();
    }
    @Override public void onBackPressed() {
        if (video != null || (current != null && current.web.canGoBack())) back();
        else finish();
    }
    private void clearPages() {
        hideVideo(); root.removeAllViews();
        for (Page p : pages.values()) p.web.destroy();
        pages.clear(); current = null;
    }
    @Override protected void onPause() {
        super.onPause();
        root.removeCallbacks(persistCookies);
        persistCookies.run();
    }
    @Override protected void onDestroy() {
        root.removeCallbacks(persistCookies);
        storage.shutdown();
        if (clearDialog != null) clearDialog.dismiss();
        if (link != null) link.close();
        link = null; clearPages(); super.onDestroy();
    }
}
