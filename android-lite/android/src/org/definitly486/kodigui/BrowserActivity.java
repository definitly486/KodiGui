package org.definitly486.kodigui;

import android.app.Activity;
import android.content.Context;
import android.content.ClipboardManager;
import android.content.ClipData;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.webkit.CookieManager;
import android.webkit.ConsoleMessage;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.Locale;

public final class BrowserActivity extends Activity {
    private static final String OKKO_URL = "https://okko.tv/";
    private final ArrayList<Tab> tabs = new ArrayList<>();
    private LinearLayout tabStrip;
    private FrameLayout webContainer;
    private EditText address;
    private TextView drmStatus;
    private TextView captureStatus;
    private volatile String capturedMediaUrl = "";
    private int activeTab = -1;

    private static final class Tab {
        final WebView view;
        String title = "Новая вкладка";
        String url = "about:blank";
        Tab(WebView view) { this.view = view; }
    }

    public static void open(Context context) {
        Intent intent = new Intent(context, BrowserActivity.class);
        context.startActivity(intent);
    }

    public static void openMatchTv(Context context) {
        Intent intent = new Intent(context, BrowserActivity.class);
        intent.putExtra("initial_url", "https://matchtv.ru/on-air");
        context.startActivity(intent);
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setStatusBarColor(Color.rgb(18, 24, 35));
        getWindow().setNavigationBarColor(Color.rgb(18, 24, 35));
        getWindow().setNavigationBarColor(Color.rgb(21, 25, 34));
        buildUi();
        String initialUrl = getIntent().getStringExtra("initial_url");
        addTab(initialUrl == null || initialUrl.isEmpty() ? OKKO_URL : initialUrl);
    }

    private int dp(float value) {
        return (int)(value * getResources().getDisplayMetrics().density + 0.5f);
    }

    private TextView textButton(String label) {
        TextView v = new TextView(this);
        v.setText(label);
        v.setTextColor(Color.WHITE);
        v.setTextSize(14);
        v.setGravity(Gravity.CENTER);
        v.setPadding(dp(10), dp(8), dp(10), dp(8));
        v.setBackgroundColor(Color.rgb(39, 52, 73));
        return v;
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(21, 25, 34));
        root.setFocusableInTouchMode(true);

        LinearLayout top = new LinearLayout(this);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(dp(6), dp(5), dp(6), dp(5));
        tabStrip = new LinearLayout(this);
        tabStrip.setGravity(Gravity.CENTER_VERTICAL);
        ScrollView tabsScroll = new ScrollView(this);
        tabsScroll.setHorizontalScrollBarEnabled(false);
        tabsScroll.setFillViewport(false);
        tabsScroll.addView(tabStrip, new ScrollView.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        top.addView(tabsScroll, new LinearLayout.LayoutParams(0, dp(44), 1));
        TextView add = textButton("+");
        add.setTextSize(22);
        add.setOnClickListener(v -> addTab("https://www.google.com/"));
        top.addView(add, new LinearLayout.LayoutParams(dp(46), dp(42)));
        root.addView(top);

        LinearLayout nav = new LinearLayout(this);
        nav.setGravity(Gravity.CENTER_VERTICAL);
        nav.setPadding(dp(6), dp(4), dp(6), dp(4));
        nav.setBackgroundColor(Color.rgb(27, 34, 47));
        TextView back = textButton("‹");
        TextView forward = textButton("›");
        TextView reload = textButton("↻");
        nav.addView(back, new LinearLayout.LayoutParams(dp(42), dp(42)));
        nav.addView(forward, new LinearLayout.LayoutParams(dp(42), dp(42)));
        nav.addView(reload, new LinearLayout.LayoutParams(dp(42), dp(42)));
        address = new EditText(this);
        address.setSingleLine(true);
        address.setTextColor(Color.WHITE);
        address.setHintTextColor(Color.LTGRAY);
        address.setHint("Адрес сайта или поиск");
        address.setTextSize(14);
        address.setPadding(dp(10), 0, dp(10), 0);
        address.setSelectAllOnFocus(true);
        address.setImeOptions(EditorInfo.IME_ACTION_GO);
        address.setBackgroundColor(Color.rgb(32, 41, 56));
        address.setMinHeight(dp(44));
        address.setHint("Введите адрес сайта или поисковый запрос");
        nav.addView(address, new LinearLayout.LayoutParams(0, dp(42), 1));
        TextView go = textButton("Перейти");
        nav.addView(go, new LinearLayout.LayoutParams(dp(76), dp(42)));
        root.addView(nav, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(54)));

