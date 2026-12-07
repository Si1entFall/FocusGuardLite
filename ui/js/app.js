(() => {
'use strict';

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

const TICKS = [15, 25, 30, 45, 60, 90, 120];
const TAN8 = 0.14054;
const PRISM_MAP = { '#2563eb': 'default', '#0891b2': 'cyan', '#7c3aed': 'violet', '#d946a8': 'rose' };

const SCENES = [
  { id: 'research',  name: '深度查资料',   mode: 'whitelist', duration: 45, lock: false },
  { id: 'anti-fish', name: '防摸鱼黑名单', mode: 'blacklist', duration: 30, lock: false },
  { id: 'hardcore',  name: '考前硬核闭关', mode: 'whitelist', duration: 60, lock: true },
];

const QUICK_SITES = [
  { label: 'B 站', url: 'bilibili.com' },
  { label: '知乎', url: 'zhihu.com' },
  { label: '抖音', url: 'douyin.com' },
  { label: '微博', url: 'weibo.com' },
  { label: '小红书', url: 'xiaohongshu.com' },
  { label: 'GitHub', url: 'github.com' },
  { label: '力扣', url: 'leetcode.cn' },
  { label: 'Stack Overflow', url: 'stackoverflow.com' },
];

const state = {
  view: 'focus',
  config: null,
  status: null,
  dataDir: '',
  activeSceneId: 'anti-fish',
  editingClock: false,
  logOpen: false,
  selectedScope: 'domain',
  anchorRemain: 0,
  anchorMs: 0,
  toastTimer: null,
  lastConfigSig: '',
  lastLogSig: '',
};

// ==================== IPC 桥接（含浏览器离线预览 Mock） ====================
const hasNative = Boolean(window.chrome && window.chrome.webview);
let reqSeq = 1;
const pending = new Map();

if (hasNative) {
  window.chrome.webview.addEventListener('message', (ev) => {
    let msg = null;
    try {
      msg = typeof ev.data === 'string' ? JSON.parse(ev.data) : ev.data;
    } catch {
      return;
    }
    if (!msg) return;
    if (msg.event === 'status_push') {
      const prevActive = Boolean(state.status?.active);
      const cfgChanged = setConfig(msg.config);
      if (msg.status) syncStatus(msg.status);
      if (cfgChanged || prevActive !== Boolean(state.status?.active)) {
        renderAll();
      } else {
        renderFocusStage();
      }
      return;
    }
    if (msg.event === 'system_theme_changed') {
      if (state.config?.theme?.mode === 'system') applyTheme('system', state.config.theme.seed_color, false);
      return;
    }
    if (msg.id && pending.has(msg.id)) {
      const resolve = pending.get(msg.id);
      pending.delete(msg.id);
      resolve(msg);
    }
  });
}

function callHost(action, payload = {}) {
  if (!hasNative) return mockCall(action, payload);
  const id = `r_${reqSeq++}`;
  return new Promise((resolve) => {
    pending.set(id, resolve);
    window.chrome.webview.postMessage({ id, action, payload });
  });
}

function mockCall(action, payload) {
  if (action === 'init') {
    return Promise.resolve({
      ok: true,
      data_dir: 'C:\\Users\\Demo\\AppData\\Local\\FocusGuardLite',
      config: {
        mode: 'blacklist',
        duration_minutes: 30,
        hardcore_lock: false,
        web_rules: [
          { raw_input: 'https://www.bilibili.com', normalized_pattern: 'bilibili.com', label: '哔哩哔哩 B 站', scope: 'domain', blacklist_enabled: true, whitelist_enabled: false, enabled: true },
          { raw_input: 'https://www.zhihu.com', normalized_pattern: 'zhihu.com', label: '知乎', scope: 'domain', blacklist_enabled: true, whitelist_enabled: false, enabled: true },
          { raw_input: 'https://github.com', normalized_pattern: 'github.com', label: 'GitHub', scope: 'domain', blacklist_enabled: false, whitelist_enabled: true, enabled: false },
        ],
        theme: { mode: 'system', seed_color: '#2563eb' },
        stats: { total_sessions: 2, total_focus_minutes: 75, total_blocks: 5, history: [] },
      },
      status: {
        active: false, hardcore_lock: false, mode: 'blacklist',
        remaining_seconds: 0, total_seconds: 0, block_count: 0,
        last_browser_url: '', recent_events: [],
      },
    });
  }
  if (action === 'parse_url') {
    const clean = (payload.raw_input || '').replace(/^https?:\/\//i, '').replace(/^www\./i, '').trim();
    return Promise.resolve({ ok: clean.includes('.'), normalized_pattern: clean, suggested_scope: clean.includes('/') ? 'path' : 'domain', error: '请输入有效域名' });
  }
  return Promise.resolve({ ok: true, config: state.config, status: state.status });
}

// ==================== 工具与主题 ====================
function escapeHtml(s) {
  return String(s ?? '').replace(/[&<>"']/g, (m) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[m]));
}

function showToast(text) {
  $('#toastText').textContent = text;
  const el = $('#toastShell');
  el.classList.add('show');
  clearTimeout(state.toastTimer);
  state.toastTimer = setTimeout(() => el.classList.remove('show'), 2600);
}

function isEffectiveDark(mode) {
  if (mode === 'dark') return true;
  if (mode === 'light') return false;
  return Boolean(window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches);
}

function applyTheme(mode, seedColor, syncHost = true) {
  const root = document.documentElement;
  const dark = isEffectiveDark(mode);
  root.setAttribute('data-theme', dark ? 'dark' : 'light');
  root.setAttribute('data-prism', PRISM_MAP[String(seedColor || '#2563eb').toLowerCase()] || 'default');
  const icon = $('#themeToggleIcon');
  if (icon) {
    icon.innerHTML = dark
      ? '<path d="M21 12.79A9 9 0 1 1 11.21 3a7 7 0 0 0 9.79 9.79z"/>'
      : '<circle cx="12" cy="12" r="4"/><path d="M12 2v2m0 16v2M4.93 4.93l1.41 1.41m11.32 11.32l1.41 1.41M2 12h2m16 0h2M4.93 19.07l1.41-1.41m11.32-11.32l1.41-1.41"/>';
  }
  $$('#themeModeGroup .theme-seg').forEach((b) => b.classList.toggle('active', b.dataset.theme === mode));
  $$('#seedSwatches .swatch').forEach((b) => b.classList.toggle('active', b.dataset.seed.toLowerCase() === String(seedColor || '#2563eb').toLowerCase()));
  if (syncHost && state.config) {
    const theme = { mode, seed_color: seedColor || '#2563eb' };
    state.config.theme = theme;
    callHost('update_prefs', { theme }).then((r) => {
      if (r?.ok && r.config) setConfig(r.config);
    });
  }
}

function setConfig(cfg) {
  if (!cfg) return false;
  const sig = JSON.stringify(cfg);
  const changed = sig !== state.lastConfigSig;
  state.lastConfigSig = sig;
  state.config = cfg;
  return changed;
}

async function runConfigAction(action, payload, toastMsg = '') {
  const r = await callHost(action, payload);
  if (r?.ok && r.config) {
    setConfig(r.config);
    renderAll();
    if (toastMsg) showToast(toastMsg);
    return true;
  }
  if (r?.error) showToast(r.error);
  return false;
}

function syncStatus(st) {
  state.status = st;
  if (st.active) {
    state.anchorRemain = st.remaining_seconds || 0;
    state.anchorMs = Date.now();
  }
}

function liveRemainingSeconds() {
  if (!state.status?.active) return (state.config?.duration_minutes || 30) * 60;
  const elapsed = Math.floor((Date.now() - state.anchorMs) / 1000);
  return Math.max(0, state.anchorRemain - elapsed);
}

// ==================== 导航与 8° 左侧场景滚轮 ====================
function syncNavIndicator() {
  const tabs = $('#navTabs');
  const act = $('.nav-tab.active', tabs);
  const ind = $('#navIndicator');
  if (!act || !ind) return;
  const tr = tabs.getBoundingClientRect();
  const ar = act.getBoundingClientRect();
  ind.style.transform = `translate3d(${(ar.left - tr.left).toFixed(1)}px, 0, 0) scaleX(${(ar.width / 100).toFixed(4)})`;
}

function switchView(view) {
  state.view = view;
  $('#appShell').setAttribute('data-view', view);
  $$('.nav-tab').forEach((b) => b.classList.toggle('active', b.dataset.view === view));
  $$('.view-panel').forEach((p) => p.classList.toggle('active', p.id === `view-${view}`));
  syncNavIndicator();
  if (view === 'focus') updateSceneWheelGeometry();
}

function buildSceneList() {
  const list = $('#presetList');
  const plate = $('#presetPlateShell');
  $$('.preset-item', list).forEach((el) => el.remove());

  SCENES.forEach((sc) => {
    const row = document.createElement('div');
    row.className = 'preset-item';
    row.dataset.sid = sc.id;
    row.tabIndex = 0;
    const modeTxt = sc.mode === 'whitelist' ? '白名单' : '黑名单';
    const lockTxt = sc.lock ? ' · 不可取消' : '';
    row.innerHTML = `<div class="preset-surface"><div class="preset-text"><span class="preset-name">${escapeHtml(sc.name)}</span><span class="preset-meta">${modeTxt} · ${sc.duration} 分钟${lockTxt}</span></div></div>`;
    row.addEventListener('click', () => applyScene(sc));
    row.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') {
        e.preventDefault();
        applyScene(sc);
      }
    });
    list.appendChild(row);
  });
  if (list.firstChild !== plate) list.prepend(plate);
}

function detectMatchingScene() {
  if (!state.config) return '';
  const hit = SCENES.find((s) =>
    s.mode === state.config.mode &&
    s.duration === state.config.duration_minutes &&
    s.lock === state.config.hardcore_lock);
  return hit ? hit.id : '';
}

function updateSceneWheelGeometry() {
  const wheel = $('#presetWheel');
  const plate = $('#presetPlateShell');
  const rows = $$('.preset-item', $('#presetList'));
  const activeId = detectMatchingScene();
  state.activeSceneId = activeId;
  const compact = window.innerWidth <= 860 || window.innerHeight <= 610;
  const wide = window.innerWidth >= 1440;
  const viewH = wheel.clientHeight || 280;
  const basePad = compact ? 6 : (wide ? 16 : 12);
  const maxX = compact ? 14 : (wide ? 30 : 22);

  let found = false;
  let ax = 0, ay = 0, ah = compact ? 56 : 64;
  rows.forEach((row) => {
    const isAct = row.dataset.sid === activeId;
    row.classList.toggle('active', isAct);
    const center = row.offsetTop + row.offsetHeight / 2;
    const rawSlopeX = (viewH / 2 - center) * TAN8;
    const rowW = row.offsetWidth || 200;
    const wheelW = wheel.clientWidth || (rowW + 52);
    const safeMaxX = Math.max(compact ? 4 : 8, wheelW - rowW - (compact ? 24 : 32));
    const clampedX = Math.max(compact ? 0 : 2, Math.min(Math.min(maxX, safeMaxX), basePad + rawSlopeX));
    const finalX = Math.min(safeMaxX, clampedX + (isAct ? (compact ? 6 : 8) : 0));
    row.style.transform = `translate3d(${finalX.toFixed(1)}px, 0, 0)`;
    if (isAct) {
      found = true;
      ax = finalX;
      ay = row.offsetTop;
      ah = row.offsetHeight;
    }
  });
  plate.hidden = !found;
  if (found) {
    plate.style.height = `${ah}px`;
    plate.style.transform = `translate3d(${ax.toFixed(1)}px, ${ay.toFixed(1)}px, 0)`;
  }
}

async function applyScene(sc) {
  if (state.status?.active) return showToast('专注进行中不可切换场景');
  await runConfigAction('update_prefs', {
    mode: sc.mode,
    duration_minutes: sc.duration,
    hardcore_lock: sc.lock,
  }, `已切换到「${sc.name}」`);
}

// ==================== 判定线滑块 ====================
function durationToPct(mins) {
  const m = Math.max(15, Math.min(120, mins));
  for (let i = 0; i < TICKS.length - 1; i++) {
    if (m <= TICKS[i + 1]) {
      const t = (m - TICKS[i]) / (TICKS[i + 1] - TICKS[i]);
      return ((i + t) / (TICKS.length - 1)) * 100;
    }
  }
  return 100;
}

function pctToDuration(pct) {
  const p = Math.max(0, Math.min(1, pct));
  const seg = p * (TICKS.length - 1);
  const i = Math.min(TICKS.length - 2, Math.floor(seg));
  const raw = TICKS[i] + (seg - i) * (TICKS[i + 1] - TICKS[i]);
  for (const tk of TICKS) if (Math.abs(raw - tk) <= 2.2) return tk;
  return Math.max(15, Math.min(120, Math.round(raw / 5) * 5));
}

function initJudgmentTicks() {
  const box = $('#judgmentTicks');
  box.innerHTML = '';
  TICKS.forEach((m, idx) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'tick-btn';
    b.dataset.min = String(m);
    b.textContent = `${m} 分`;
    b.style.left = `${(idx / (TICKS.length - 1)) * 100}%`;
    b.addEventListener('click', () => setDuration(m));
    box.appendChild(b);
  });
}

async function setDuration(mins) {
  if (!state.config || state.status?.active) return;
  const clamped = Math.max(1, Math.min(720, Math.round(mins)));
  state.config.duration_minutes = clamped;
  renderFocusStage();
  updateSceneWheelGeometry();
  const res = await callHost('update_prefs', { duration_minutes: clamped });
  if (res?.ok && res.config) setConfig(res.config);
}

// ==================== 渲染逻辑 ====================
function renderClockOnly() {
  if (!state.config || !state.status) return;
  const active = Boolean(state.status.active);
  const secs = liveRemainingSeconds();
  const h = Math.floor(secs / 3600);
  const m = Math.floor((secs % 3600) / 60);
  const s = secs % 60;
  $('#clockHourBtn').textContent = String(h).padStart(2, '0');
  $('#clockMinBtn').textContent = String(m).padStart(2, '0');
  $('#clockSecTail').hidden = !active;
  $('#clockSecTail').textContent = `:${String(s).padStart(2, '0')}`;

  if (active) {
    const total = Math.max(1, state.status.total_seconds || 1);
    const pctLeft = Math.max(0, Math.min(100, (secs / total) * 100));
    const pctDone = 100 - pctLeft;
    $('#judgmentFill').style.width = `${pctDone.toFixed(2)}%`;
    $('#judgmentThumb').style.left = `${pctDone.toFixed(2)}%`;
    const elapsed = Math.max(0, total - secs);
    $('#focusElapsedLbl').textContent = `已专注 ${String(Math.floor(elapsed / 60)).padStart(2, '0')}:${String(elapsed % 60).padStart(2, '0')}`;
    $('#focusPctLbl').textContent = `剩余 ${Math.round(pctLeft)}%`;
    const eta = new Date(Date.now() + secs * 1000);
    $('#focusEndEtaLbl').textContent = `预计 ${String(eta.getHours()).padStart(2, '0')}:${String(eta.getMinutes()).padStart(2, '0')} 结束`;
  }
}

function renderFocusStage() {
  if (!state.config || !state.status) return;
  const active = Boolean(state.status.active);
  const mode = active ? state.status.mode : state.config.mode;
  const mins = state.config.duration_minutes || 30;
  const locked = active ? state.status.hardcore_lock : state.config.hardcore_lock;

  $('#appShell').setAttribute('data-focusing', active ? 'true' : 'false');
  $('#homeModeSwitch').setAttribute('data-mode', mode);
  $$('#homeModeSwitch .mode-btn').forEach((b) => {
    b.classList.toggle('active', b.dataset.mode === mode);
    b.disabled = active;
  });
  $('#lockChipBtn').classList.toggle('on', locked);

  const sc = SCENES.find((x) => x.id === detectMatchingScene());
  const modeLabel = mode === 'whitelist' ? '网页白名单' : '网页黑名单';
  if (active) {
    $('#timerSub').innerHTML = `<span class="live-pill ${locked ? 'locked' : ''}"><span class="live-dot"></span>${locked ? '不可取消锁定中' : '网页守护中'} · ${modeLabel}</span>`;
  } else {
    $('#timerSub').textContent = `${sc ? sc.name : '自由配置'} · ${modeLabel}`;
  }

  $('#clockHourBtn').disabled = active;
  $('#clockMinBtn').disabled = active;
  renderClockOnly();

  const websOn = (state.config.web_rules || []).filter((w) => mode === 'whitelist' ? w.whitelist_enabled : w.blacklist_enabled);
  $('#navRuleCount').textContent = String(websOn.length);

  const names = websOn.map((w) => w.label || w.normalized_pattern);
  const verb = mode === 'whitelist' ? '仅允许访问' : '将拦截网站';
  const preview = names.slice(0, 3).join('、') + (names.length > 3 ? ` 等 ${names.length} 个站点` : `（共 ${names.length} 个站点）`);
  $('#summaryText').textContent = `${verb} ${names.length ? preview : '0 个站点'}`;
  $('#summaryLinkBtn').hidden = active;

  $('#liveTelemetry').hidden = !active;
  if (active) {
    $('#activeStatsText').textContent = `已关闭 ${state.status.block_count || 0} 个分心标签页`;
    const logBox = $('#activeLogDrawer');
    logBox.hidden = !state.logOpen;
    if (state.logOpen) {
      const evs = state.status.recent_events || [];
      const logSig = evs.length ? `${state.status.block_count || 0}:${evs.length}:${evs[0].timestamp}:${evs[0].target}` : 'empty';
      if (logSig !== state.lastLogSig) {
        state.lastLogSig = logSig;
        logBox.innerHTML = evs.length
          ? evs.map((e) => `<div class="log-line"><time>${escapeHtml(e.timestamp)}</time><span>${escapeHtml(e.target)} · ${escapeHtml(e.reason)}</span></div>`).join('')
          : '<div class="log-line">暂无拦截记录，保持专注！</div>';
      }
    }
  } else {
    state.lastLogSig = '';
    $('#activeLogDrawer').hidden = true;
    const pct = durationToPct(mins);
    $('#judgmentRail').setAttribute('aria-valuenow', String(mins));
    $('#judgmentFill').style.width = `${pct.toFixed(2)}%`;
    $('#judgmentThumb').style.left = `${pct.toFixed(2)}%`;
    $$('#judgmentTicks .tick-btn').forEach((b) => b.classList.toggle('active', Number(b.dataset.min) === mins));
  }
  $('#judgmentFill').classList.toggle('locked', active && locked);
  $('#judgmentThumb').classList.toggle('locked', active && locked);

  const ctaBtn = $('#primaryCtaBtn');
  const ctaShell = $('#ctaShell');
  ctaBtn.classList.toggle('running', active);
  ctaShell.classList.toggle('flat', active);
  ctaBtn.disabled = active && locked;
  if (active) {
    $('#ctaIcon').innerHTML = '<rect x="3" y="3" width="10" height="10" rx="1"/>';
    $('#ctaLabel').textContent = locked ? '不可取消锁定中' : '提前结束专注';
    $('#ctaHint').textContent = locked ? '倒计时归零后自动解除' : '可点击结束或关闭窗口转入托盘';
  } else {
    $('#ctaIcon').innerHTML = '<path d="M4 2.5L13.5 8L4 13.5V2.5Z"/>';
    $('#ctaLabel').textContent = `开始 ${mins} 分钟专注`;
    $('#ctaHint').textContent = 'Space 快捷启停 · ↑↓ 切换场景';
  }
}

function renderRulesView() {
  if (!state.config) return;
  const mode = state.config.mode;
  const locked = Boolean(state.status?.active);
  $('#rulesModeSwitch').setAttribute('data-mode', mode);
  $$('#rulesModeSwitch .mode-btn').forEach((b) => {
    b.classList.toggle('active', b.dataset.mode === mode);
    b.disabled = locked;
  });
  $('#rulesTitle').textContent = mode === 'whitelist' ? '白名单网站' : '黑名单网站';
  $('#rulesSubtitle').textContent = mode === 'whitelist'
    ? '仅允许访问开启开关的网站（新标签页与输入网址过程自动放行），其余分心网页将自动关闭对应标签页；黑白名单独立存储。'
    : '开启开关的网站将在专注期间自动关闭对应标签页，不影响其他工作标签与桌面软件；黑白名单独立存储。';
  $('#webUrlInput').disabled = locked;
  $('#addWebBtn').disabled = locked;

  const webs = state.config.web_rules || [];
  const webList = $('#webList');
  webList.innerHTML = webs.length ? '' : '<div class="empty-hint">暂无网站规则，输入域名或点击上方快捷标签即可加入。</div>';
  webs.forEach((w) => {
    const on = mode === 'whitelist' ? w.whitelist_enabled : w.blacklist_enabled;
    const scTxt = w.scope === 'path' ? '路径' : (w.scope === 'exact' ? '精确页' : '整站');
    const row = document.createElement('div');
    row.className = 'rule-row';
    row.innerHTML = `
      <div class="rule-info"><span class="rule-name">${escapeHtml(w.label || w.normalized_pattern)}</span><span class="rule-target">${escapeHtml(w.normalized_pattern)} · ${scTxt}</span></div>
      <div class="rule-actions">
        <button type="button" class="row-del-btn" title="删除规则" ${locked ? 'disabled' : ''}>×</button>
        <button type="button" class="slant-toggle ${on ? 'on' : ''}" role="switch" aria-checked="${on}" ${locked ? 'disabled' : ''}></button>
      </div>`;
    $('.slant-toggle', row).addEventListener('click', () =>
      runConfigAction('save_web_rule', { raw_input: w.raw_input, normalized_pattern: w.normalized_pattern, label: w.label, scope: w.scope, enabled: !on }));
    $('.row-del-btn', row).addEventListener('click', () =>
      runConfigAction('remove_web_rule', { normalized_pattern: w.normalized_pattern, scope: w.scope }, `已移除 ${w.label || w.normalized_pattern}`));
    webList.appendChild(row);
  });

  const quick = $('#quickSitesRow');
  if (!quick.children.length) {
    QUICK_SITES.forEach((qs) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'quick-chip';
      b.textContent = `+ ${qs.label}`;
      b.addEventListener('click', () => {
        if (state.status?.active) return showToast('专注进行中不可修改规则');
        runConfigAction('save_web_rule', { raw_input: qs.url, label: qs.label, scope: 'domain', enabled: true }, `已加入 ${qs.label}`);
      });
      quick.appendChild(b);
    });
  }
  $$('.quick-chip', quick).forEach((b) => { b.disabled = locked; });
}

