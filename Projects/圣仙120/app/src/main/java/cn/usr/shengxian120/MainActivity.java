package cn.usr.shengxian120;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.Surface;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.webkit.CookieManager;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.TextView;

public class MainActivity extends Activity {
    private static final String START_URL =
            "https://mp.usr.cn/usr-draw/s.html?s=ah4k799619&a=aHR0cHM6Ly9hcGltcC51c3IuY24vdXNyQ2xvdWQ=&l=cn";

    private static final String ADAPTATION_SCRIPT_TEMPLATE = """
            (() => {
              const PASSWORD_STYLE_ID = 'sx120-password-style';
              const SCREEN_STYLE_ID = 'sx120-screen-style';

              const ensureStyle = (id, css) => {
                let style = document.getElementById(id);
                if (!style) {
                  style = document.createElement('style');
                  style.id = id;
                  document.head.appendChild(style);
                }
                if (style.textContent !== css) {
                  style.textContent = css;
                }
              };

              const ensureViewport = () => {
                let meta = document.querySelector('meta[name="viewport"]');
                const content = 'width=device-width, initial-scale=1, minimum-scale=1, maximum-scale=5, user-scalable=yes, viewport-fit=cover';
                if (!meta) {
                  meta = document.createElement('meta');
                  meta.name = 'viewport';
                  document.head.appendChild(meta);
                }
                meta.setAttribute('content', content);
              };

              const setInlineStyle = (element, styleText) => {
                if (!element) {
                  return;
                }
                if (styleText) {
                  element.setAttribute('style', styleText);
                } else {
                  element.removeAttribute('style');
                }
              };

              const parseStylePx = (styleText, name, fallbackValue = 0) => {
                const source = styleText || '';
                const lowerSource = source.toLowerCase();
                const lowerName = `${name}:`.toLowerCase();
                const start = lowerSource.indexOf(lowerName);
                if (start < 0) {
                  return fallbackValue;
                }
                const rest = source.slice(start + lowerName.length).trimStart();
                const value = parseFloat(rest);
                return Number.isFinite(value) ? value : fallbackValue;
              };

              const getDashboardState = () => {
                const screen = document.querySelector('#app > .screen-view, .screen-view');
                const remoteWrapper = screen ? screen.parentElement : null;
                const content = screen ? screen.querySelector('.screen-view__content') : null;
                return {
                  html: document.documentElement,
                  body: document.body,
                  screen,
                  remoteWrapper,
                  content
                };
              };

              const storeOriginalStyles = (state) => {
                if (!state.remoteWrapper || !state.screen || !state.content || window.__sx120OriginalStyles) {
                  return;
                }
                window.__sx120OriginalStyles = {
                  htmlStyle: state.html.getAttribute('style') || '',
                  bodyStyle: state.body.getAttribute('style') || '',
                  remoteWrapperStyle: state.remoteWrapper.getAttribute('style') || '',
                  screenStyle: state.screen.getAttribute('style') || '',
                  contentStyle: state.content.getAttribute('style') || ''
                };
              };

              const restoreOriginalStyles = (state) => {
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return;
                }
                const originalStyles = window.__sx120OriginalStyles;
                if (!originalStyles) {
                  return;
                }
                setInlineStyle(state.html, originalStyles.htmlStyle);
                setInlineStyle(state.body, originalStyles.bodyStyle);
                setInlineStyle(state.remoteWrapper, originalStyles.remoteWrapperStyle);
                setInlineStyle(state.screen, originalStyles.screenStyle);
                setInlineStyle(state.content, originalStyles.contentStyle);
              };

              const getDashboardSize = (content) => {
                if (!content) {
                  return {
                    width: 1920,
                    height: 1080
                  };
                }

                const components = Array.from(content.querySelectorAll('.component-wrapper'));
                if (components.length === 0) {
                  return {
                    width: Math.max(1920, content.scrollWidth || 0, content.offsetWidth || 0),
                    height: Math.max(1080, content.scrollHeight || 0, content.offsetHeight || 0)
                  };
                }

                let maxRight = 0;
                let maxBottom = 0;
                components.forEach((element) => {
                  const styleText = element.getAttribute('style') || '';
                  const computedStyle = window.getComputedStyle(element);
                  const left = parseStylePx(styleText, 'left', parseFloat(computedStyle.left) || element.offsetLeft);
                  const top = parseStylePx(styleText, 'top', parseFloat(computedStyle.top) || element.offsetTop);
                  const width = parseStylePx(styleText, 'width', parseFloat(computedStyle.width) || element.offsetWidth);
                  const height = parseStylePx(styleText, 'height', parseFloat(computedStyle.height) || element.offsetHeight);
                  maxRight = Math.max(maxRight, left + width);
                  maxBottom = Math.max(maxBottom, top + height);
                });

                return {
                  width: Math.max(1920, Math.ceil(maxRight)),
                  height: Math.max(1080, Math.ceil(maxBottom))
                };
              };

              const applyPasswordPage = () => {
                const input = document.querySelector('input, .el-input__inner');
                const button = Array.from(document.querySelectorAll('button, .el-button'))
                  .find((element) => element.offsetParent !== null) || null;
                const looksLikePasswordPage =
                  location.pathname.includes('/share') &&
                  !location.pathname.includes('/sc/') &&
                  !!input &&
                  !!button;

                if (!looksLikePasswordPage) {
                  return false;
                }

                ensureViewport();
                ensureStyle(PASSWORD_STYLE_ID, `
                  html, body {
                    width: 100% !important;
                    min-height: 100% !important;
                    overflow-x: hidden !important;
                  }
                  body {
                    margin: 0 !important;
                    background: #0d2a43 !important;
                  }
                  #app, .share {
                    width: 100% !important;
                    min-height: 100vh !important;
                  }
                  .share {
                    display: flex !important;
                    align-items: center !important;
                    justify-content: center !important;
                    padding: 16px !important;
                    box-sizing: border-box !important;
                    background-position: center !important;
                    background-size: cover !important;
                  }
                  .share__main {
                    position: relative !important;
                    left: auto !important;
                    top: auto !important;
                    transform: none !important;
                    width: min(92vw, 500px) !important;
                    max-width: 500px !important;
                    height: auto !important;
                    min-height: 200px !important;
                    background-size: 100% 100% !important;
                  }
                  input, .el-input, .el-input__inner, button, .el-button {
                    max-width: 100% !important;
                    box-sizing: border-box !important;
                  }
                  button, .el-button {
                    min-height: 44px !important;
                  }
                `);
                return true;
              };

              const applyLandscapeScreen = () => {
                const state = getDashboardState();
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return false;
                }

                storeOriginalStyles(state);
                restoreOriginalStyles(state);
                ensureViewport();
                ensureStyle(SCREEN_STYLE_ID, `
                  html, body {
                    margin: 0 !important;
                    background: #0d2a43 !important;
                    overflow: hidden !important;
                  }
                `);

                const viewportWidth =
                  Math.max(window.innerWidth || 0, document.documentElement.clientWidth || 0, 1);
                const viewportHeight =
                  Math.max(window.innerHeight || 0, document.documentElement.clientHeight || 0, 1);
                const dashboardSize = getDashboardSize(state.content);
                const scale = Math.min(
                  viewportWidth / Math.max(dashboardSize.width, 1),
                  viewportHeight / Math.max(dashboardSize.height, 1)
                );
                const scaledWidth = Math.ceil(dashboardSize.width * scale);
                const scaledHeight = Math.ceil(dashboardSize.height * scale);
                const offsetX = Math.max(0, Math.floor((viewportWidth - scaledWidth) / 2));
                const offsetY = Math.max(0, Math.floor((viewportHeight - scaledHeight) / 2));

                state.html.style.width = viewportWidth + 'px';
                state.html.style.minWidth = viewportWidth + 'px';
                state.html.style.height = viewportHeight + 'px';
                state.html.style.minHeight = viewportHeight + 'px';
                state.html.style.overflow = 'hidden';

                state.body.style.width = viewportWidth + 'px';
                state.body.style.minWidth = viewportWidth + 'px';
                state.body.style.height = viewportHeight + 'px';
                state.body.style.minHeight = viewportHeight + 'px';
                state.body.style.margin = '0';
                state.body.style.position = 'relative';
                state.body.style.overflow = 'hidden';
                state.body.style.background = '#0d2a43';

                state.remoteWrapper.style.width = dashboardSize.width + 'px';
                state.remoteWrapper.style.height = dashboardSize.height + 'px';
                state.remoteWrapper.style.position = 'absolute';
                state.remoteWrapper.style.left = offsetX + 'px';
                state.remoteWrapper.style.top = offsetY + 'px';
                state.remoteWrapper.style.margin = '0';
                state.remoteWrapper.style.transformOrigin = 'top left';
                state.remoteWrapper.style.transform = `scale(${scale})`;

                state.screen.style.width = dashboardSize.width + 'px';
                state.screen.style.height = dashboardSize.height + 'px';
                state.screen.style.overflow = 'hidden';

                state.content.style.width = dashboardSize.width + 'px';
                state.content.style.height = dashboardSize.height + 'px';
                state.content.style.position = 'relative';

                window.scrollTo(0, 0);
                return true;
              };

              if (!window.__sx120ListenersInstalled) {
                window.__sx120ListenersInstalled = true;
                window.addEventListener(
                  'resize',
                  () => setTimeout(() => window.__sx120ApplyAdaptation(), 30),
                  { passive: true }
                );
                window.addEventListener(
                  'orientationchange',
                  () => setTimeout(() => window.__sx120ApplyAdaptation(), 60),
                  { passive: true }
                );
              }

              window.__sx120ApplyAdaptation = () => {
                try {
                  applyPasswordPage();
                } catch (error) {}
                try {
                  applyLandscapeScreen();
                } catch (error) {}
                return true;
              };

              return window.__sx120ApplyAdaptation();
            })();
            """;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable hideHintRunnable = () -> {
        TextView hintView = findViewById(R.id.hint_view);
        hintView.setVisibility(View.GONE);
    };