        webContainer = new FrameLayout(this);
        root.addView(webContainer, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));

        LinearLayout bottom = new LinearLayout(this);
        bottom.setGravity(Gravity.CENTER_VERTICAL);
        bottom.setPadding(dp(6), dp(5), dp(6), dp(5));
        bottom.setBackgroundColor(Color.rgb(27, 34, 47));
        TextView okko = textButton("Okko");
        TextView drm = textButton("Проверить DRM");
        TextView copyStream = textButton("URL потока");
        captureStatus = new TextView(this);
        captureStatus.setText("Поток: не найден");
        captureStatus.setTextColor(Color.LTGRAY);
        captureStatus.setTextSize(10);
        drmStatus = new TextView(this);
        drmStatus.setText("DRM: не проверен");
        drmStatus.setTextColor(Color.LTGRAY);
        drmStatus.setTextSize(11);
        drmStatus.setGravity(Gravity.CENTER_VERTICAL);
        bottom.addView(okko, new LinearLayout.LayoutParams(dp(72), dp(42)));
        bottom.addView(drm, new LinearLayout.LayoutParams(dp(112), dp(42)));
        bottom.addView(copyStream, new LinearLayout.LayoutParams(dp(104), dp(42)));
        bottom.addView(captureStatus, new LinearLayout.LayoutParams(0, dp(42), 1));
        root.addView(bottom, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(54)));
        setContentView(root);

        back.setOnClickListener(v -> { WebView w = currentWebView(); if (w != null && w.canGoBack()) w.goBack(); });
        forward.setOnClickListener(v -> { WebView w = currentWebView(); if (w != null && w.canGoForward()) w.goForward(); });
        reload.setOnClickListener(v -> { WebView w = currentWebView(); if (w != null) w.reload(); });
        go.setOnClickListener(v -> navigateFromAddress());
        address.setOnEditorActionListener((v, action, event) -> {
            if (action == EditorInfo.IME_ACTION_GO || action == EditorInfo.IME_ACTION_DONE) {
                navigateFromAddress(); return true;
            }
            return false;
        });
        okko.setOnClickListener(v -> navigate(OKKO_URL));
        drm.setOnClickListener(v -> checkWidevine());
        copyStream.setOnClickListener(v -> copyCapturedMediaUrl());
    }

    private WebView currentWebView() {
        return activeTab >= 0 && activeTab < tabs.size() ? tabs.get(activeTab).view : null;
    }

    private void addTab(String url) {
        WebView web = new WebView(this);
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setSupportMultipleWindows(false);
        settings.setJavaScriptCanOpenWindowsAutomatically(false);
        if (Build.VERSION.SDK_INT >= 26) settings.setSafeBrowsingEnabled(true);
        CookieManager cookies = CookieManager.getInstance();
        cookies.setAcceptCookie(true);
        cookies.setAcceptThirdPartyCookies(web, true);

        Tab tab = new Tab(web);
        tabs.add(tab);
        web.setWebViewClient(new WebViewClient() {
            @Override public android.webkit.WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                captureMediaUrl(request.getUrl().toString());
                return super.shouldInterceptRequest(view, request);
            }
            @Override public android.webkit.WebResourceResponse shouldInterceptRequest(WebView view, String url) {
                captureMediaUrl(url);
                return super.shouldInterceptRequest(view, url);
            }
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return handleUrl(request.getUrl().toString());
            }
            @Override public boolean shouldOverrideUrlLoading(WebView view, String url) {
                return handleUrl(url);
            }
            @Override public void onPageFinished(WebView view, String url) {
                int index = indexOf(view);
                if (index >= 0) {
                    tabs.get(index).url = url;
                    if (index == activeTab) address.setText(url);
                }
            }
            @Override public void onReceivedSslError(WebView view,
                    android.webkit.SslErrorHandler handler, android.net.http.SslError error) {
                handler.cancel();
                Toast.makeText(BrowserActivity.this, "Ошибка сертификата TLS — соединение отменено", Toast.LENGTH_LONG).show();
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override public void onReceivedTitle(WebView view, String title) {
                int index = indexOf(view);
                if (index >= 0) {
                    tabs.get(index).title = title == null || title.isEmpty() ? "Вкладка" : title;
                    rebuildTabs();
                }
            }
            @Override public boolean onConsoleMessage(ConsoleMessage message) {
                String text = message.message();
                if (text != null && text.startsWith("KODIGUI_DRM:") && drmStatus != null) {
                    drmStatus.setText("DRM: " + text.substring("KODIGUI_DRM:".length()));
                }
                return true;
            }
        });
        webContainer.addView(web, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        web.setVisibility(View.GONE);
        selectTab(tabs.size() - 1);
        web.loadUrl(url);
    }


    private void captureMediaUrl(String raw) {
        if (raw == null) return;
        String lower = raw.toLowerCase(Locale.ROOT);
        String path = Uri.parse(raw).getPath();
        if (path == null) path = "";
        String p = path.toLowerCase(Locale.ROOT);
        if (!(p.endsWith(".m3u8") || p.endsWith(".mpd") ||
              p.contains("playlist.m3u") || p.endsWith(".ism/manifest"))) return;
        capturedMediaUrl = raw;
        runOnUiThread(() -> {
            if (captureStatus != null) captureStatus.setText("Поток найден • нажмите URL потока");
        });
    }

    private void copyCapturedMediaUrl() {
        String value = capturedMediaUrl;
        if (value == null || value.isEmpty()) {
            Toast.makeText(this, "URL потока Match ТВ пока не найден", Toast.LENGTH_LONG).show();
            return;
        }
        ClipboardManager clipboard = (ClipboardManager)getSystemService(CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText("Match TV stream URL", value));
        Toast.makeText(this, "URL потока скопирован. Вернитесь в KodiGui и вставьте его.", Toast.LENGTH_LONG).show();
    }

    private boolean handleUrl(String raw) {
        Uri uri = Uri.parse(raw);
        String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase(Locale.ROOT);
        if (scheme.equals("http") || scheme.equals("https") || scheme.equals("about"))
            return false;
        try { startActivity(new Intent(Intent.ACTION_VIEW, uri)); }
        catch (Exception ignored) {
            Toast.makeText(this, "Не удалось открыть ссылку", Toast.LENGTH_SHORT).show();
        }
        return true;
    }

    private int indexOf(WebView view) {
        for (int i = 0; i < tabs.size(); i++) if (tabs.get(i).view == view) return i;
        return -1;
    }

    private void selectTab(int index) {
        if (index < 0 || index >= tabs.size()) return;
        WebView previous = currentWebView();
        if (previous != null) previous.setVisibility(View.GONE);
        activeTab = index;
        WebView selected = currentWebView();
        selected.setVisibility(View.VISIBLE);
        address.setText(selected.getUrl() == null ? "" : selected.getUrl());
        rebuildTabs();
    }

    private void rebuildTabs() {
        if (tabStrip == null) return;
        tabStrip.removeAllViews();
        for (int i = 0; i < tabs.size(); i++) {
            final int index = i;
            LinearLayout item = new LinearLayout(this);
            item.setGravity(Gravity.CENTER_VERTICAL);
            item.setBackgroundColor(i == activeTab ? Color.rgb(55, 77, 108) : Color.rgb(32, 41, 56));
            TextView title = new TextView(this);
            String name = tabs.get(i).title;
            if (name.length() > 14) name = name.substring(0, 14) + "…";
            title.setText(name);
            title.setTextColor(Color.WHITE);
            title.setTextSize(12);
            title.setPadding(dp(9), dp(8), dp(4), dp(8));
            title.setOnClickListener(v -> selectTab(index));
            item.addView(title);
            TextView close = textButton("×");
            close.setPadding(dp(7), dp(5), dp(7), dp(5));
            close.setOnClickListener(v -> closeTab(index));
            item.addView(close);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(38));
            lp.setMargins(dp(2), 0, dp(2), 0);
            tabStrip.addView(item, lp);
        }
    }

    private void closeTab(int index) {
        if (index < 0 || index >= tabs.size()) return;
        Tab tab = tabs.remove(index);
        webContainer.removeView(tab.view);
        tab.view.stopLoading();
        tab.view.loadUrl("about:blank");
        tab.view.destroy();
        if (tabs.isEmpty()) { addTab(OKKO_URL); return; }
        if (activeTab >= tabs.size()) activeTab = tabs.size() - 1;
        else if (index < activeTab) activeTab--;
        activeTab = -1;
        selectTab(Math.min(index, tabs.size() - 1));
    }

    private void navigateFromAddress() {
        String value = address.getText().toString().trim();
        if (value.isEmpty()) return;
        if (!value.matches("(?i)^[a-z][a-z0-9+.-]*://.*") && value.contains(".") && !value.contains(" "))
            value = "https://" + value;
        else if (!value.matches("(?i)^[a-z][a-z0-9+.-]*://.*"))
            value = "https://www.google.com/search?q=" + Uri.encode(value);
        navigate(value);
    }

    private void navigate(String url) {
        WebView web = currentWebView();
        if (web == null) { addTab(url); return; }
        web.loadUrl(url);
    }

    private void checkWidevine() {
        WebView web = currentWebView();
        if (web == null) return;
        drmStatus.setText("DRM: проверка…");
        String js = "(function(){if(!navigator.requestMediaKeySystemAccess){" +
            "console.log('KODIGUI_DRM: EME API недоступен');return;}" +
            "navigator.requestMediaKeySystemAccess('com.widevine.alpha',[{" +
            "initDataTypes:['cenc'],audioCapabilities:[{contentType:'audio/mp4; codecs=\\\"mp4a.40.2\\\"'}]," +
            "videoCapabilities:[{contentType:'video/mp4; codecs=\\\"avc1.42E01E\\\"'}]}])" +
            ".then(function(){console.log('KODIGUI_DRM: Widevine EME доступен');})" +
            ".catch(function(e){console.log('KODIGUI_DRM: Widevine недоступен ('+e.name+')');});})()";
        web.evaluateJavascript(js, null);
    }

    @Override public void onBackPressed() {
        WebView web = currentWebView();
        if (web != null && web.canGoBack()) web.goBack();
        else super.onBackPressed();
    }

    @Override protected void onDestroy() {
        for (Tab tab : tabs) {
            tab.view.stopLoading();
            tab.view.destroy();
        }
        tabs.clear();
        super.onDestroy();
    }
}