function renderSettingsView() {
  if (!state.config) return;
  const st = state.config.stats || {};
  $('#statTotalMins').textContent = String(st.total_focus_minutes || 0);
  $('#statTotalSessions').textContent = String(st.total_sessions || 0);
  $('#statTotalBlocks').textContent = String(st.total_blocks || 0);
  $('#dataDirLabel').textContent = state.dataDir || '-';

  const hist = $('#historyList');
  const rows = st.history || [];
  hist.innerHTML = rows.length
    ? rows.map((h) => `<div class="history-row"><span class="history-time">${escapeHtml(h.finished_at)}</span><span>${h.mode === 'whitelist' ? '白名单' : '黑名单'}</span><span>${h.duration_minutes} 分钟</span><span>拦截 ${h.blocks} 次</span></div>`).join('')
    : '<div class="empty-hint">完成一次专注后会记录在这里</div>';
}

function renderAll() {
  renderFocusStage();
  renderRulesView();
  renderSettingsView();
  updateSceneWheelGeometry();
}

// ==================== 交互绑定 ====================
function enterClockEdit(focusMin) {
  if (state.status?.active || state.editingClock) return;
  state.editingClock = true;
  const mins = state.config?.duration_minutes || 30;
  $('#clockHourInput').value = String(Math.floor(mins / 60)).padStart(2, '0');
  $('#clockMinInput').value = String(mins % 60).padStart(2, '0');
  $('#clockWrap').classList.add('editing');
  $('#heroClock').hidden = true;
  $('#clockEditor').hidden = false;
  const target = focusMin ? $('#clockMinInput') : $('#clockHourInput');
  target.focus();
  target.select();
}

