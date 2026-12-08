package com.ryanmorph.othello;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.window.OnBackInvokedDispatcher;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

public class MainActivity extends Activity {
    private WebView webView;
    private final ExecutorService engineExecutor = Executors.newSingleThreadExecutor();
    private final AtomicInteger latestReqId = new AtomicInteger(0);
    private long lastBackPressMs = 0L;

    @SuppressLint("SetJavaScriptEnabled")
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        webView = new WebView(this);
        webView.setBackgroundColor(Color.parseColor("#06140f"));
        WebSettings ws = webView.getSettings();
        ws.setJavaScriptEnabled(true);
        ws.setDomStorageEnabled(true);
        ws.setDatabaseEnabled(true);
        ws.setCacheMode(WebSettings.LOAD_DEFAULT);
        ws.setAllowFileAccess(true);
        ws.setAllowContentAccess(true);
        ws.setBuiltInZoomControls(false);
        ws.setDisplayZoomControls(false);
        ws.setMediaPlaybackRequiresUserGesture(false);

        webView.setWebChromeClient(new WebChromeClient());
        webView.setWebViewClient(new WebViewClient());
        webView.addJavascriptInterface(new AndroidNativeBridge(), "AndroidNativeOthello");

        setContentView(webView);
        webView.loadUrl("file:///android_asset/ryan-morph-othello-ai-v11.html");
        if (Build.VERSION.SDK_INT >= 33) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                this::handleBackAction
            );
        }
    }

    @Override
    protected void onPause() {
        latestReqId.incrementAndGet();
        NativeEngine.nativeCancel();
        super.onPause();
    }

    private void handleBackAction() {
        if (webView != null && webView.canGoBack()) {
            webView.goBack();
            return;
        }
        if (webView != null) {
            webView.evaluateJavascript(
                "(function(){if(window.__handleAndroidBack){return window.__handleAndroidBack();}return 'exit';})()",
                value -> {
                    if (value != null && value.contains("handled")) {
                        return;
                    }
                    long now = System.currentTimeMillis();
                    if (now - lastBackPressMs < 2000L) {
                        finish();
                    } else {
                        lastBackPressMs = now;
                        Toast.makeText(MainActivity.this, "Nhấn Back lần nữa để thoát", Toast.LENGTH_SHORT).show();
                    }
                }
            );
        } else {
            finish();
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (Build.VERSION.SDK_INT < 33) {
            handleBackAction();
        } else {
            super.onBackPressed();
        }
    }

    @Override
    protected void onDestroy() {
        NativeEngine.nativeCancel();
        engineExecutor.shutdownNow();
        if (webView != null) {
            webView.destroy();
        }
        super.onDestroy();
    }

    private class AndroidNativeBridge {
        @JavascriptInterface
        public String analyzeSync(String blackHex, String whiteHex, int turn, int varId, int mode, String histJson) {
            return NativeEngine.nativeAnalyze(blackHex, whiteHex, turn, varId, mode, histJson);
        }

        @JavascriptInterface
        public void analyzeAsync(int reqId, String blackHex, String whiteHex, int turn, int varId, int mode, String histJson) {
            latestReqId.set(reqId);
            NativeEngine.nativeCancel();
            engineExecutor.execute(() -> {
                if (reqId != latestReqId.get()) return;
                final String json = NativeEngine.nativeAnalyze(blackHex, whiteHex, turn, varId, mode, histJson);
                if (reqId != latestReqId.get()) return;
                if (webView != null) {
                    webView.post(() -> {
                        if (reqId == latestReqId.get() && webView != null) {
                            webView.evaluateJavascript("window.__onNativeResult(" + reqId + "," + json + ")", null);
                        }
                    });
                }
            });
        }

        @JavascriptInterface
        public void ponderAsync(String blackHex, String whiteHex, int turn, int varId, int mode, String histJson) {
            final int snapReq = latestReqId.get();
            engineExecutor.execute(() -> {
                if (snapReq != latestReqId.get()) return;
                NativeEngine.nativeAnalyze(blackHex, whiteHex, turn, varId, Math.min(mode, 4), histJson);
            });
        }

        @JavascriptInterface
        public void cancelSearch() {
            latestReqId.incrementAndGet();
            NativeEngine.nativeCancel();
        }

        @JavascriptInterface
        public void clearCache() {
            NativeEngine.nativeClearTT();
        }

        @JavascriptInterface
        public void setNnWeights(String payload, int mix) {
            // Pattern weights are embedded natively in C++
        }
    }
}
