
            (() => {
              const PASSWORD = "1m20";
              const PASSWORD_STYLE_ID = 'sx120-password-style';
              const SCREEN_STYLE_ID = 'sx120-screen-style';
              const PORTRAIT_MIN_PADDING = 16;
              const PORTRAIT_MAX_PADDING = 28;
              const PORTRAIT_MIN_GAP = 12;
              const PORTRAIT_MAX_GAP = 18;
              const CARD_STYLE = `
                background: linear-gradient(180deg, rgba(12, 36, 66, 0.96), rgba(7, 21, 42, 0.96));
                border: 1px solid rgba(82, 180, 255, 0.38);
                border-radius: 28px;
                overflow: hidden;
                box-shadow: 0 10px 30px rgba(0, 0, 0, 0.24);
              `;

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
                const match = new RegExp(`${name}:\\s*([-0-9.]+)px`, 'i').exec(styleText || '');
                return match ? parseFloat(match[1]) : fallbackValue;
              };

              const parseStyleValue = (styleText, name, fallbackValue = '') => {
                const match = new RegExp(`${name}:\\s*([^;]+)`, 'i').exec(styleText || '');
                return match ? match[1].trim() : fallbackValue;
              };

              const cleanupStyle = (styleText) =>
                (styleText || '')
                  .replace(/(?:^|;)\s*(width|height|top|left|transform)\s*:[^;]*/gi, '')
                  .replace(/^;+|;+$/g, '')
                  .trim();

              const getPasswordControls = () => {
                const input = document.querySelector('input, .el-input__inner');
                const button = Array.from(document.querySelectorAll('button, .el-button'))
                  .find((element) => element.offsetParent !== null) || null;
                return { input, button };
              };

              const applyPasswordPage = () => {
                const { input, button } = getPasswordControls();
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

                if (input && input.value !== PASSWORD) {
                  input.focus();
                  input.value = PASSWORD;
                  input.dispatchEvent(new Event('input', { bubbles: true }));
                  input.dispatchEvent(new Event('change', { bubbles: true }));
                  input.blur();
                }

                if (input && button && input.value === PASSWORD && !location.pathname.includes('/sc/')) {
                  const submitKey = location.href;
                  if (window.__sx120PasswordSubmittedFor !== submitKey) {
                    window.__sx120PasswordSubmittedFor = submitKey;
                    setTimeout(() => button.click(), 180);
                  }
                }
                return true;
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

              const getComponents = (content) => {
                if (!content) {
                  return [];
                }
                const children = Array.from(content.querySelectorAll('.component-wrapper'));
                if (
                  !window.__sx120Components ||
                  window.__sx120ComponentsRoot !== content ||
                  children.length !== window.__sx120Components.length
                ) {
                  window.__sx120ComponentsRoot = content;
                  window.__sx120Components = children.map((element, index) => {
                    const styleText = element.getAttribute('style') || '';
                    return {
                      index,
                      element,
                      styleText,
                      left: parseStylePx(styleText, 'left'),
                      top: parseStylePx(styleText, 'top'),
                      width: parseStylePx(styleText, 'width', element.offsetWidth),
                      height: parseStylePx(styleText, 'height', element.offsetHeight),
                      transform: parseStyleValue(styleText, 'transform', 'rotate(0deg)'),
                      extraStyle: cleanupStyle(styleText)
                    };
                  });
                }
                return window.__sx120Components;
              };

              const storeLandscapeState = (state) => {
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return;
                }
                if (window.__sx120PortraitActive) {
                  return;
                }
                window.__sx120LandscapeState = {
                  htmlStyle: state.html.getAttribute('style') || '',
                  bodyStyle: state.body.getAttribute('style') || '',
                  remoteWrapperStyle: state.remoteWrapper.getAttribute('style') || '',
                  screenStyle: state.screen.getAttribute('style') || '',
                  contentStyle: state.content.getAttribute('style') || ''
                };
              };

              const restoreLandscapeState = (state) => {
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return;
                }
                const landscapeState = window.__sx120LandscapeState;
                if (landscapeState) {
                  setInlineStyle(state.html, landscapeState.htmlStyle);
                  setInlineStyle(state.body, landscapeState.bodyStyle);
                  setInlineStyle(state.remoteWrapper, landscapeState.remoteWrapperStyle);
                  setInlineStyle(state.screen, landscapeState.screenStyle);
                  setInlineStyle(state.content, landscapeState.contentStyle);
                }
              };

              const restoreComponentTree = (content) => {
                if (!content) {
                  return;
                }
                const components = getComponents(content).slice().sort((a, b) => a.index - b.index);
                components.forEach((component) => {
                  content.appendChild(component.element);
                  setInlineStyle(component.element, component.styleText);
                });
                Array.from(content.querySelectorAll('[data-sx120-group-host="1"]')).forEach((node) => node.remove());
              };

              const getZoneName = (component) => {
                if (component.width >= 1800 && component.height >= 900) {
                  return null;
                }
                if (component.top < 80) {
                  return 'header';
                }
                if (component.left < 560 && component.top < 330) {
                  return 'metrics';
                }
                if (component.left < 560 && component.top < 560) {
                  return 'notice';
                }
                if (component.left < 1360 && component.top < 560) {
                  return 'hero';
                }
                if (component.left >= 1360 && component.top < 330) {
                  return 'overview';
                }
                if (component.left >= 1360 && component.top < 560) {
                  return 'alerts';
                }
                if (component.left < 500) {
                  return 'lower_left';
                }
                if (component.left < 970) {
                  return 'lower_mid';
                }
                if (component.left < 1440) {
                  return 'lower_right';
                }
                return 'far_right';
              };

              const buildPortraitGroups = (content) => {
                const groups = {};
                getComponents(content).forEach((component) => {
                  const zone = getZoneName(component);
                  if (!zone) {
                    component.element.style.display = 'none';
                    return;
                  }
                  component.element.style.display = '';
                  if (!groups[zone]) {
                    groups[zone] = [];
                  }
                  groups[zone].push(component);
                });
                return groups;
              };

              const getBoundingBox = (components) => {
                const left = Math.min(...components.map((component) => component.left));
                const top = Math.min(...components.map((component) => component.top));
                const right = Math.max(...components.map((component) => component.left + component.width));
                const bottom = Math.max(...components.map((component) => component.top + component.height));
                return {
                  left,
                  top,
                  width: right - left,
                  height: bottom - top
                };
              };

              const getPortraitMetrics = () => {
                const viewportWidth =
                  Math.max(window.innerWidth || 0, document.documentElement.clientWidth || 0, 320);
                const padding = Math.min(
                  PORTRAIT_MAX_PADDING,
                  Math.max(PORTRAIT_MIN_PADDING, Math.round(viewportWidth * 0.04))
                );
                const gap = Math.min(
                  PORTRAIT_MAX_GAP,
                  Math.max(PORTRAIT_MIN_GAP, Math.round(viewportWidth * 0.03))
                );
                const fullWidth = Math.max(viewportWidth - padding * 2, 220);
                const halfWidth = Math.max(
                  Math.floor((viewportWidth - padding * 2 - gap) / 2),
                  100
                );
                return {
                  viewportWidth,
                  padding,
                  gap,
                  fullWidth,
                  halfWidth
                };
              };

              const getDashboardSize = (content) => {
                const components = getComponents(content);
                if (components.length === 0) {
                  return {
                    width: 1920,
                    height: 1080
                  };
                }
                const maxRight = Math.max(...components.map((component) => component.left + component.width));
                const maxBottom = Math.max(...components.map((component) => component.top + component.height));
                return {
                  width: Math.max(1920, Math.ceil(maxRight)),
                  height: Math.max(1080, Math.ceil(maxBottom))
                };
              };

              const createGroupHost = (content, zone, components, targetWidth, x, y) => {
                if (!components || components.length === 0) {
                  return 0;
                }

                const box = getBoundingBox(components);
                const scale = targetWidth / Math.max(box.width, 1);
                const host = document.createElement('div');
                host.setAttribute('data-sx120-group-host', '1');
                host.setAttribute('data-zone', zone);
                host.style.cssText = [
                  'position:absolute',
                  `left:${x}px`,
                  `top:${y}px`,
                  `width:${targetWidth}px`,
                  `height:${Math.ceil(box.height * scale)}px`,
                  CARD_STYLE
                ].join(';');

                const inner = document.createElement('div');
                inner.style.cssText = [
                  'position:absolute',
                  'left:0',
                  'top:0',
                  `width:${box.width}px`,
                  `height:${box.height}px`,
                  'transform-origin:top left',
                  `transform:scale(${scale})`
                ].join(';');
                host.appendChild(inner);

                components.forEach((component) => {
                  inner.appendChild(component.element);
                  const newStyle = [
                    `width:${component.width}px`,
                    `height:${component.height}px`,
                    `top:${component.top - box.top}px`,
                    `left:${component.left - box.left}px`,
                    `transform:${component.transform || 'rotate(0deg)'}`,
                    component.extraStyle
                  ].filter(Boolean).join(';');
                  component.element.setAttribute('style', newStyle);
                });

                content.appendChild(host);
                return Math.ceil(box.height * scale);
              };

              const applyLandscapeScreen = () => {
                const state = getDashboardState();
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return false;
                }

                const hadPortrait = !!window.__sx120PortraitActive;
                restoreComponentTree(state.content);
                if (hadPortrait) {
                  restoreLandscapeState(state);
                } else {
                  storeLandscapeState(state);
                }

                ensureViewport();
                ensureStyle(SCREEN_STYLE_ID, `
                  html, body {
                    margin: 0 !important;
                    min-height: 100% !important;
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
                window.__sx120PortraitActive = false;
                return true;
              };

              const applyPortraitScreen = () => {
                const state = getDashboardState();
                if (!state.remoteWrapper || !state.screen || !state.content) {
                  return false;
                }

                storeLandscapeState(state);
                restoreComponentTree(state.content);

                const groups = buildPortraitGroups(state.content);
                ensureViewport();
                ensureStyle(SCREEN_STYLE_ID, `
                  html, body {
                    margin: 0 !important;
                    background: #07172b !important;
                  }
                  body {
                    overflow-x: hidden !important;
                    overflow-y: auto !important;
                    -webkit-overflow-scrolling: touch !important;
                  }
                `);

                const { viewportWidth, padding, gap, fullWidth, halfWidth } = getPortraitMetrics();
                let cursorY = padding;
                const layoutRows = [
                  [{ zone: 'header', width: fullWidth }],
                  [{ zone: 'hero', width: fullWidth }],
                  [{ zone: 'metrics', width: fullWidth }],
                  [
                    { zone: 'overview', width: halfWidth },
                    { zone: 'alerts', width: halfWidth }
                  ],
                  [{ zone: 'notice', width: fullWidth }],
                  [
                    { zone: 'lower_left', width: halfWidth },
                    { zone: 'lower_mid', width: halfWidth }
                  ],
                  [
                    { zone: 'lower_right', width: halfWidth },
                    { zone: 'far_right', width: halfWidth }
                  ]
                ];

                layoutRows.forEach((row) => {
                  const visible = row.filter((entry) => (groups[entry.zone] || []).length > 0);
                  if (visible.length === 0) {
                    return;
                  }

                  if (visible.length === 1 && visible[0].width === halfWidth) {
                    visible[0] = { zone: visible[0].zone, width: fullWidth };
                  }

                  let rowHeight = 0;
                  visible.forEach((entry, index) => {
                    const x = visible.length === 1
                      ? padding
                      : padding + index * (halfWidth + gap);
                    const height =
                      createGroupHost(state.content, entry.zone, groups[entry.zone], entry.width, x, cursorY);
                    rowHeight = Math.max(rowHeight, height);
                  });
                  cursorY += rowHeight + gap;
                });

                const contentHeight = Math.max(cursorY, padding * 2);

                state.html.style.overflowX = 'hidden';
                state.html.style.overflowY = 'auto';
                state.html.style.width = viewportWidth + 'px';
                state.html.style.minWidth = viewportWidth + 'px';
                state.html.style.height = contentHeight + 'px';
                state.html.style.minHeight = contentHeight + 'px';
                state.body.style.margin = '0';
                state.body.style.position = 'relative';
                state.body.style.overflowX = 'hidden';
                state.body.style.overflowY = 'auto';
                state.body.style.background = '#07172b';
                state.body.style.width = viewportWidth + 'px';
                state.body.style.minWidth = viewportWidth + 'px';
                state.body.style.height = contentHeight + 'px';
                state.body.style.minHeight = contentHeight + 'px';

                state.remoteWrapper.style.width = viewportWidth + 'px';
                state.remoteWrapper.style.height = contentHeight + 'px';
                state.remoteWrapper.style.transformOrigin = '';
                state.remoteWrapper.style.transform = 'none';
                state.remoteWrapper.style.margin = '0';
                state.remoteWrapper.style.position = 'relative';
                state.remoteWrapper.style.left = '0';
                state.remoteWrapper.style.top = '0';

                state.screen.style.width = viewportWidth + 'px';
                state.screen.style.height = contentHeight + 'px';
                state.screen.style.background = '#07172b';
                state.screen.style.overflow = 'hidden';

                state.content.style.width = viewportWidth + 'px';
                state.content.style.height = contentHeight + 'px';
                state.content.style.position = 'relative';
                state.content.style.background = 'linear-gradient(180deg, #0b2240 0%, #07172b 100%)';

                window.scrollTo(0, 0);
                window.__sx120PortraitActive = true;
                return true;
              };

              const applyScreenPage = () => {
                const state = getDashboardState();
                if (!state.screen || !state.remoteWrapper || !state.content) {
                  return false;
                }
                if (window.innerHeight > window.innerWidth) {
                  return applyPortraitScreen();
                }
                return applyLandscapeScreen();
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
                  applyScreenPage();
                } catch (error) {}
                return true;
              };

              return window.__sx120ApplyAdaptation();
            })();
            