function commitClockEdit(save) {
  if (!state.editingClock) return;
  state.editingClock = false;
  $('#clockWrap').classList.remove('editing');
  $('#heroClock').hidden = false;
  $('#clockEditor').hidden = true;
  if (save) {
    const h = Math.max(0, Math.min(12, parseInt($('#clockHourInput').value || '0', 10) || 0));
    const m = Math.max(0, Math.min(59, parseInt($('#clockMinInput').value || '0', 10) || 0));
    setDuration(Math.max(1, Math.min(720, h * 60 + m)));
  }
}

async function handlePrimaryCta() {
  if (!state.config || !state.status) return;
  if (state.status.active) {
    if (state.status.hardcore_lock) return showToast('已启用不可取消锁定，倒计时结束后自动结束');
    const r = await callHost('stop_focus');
    if (r?.ok) { syncStatus(r.status); renderAll(); showToast('已结束本次专注'); }
    else if (r?.error) showToast(r.error);
  } else {
    const r = await callHost('start_focus', {
      duration_minutes: state.config.duration_minutes,
      mode: state.config.mode,
      hardcore_lock: state.config.hardcore_lock,
    });
    if (r?.ok) {
      if (r.config) setConfig(r.config);
      if (r.status) syncStatus(r.status);
      renderAll();
    } else if (r?.error) showToast(r.error);
  }
}