    private WebView webView;
    private View loadingPanel;
    private View errorPanel;
    private TextView errorMessage;
    private Button backButton;
    private Button orientationToggleButton;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        webView = findViewById(R.id.web_view);
        loadingPanel = findViewById(R.id.loading_panel);
        errorPanel = findViewById(R.id.error_panel);
        errorMessage = findViewById(R.id.error_message);
        backButton = findViewById(R.id.action_back);
        orientationToggleButton = findViewById(R.id.action_toggle_orientation);

        Button retryButton = findViewById(R.id.action_retry);
        retryButton.setOnClickListener((view) -> loadStartPage());
        backButton.setOnClickListener((view) -> navigateBack());
        orientationToggleButton.setOnClickListener((view) -> toggleOrientation());

        configureWindow();
        configureWebView();
        updateHintText();
        updateBackButtonState();
        updateOrientationToggleButton();

        if (savedInstanceState != null) {
            webView.restoreState(savedInstanceState);
            scheduleAdaptationPasses();
        } else {
            loadStartPage();
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private void configureWebView() {
        CookieManager cookieManager = CookieManager.getInstance();
        cookieManager.setAcceptCookie(true);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
            cookieManager.setAcceptThirdPartyCookies(webView, true);
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT) {
            boolean isDebuggable =
                    (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
            WebView.setWebContentsDebuggingEnabled(isDebuggable);
        }

        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setSupportZoom(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(false);
        settings.setJavaScriptCanOpenWindowsAutomatically(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setAllowContentAccess(true);
        settings.setAllowFileAccess(false);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
            settings.setMixedContentMode(WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE);
        }

        webView.setBackgroundColor(0xFF000000);
        webView.setWebChromeClient(new AppChromeClient());
        webView.setWebViewClient(new AppWebViewClient());
    }

    private void loadStartPage() {
        errorPanel.setVisibility(View.GONE);
        loadingPanel.setVisibility(View.VISIBLE);
        webView.setVisibility(View.VISIBLE);
        webView.loadUrl(START_URL);
        scheduleAdaptationPasses();
    }

    private void scheduleAdaptationPasses() {
        int[] delays = new int[]{100, 500, 1400, 3200};
        for (int delay : delays) {
            handler.postDelayed(this::applyAdaptationScript, delay);
        }
    }

    private void applyAdaptationScript() {
        if (webView == null) {
            return;
        }
        webView.evaluateJavascript(ADAPTATION_SCRIPT_TEMPLATE, null);
    }

    private void showError(CharSequence message) {
        errorMessage.setText(message == null || message.length() == 0
                ? getString(R.string.error_default)
                : message);
        errorPanel.setVisibility(View.VISIBLE);
        loadingPanel.setVisibility(View.GONE);
    }

    private void hideSystemUi() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.systemBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                );
            }
        } else {
            View decorView = getWindow().getDecorView();
            decorView.setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            );
        }
    }

    private void configureWindow() {
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams attributes = getWindow().getAttributes();
            attributes.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(attributes);
        }
        hideSystemUi();
    }

    private void updateHintText() {
        TextView hintView = findViewById(R.id.hint_view);
        int orientation = getResources().getConfiguration().orientation;
        int hintResId = orientation == Configuration.ORIENTATION_LANDSCAPE
                ? R.string.hint_landscape
                : R.string.hint_portrait;
        CharSequence hintText = getText(hintResId);
        if (hintText == null || hintText.length() == 0) {
            hintView.setVisibility(View.GONE);
            handler.removeCallbacks(hideHintRunnable);
            return;
        }
        hintView.setText(hintText);
        hintView.setVisibility(View.VISIBLE);
        handler.removeCallbacks(hideHintRunnable);
        handler.postDelayed(hideHintRunnable, 4000);
    }

    private void updateOrientationToggleButton() {
        if (orientationToggleButton == null) {
            return;
        }
        int orientation = getResources().getConfiguration().orientation;
        orientationToggleButton.setText(orientation == Configuration.ORIENTATION_LANDSCAPE
                ? R.string.action_switch_portrait
                : R.string.action_switch_landscape);
    }

    private void updateBackButtonState() {
        if (backButton == null) {
            return;
        }
        boolean canGoBack = webView != null && webView.canGoBack();
        backButton.setEnabled(canGoBack);
        backButton.setAlpha(canGoBack ? 1f : 0.45f);
    }

    private void navigateBack() {
        if (webView == null || !webView.canGoBack()) {
            updateBackButtonState();
            return;
        }
        webView.goBack();
        handler.postDelayed(this::updateBackButtonState, 150);
    }

    private void toggleOrientation() {
        int orientation = getResources().getConfiguration().orientation;
        int rotation = getCurrentRotation();
        if (orientation == Configuration.ORIENTATION_LANDSCAPE) {
            setRequestedOrientation(rotation == Surface.ROTATION_270
                    ? ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT
                    : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
            return;
        }
        setRequestedOrientation(rotation == Surface.ROTATION_180
                ? ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE
                : ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    private int getCurrentRotation() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && getDisplay() != null) {
            return getDisplay().getRotation();
        }
        return getWindowManager().getDefaultDisplay().getRotation();
    }

    private void openExternally(Uri uri) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, uri));
        } catch (ActivityNotFoundException ignored) {
            showError(getString(R.string.error_unsupported_link));
        }
    }

    @Override
    public void onBackPressed() {
        if (webView != null && webView.canGoBack()) {
            webView.goBack();
            handler.postDelayed(this::updateBackButtonState, 150);
            return;
        }
        super.onBackPressed();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (webView != null) {
            webView.onResume();
        }
        hideSystemUi();
        updateHintText();
        updateBackButtonState();
        updateOrientationToggleButton();
        scheduleAdaptationPasses();
    }

    @Override
    protected void onPause() {
        if (webView != null) {
            webView.onPause();
        }
        super.onPause();
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        hideSystemUi();
        updateHintText();
        updateBackButtonState();
        updateOrientationToggleButton();
        scheduleAdaptationPasses();
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        if (webView != null) {
            webView.saveState(outState);
        }
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        if (webView != null) {
            webView.stopLoading();
            webView.setWebChromeClient(null);
            webView.setWebViewClient(null);
            webView.destroy();
            webView = null;
        }
        super.onDestroy();
    }

    private final class AppChromeClient extends WebChromeClient {
        @Override
        public void onProgressChanged(WebView view, int newProgress) {
            if (newProgress < 100) {
                loadingPanel.setVisibility(View.VISIBLE);
                return;
            }
            handler.postDelayed(() -> loadingPanel.setVisibility(View.GONE), 250);
        }
    }

    private final class AppWebViewClient extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            Uri uri = request.getUrl();
            String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase();
            if ("http".equals(scheme) || "https".equals(scheme)) {
                return false;
            }
            openExternally(uri);
            return true;
        }

        @Override
        public void onPageStarted(WebView view, String url, Bitmap favicon) {
            super.onPageStarted(view, url, favicon);
            loadingPanel.setVisibility(View.VISIBLE);
            errorPanel.setVisibility(View.GONE);
            updateBackButtonState();
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            super.onPageFinished(view, url);
            scheduleAdaptationPasses();
            updateHintText();
            updateBackButtonState();
        }

        @Override
        public void onReceivedError(
                WebView view,
                WebResourceRequest request,
                WebResourceError error
        ) {
            super.onReceivedError(view, request, error);
            if (request.isForMainFrame()) {
                showError(error == null ? null : error.getDescription());
            }
        }

        @Override
        public void onReceivedHttpError(
                WebView view,
                WebResourceRequest request,
                WebResourceResponse errorResponse
        ) {
            super.onReceivedHttpError(view, request, errorResponse);
            if (request.isForMainFrame() && errorResponse != null && errorResponse.getStatusCode() >= 400) {
                showError(getString(R.string.error_http, errorResponse.getStatusCode()));
            }
        }

        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            showError(getString(R.string.error_render_process_gone));
            return true;
        }
    }
}