async function setMode(mode) {
  if (state.status?.active) return;
  await runConfigAction('update_prefs', { mode });
}

function bindNavigationAndThemeEvents() {
  $$('.nav-tab').forEach((b) => b.addEventListener('click', () => switchView(b.dataset.view)));
  $('#summaryLinkBtn').addEventListener('click', () => switchView('rules'));

  $('#themeToggleBtn').addEventListener('click', () => {
    const cur = state.config?.theme?.mode || 'system';
    const next = cur === 'system' ? 'light' : (cur === 'light' ? 'dark' : 'system');
    applyTheme(next, state.config?.theme?.seed_color || '#2563eb', true);
    showToast(`外观：${next === 'system' ? '跟随系统' : (next === 'dark' ? '暗夜' : '浅色')}`);
  });
  $$('#themeModeGroup .theme-seg').forEach((b) => b.addEventListener('click', () => {
    applyTheme(b.dataset.theme, state.config?.theme?.seed_color || '#2563eb', true);
  }));
  $$('#seedSwatches .swatch').forEach((b) => b.addEventListener('click', () => {
    applyTheme(state.config?.theme?.mode || 'system', b.dataset.seed, true);
  }));
  $('#openDataDirBtn').addEventListener('click', () => callHost('open_data_dir'));

  window.addEventListener('resize', () => {
    syncNavIndicator();
    updateSceneWheelGeometry();
  });
}

function bindFocusControlsEvents() {
  $$('#homeModeSwitch .mode-btn, #rulesModeSwitch .mode-btn').forEach((b) =>
    b.addEventListener('click', () => setMode(b.dataset.mode)));

  $('#lockChipBtn').addEventListener('click', () => {
    if (!state.config || state.status?.active) return;
    runConfigAction('update_prefs', { hardcore_lock: !state.config.hardcore_lock });
  });

  $('#clockHourBtn').addEventListener('click', () => enterClockEdit(false));
  $('#clockMinBtn').addEventListener('click', () => enterClockEdit(true));
  [$('#clockHourInput'), $('#clockMinInput')].forEach((inp) => {
    inp.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') { e.preventDefault(); commitClockEdit(true); }
      else if (e.key === 'Escape') { e.preventDefault(); commitClockEdit(false); }
    });
    inp.addEventListener('blur', () => {
      setTimeout(() => {
        if (document.activeElement !== $('#clockHourInput') && document.activeElement !== $('#clockMinInput')) {
          commitClockEdit(true);
        }
      }, 20);
    });
  });

  $('#primaryCtaBtn').addEventListener('click', handlePrimaryCta);
  $('#toggleLogBtn').addEventListener('click', () => {
    state.logOpen = !state.logOpen;
    state.lastLogSig = '';
    renderFocusStage();
  });
}

function bindJudgmentRailEvents() {
  const rail = $('#judgmentRail');
  let dragging = false;
  const applyPointer = (clientX) => {
    const rect = $('.judgment-track', rail).getBoundingClientRect();
    const pct = Math.max(0, Math.min(1, (clientX - rect.left) / Math.max(1, rect.width)));
    const mins = pctToDuration(pct);
    state.config.duration_minutes = mins;
    $('#dragBubble').textContent = `${mins} 分钟`;
    $('#dragBubble').style.left = `${(pct * 100).toFixed(2)}%`;
    renderFocusStage();
  };
  rail.addEventListener('pointerdown', (e) => {
    if (!state.config || state.status?.active) return;
    dragging = true;
    rail.classList.add('dragging');
    rail.setPointerCapture(e.pointerId);
    applyPointer(e.clientX);
  });
  rail.addEventListener('pointermove', (e) => { if (dragging) applyPointer(e.clientX); });
  const endDrag = () => {
    if (!dragging) return;
    dragging = false;
    rail.classList.remove('dragging');
    if (state.config) setDuration(state.config.duration_minutes);
  };
  rail.addEventListener('pointerup', endDrag);
  rail.addEventListener('pointercancel', endDrag);
  rail.addEventListener('keydown', (e) => {
    if (state.status?.active) return;
    if (e.key === 'ArrowRight' || e.key === 'ArrowUp') {
      e.preventDefault();
      setDuration(Math.min(120, (state.config?.duration_minutes || 30) + 5));
    } else if (e.key === 'ArrowLeft' || e.key === 'ArrowDown') {
      e.preventDefault();
      setDuration(Math.max(15, (state.config?.duration_minutes || 30) - 5));
    }
  });
}

function bindRulesFormEvents() {
  const updateUrlPreview = async () => {
    const raw = $('#webUrlInput').value.trim();
    const box = $('#urlAssist');
    if (!raw) { box.hidden = true; return; }
    const r = await callHost('parse_url', { raw_input: raw, scope: state.selectedScope });
    box.hidden = false;
    box.classList.toggle('invalid', !r?.ok);
    $('#urlPreviewLine').textContent = r?.ok ? `将匹配：${r.normalized_pattern}` : (r?.error || '请输入有效网址');
  };
  $('#webUrlInput').addEventListener('input', updateUrlPreview);
  $$('#scopeRow .scope-chip').forEach((b) => b.addEventListener('click', () => {
    state.selectedScope = b.dataset.scope;
    $$('#scopeRow .scope-chip').forEach((x) => x.classList.toggle('active', x === b));
    updateUrlPreview();
  }));
  const submitWeb = async () => {
    const raw = $('#webUrlInput').value.trim();
    if (!raw) return;
    const ok = await runConfigAction('save_web_rule', { raw_input: raw, scope: state.selectedScope, enabled: true }, '已添加网站规则');
    if (ok) {
      $('#webUrlInput').value = '';
      $('#urlAssist').hidden = true;
    }
  };
  $('#addWebBtn').addEventListener('click', submitWeb);
  $('#webUrlInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); submitWeb(); } });
}

function bindGlobalShortcuts() {
  window.addEventListener('keydown', (e) => {
    if (e.defaultPrevented) return;
    const tag = document.activeElement?.tagName;
    if (tag === 'INPUT' || tag === 'TEXTAREA') return;
    if (e.code === 'Space' && state.view === 'focus') {
      e.preventDefault();
      handlePrimaryCta();
    } else if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && state.view === 'focus' && !state.status?.active) {
      e.preventDefault();
      const idx = Math.max(0, SCENES.findIndex((s) => s.id === state.activeSceneId));
      const next = (idx + (e.key === 'ArrowDown' ? 1 : -1) + SCENES.length) % SCENES.length;
      applyScene(SCENES[next]);
    }
  });
}

function bindEvents() {
  bindNavigationAndThemeEvents();
  bindFocusControlsEvents();
  bindJudgmentRailEvents();
  bindRulesFormEvents();
  bindGlobalShortcuts();
}

async function bootstrap() {
  buildSceneList();
  initJudgmentTicks();
  bindEvents();

  const res = await callHost('init');
  if (res?.ok) {
    setConfig(res.config);
    state.dataDir = res.data_dir || '';
    syncStatus(res.status);
    applyTheme(state.config.theme?.mode || 'system', state.config.theme?.seed_color || '#2563eb', false);
    renderAll();
  }

  requestAnimationFrame(() => {
    syncNavIndicator();
    updateSceneWheelGeometry();
    requestAnimationFrame(() => {
      $('#appShell').classList.remove('no-anim');
      callHost('ui_ready');
    });
  });

  setInterval(() => {
    if (state.status?.active) renderClockOnly();
  }, 500);
}

bootstrap();
})();
