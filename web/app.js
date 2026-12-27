// ============================================================================
// 三国杀 · 规则引擎 —— 浏览器前端（ES Module）
//
// 与 WASM 桥的约定：
//   * 所有接口输入 / 输出都是 JSON 字符串，桥内部维护唯一的 Engine。
//   * 引擎从不阻塞：每次需要决策时挂起协程，页面读取 pendingRequest，
//     收集人类操作或让内置 AI（只读快照与请求）给出响应，再提交回去。
//   * 事件流由引擎排队，页面用 requestAnimationFrame 分批消费，动画只改
//     transform / opacity，配合 CSS 合成层保持 60fps。
// ============================================================================

import { generalArtUrl, cardArtUrl } from './asset_map.js';

const $ = (id) => document.getElementById(id);

const CATEGORY_KEYS = ['Basic', 'Trick', 'DelayedTrick', 'Weapon', 'Armor', 'OffensiveHorse', 'DefensiveHorse'];
const KINGDOM_CLASS = ['kg-wei', 'kg-shu', 'kg-wu', 'kg-qun'];
const ROLE_CLASS = { 0: 'lord', 1: 'loyalist', 2: 'rebel', 3: 'renegade' };

const FEED_CLASS = {
  game_start: 'ev-system',
  game_over: 'ev-system',
  turn_start: 'ev-turn',
  turn_end: 'ev-turn',
  phase_change: 'ev-phase',
  draw: 'ev-phase',
  gain: 'ev-use',
  discard: 'ev-phase',
  use_card: 'ev-use',
  respond_card: 'ev-respond',
  wuxie: 'ev-wuxie',
  nullify: 'ev-wuxie',
  damage: 'ev-damage',
  heal: 'ev-heal',
  lose_hp: 'ev-damage',
  dying: 'ev-dying',
  saved: 'ev-heal',
  death: 'ev-death',
  judge: 'ev-judge',
  guicai: 'ev-judge',
  equip: 'ev-skill',
  skill: 'ev-skill',
  shuffle: 'ev-phase',
  error: 'ev-error',
  info: 'ev-system',
};

const STORAGE_KEY = 'sgs_stage1_settings_v1';
const FEED_LIMIT = 36;
const BASE_STEP_DELAY = 320; // 回放 1x 时每步的基础间隔（毫秒）

const state = {
  bridge: null,
  meta: null,
  metaIndex: {
    skillById: new Map(),
    skillByName: new Map(),
    cardByName: new Map(),
  },
  booted: false,
  snapshot: null,
  pending: null,
  selectedCards: [],
  selectedTargets: [],
  arrangeTop: [],
  armedSkill: null,
  skillEntries: [],
  eventQueue: [],
  lastEventAt: 0,
  aiTimer: 0,
  replayTimer: 0,
  humanDeadline: 0,
  humanTimerTotal: 0,
  timerRaf: 0,
  finishedShown: false,
  feedOpen: true,
  feedCount: 0,
  flyActive: [],
  settings: {
    players: 5,
    seed: 20261227,
    hero: '',
    timerLimited: false,
    timerSeconds: 30,
    aiDelay: 400,
    liveSpeed: 1,
  },
  replay: {
    active: false,
    paused: false,
    speed: 1,
    cursor: 0,
    total: 0,
    text: '',
  },
};

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

function esc(value) {
  return String(value == null ? '' : value)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&#39;');
}

function parseNullable(text) {
  if (!text || text === 'null') return null;
  try {
    return JSON.parse(text);
  } catch (err) {
    return null;
  }
}

function parseBridge(text) {
  if (!text || text === 'null') return null;
  try {
    return JSON.parse(text);
  } catch (err) {
    return { ok: false, error: '桥接返回了无法解析的数据' };
  }
}

function buildMetaIndex() {
  const idx = {
    skillById: new Map(),
    skillByName: new Map(),
    cardByName: new Map(),
  };
  const meta = state.meta || {};
  for (const g of meta.generals || []) {
    for (const s of g.skills || []) {
      if (s.id && !idx.skillById.has(s.id)) idx.skillById.set(s.id, s);
      if (s.name && !idx.skillByName.has(s.name)) idx.skillByName.set(s.name, s);
    }
  }
  for (const c of meta.cards || []) {
    if (c.typeName && !idx.cardByName.has(c.typeName)) idx.cardByName.set(c.typeName, c);
  }
  state.metaIndex = idx;
}

function skillMeta(skillId, fallbackName) {
  const idx = state.metaIndex;
  let meta = skillId ? idx.skillById.get(skillId) : null;
  if (!meta && fallbackName) meta = idx.skillByName.get(fallbackName) || null;
  if (!meta && skillId === 'zhangba') {
    const card = idx.cardByName.get('丈八蛇矛');
    if (card) return { name: '丈八蛇矛', desc: card.desc || '你可以将两张手牌当【杀】使用或打出。' };
  }
  if (!meta && fallbackName) {
    const card = idx.cardByName.get(fallbackName);
    if (card) return { name: fallbackName, desc: card.desc || '' };
  }
  return {
    name: (meta && meta.name) || fallbackName || skillId || '技能',
    desc: (meta && meta.description) || '',
  };
}

function skillShortName(option) {
  if (!option) return '技能';
  if (option.skillName) return option.skillName;
  const label = String(option.label || '');
  const m = label.match(/【([^】]+)】/);
  if (m) return m[1];
  if (option.skillId) {
    const meta = skillMeta(option.skillId, '');
    if (meta.name) return meta.name;
  }
  return option.skillId || '技能';
}

function skillNameFromEvent(ev) {
  const text = String(ev.text || '');
  const m = text.match(/【([^】]{1,10})】/);
  if (m) return m[1];
  const snap = state.snapshot;
  const p = snap && snap.players && snap.players[ev.player];
  if (p && Array.isArray(p.skillNames)) {
    for (const name of p.skillNames) {
      if (name && text.includes(name)) return name;
    }
  }
  return '技能';
}

function showToast(message, kind) {
  const layer = $('toastLayer');
  if (!layer) return;
  const toast = document.createElement('div');
  toast.className = 'toast' + (kind ? ' ' + kind : '');
  toast.textContent = String(message || '');
  layer.appendChild(toast);
  while (layer.children.length > 3) layer.removeChild(layer.firstChild);
  const remove = () => {
    if (!toast.isConnected) return;
    toast.classList.add('out');
    toast.addEventListener('animationend', () => toast.remove(), { once: true });
    setTimeout(() => toast.remove(), 500);
  };
  setTimeout(remove, kind === 'error' ? 2600 : 1900);
}

function openModal(id) {
  const el = $(id);
  if (el) el.classList.remove('hidden');
}

function closeModal(id) {
  const el = $(id);
  if (el) el.classList.add('hidden');
}

function anyModalOpen() {
  return Array.from(document.querySelectorAll('.modal')).some((m) => !m.classList.contains('hidden'));
}

// ---------------------------------------------------------------------------
// 设置持久化与表单
// ---------------------------------------------------------------------------

function loadSettings() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (!raw) return;
    const saved = JSON.parse(raw);
    if (!saved || typeof saved !== 'object') return;
    for (const key of Object.keys(state.settings)) {
      if (key in saved) state.settings[key] = saved[key];
    }
  } catch (err) {
    /* localStorage 不可用时静默使用默认值 */
  }
  state.settings.players = Math.max(2, Math.min(8, Number(state.settings.players) || 5));
  state.settings.seed = Number(state.settings.seed) >>> 0;
  state.settings.hero = typeof state.settings.hero === 'string' ? state.settings.hero : '';
  state.settings.timerSeconds = Math.max(5, Math.min(300, Number(state.settings.timerSeconds) || 30));
  state.settings.timerLimited = Boolean(state.settings.timerLimited);
  state.settings.aiDelay = Math.max(0, Math.min(1500, Number(state.settings.aiDelay) || 0));
  state.settings.liveSpeed = [1, 2, 4].includes(Number(state.settings.liveSpeed)) ? Number(state.settings.liveSpeed) : 1;
}

function saveSettings() {
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify(state.settings));
  } catch (err) {
    /* 忽略写入失败 */
  }
}

function fillSettingsOptions() {
  const playersSel = $('setPlayers');
  playersSel.innerHTML = '';
  const counts = (state.meta && state.meta.playerCounts) || [2, 3, 4, 5, 6, 7, 8];
  for (const n of counts) {
    const opt = document.createElement('option');
    opt.value = String(n);
    opt.textContent = `${n} 人`;
    playersSel.appendChild(opt);
  }

  const heroSel = $('setHero');
  heroSel.innerHTML = '';
  const randomOpt = document.createElement('option');
  randomOpt.value = '';
  randomOpt.textContent = '随机武将';
  heroSel.appendChild(randomOpt);
  const generals = (state.meta && state.meta.generals) || [];
  const kingdomOrder = ['魏', '蜀', '吴', '群'];
  for (const kingdom of kingdomOrder) {
    const group = document.createElement('optgroup');
    group.label = `${kingdom}势力`;
    for (const g of generals) {
      if (g.kingdomName !== kingdom) continue;
      const opt = document.createElement('option');
      opt.value = g.id;
      opt.textContent = `${g.name} · ${g.maxHp} 体力 · ${g.title}`;
      group.appendChild(opt);
    }
    if (group.children.length) heroSel.appendChild(group);
  }
}

function syncFormFromSettings() {
  const s = state.settings;
  $('setPlayers').value = String(s.players);
  $('setSeed').value = String(s.seed);
  $('setHero').value = s.hero || '';
  $('setTimerLimited').checked = Boolean(s.timerLimited);
  $('setTimerSeconds').value = String(s.timerSeconds);
  $('setAiDelay').value = String(s.aiDelay);
  $('aiDelayVal').textContent = `${s.aiDelay} ms`;
  $('setLiveSpeed').value = String(s.liveSpeed);
  updateHeroInfo();
}

function readFormToSettings() {
  const s = state.settings;
  s.players = Math.max(2, Math.min(8, Number($('setPlayers').value) || 5));
  const seedRaw = Math.floor(Number($('setSeed').value));
  s.seed = Number.isFinite(seedRaw) && seedRaw >= 0 ? seedRaw >>> 0 : 20261227;
  s.hero = $('setHero').value || '';
  s.timerLimited = Boolean($('setTimerLimited').checked);
  s.timerSeconds = Math.max(5, Math.min(300, Math.floor(Number($('setTimerSeconds').value)) || 30));
  s.aiDelay = Math.max(0, Math.min(1500, Math.floor(Number($('setAiDelay').value)) || 0));
  s.liveSpeed = [1, 2, 4].includes(Number($('setLiveSpeed').value)) ? Number($('setLiveSpeed').value) : 1;
}

function updateHeroInfo() {
  const info = $('heroInfo');
  if (!info) return;
  const heroId = $('setHero') ? $('setHero').value : '';
  const generals = (state.meta && state.meta.generals) || [];
  if (!heroId) {
    info.innerHTML = '<strong>随机武将</strong>：由随机种子决定你的武将；你固定坐在 0 号位（主公），其余位置由 AI 接管。';
    return;
  }
  const g = generals.find((x) => x.id === heroId);
  if (!g) {
    info.textContent = '';
    return;
  }
  const skills = g.skills
    .map((sk) => `<div><strong>${esc(sk.name)}</strong>：${esc(sk.description)}</div>`)
    .join('');
  info.innerHTML =
    `<div><strong>${esc(g.name)}</strong> · ${esc(g.kingdomName)} · ${esc(g.genderName)} · ${g.maxHp} 体力 · ${esc(g.title)}</div>${skills}`;
}

// ---------------------------------------------------------------------------
// 启动与模块加载
// ---------------------------------------------------------------------------

async function boot() {
  loadSettings();
  bindUi();
  ensureFeed();
  requestAnimationFrame(mainFrame);
  await initModuleAndGame();
}

async function initModuleAndGame() {
  closeModal('bootModal');
  $('statusMode').textContent = '加载模块';
  try {
    const mod = await import('./sgs_wasm.js');
    const createSgsModule = mod.default || mod.createSgsModule;
    if (typeof createSgsModule !== 'function') {
      throw new Error('web/sgs_wasm.js 未导出 createSgsModule（请用 Emscripten 构建 sgs_wasm 目标）');
    }
    const instance = await createSgsModule();
    if (!instance || typeof instance.SgsBridge !== 'function') {
      throw new Error('WASM 模块缺少 SgsBridge 绑定');
    }
    state.bridge = new instance.SgsBridge();
    state.meta = parseBridge(state.bridge.metaJson());
    buildMetaIndex();
    fillSettingsOptions();
    syncFormFromSettings();
    state.booted = true;
    startNewGame();
  } catch (err) {
    state.booted = false;
    showBootModal(err);
  }
}

function showBootModal(err) {
  const detail = err && err.message ? err.message : String(err || '未知错误');
  $('statusMode').textContent = '模块未就绪';
  $('bootText').textContent =
    `加载 web/sgs_wasm.js 失败：${detail}。请先安装 Emscripten（emsdk），并在项目根目录执行下面的命令生成 WASM 目标，然后通过 HTTP 服务器打开本页面。`;
  $('bootCode').textContent =
    'emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=Release\n' +
    'cmake --build build-wasm --config Release --target sgs_wasm -j 4\n' +
    'cd web && python -m http.server 8080\n' +
    '# 浏览器打开 http://localhost:8080/';
  openModal('bootModal');
}

function bindUi() {
  $('btnSettings').addEventListener('click', openSettings);
  $('btnCloseSettings').addEventListener('click', () => closeModal('settingsModal'));
  $('btnStartGame').addEventListener('click', () => {
    readFormToSettings();
    saveSettings();
    closeModal('settingsModal');
    startNewGame();
  });
  $('btnDice').addEventListener('click', () => {
    const seed = Math.floor(Math.random() * 0xffffffff) >>> 0;
    $('setSeed').value = String(seed);
  });
  $('setHero').addEventListener('change', updateHeroInfo);
  $('setAiDelay').addEventListener('input', () => {
    $('aiDelayVal').textContent = `${$('setAiDelay').value} ms`;
  });

  $('btnReplayPanel').addEventListener('click', () => openModal('replayModal'));
  $('btnCloseReplay').addEventListener('click', () => closeModal('replayModal'));
  $('btnExportReplay').addEventListener('click', exportReplay);
  $('btnStartReplay').addEventListener('click', () => beginReplay($('replayText').value));
  $('fileReplay').addEventListener('change', async (ev) => {
    const file = ev.target.files && ev.target.files[0];
    if (!file) return;
    try {
      $('replayText').value = await file.text();
      showToast(`已载入录像文件：${file.name}`, 'ok');
    } catch (err) {
      showToast('读取录像文件失败', 'error');
    }
    ev.target.value = '';
  });

  $('btnReplayPause').addEventListener('click', toggleReplayPause);
  $('btnReplayStep').addEventListener('click', stepReplayOnce);
  $('btnReplayExit').addEventListener('click', stopReplay);
  $('replaySpeedSel').addEventListener('change', () => {
    state.replay.speed = Number($('replaySpeedSel').value) || 1;
    updateReplayControls();
  });

  $('btnGoNew').addEventListener('click', () => {
    closeModal('gameOverModal');
    openSettings();
  });
  $('btnGoExport').addEventListener('click', exportReplay);
  $('btnGoClose').addEventListener('click', () => closeModal('gameOverModal'));

  $('btnToggleFeed').addEventListener('click', toggleFeed);
  $('btnCloseFeed').addEventListener('click', () => setFeedOpen(false));
  $('feedScrim').addEventListener('click', () => setFeedOpen(false));
  initFeedLayout();

  $('btnCancel').addEventListener('click', onCancel);
  $('btnConfirm').addEventListener('click', onConfirm);
  $('btnEndPlay').addEventListener('click', onEndPlay);

  $('skillList').addEventListener('click', (ev) => {
    const btn = ev.target.closest ? ev.target.closest('.skill-slot') : null;
    if (!btn) return;
    onSkillSlotClick(btn.dataset.skillId || '');
  });
  // 右下角本人角色框：点击可把本人选为目标（桃 / 青囊 / 结姻等自选目标技能）；
  // 立绘加载失败时降级为精简暗金卡片样式（no-art）。
  const selfHeroEl = $('selfHero');
  if (selfHeroEl) {
    selfHeroEl.addEventListener('click', (ev) => {
      if (ev.target && ev.target.closest && ev.target.closest('.skill-slot')) return;
      const snap = state.snapshot;
      if (snap && snap.humanSeat >= 0) onSeatClick(snap.humanSeat);
    });
  }
  const selfArtEl = $('selfArt');
  if (selfArtEl) {
    selfArtEl.addEventListener('error', () => {
      selfArtEl.dataset.failed = '1';
      if (selfHeroEl) selfHeroEl.classList.add('no-art');
    });
    selfArtEl.addEventListener('load', () => {
      delete selfArtEl.dataset.failed;
      if (selfHeroEl) selfHeroEl.classList.remove('no-art');
    });
  }
  bindSkillTooltip();

  $('btnBootRetry').addEventListener('click', () => {
    initModuleAndGame();
  });

  document.addEventListener('keydown', (ev) => {
    if (ev.key !== 'Escape') return;
    for (const id of ['settingsModal', 'replayModal', 'gameOverModal']) {
      if (!$(id).classList.contains('hidden')) {
        closeModal(id);
        return;
      }
    }
    if (state.feedOpen && !window.matchMedia('(min-width: 1024px)').matches) {
      setFeedOpen(false);
    }
  });

  document.querySelectorAll('.modal').forEach((modal) => {
    modal.addEventListener('click', (ev) => {
      if (ev.target === modal && modal.id !== 'bootModal' && modal.id !== 'gameOverModal') {
        closeModal(modal.id);
      }
    });
  });
}

function openSettings() {
  if (state.meta) {
    fillSettingsOptions();
    syncFormFromSettings();
  }
  openModal('settingsModal');
}

// ---------------------------------------------------------------------------
// 对局生命周期
// ---------------------------------------------------------------------------

function startNewGame() {
  if (!state.bridge) return;
  stopAllTimers();
  state.replay.active = false;
  state.replay.paused = false;
  state.replay.cursor = 0;
  state.replay.total = 0;
  $('replayBar').classList.add('hidden');
  closeModal('gameOverModal');

  const s = state.settings;
  const config = {
    seed: Number(s.seed) >>> 0,
    players: Number(s.players) || 5,
    humanSeats: 1,
    humanHero: s.hero || '',
    timerMode: s.timerLimited ? 'limited' : 'unlimited',
    turnTimeMs: Math.max(5, Number(s.timerSeconds) || 30) * 1000,
  };
  const res = parseBridge(state.bridge.initGame(JSON.stringify(config)));
  if (!res || !res.ok) {
    showToast((res && res.error) || '开局失败', 'error');
    return;
  }
  state.finishedShown = false;
  state.eventQueue = [];
  state.lastEventAt = 0;
  state.snapshot = null;
  state.pending = null;
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  state.armedSkill = null;
  clearFlyLayer();
  clearFeed();
  resetReplayMeta();
  ingestEvents();
  refresh();
}

function resetReplayMeta() {
  state.replay.cursor = 0;
  state.replay.total = 0;
}

function stopAllTimers() {
  clearTimeout(state.aiTimer);
  state.aiTimer = 0;
  clearTimeout(state.replayTimer);
  state.replayTimer = 0;
  state.humanDeadline = 0;
  if (state.timerRaf) {
    cancelAnimationFrame(state.timerRaf);
    state.timerRaf = 0;
  }
  $('timerTrack').classList.add('hidden');
}

function ingestEvents() {
  if (!state.bridge) return;
  const events = parseBridge(state.bridge.drainEventsJson());
  if (!Array.isArray(events)) return;
  for (const ev of events) state.eventQueue.push(ev);
}

// 提交一个响应，然后读取新事件、新快照与新的待处理请求。
function advance(response) {
  if (!state.bridge) return;
  if (state.replay.active) return;
  if (!state.pending) return;
  clearTimeout(state.aiTimer);
  state.aiTimer = 0;
  state.humanDeadline = 0;
  $('timerTrack').classList.add('hidden');
  if (response) {
    const res = parseBridge(state.bridge.submitResponseJson(JSON.stringify(response)));
    if (res && res.ok === false) {
      showToast(res.error || '操作未被接受', 'error');
    }
  }
  ingestEvents();
  refresh();
}

function refresh(snapshotOverride) {
  if (!state.bridge) return;
  const snap = snapshotOverride !== undefined ? snapshotOverride : parseNullable(state.bridge.snapshotJson());
  const pend = state.replay.active ? null : parseNullable(state.bridge.pendingJson());
  const previous = state.pending;
  const isNewRequest = !pend || !previous || pend.requestId !== previous.requestId || pend.player !== previous.player;

  state.snapshot = snap || null;
  state.pending = pend || null;

  if (isNewRequest) {
    state.selectedCards = [];
    state.selectedTargets = [];
    state.arrangeTop = [];
    state.armedSkill = null;
  }
  renderAll();
  if (state.replay.active) {
    scheduleReplayStep();
    return;
  }
  scheduleNext();
}

function scheduleNext() {
  clearTimeout(state.aiTimer);
  state.aiTimer = 0;
  if (state.replay.active) return;
  const snap = state.snapshot;
  if (!snap) return;
  if (snap.finished) {
    $('timerTrack').classList.add('hidden');
    onGameOver();
    return;
  }
  const pend = state.pending;
  if (!pend) return;
  const humanSeat = snap.humanSeat;
  const isHumanTurn = humanSeat >= 0 && pend.player === humanSeat;
  if (isHumanTurn) {
    startHumanTimer();
    return;
  }
  // 非人类座位：由内置 AI 仅凭快照与当前请求决策。
  $('timerTrack').classList.add('hidden');
  const backlog = state.eventQueue.length;
  const base = Math.max(10, Number(state.settings.aiDelay) || 0);
  let delay = base;
  if (backlog > 180) delay += 160;
  else if (backlog > 80) delay += 90;
  else if (backlog > 24) delay += 30;
  state.aiTimer = setTimeout(() => {
    state.aiTimer = 0;
    if (state.replay.active) return;
    const cur = state.pending;
    const curSnap = state.snapshot;
    if (!cur || !curSnap || curSnap.finished) return;
    if (curSnap.humanSeat >= 0 && cur.player === curSnap.humanSeat) return;
    const resp = parseBridge(state.bridge.aiResponseJson());
    if (resp && resp.type) {
      advance(resp);
    } else {
      advance(null);
    }
  }, delay);
}

function onGameOver() {
  const snap = state.snapshot;
  if (!snap || state.replay.active) return;
  if (state.finishedShown) return;
  state.finishedShown = true;
  $('goTitle').textContent = '对局结束';
  const winner = snap.winnerText || '对局结束';
  $('goText').textContent = `${winner}（共 ${snap.turnNumber} 回合，运行种子 ${snap.seed}）`;
  openModal('gameOverModal');
}

// ---------------------------------------------------------------------------
// 人类回合倒计时（宿主侧计时；引擎从不阻塞）
// ---------------------------------------------------------------------------

function startHumanTimer() {
  const pend = state.pending;
  const snap = state.snapshot;
  const track = $('timerTrack');
  const limited =
    state.settings.timerLimited &&
    Number(state.settings.timerSeconds) > 0 &&
    pend &&
    snap &&
    snap.humanSeat >= 0 &&
    pend.player === snap.humanSeat &&
    !snap.finished &&
    !state.replay.active;
  if (!limited) {
    track.classList.add('hidden');
    state.humanDeadline = 0;
    return;
  }
  $('timerFill').style.transform = 'scaleX(1)';
  track.classList.remove('hidden');
  track.classList.remove('urgent');
  state.humanTimerTotal = Math.max(1000, Number(state.settings.timerSeconds) * 1000);
  state.humanDeadline = performance.now() + state.humanTimerTotal;
  if (!state.timerRaf) state.timerRaf = requestAnimationFrame(timerFrame);
}

function timerFrame(ts) {
  state.timerRaf = 0;
  const deadline = state.humanDeadline;
  if (!deadline) return;
  const remain = deadline - ts;
  const ratio = Math.max(0, Math.min(1, remain / (state.humanTimerTotal || 1)));
  $('timerFill').style.transform = `scaleX(${ratio.toFixed(4)})`;
  $('timerTrack').classList.toggle('urgent', ratio < 0.25);
  if (remain <= 0) {
    state.humanDeadline = 0;
    $('timerTrack').classList.add('hidden');
    const pend = state.pending;
    const snap = state.snapshot;
    if (
      pend &&
      snap &&
      !state.replay.active &&
      !snap.finished &&
      snap.humanSeat >= 0 &&
      pend.player === snap.humanSeat
    ) {
      showToast('回合限时已到，按默认操作继续', 'error');
      const resp = parseBridge(state.bridge.defaultResponseJson());
      if (resp && resp.type) advance(resp);
    }
    return;
  }
  state.timerRaf = requestAnimationFrame(timerFrame);
}

// ---------------------------------------------------------------------------
// 事件队列：requestAnimationFrame 批量消费 + 视觉反馈
// ---------------------------------------------------------------------------

function ensureFeed() {
  const feed = $('eventFeed');
  if (feed && !feed.dataset.ready) feed.dataset.ready = '1';
}

function updateFeedCount() {
  const el = $('feedCount');
  if (el) el.textContent = String(state.feedCount);
}

function clearFeed() {
  const feed = $('eventFeed');
  if (feed) feed.innerHTML = '';
  state.feedCount = 0;
  updateFeedCount();
}

function toggleFeed() {
  setFeedOpen(!state.feedOpen);
}

function setFeedOpen(open) {
  state.feedOpen = Boolean(open);
  applyFeedLayout();
}

function initFeedLayout() {
  const mq = window.matchMedia('(min-width: 1024px)');
  state.feedOpen = mq.matches;
  applyFeedLayout();
  const onChange = () => {
    state.feedOpen = mq.matches;
    applyFeedLayout();
  };
  if (mq.addEventListener) mq.addEventListener('change', onChange);
  else if (mq.addListener) mq.addListener(onChange);
}

function applyFeedLayout() {
  const ws = $('workspace');
  const btn = $('btnToggleFeed');
  if (!ws || !btn) return;
  const desktop = window.matchMedia('(min-width: 1024px)').matches;
  if (desktop) {
    ws.classList.toggle('feed-collapsed', !state.feedOpen);
    ws.classList.remove('feed-open');
  } else {
    ws.classList.remove('feed-collapsed');
    ws.classList.toggle('feed-open', state.feedOpen);
  }
  btn.setAttribute('aria-expanded', String(state.feedOpen));
  btn.textContent = desktop
    ? (state.feedOpen ? '折叠战报' : '展开战报')
    : (state.feedOpen ? '收起战报' : '战报');
}

function bindSkillTooltip() {
  const tip = $('skillTooltip');
  if (!tip) return;
  let touchTimer = 0;
  let hideTimer = 0;

  const show = (target) => {
    if (!target || !target.dataset || !target.dataset.tipTitle) return;
    clearTimeout(hideTimer);
    const title = target.dataset.tipTitle || '';
    const desc = target.dataset.tipDesc || '';
    const stateText = target.dataset.tipState || '';
    const stateLocked = target.dataset.tipStateLocked === '1';
    tip.innerHTML =
      `<strong>${esc(title)}</strong>` +
      (desc ? `<span class="tip-desc">${esc(desc)}</span>` : '') +
      (stateText ? `<span class="tip-state${stateLocked ? ' locked' : ''}">${esc(stateText)}</span>` : '');
    tip.classList.add('show');
    const rect = target.getBoundingClientRect();
    const tw = tip.offsetWidth;
    const th = tip.offsetHeight;
    let x = rect.left + rect.width / 2 - tw / 2;
    x = Math.max(8, Math.min(window.innerWidth - tw - 8, x));
    let y = rect.top - th - 10;
    if (y < 8) y = rect.bottom + 10;
    y = Math.max(8, Math.min(window.innerHeight - th - 8, y));
    tip.style.left = `${Math.round(x)}px`;
    tip.style.top = `${Math.round(y)}px`;
  };

  const hide = () => {
    tip.classList.remove('show');
  };

  document.addEventListener('mouseover', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (target) show(target);
  });
  document.addEventListener('mouseout', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (!target) return;
    if (ev.relatedTarget && target.contains(ev.relatedTarget)) return;
    hide();
  });
  document.addEventListener('focusin', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (target) show(target);
  });
  document.addEventListener('focusout', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (target) hide();
  });
  document.addEventListener('touchstart', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (!target) return;
    clearTimeout(touchTimer);
    touchTimer = setTimeout(() => show(target), 420);
  }, { passive: true });
  document.addEventListener('touchmove', () => {
    clearTimeout(touchTimer);
  }, { passive: true });
  document.addEventListener('touchend', () => {
    clearTimeout(touchTimer);
    hideTimer = setTimeout(hide, 1800);
  }, { passive: true });
  document.addEventListener('touchcancel', () => {
    clearTimeout(touchTimer);
    hide();
  }, { passive: true });
}

function mainFrame(ts) {
  requestAnimationFrame(mainFrame);
  const q = state.eventQueue;
  if (!q.length) return;
  const speed = state.replay.active ? state.replay.speed : Number(state.settings.liveSpeed) || 1;
  const backlog = q.length;
  const interval = backlog > 140 ? 0 : Math.max(12, 150 / speed);
  if (ts - state.lastEventAt < interval) return;
  state.lastEventAt = ts;
  let budget = backlog > 140 ? 8 : backlog > 60 ? 5 : state.replay.active ? Math.max(2, Math.round(speed) + 1) : 2;
  while (q.length && budget > 0) {
    applyEvent(q.shift());
    budget -= 1;
  }
}

function appendFeed(ev) {
  const feed = $('eventFeed');
  if (!feed) return;
  const item = document.createElement('div');
  item.className = 'feed-item ' + (FEED_CLASS[ev.type] || 'ev-system');
  item.textContent = ev.text || '';
  feed.appendChild(item);
  while (feed.children.length > FEED_LIMIT) feed.removeChild(feed.firstChild);
  feed.scrollTop = feed.scrollHeight;
  state.feedCount += 1;
  updateFeedCount();
}

// 椭圆牌桌只摆放除本人以外的角色：按座次相对本人依次分布在左、上、右侧。
// 本人（rel === 0）固定渲染在底部控制区右下角的角色框内。
function layoutFor(snap, seat) {
  const n = snap.playerCount || 1;
  const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : 0;
  const rel = ((seat - humanSeat) % n + n) % n;
  const others = Math.max(1, n - 1);
  if (rel === 0) return { x: 86, y: 96 };
  const idx = rel - 1;
  const angle = others <= 1 ? 90 : 180 - (180 * idx) / (others - 1);
  const rad = (angle * Math.PI) / 180;
  // 竖版武将牌较高：收敛纵向椭圆半径，保证顶部座位完整落在牌桌内
  const rx = n <= 4 ? 37 : 39;
  const ry = 28;
  return { x: 50 + rx * Math.cos(rad), y: 48 - ry * Math.sin(rad) };
}

// 查找某座位对应的 DOM（其他角色在牌桌 #seats，本人在右下角 #selfHero）。
function seatElFor(seat) {
  const snap = state.snapshot;
  if (snap && snap.humanSeat >= 0 && seat === snap.humanSeat) return $('selfHero');
  const layer = $('seats');
  return layer ? layer.querySelector(`.seat[data-seat="${seat}"]`) : null;
}

function applyEvent(ev) {
  appendFeed(ev);
  const snap = state.snapshot;
  if (!snap) return;
  switch (ev.type) {
    case 'damage':
    case 'lose_hp': {
      const seat = ev.type === 'damage' ? (ev.target >= 0 ? ev.target : ev.player) : ev.player;
      spawnFloat(seat, `-${ev.value || 1}`, 'dmg');
      hitSeat(seat);
      break;
    }
    case 'heal':
      spawnFloat(ev.player, `+${ev.value || 1}`, 'heal');
      break;
    case 'saved':
      spawnFloat(ev.player, '脱险', 'heal');
      break;
    case 'dying':
      spawnFloat(ev.player, '濒死', 'dmg');
      showBanner(ev.text);
      break;
    case 'death':
      spawnFloat(ev.player, '阵亡', 'dmg');
      hitSeat(ev.player);
      break;
    case 'draw':
      if (ev.value > 0) spawnFloat(ev.player, `摸 ${ev.value}`, 'draw');
      break;
    case 'skill':
      spawnSkillCallout(ev.player, skillNameFromEvent(ev));
      break;
    case 'use_card':
      showBanner(ev.text);
      spawnPlayedCard(ev);
      break;
    case 'turn_start':
    case 'wuxie':
    case 'nullify':
    case 'game_over':
      showBanner(ev.text);
      break;
    case 'error':
      if (ev.text) showToast(ev.text, 'error');
      break;
    default:
      break;
  }
}

function spawnFloat(seat, text, cls) {
  const snap = state.snapshot;
  if (!snap || seat < 0 || seat >= snap.playerCount) return;
  const isHuman = snap.humanSeat >= 0 && seat === snap.humanSeat;
  // 本人角色框位于底部控制区，不属于牌桌浮层，因此使用框内独立浮层。
  const host = isHuman ? $('selfFloatLayer') : $('floatLayer');
  if (!host) return;
  const pos = isHuman ? { x: 50, y: 34 } : layoutFor(snap, seat);
  const el = document.createElement('div');
  el.className = 'float-num ' + (cls || 'info');
  el.textContent = text;
  el.style.left = `${pos.x}%`;
  el.style.top = `${pos.y}%`;
  host.appendChild(el);
  const anim = el.animate(
    [
      { transform: 'translate(-50%,-50%) scale(0.78)', opacity: 0 },
      { transform: 'translate(-50%,-115%) scale(1.14)', opacity: 1, offset: 0.25 },
      { transform: 'translate(-50%,-215%) scale(1)', opacity: 0 },
    ],
    { duration: 900, easing: 'cubic-bezier(0.2,0.8,0.3,1)' }
  );
  const cleanup = () => el.remove();
  anim.onfinish = cleanup;
  anim.oncancel = cleanup;
  setTimeout(cleanup, 1200);
}

function hitSeat(seat) {
  const seatEl = seatElFor(seat);
  if (!seatEl) return;
  const card = seatEl.classList.contains('seat-card') ? seatEl : seatEl.querySelector('.seat-card');
  if (card) {
    if (card.getAnimations) {
      card.getAnimations().forEach((a) => {
        if (a.id === 'seat-hit') a.cancel();
      });
    }
    const shake = card.animate(
      [
        { transform: 'translate3d(0, 0, 0)' },
        { transform: 'translate3d(-7px, 0, 0)' },
        { transform: 'translate3d(6px, 0, 0)' },
        { transform: 'translate3d(-4px, 0, 0)' },
        { transform: 'translate3d(2px, 0, 0)' },
        { transform: 'translate3d(0, 0, 0)' },
      ],
      { duration: 420, easing: 'cubic-bezier(0.36, 0.07, 0.19, 0.97)' }
    );
    shake.id = 'seat-hit';
  }
  const flash = seatEl.querySelector('.seat-flash');
  if (flash) {
    if (flash.getAnimations) {
      flash.getAnimations().forEach((a) => {
        if (a.id === 'seat-flash') a.cancel();
      });
    }
    const glow = flash.animate(
      [
        { opacity: 0 },
        { opacity: 1, offset: 0.18 },
        { opacity: 0.55, offset: 0.5 },
        { opacity: 0 },
      ],
      { duration: 520, easing: 'ease-out' }
    );
    glow.id = 'seat-flash';
  }
}

function cardInfoById(cardId) {
  if (cardId === undefined || cardId === null || cardId < 0) return null;
  const cards = (state.meta && state.meta.cards) || [];
  if (cards[cardId] && cards[cardId].id === cardId) return cards[cardId];
  return cards.find((c) => c.id === cardId) || null;
}

function clearFlyLayer() {
  const layer = $('playFlyLayer');
  if (layer) layer.innerHTML = '';
  state.flyActive = [];
}

function spawnPlayedCard(ev) {
  const layer = $('playFlyLayer');
  if (!layer) return;
  const layerRect = layer.getBoundingClientRect();
  if (!layerRect.width || !layerRect.height) return;

  const slotOrder = [0, -1, 1, -2, 2];
  const usedSlots = new Set(state.flyActive.map((c) => c.slot));
  let slot = slotOrder.find((s) => !usedSlots.has(s));
  if (slot === undefined) slot = 0;

  const physicalId =
    ev.cardId >= 0 ? ev.cardId : (Array.isArray(ev.cardIds) && ev.cardIds.length ? ev.cardIds[0] : -1);
  const info = cardInfoById(physicalId) || (Array.isArray(ev.cardIds) ? cardInfoById(ev.cardIds[0]) : null);
  const typeName = ev.cardTypeName || (info && info.typeName) || '牌';
  const isRed = info ? info.suit === 1 || info.suit === 3 : false;

  const artUrl = cardArtUrl(typeName) || (info ? cardArtUrl(info.typeName || '') : '');
  const el = document.createElement('div');
  el.className = `card played-card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
  if (info) el.dataset.category = CATEGORY_KEYS[info.category] || 'Basic';
  el.innerHTML = `
    ${
      artUrl
        ? `<span class="card-art-wrap"><img class="card-art" src="${artUrl}" alt="" draggable="false"></span>`
        : ''
    }
    <span class="card-corner">
      <span class="card-rank">${esc(info ? info.rankName : '')}</span>
      <span class="card-suit">${esc(info ? info.suitSymbol : '')}</span>
    </span>
    <span class="card-name">${esc(typeName)}</span>
    <span class="card-type-hint">${esc(ev.skillId ? '转化' : (info && info.categoryName) || '牌')}</span>
  `;
  el.title = ev.text || typeName;
  const art = el.querySelector('.card-art');
  if (art) art.addEventListener('error', () => el.classList.add('art-missing'));
  layer.appendChild(el);

  const w = el.offsetWidth || 72;
  const h = el.offsetHeight || 100;

  let srcCx = layerRect.width / 2;
  let srcCy = layerRect.height * 0.72;
  const seatEl = ev.player >= 0 ? seatElFor(ev.player) : null;
  if (seatEl) {
    const sr = seatEl.getBoundingClientRect();
    srcCx = sr.left + sr.width / 2 - layerRect.left;
    srcCy = sr.top + sr.height / 2 - layerRect.top;
  } else if (state.snapshot && ev.player >= 0) {
    const pos = layoutFor(state.snapshot, ev.player);
    srcCx = (layerRect.width * pos.x) / 100;
    srcCy = (layerRect.height * pos.y) / 100;
  }

  const slotDx = slot * Math.min(w * 0.68, 62);
  const slotDy = Math.abs(slot) * 5;
  // 牌桌正中央作为纯粹出牌展示区（略低于正中，避开顶部座位的下缘）
  const dstCx = layerRect.width / 2 + slotDx;
  const dstCy = layerRect.height * 0.54 + slotDy;
  const fromX = srcCx - w / 2;
  const fromY = srcCy - h / 2;
  const toX = dstCx - w / 2;
  const toY = dstCy - h / 2;

  el.style.transform = `translate3d(${fromX}px, ${fromY}px, 0) scale(0.66)`;
  el.style.opacity = '0';

  const entry = { el, slot };
  state.flyActive.push(entry);
  const release = () => {
    state.flyActive = state.flyActive.filter((x) => x !== entry);
  };

  const fadeOut = () => {
    if (!el.isConnected) {
      release();
      return;
    }
    el.style.transform = `translate3d(${toX}px, ${toY}px, 0) scale(1)`;
    el.style.opacity = '1';
    // 渐隐时向牌桌右上角牌堆图标方向轻微收拢，表现“进入弃牌堆”。
    let outX = toX;
    let outY = toY;
    const deckIcon = document.querySelector('#hudDeckWrap .hud-deck-icon');
    if (deckIcon) {
      const dr = deckIcon.getBoundingClientRect();
      const dcx = dr.left + dr.width / 2 - layerRect.left;
      const dcy = dr.top + dr.height / 2 - layerRect.top;
      outX = toX + (dcx - dstCx) * 0.3;
      outY = toY + (dcy - dstCy) * 0.3;
    }
    const out = el.animate(
      [
        { transform: `translate3d(${toX}px, ${toY}px, 0) scale(1)`, opacity: 1 },
        { transform: `translate3d(${outX}px, ${outY}px, 0) scale(0.82)`, opacity: 0 },
      ],
      { duration: 320, easing: 'cubic-bezier(0.4, 0, 0.2, 1)', fill: 'forwards' }
    );
    const done = () => {
      release();
      el.remove();
    };
    out.onfinish = done;
    out.oncancel = done;
  };

  const fly = el.animate(
    [
      { transform: `translate3d(${fromX}px, ${fromY}px, 0) scale(0.66)`, opacity: 0 },
      { transform: `translate3d(${toX}px, ${toY}px, 0) scale(1)`, opacity: 1 },
    ],
    { duration: 260, easing: 'cubic-bezier(0.22, 1, 0.36, 1)', fill: 'both' }
  );
  fly.onfinish = () => {
    if (!el.isConnected) {
      release();
      return;
    }
    // 把最终位置写回 style，再释放飞入动画，停留 700ms 后渐隐缩小。
    el.style.transform = `translate3d(${toX}px, ${toY}px, 0) scale(1)`;
    el.style.opacity = '1';
    fly.cancel();
    setTimeout(fadeOut, 700);
  };
}

function spawnSkillCallout(seat, name) {
  const snap = state.snapshot;
  if (!snap || seat < 0 || seat >= snap.playerCount) return;
  const isHuman = snap.humanSeat >= 0 && seat === snap.humanSeat;
  // 其他角色浮层挂在牌桌；本人角色框在底部控制区，使用框内浮层（向上溢出显示）。
  const host = isHuman ? $('selfFloatLayer') : $('floatLayer');
  if (!host) return;
  const seatEl = seatElFor(seat);
  let x;
  let y;
  if (seatEl) {
    const lr = host.getBoundingClientRect();
    const sr = seatEl.getBoundingClientRect();
    x = sr.left + sr.width / 2 - lr.left;
    y = sr.top - lr.top - 6;
  } else {
    const pos = layoutFor(snap, seat);
    const lr = host.getBoundingClientRect();
    x = (lr.width * pos.x) / 100;
    y = (lr.height * pos.y) / 100 - 40;
  }
  const el = document.createElement('div');
  el.className = 'skill-callout';
  el.textContent = `【${name || '技能'}】`;
  el.style.left = `${x}px`;
  el.style.top = `${y}px`;
  host.appendChild(el);
  const anim = el.animate(
    [
      { transform: 'translate3d(-50%, -50%, 0) translate3d(0, 10px, 0) scale(0.86)', opacity: 0 },
      { transform: 'translate3d(-50%, -50%, 0) translate3d(0, -8px, 0) scale(1.08)', opacity: 1, offset: 0.22 },
      { transform: 'translate3d(-50%, -50%, 0) translate3d(0, -44px, 0) scale(1)', opacity: 0 },
    ],
    { duration: 1050, easing: 'cubic-bezier(0.2, 0.8, 0.3, 1)' }
  );
  const cleanup = () => el.remove();
  anim.onfinish = cleanup;
  anim.oncancel = cleanup;
  setTimeout(cleanup, 1300);
}

function showBanner(text) {
  if (!text) return;
  const el = $('centerBanner');
  if (!el) return;
  const clean = String(text);
  if (el.getAnimations) el.getAnimations().forEach((a) => a.cancel());
  el.textContent = clean.length > 34 ? `${clean.slice(0, 33)}…` : clean;
  el.classList.remove('hidden');
  const anim = el.animate(
    [
      { opacity: 0, transform: 'translate(-50%,-30%) scale(0.94)' },
      { opacity: 1, transform: 'translate(-50%,-50%) scale(1)', offset: 0.16 },
      { opacity: 1, transform: 'translate(-50%,-50%) scale(1)', offset: 0.76 },
      { opacity: 0, transform: 'translate(-50%,-72%) scale(0.98)' },
    ],
    { duration: 1150, easing: 'ease-out' }
  );
  anim.onfinish = () => el.classList.add('hidden');
  anim.oncancel = () => el.classList.add('hidden');
}

// ---------------------------------------------------------------------------
// 渲染：顶栏、座位、中央、手牌、提示、操作区
// ---------------------------------------------------------------------------

function renderAll() {
  renderStatus();
  renderSeats();
  renderSelfZone();
  renderSelfHero();
  renderCenter();
  renderSkillBar();
  renderHand();
  renderPrompt();
  renderActions();
}

function renderStatus() {
  const snap = state.snapshot;
  const chip = $('statusMode');
  chip.classList.remove('mode-live', 'mode-replay', 'mode-over');
  if (state.replay.active) {
    chip.textContent = '回放中';
    chip.classList.add('mode-replay');
  } else if (!snap) {
    chip.textContent = '等待开始';
  } else if (snap.finished) {
    chip.textContent = '已结束';
    chip.classList.add('mode-over');
  } else {
    chip.textContent = '对局中';
    chip.classList.add('mode-live');
  }

  const deckEl = $('hudDeck');
  const roundEl = $('hudRound');
  const actorEl = $('hudActor');
  const phaseEl = $('hudPhase');
  if (!deckEl || !roundEl || !actorEl || !phaseEl) return;

  if (state.replay.active) {
    const rs = state.snapshot;
    deckEl.textContent = String(rs ? rs.deckCount : 0);
    roundEl.textContent = `回放 ${state.replay.cursor}/${state.replay.total}`;
    const cur = rs && rs.players ? rs.players[rs.currentPlayer] : null;
    actorEl.textContent = cur ? cur.generalName : '';
    phaseEl.textContent = rs ? (rs.finished ? '回放结束' : rs.phaseName || '') : '';
    return;
  }
  if (!snap) {
    deckEl.textContent = '0';
    roundEl.textContent = '等待开局';
    actorEl.textContent = '';
    phaseEl.textContent = '';
    return;
  }
  deckEl.textContent = String(snap.deckCount ?? 0);
  if (snap.finished) {
    roundEl.textContent = '对局结束';
    actorEl.textContent = snap.winnerText || '';
    phaseEl.textContent = '';
    return;
  }
  const cur = snap.players && snap.players[snap.currentPlayer];
  roundEl.textContent = `第 ${snap.turnNumber} 回合`;
  actorEl.textContent = cur ? `${cur.generalName}${cur.isLord ? '（主公）' : ''}` : '';
  phaseEl.textContent = snap.phaseName || '';
}

function roleText(p, snap, humanSeat) {
  if (p.roleRevealed || p.seat === humanSeat || !p.alive || snap.finished) {
    return `<span class="seat-role ${ROLE_CLASS[p.role] || ''}">${esc(p.roleName)}</span>`;
  }
  return '<span class="seat-role unknown">未知</span>';
}

// 判定区独立徽章：延时锦囊以圆形小图标（乐 / 兵 / 电）悬浮展示，悬停显示完整花色点数与牌名。
function judgeBadgeChar(typeName) {
  const t = String(typeName || '');
  if (t.includes('乐')) return '乐';
  if (t.includes('兵')) return '兵';
  if (t.includes('闪电') || t === '电') return '电';
  return t ? t.slice(0, 1) : '判';
}

function judgeBadgeKind(typeName) {
  const t = String(typeName || '');
  if (t.includes('乐')) return 'le';
  if (t.includes('兵')) return 'bing';
  if (t.includes('闪电') || t === '电') return 'dian';
  return 'other';
}

function judgeBadgeHtml(c) {
  const name = c.typeName || '判定牌';
  const title = `${name} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
  const desc = c.label && c.label !== title ? c.label : `延时锦囊 · ${title}`;
  const kind = judgeBadgeKind(name);
  return (
    `<span class="judge-badge ${kind}" tabindex="0" role="img"` +
    ` data-tip-title="${esc(title)}" data-tip-desc="${esc(desc)}"` +
    ` aria-label="${esc(title)}">${esc(judgeBadgeChar(name))}</span>`
  );
}

function seatHtml(p, snap, humanSeat) {
  const kg = KINGDOM_CLASS[p.kingdom] || 'kg-qun';
  const pips = [];
  for (let i = 0; i < p.maxHp; i += 1) {
    pips.push(`<span class="pip${i < p.hp ? '' : ' lost'}"></span>`);
  }
  const equips = (p.equips || [])
    .map((c) => {
      const cat = c.category === 4 ? 'armor' : c.category >= 5 ? 'horse' : 'weapon';
      const label = `${c.typeName || ''} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
      return `<span class="equip-chip ${cat}" title="${esc(c.label || label)}">${esc(c.typeName || '')}</span>`;
    })
    .join('');
  const judges = (p.judgeZone || []).map((c) => judgeBadgeHtml(c)).join('');
  const skills = (p.skillNames || [])
    .map((n, i) => {
      const sid = (p.skillIds || [])[i] || '';
      const meta = skillMeta(sid, n);
      return `<span class="skill-chip" tabindex="0" data-tip-title="${esc(n)}" data-tip-desc="${esc(meta.desc || '')}">${esc(n)}</span>`;
    })
    .join('');
  const flags = [];
  if (p.isCurrent && p.alive && !snap.finished) flags.push('<span class="seat-flag">当前回合</span>');
  if (!p.alive) flags.push('<span class="seat-flag dead-flag">阵亡</span>');

  return `
    <div class="seat-card">
      <img class="seat-art" alt="" draggable="false" loading="lazy">
      <div class="seat-scrim" aria-hidden="true"></div>
      <div class="seat-head">
        <span class="kingdom ${kg}">${esc(p.kingdomName)}</span>
        <span class="seat-name" title="${esc(p.generalName)} · ${esc(p.title)}">${esc(p.generalName)}</span>
      </div>
      ${roleText(p, snap, humanSeat)}
      <div class="seat-hp">${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span></div>
      <div class="seat-stats">
        <span class="badge hand">手牌 ${p.handCount}</span>
        ${p.alive ? `<span class="badge">范围 ${p.attackRange}</span>` : ''}
      </div>
      ${skills ? `<div class="seat-skills">${skills}</div>` : ''}
      ${equips ? `<div class="seat-equips">${equips}</div>` : ''}
    </div>
    ${judges ? `<div class="seat-judge-badges">${judges}</div>` : ''}
    <div class="seat-badges">${flags.join('')}</div>
    <span class="seat-flash" aria-hidden="true"></span>
    <span class="target-check" aria-hidden="true"></span>`;
}

// ---------------------------------------------------------------------------
// 交互状态推导：目标模板、技能状态、常驻技能栏
// ---------------------------------------------------------------------------

function sameIntArray(a, b) {
  if (!a || !b || a.length !== b.length) return false;
  for (let i = 0; i < a.length; i += 1) {
    if (a[i] !== b[i]) return false;
  }
  return true;
}

function matchingActions() {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action') return [];
  if (state.armedSkill) return [];
  if (!state.selectedCards.length) return [];
  const selected = new Set(state.selectedCards);
  return (pend.actions || []).filter((a) => {
    const ids = a.cardIds || [];
    if (ids.length !== selected.size) return false;
    return ids.every((id) => selected.has(id));
  });
}

function currentMatchedActions() {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action') return [];
  if (state.armedSkill) {
    if (!state.armedSkill.conversion) return [];
    const selected = new Set(state.selectedCards);
    if (!selected.size) return [];
    const actions = state.armedSkill.actions || (pend.actions || []).filter((a) => a.skillId === state.armedSkill.skillId);
    return actions.filter((a) => {
      const ids = a.cardIds || [];
      return ids.length === selected.size && ids.every((id) => selected.has(id));
    });
  }
  return matchingActions();
}

function matchActionFromList(list, targets) {
  if (!list || !list.length) return null;
  const exact = list.find((a) => sameIntArray(a.targetIds || [], targets));
  if (exact) return exact;
  const sortedSel = targets.slice().sort((a, b) => a - b);
  return (
    list.find((a) => {
      const ids = a.targetIds || [];
      if (ids.length !== targets.length) return false;
      const sortedIds = ids.slice().sort((x, y) => x - y);
      return sameIntArray(sortedIds, sortedSel);
    }) || null
  );
}

function skillCardCheck(skill) {
  const min = Math.max(0, Number(skill.minCards) || 0);
  const max = Math.max(min, Number(skill.maxCards) || Math.max(0, (skill.cardIds || []).length));
  const allowed = new Set(skill.cardIds || []);
  const sel = state.selectedCards;
  const ok = sel.length >= min && sel.length <= max && sel.every((id) => allowed.has(id));
  return { min, max, allowed, ok };
}

function freeTargetInfo(allArr, minT, maxT, sel) {
  const all = new Set(allArr);
  const clean = sel.filter((s) => all.has(s));
  const max = Math.max(minT, maxT);
  const complete = clean.length >= minT && clean.length <= max;
  let candidates = [];
  if (max <= 1) {
    candidates = clean.length === 0 ? allArr.slice() : allArr.filter((s) => s !== clean[0]);
  } else if (clean.length < max) {
    candidates = allArr.filter((s) => !clean.includes(s));
  }
  return { active: true, all, candidates, min: minT, max, complete, selected: clean, matched: [] };
}

function buildTemplateTargetInfo(templates, sel, matched) {
  if (!templates || !templates.length) {
    return { active: false, all: new Set(), candidates: [], min: 0, max: 0, complete: false, templates: [], matched };
  }
  const maxLen = templates.reduce((m, t) => Math.max(m, t.length), 0);
  if (maxLen === 0) {
    return { active: false, all: new Set(), candidates: [], min: 0, max: 0, complete: true, templates, matched };
  }
  const all = new Set();
  for (const t of templates) {
    for (const s of t) all.add(s);
  }
  const validPrefix = templates.filter((t) => sel.length <= t.length && sel.every((s, i) => t[i] === s));
  let candidates = [];
  let complete = false;
  for (const t of validPrefix) {
    if (sel.length === t.length) complete = true;
    else if (sel.length < t.length) {
      const next = t[sel.length];
      if (!candidates.includes(next)) candidates.push(next);
    }
  }
  if (!complete && matchActionFromList(matched, sel)) complete = true;
  if (maxLen <= 1 && sel.length >= 1) {
    complete = templates.some((t) => t.length === 1 && t[0] === sel[0]);
    candidates = [];
    for (const t of templates) {
      if (t.length && t[0] !== sel[0] && !candidates.includes(t[0])) candidates.push(t[0]);
    }
  }
  return {
    active: true,
    all,
    candidates,
    min: Math.min(...templates.map((t) => t.length)),
    max: maxLen,
    complete,
    templates,
    matched,
  };
}

function targetInfo() {
  const pend = state.pending;
  const snap = state.snapshot;
  const inactive = { active: false, all: new Set(), candidates: [], min: 0, max: 0, complete: false, matched: [] };
  if (!pend || !snap || state.replay.active) return inactive;
  const sel = state.selectedTargets;

  if (pend.kind === 'choose_target') {
    const minT = Math.max(1, Number(pend.minTargets) || 1);
    const maxT = Math.max(minT, Number(pend.maxTargets) || minT);
    return freeTargetInfo(pend.targets || [], minT, maxT, sel);
  }
  if (pend.kind !== 'play_action') return inactive;

  if (state.armedSkill) {
    const sk = state.armedSkill;
    if (sk.conversion) {
      const matched = currentMatchedActions();
      if (!matched.length) return inactive;
      const templates = matched.map((a) => a.targetIds || []);
      return buildTemplateTargetInfo(templates, sel, matched);
    }
    const rc = skillCardCheck(sk);
    const minT = Math.max(0, Number(sk.minTargets) || 0);
    const maxT = Math.max(minT, Number(sk.maxTargets) || minT);
    if (!rc.ok || minT <= 0 || !(sk.targetIds || []).length) {
      return {
        active: false,
        all: new Set(),
        candidates: [],
        min: minT,
        max: maxT,
        complete: minT <= 0,
        waitingCards: !rc.ok,
        matched: [],
      };
    }
    return freeTargetInfo(sk.targetIds || [], minT, maxT, sel);
  }

  const matched = matchingActions();
  if (!matched.length) return inactive;
  const templates = matched.map((a) => a.targetIds || []);
  return buildTemplateTargetInfo(templates, sel, matched);
}

function currentSkillEntries() {
  const snap = state.snapshot;
  const pend = state.pending;
  const entries = [];
  if (!snap || snap.humanSeat < 0) return entries;
  const human = snap.players && snap.players[snap.humanSeat];
  if (!human) return entries;
  const seen = new Set();

  const ids = human.skillIds || [];
  const names = human.skillNames || [];
  for (let i = 0; i < ids.length; i += 1) {
    const id = ids[i];
    if (!id || seen.has(id)) continue;
    const name = names[i] || skillMeta(id, id).name;
    const meta = skillMeta(id, name);
    entries.push({ id, name, desc: meta.desc || '', kind: 'general', usable: false, active: false });
    seen.add(id);
  }

  const zhangbaEquip = (human.equips || []).find((c) => c.typeName === '丈八蛇矛');
  if (zhangbaEquip && !seen.has('zhangba')) {
    const meta = skillMeta('zhangba', '丈八蛇矛');
    entries.push({
      id: 'zhangba',
      name: '丈八蛇矛',
      desc: meta.desc || '你可以将两张手牌当【杀】使用或打出。',
      kind: 'weapon',
      usable: false,
      active: false,
    });
    seen.add('zhangba');
  }

  const isHumanPlay = Boolean(
    pend && pend.kind === 'play_action' && pend.player === snap.humanSeat && !state.replay.active && !snap.finished
  );
  const pendSkills = pend && pend.kind === 'play_action' && pend.player === snap.humanSeat ? pend.skills || [] : [];
  for (const opt of pendSkills) {
    const id = opt.skillId || '';
    if (!id || seen.has(id)) continue;
    const meta = skillMeta(id, opt.skillName || '');
    entries.push({
      id,
      name: opt.skillName || meta.name || id,
      desc: meta.desc || String(opt.label || '').replace(/^【[^】]*】/, ''),
      kind: 'extra',
      usable: false,
      active: false,
    });
    seen.add(id);
  }

  if (isHumanPlay) {
    const activeById = new Map(pendSkills.map((s) => [s.skillId, s]));
    for (const e of entries) {
      const option = activeById.get(e.id);
      if (option) {
        e.usable = true;
        e.mode = 'active';
        e.option = option;
      } else {
        const acts = (pend.actions || []).filter((a) => a.skillId === e.id);
        if (acts.length) {
          e.usable = true;
          e.mode = 'viewas';
          e.actions = acts;
        }
      }
      if (state.armedSkill && state.armedSkill.skillId === e.id) e.active = true;
    }
  }
  return entries;
}

function renderSkillBar() {
  const list = $('skillList');
  if (!list) return;
  const entries = currentSkillEntries();
  state.skillEntries = entries;
  if (!entries.length) {
    const snap = state.snapshot;
    list.innerHTML = `<span class="skill-empty">${snap && snap.humanSeat >= 0 ? '暂无技能' : '—'}</span>`;
    return;
  }
  list.innerHTML = entries
    .map((e) => {
      const cls = `skill-slot ${e.usable ? 'usable' : 'locked'}${e.active ? ' active' : ''}`;
      const stateText = e.usable ? (e.active ? '已选中 · 请选择手牌或目标' : '可发动') : '当前不可发动 / 非当前时机';
      return (
        `<button type="button" class="${cls}" data-skill-id="${esc(e.id)}"` +
        ` data-tip-title="${esc(e.name)}" data-tip-desc="${esc(e.desc || '')}"` +
        ` data-tip-state="${esc(stateText)}" data-tip-state-locked="${e.usable ? '0' : '1'}"` +
        ` aria-disabled="${e.usable ? 'false' : 'true'}" aria-pressed="${e.active ? 'true' : 'false'}">` +
        `${esc(e.name)}</button>`
      );
    })
    .join('');
}

// ---------------------------------------------------------------------------
// 渲染：座位、中央、手牌、提示、操作栏
// ---------------------------------------------------------------------------

const EQUIP_SLOTS = [
  { key: 'weapon', label: '武器', cats: [3] },
  { key: 'armor', label: '防具', cats: [4] },
  { key: 'horsePlus', label: '+1 马', cats: [6] },
  { key: 'horseMinus', label: '-1 马', cats: [5] },
];

function renderSeats() {
  const layer = $('seats');
  const snap = state.snapshot;
  layer.innerHTML = '';
  if (!snap) return;
  const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : -1;

  for (const p of snap.players) {
    // 本人固定在底部控制区右下角角色框，椭圆牌桌仅渲染其他角色。
    if (p.seat === humanSeat) continue;
    const pos = layoutFor(snap, p.seat);
    const el = document.createElement('div');
    el.className = 'seat';
    el.dataset.seat = String(p.seat);
    if (p.isCurrent && p.alive && !snap.finished) el.classList.add('current');
    if (!p.alive) el.classList.add('dead');
    if (p.alive && p.hp <= 1) el.classList.add('low-hp');
    const artUrl = generalArtUrl(p.generalId);
    if (!artUrl) el.classList.add('no-art');
    el.style.setProperty('--x', `${pos.x.toFixed(2)}%`);
    el.style.setProperty('--y', `${pos.y.toFixed(2)}%`);
    el.innerHTML = seatHtml(p, snap, humanSeat);
    const art = el.querySelector('.seat-art');
    if (art) {
      if (artUrl) {
        art.src = artUrl;
        art.addEventListener('error', () => {
          el.classList.add('no-art');
        });
      } else {
        el.classList.add('no-art');
      }
    }
    el.addEventListener('click', (ev) => {
      if (ev.target && ev.target.closest && ev.target.closest('.skill-chip, .judge-badge')) return;
      onSeatClick(p.seat);
    });
    layer.appendChild(el);
    // 以牌桌实际可用区域钳制座位中心，确保竖版武将牌（含选中放大）不越出牌桌
    const tw = layer.clientWidth;
    const th = layer.clientHeight;
    if (tw && th) {
      const hw = el.offsetWidth / 2 + 10;
      const hh = el.offsetHeight / 2 + 10;
      const minX = (hw / tw) * 100;
      const maxX = 100 - minX;
      const minY = (hh / th) * 100;
      const maxY = 100 - minY;
      const sx = Math.min(maxX, Math.max(minX, pos.x));
      const sy = Math.min(maxY, Math.max(minY, pos.y));
      el.style.setProperty('--x', `${sx.toFixed(2)}%`);
      el.style.setProperty('--y', `${sy.toFixed(2)}%`);
    }
  }
  syncSeatTargets();
}

// 左下角：本人装备区（纯 4 行：武器/防具/+1马/-1马）与独立判定区（乐/兵/闪电徽章）
function renderSelfZone() {
  const equipsEl = $('selfEquips');
  const judgeEl = $('selfJudges');
  if (!equipsEl) return;
  const snap = state.snapshot;
  const p = snap && snap.humanSeat >= 0 ? snap.players[snap.humanSeat] : null;
  if (!p) {
    equipsEl.innerHTML = EQUIP_SLOTS.map(
      (slot) =>
        `<div class="self-equip empty"><span class="slot-label">${slot.label}</span><span class="slot-card">—</span></div>`
    ).join('');
    if (judgeEl) {
      judgeEl.innerHTML = '';
      judgeEl.classList.add('hidden');
    }
    return;
  }
  const equips = p.equips || [];
  equipsEl.innerHTML = EQUIP_SLOTS.map((slot) => {
    const card = equips.find((c) => slot.cats.includes(Number(c.category)));
    if (!card) {
      return `<div class="self-equip empty"><span class="slot-label">${slot.label}</span><span class="slot-card">—</span></div>`;
    }
    const label = `${card.typeName || ''} ${card.suitSymbol || ''}${card.rankName || ''}`.trim();
    return (
      `<div class="self-equip filled ${slot.key}" title="${esc(card.label || label)}">` +
      `<span class="slot-label">${slot.label}</span>` +
      `<span class="slot-card">${esc(card.typeName || '')}</span>` +
      `<span class="slot-meta">${esc(card.suitSymbol || '')}${esc(card.rankName || '')}</span>` +
      `</div>`
    );
  }).join('');
  // 判定区完全独立于装备区：有延时锦囊时显示独立图标徽章，无判定牌时整体隐藏。
  if (judgeEl) {
    const judges = p.judgeZone || [];
    if (judges.length) {
      judgeEl.innerHTML = judges.map((c) => judgeBadgeHtml(c)).join('');
      judgeEl.classList.remove('hidden');
    } else {
      judgeEl.innerHTML = '';
      judgeEl.classList.add('hidden');
    }
  }
}

// 右下角：本人角色框（大尺寸立绘 + 势力/身份/血条/手牌数/攻击范围 + 内嵌技能按钮）
function renderSelfHero() {
  const host = $('selfHero');
  if (!host) return;
  const snap = state.snapshot;
  const humanSeat = snap && snap.humanSeat >= 0 ? snap.humanSeat : -1;
  const p = snap && humanSeat >= 0 ? snap.players[humanSeat] : null;
  const art = $('selfArt');
  if (!p) {
    host.classList.add('empty', 'no-art');
    host.removeAttribute('data-seat');
    host.classList.remove('current', 'dead', 'low-hp');
    if (art) art.removeAttribute('src');
    $('selfKingdom').className = 'kingdom';
    $('selfKingdom').textContent = '';
    $('selfName').textContent = '未上阵';
    $('selfRole').className = 'seat-role unknown';
    $('selfRole').textContent = '—';
    $('selfHp').innerHTML = '';
    $('selfStats').innerHTML = '';
    return;
  }
  host.classList.remove('empty');
  host.dataset.seat = String(p.seat);
  host.classList.toggle('current', Boolean(p.isCurrent && p.alive && !snap.finished));
  host.classList.toggle('dead', !p.alive);
  host.classList.toggle('low-hp', Boolean(p.alive && p.hp <= 1));
  host.classList.remove('human');
  host.title = `${p.generalName || ''} · ${p.title || ''}`;

  const kg = KINGDOM_CLASS[p.kingdom] || 'kg-qun';
  const kgEl = $('selfKingdom');
  kgEl.className = `kingdom ${kg}`;
  kgEl.textContent = p.kingdomName || '';
  $('selfName').textContent = p.generalName || '';
  const roleEl = $('selfRole');
  roleEl.className = `seat-role ${ROLE_CLASS[p.role] || ''}`;
  roleEl.textContent = p.roleName || '未知';

  const pips = [];
  for (let i = 0; i < p.maxHp; i += 1) {
    pips.push(`<span class="pip${i < p.hp ? '' : ' lost'}"></span>`);
  }
  $('selfHp').innerHTML = `${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span>`;

  const stats = [`<span class="badge hand">手牌 ${p.handCount}</span>`];
  if (p.alive) stats.push(`<span class="badge">范围 ${p.attackRange}</span>`);
  if (p.isCurrent && p.alive && !snap.finished) stats.push('<span class="seat-flag">当前回合</span>');
  if (!p.alive) stats.push('<span class="seat-flag dead-flag">阵亡</span>');
  $('selfStats').innerHTML = stats.join('');

  if (art) {
    const url = generalArtUrl(p.generalId);
    if (url) {
      if (art.dataset.src !== url) {
        art.dataset.src = url;
        art.src = url;
      }
      if (art.complete && art.naturalWidth === 0 && art.dataset.failed === '1') host.classList.add('no-art');
      else if (art.dataset.failed !== '1') host.classList.remove('no-art');
    } else {
      host.classList.add('no-art');
      art.removeAttribute('src');
    }
  }
}

function syncSeatTargets() {
  const info = targetInfo();
  const selected = new Set(state.selectedTargets);
  const candidates = new Set(info.active ? info.candidates : []);
  const all = info.active ? info.all : null;
  const multi = info.active && info.max > 1;
  document.querySelectorAll('#seats .seat, #selfHero').forEach((el) => {
    if (!el.dataset.seat) return;
    const seat = Number(el.dataset.seat);
    const isHero = el.id === 'selfHero';
    el.classList.remove('target-selectable', 'target-selected', 'target-dimmed');
    const mark = el.querySelector('.target-check');
    if (mark) mark.textContent = '';
    if (!info.active || !all) return;
    if (!all.has(seat)) {
      el.classList.add('target-dimmed');
      return;
    }
    const isSel = selected.has(seat);
    const canClick = isSel || candidates.has(seat);
    el.classList.toggle('target-selectable', canClick);
    el.classList.toggle('target-selected', isSel);
    if (mark && isSel) mark.textContent = multi ? String(state.selectedTargets.indexOf(seat) + 1) : '✓';
    if (isHero && canClick) el.setAttribute('aria-label', `我的角色 ${el.title || ''}（可点击选择为目标）`);
  });
}

function renderCenter() {
  const snap = state.snapshot;
  const revealedEl = $('revealedRow');
  const tableEl = $('tableCardsRow');
  if (!revealedEl || !tableEl) return;
  if (!snap) {
    revealedEl.innerHTML = '';
    tableEl.innerHTML = '';
    return;
  }
  revealedEl.innerHTML = (snap.revealedCards || [])
    .map(
      (c) =>
        `<span class="mini-card${c.suit === 1 || c.suit === 3 ? ' red' : ''}">${esc(c.suitSymbol)}${esc(c.rankName)}${esc(c.typeName)}</span>`
    )
    .join('');
  tableEl.innerHTML = (snap.tableCards || [])
    .map(
      (c) =>
        `<span class="mini-card${c.suit === 1 || c.suit === 3 ? ' red' : ''}">${esc(c.suitSymbol)}${esc(c.rankName)}${esc(c.typeName)}</span>`
    )
    .join('');
}

function humanHand() {
  const snap = state.snapshot;
  if (!snap || snap.humanSeat < 0) return [];
  const p = snap.players[snap.humanSeat];
  return (p && p.hand) || [];
}

function isHumanPending() {
  const snap = state.snapshot;
  const pend = state.pending;
  return Boolean(snap && pend && !state.replay.active && snap.humanSeat >= 0 && pend.player === snap.humanSeat);
}

function handDisplay() {
  const pend = state.pending;
  const snap = state.snapshot;
  const hand = humanHand();
  if (state.replay.active || !snap) return { cards: [], mode: 'empty' };
  if (!pend) return { cards: hand, mode: 'view' };
  // 其他座位（AI）的请求期间：只读展示自己的手牌，不暴露待响应牌。
  if (!isHumanPending()) return { cards: hand, mode: 'view' };
  if (pend.kind === 'play_action') return { cards: hand, mode: 'play' };
  if (pend.kind === 'ask_card') {
    const maxCards = Math.max(1, Number(pend.maxCards) || 1);
    // 丈八蛇矛等允许把两张手牌当【杀】打出：展示全部手牌供任意组合。
    return { cards: maxCards > 1 ? hand : pend.cards || [], mode: 'ask_card' };
  }
  if (pend.kind === 'ask_wuxie') return { cards: pend.cards || [], mode: 'ask_wuxie' };
  if (pend.kind === 'choose_cards' || pend.kind === 'discard' || pend.kind === 'arrange_top') {
    return { cards: pend.cards || [], mode: pend.kind };
  }
  return { cards: hand, mode: 'view' };
}

function playableSets() {
  const playableCards = new Set();
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action') return { playableCards };
  for (const a of pend.actions || []) {
    for (const id of a.cardIds || []) playableCards.add(id);
  }
  return { playableCards };
}

function makeCardEl(card, opts) {
  const btn = document.createElement('button');
  btn.type = 'button';
  const isRed = card.suit === 1 || card.suit === 3;
  const artUrl = cardArtUrl(card);
  btn.className = `card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
  btn.dataset.id = String(card.id);
  btn.dataset.category = CATEGORY_KEYS[card.category] || 'Basic';
  if (opts && opts.selected) btn.classList.add('selected');
  if (opts && opts.playable) btn.classList.add('playable');
  if (opts && opts.readonly) btn.classList.add('readonly');
  const orderIdx = opts && opts.orderIndex;
  btn.title = `${card.label || card.typeName} ${card.desc || ''}`;

  btn.innerHTML = `
    ${
      artUrl
        ? `<span class="card-art-wrap"><img class="card-art" src="${artUrl}" alt="" draggable="false" loading="lazy"></span>`
        : ''
    }
    <span class="card-corner">
      <span class="card-rank">${esc(card.rankName)}</span>
      <span class="card-suit">${esc(card.suitSymbol)}</span>
    </span>
    <span class="card-name">${esc(card.typeName)}</span>
    <span class="card-type-hint">${esc(card.categoryName)}</span>
    ${orderIdx ? `<span class="card-order">${orderIdx}</span>` : ''}
  `;
  const art = btn.querySelector('.card-art');
  if (art) art.addEventListener('error', () => btn.classList.add('art-missing'));
  return btn;
}

function renderHand() {
  const handEl = $('hand');
  handEl.innerHTML = '';
  const display = handDisplay();
  handEl.classList.toggle('readonly', display.mode === 'view' || display.mode === 'empty');

  if (!display.cards.length) {
    const empty = document.createElement('div');
    empty.className = 'hand-empty';
    if (state.replay.active) empty.textContent = '回放模式：手牌由录像重放驱动';
    else if (!state.snapshot) empty.textContent = '尚未开局';
    else if (display.mode === 'play' || display.mode === 'view') empty.textContent = '没有手牌';
    else empty.textContent = '请从上方提示中选择';
    handEl.appendChild(empty);
    return;
  }

  const { playableCards } = playableSets();
  const interactive = ['play', 'ask_card', 'ask_wuxie', 'choose_cards', 'discard', 'arrange_top'].includes(display.mode);
  const armed = display.mode === 'play' ? state.armedSkill : null;
  const armedCheck = armed ? skillCardCheck(armed) : null;

  for (const card of display.cards) {
    const selected = state.selectedCards.includes(card.id);
    const orderIdx = display.mode === 'arrange_top' ? state.arrangeTop.indexOf(card.id) + 1 : 0;
    let playable = false;
    let disabled = false;
    if (display.mode === 'play') {
      if (armed) {
        playable = armedCheck.allowed.has(card.id);
        disabled = !playable;
      } else {
        playable = playableCards.has(card.id);
      }
    }
    const el = makeCardEl(card, { selected, playable, orderIndex: orderIdx, readonly: !interactive });
    if (disabled && !selected) el.classList.add('disabled');
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
    if (interactive) {
      el.addEventListener('click', () => onCardClick(card.id, display.mode));
    } else {
      el.tabIndex = -1;
    }
    handEl.appendChild(el);
  }
}

function syncHandStates() {
  const display = handDisplay();
  const { playableCards } = playableSets();
  const armed = display.mode === 'play' ? state.armedSkill : null;
  const armedCheck = armed ? skillCardCheck(armed) : null;
  document.querySelectorAll('#hand .card').forEach((el) => {
    const id = Number(el.dataset.id);
    const selected = state.selectedCards.includes(id);
    let playable = false;
    let disabled = false;
    if (display.mode === 'play') {
      if (armed) {
        playable = armedCheck.allowed.has(id);
        disabled = !playable;
      } else {
        playable = playableCards.has(id);
      }
    }
    el.classList.toggle('selected', selected);
    el.classList.toggle('playable', playable && !selected);
    el.classList.toggle('disabled', disabled && !selected);
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
  });
}

function renderPrompt() {
  const titleEl = $('promptTitle');
  const textEl = $('promptText');
  const snap = state.snapshot;
  const pend = state.pending;

  if (state.replay.active) {
    titleEl.textContent = '录像回放';
    textEl.textContent = state.replay.paused
      ? `已暂停（第 ${state.replay.cursor} / ${state.replay.total} 步），可用“单步”逐条推进。`
      : `正在重放操作日志（第 ${state.replay.cursor} / ${state.replay.total} 步）。`;
    return;
  }
  if (!snap) {
    titleEl.textContent = '';
    textEl.textContent = '打开“设置”开始新对局，或在“录像”中导入一份 Event Sourcing 录像。';
    return;
  }
  if (snap.finished) {
    titleEl.textContent = '对局结束';
    textEl.textContent = snap.winnerText || '';
    return;
  }
  if (!pend) {
    titleEl.textContent = '';
    textEl.textContent = '';
    return;
  }
  const actor = (snap.players[pend.player] && snap.players[pend.player].generalName) || `座位 ${pend.player}`;
  const humanSeat = snap.humanSeat;
  const isHuman = humanSeat >= 0 && pend.player === humanSeat;
  titleEl.textContent = `${actor} · ${pend.title || '需要决策'}`;
  let extra = pend.prompt || '';
  if (pend.kind === 'play_action' && isHuman) {
    extra = state.armedSkill
      ? `已选择【${state.armedSkill.skillName || skillShortName(state.armedSkill)}】：完成选牌/目标后点击【确认】。`
      : '点击手牌或右下角技能按钮，再在牌桌或本人角色框点选目标，最后点击【确认】。';
  }
  if (pend.kind === 'choose_target' && isHuman) {
    extra = '在牌桌或其他角色、本人角色框上点击目标，再次点击可取消，选好后点击【确认】。';
  }
  if (!isHuman) extra = `${extra}（AI 正在决策）`.trim();
  if (pend.kind === 'arrange_top' && isHuman) {
    extra = '按点击顺序把牌放到牌堆顶（带序号）；未选的牌会按原顺序置于牌堆底。';
  }
  textEl.textContent = extra;
}

// ---------------------------------------------------------------------------
// 底部操作栏与技能栏交互
// ---------------------------------------------------------------------------

function hasSelection() {
  return (
    state.selectedCards.length > 0 ||
    state.selectedTargets.length > 0 ||
    state.arrangeTop.length > 0 ||
    Boolean(state.armedSkill)
  );
}

function clearSelection() {
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  state.armedSkill = null;
  syncSelectionUi();
}

function syncSelectionUi() {
  renderSkillBar();
  syncHandStates();
  syncSeatTargets();
  renderActions();
}

function updateActionFloat(opts) {
  const confirmBtn = $('btnConfirm');
  const cancelBtn = $('btnCancel');
  const endBtn = $('btnEndPlay');
  const hintEl = $('floatHint');
  const bar = $('actionFloat');
  confirmBtn.classList.toggle('hidden', !opts.confirmShow);
  confirmBtn.disabled = !opts.confirmEnabled;
  confirmBtn.classList.toggle('ready', Boolean(opts.confirmShow && opts.confirmEnabled));
  cancelBtn.classList.toggle('hidden', !opts.cancelShow);
  cancelBtn.disabled = !opts.cancelEnabled;
  endBtn.classList.toggle('hidden', !opts.endShow);
  endBtn.disabled = opts.endEnabled === false;
  endBtn.classList.toggle('pulse', Boolean(opts.endPulse));
  bar.classList.toggle('hidden', !(opts.confirmShow || opts.cancelShow || opts.endShow));
  if (opts.hint) {
    hintEl.textContent = opts.hint;
    hintEl.classList.remove('hidden');
    hintEl.classList.toggle('ready', Boolean(opts.ready));
  } else {
    hintEl.textContent = '';
    hintEl.classList.add('hidden');
    hintEl.classList.remove('ready');
  }
}

function targetProgressHint(info, pname) {
  const selCount = state.selectedTargets.length;
  if (info.complete) {
    const namesText = state.selectedTargets.map(pname).join('、');
    const extra = info.max > info.min && selCount < info.max ? `（还可再选 ${info.max - selCount} 名）` : '';
    return `已选择目标：${namesText}${extra} · 点击【确认】`;
  }
  if (selCount === 0) {
    return info.min <= 1 ? '请点击 1 名目标（牌桌或本人角色框）' : `请依次点击 ${info.min} 名目标（牌桌或本人角色框）`;
  }
  const remain = Math.max(0, info.min - selCount);
  if (remain > 0) return `还需选择 ${remain} 名目标（已选 ${selCount}/${info.max}）`;
  return `请选择目标（已选 ${selCount}/${info.max}）`;
}

function renderActions() {
  const contextEl = $('contextActions');
  const contextBar = $('contextBar');
  contextEl.innerHTML = '';
  contextBar.classList.add('hidden');
  updateActionFloat({ confirmShow: false, cancelShow: false, endShow: false, hint: '' });

  const pend = state.pending;
  const snap = state.snapshot;
  if (state.replay.active || !snap || snap.finished || !pend) return;

  const humanSeat = snap.humanSeat;
  const isHuman = humanSeat >= 0 && pend.player === humanSeat;
  if (!isHuman) {
    const actor = snap.players[pend.player] ? snap.players[pend.player].generalName : '';
    updateActionFloat({ hint: actor ? `等待 ${actor} 行动…` : '等待行动…' });
    return;
  }

  const pname = (seat) => (snap.players && snap.players[seat] ? snap.players[seat].generalName : `座位${seat}`);
  const addContextBtn = (cls, text, title, onClick) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = cls;
    b.textContent = text;
    if (title) b.title = title;
    b.addEventListener('click', onClick);
    contextEl.appendChild(b);
  };

  switch (pend.kind) {
    case 'play_action': {
      const matched = currentMatchedActions();
      const info = targetInfo();
      let hint = '';
      let ready = false;
      let confirmEnabled = false;
      const cancelEnabled = hasSelection();

      if (state.armedSkill) {
        const sk = state.armedSkill;
        const rc = skillCardCheck(sk);
        if (!rc.ok) {
          if (rc.min > 0) {
            const need = rc.min === rc.max ? String(rc.min) : `${rc.min}~${rc.max}`;
            hint = `请选择 ${need} 张手牌${state.selectedCards.length ? `（已选 ${state.selectedCards.length}）` : ''} · 【${sk.skillName || skillShortName(sk)}】`;
          } else {
            hint = `点击【确认】发动【${sk.skillName || skillShortName(sk)}】`;
          }
        } else if (info.active && !info.complete) {
          hint = targetProgressHint(info, pname);
        } else if (sk.conversion && !matchActionFromList(matched, state.selectedTargets)) {
          hint = '当前选择没有可执行的操作';
        } else {
          hint = info.active
            ? targetProgressHint(info, pname)
            : `点击【确认】发动【${sk.skillName || skillShortName(sk)}】`;
          ready = true;
          confirmEnabled = true;
        }
      } else if (!state.selectedCards.length) {
        hint = '点击手牌选择要使用的牌，或点击右下角技能按钮';
      } else if (!matched.length) {
        hint = '该牌当前无法使用';
      } else if (info.active) {
        if (!info.complete) {
          hint = targetProgressHint(info, pname);
        } else {
          const act = matchActionFromList(matched, state.selectedTargets);
          if (!act) {
            hint = '当前目标组合不可用';
          } else {
            hint = targetProgressHint(info, pname);
            ready = true;
            confirmEnabled = true;
          }
        }
      } else {
        const act = matchActionFromList(matched, []);
        if (!act) {
          hint = '当前选择没有可执行的操作';
        } else {
          const label = act.skillId ? `【${skillShortName(act)}】` : `【${act.cardTypeName || '牌'}】`;
          hint = `点击【确认】使用${label}`;
          ready = true;
          confirmEnabled = true;
        }
      }
      updateActionFloat({
        confirmShow: true,
        confirmEnabled,
        ready,
        cancelShow: true,
        cancelEnabled,
        endShow: pend.canEndPlay !== false,
        endEnabled: true,
        endPulse: !hasSelection() && pend.canEndPlay !== false,
        hint,
      });
      break;
    }
    case 'ask_card': {
      const methods = pend.methods || [];
      for (const m of methods) {
        addContextBtn('method-btn', m.label || `发动【${m.skillName || m.skillId}】`, m.label || '', () => {
          advance({ type: m.type || 'use_skill', skillId: m.skillId || '' });
        });
      }
      if (methods.length) contextBar.classList.remove('hidden');
      const maxCards = Math.max(1, Number(pend.maxCards) || 1);
      const req = pend.requiredCardName ? `【${pend.requiredCardName}】` : '牌';
      if (maxCards > 1) {
        const n = state.selectedCards.length;
        const ok = n >= 1 && n <= maxCards;
        updateActionFloat({
          confirmShow: true,
          confirmEnabled: ok,
          ready: ok,
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint: ok ? `已选择 ${n} 张 · 点击【确认】打出${req}` : `请选择 1~${maxCards} 张手牌打出${req}${n ? `（已选 ${n}）` : ''}`,
        });
      } else {
        const cardCount = (pend.cards || []).length;
        updateActionFloat({
          confirmShow: false,
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint: cardCount ? `点击手牌直接打出${req}` : '没有可用于响应的手牌',
        });
      }
      break;
    }
    case 'ask_wuxie': {
      const has = (pend.cards || []).length > 0;
      updateActionFloat({
        confirmShow: false,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: has ? '点击【无懈可击】立即打出，或点击【取消】放弃' : '没有可用的【无懈可击】',
      });
      break;
    }
    case 'choose_option': {
      (pend.options || []).forEach((label, idx) => {
        addContextBtn('option-btn', label, label, () => advance({ type: 'choose', option: idx }));
      });
      contextBar.classList.remove('hidden');
      updateActionFloat({
        confirmShow: false,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: '请选择一个选项',
      });
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      const n = state.selectedCards.length;
      if (minC === 1 && maxC === 1) {
        updateActionFloat({
          confirmShow: false,
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint: '点击一张牌直接选择',
        });
      } else {
        const ok = n >= minC && n <= maxC;
        updateActionFloat({
          confirmShow: true,
          confirmEnabled: ok,
          ready: ok,
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint: ok ? `已选择 ${n} 张 · 点击【确认】` : `请选择 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌（已选 ${n}）`,
        });
      }
      break;
    }
    case 'discard': {
      const minC = Number(pend.minCards) || 0;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      const n = state.selectedCards.length;
      const ok = n >= minC && n <= maxC;
      updateActionFloat({
        confirmShow: true,
        confirmEnabled: ok,
        ready: ok,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: ok ? `已选择 ${n} 张 · 点击【确认】弃置` : `请弃置 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌（已选 ${n}）`,
      });
      break;
    }
    case 'choose_target': {
      const info = targetInfo();
      updateActionFloat({
        confirmShow: true,
        confirmEnabled: info.complete,
        ready: info.complete,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: targetProgressHint(info, pname),
      });
      break;
    }
    case 'arrange_top': {
      const total = (pend.cards || []).length;
      const top = state.arrangeTop.length;
      updateActionFloat({
        confirmShow: true,
        confirmEnabled: true,
        ready: true,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: `置顶 ${top} 张 / 置底 ${total - top} 张 · 点击【确认】`,
      });
      break;
    }
    default: {
      updateActionFloat({
        confirmShow: false,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: pend.prompt || '',
      });
      break;
    }
  }
}

// ---------------------------------------------------------------------------
// 人类操作
// ---------------------------------------------------------------------------

function onSkillSlotClick(skillId) {
  const entry = (state.skillEntries || []).find((e) => e.id === skillId);
  if (!entry || !entry.usable) return;
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action' || state.replay.active) return;
  if (entry.mode === 'active' && entry.option) {
    onSkillClick(entry.option);
  } else if (entry.mode === 'viewas') {
    onViewAsSkillClick(entry);
  }
}

function onSkillClick(skill) {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action' || state.replay.active) return;
  if (state.armedSkill && !state.armedSkill.conversion && state.armedSkill.skillId === skill.skillId) {
    clearSelection();
    return;
  }
  state.armedSkill = { ...skill, conversion: false };
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  syncSelectionUi();
}

function onViewAsSkillClick(entry) {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action' || state.replay.active) return;
  if (state.armedSkill && state.armedSkill.conversion && state.armedSkill.skillId === entry.id) {
    clearSelection();
    return;
  }
  const eligible = [];
  for (const a of entry.actions || []) {
    for (const id of a.cardIds || []) {
      if (!eligible.includes(id)) eligible.push(id);
    }
  }
  state.armedSkill = {
    skillId: entry.id,
    skillName: entry.name,
    conversion: true,
    cardIds: eligible,
    minCards: 1,
    maxCards: 1,
    targetIds: [],
    minTargets: 0,
    maxTargets: 0,
    label: entry.desc || '',
    actions: entry.actions || [],
    type: 'play_card',
  };
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  syncSelectionUi();
}

function onCardClick(cardId, mode) {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;

  switch (mode) {
    case 'play': {
      if (state.armedSkill) {
        const sk = state.armedSkill;
        const rc = skillCardCheck(sk);
        if (rc.min > 0) {
          if (!rc.allowed.has(cardId)) {
            showToast('该牌不能用于此技能', 'error');
            return;
          }
          const idx = state.selectedCards.indexOf(cardId);
          if (idx >= 0) {
            state.selectedCards.splice(idx, 1);
          } else if (state.selectedCards.length >= rc.max) {
            if (rc.max <= 1) {
              state.selectedCards = [cardId];
            } else {
              showToast(`最多选择 ${rc.max} 张手牌`, 'error');
              return;
            }
          } else {
            state.selectedCards.push(cardId);
          }
          if (sk.conversion) state.selectedTargets = [];
          syncSelectionUi();
          return;
        }
        // 无需牌成本的技能：点击手牌自动转回普通出牌选择
        state.armedSkill = null;
      }
      const idx = state.selectedCards.indexOf(cardId);
      if (idx >= 0) state.selectedCards.splice(idx, 1);
      else state.selectedCards = [cardId];
      state.selectedTargets = [];
      syncSelectionUi();
      break;
    }
    case 'ask_card': {
      const maxCards = Math.max(1, Number(pend.maxCards) || 1);
      if (maxCards <= 1) {
        advance({ type: 'respond_card', cardIds: [cardId] });
        return;
      }
      toggleSelectedCard(cardId, maxCards);
      syncHandStates();
      renderActions();
      break;
    }
    case 'ask_wuxie': {
      advance({ type: 'respond_card', cardIds: [cardId] });
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      if (minC === 1 && maxC === 1) {
        advance({ type: 'choose', cardIds: [cardId] });
        return;
      }
      toggleSelectedCard(cardId, maxC);
      syncHandStates();
      renderActions();
      break;
    }
    case 'discard': {
      const maxC = Math.max(1, Number(pend.maxCards) || Number(pend.minCards) || 1);
      toggleSelectedCard(cardId, maxC);
      syncHandStates();
      renderActions();
      break;
    }
    case 'arrange_top': {
      const idx = state.arrangeTop.indexOf(cardId);
      if (idx >= 0) state.arrangeTop.splice(idx, 1);
      else state.arrangeTop.push(cardId);
      renderHand();
      renderActions();
      break;
    }
    default:
      break;
  }
}

function toggleSelectedCard(cardId, maxCount) {
  const idx = state.selectedCards.indexOf(cardId);
  if (idx >= 0) {
    state.selectedCards.splice(idx, 1);
    return;
  }
  if (state.selectedCards.length >= maxCount) {
    state.selectedCards.shift();
  }
  state.selectedCards.push(cardId);
}

function onSeatClick(seat) {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  const info = targetInfo();
  if (!info.active || !info.all.has(seat)) return;
  const sel = state.selectedTargets;
  const idx = sel.indexOf(seat);
  const isSel = idx >= 0;
  if (!isSel && !info.candidates.includes(seat)) return;

  if (isSel) {
    sel.splice(idx);
  } else {
    if (sel.length >= info.max) sel.length = 0;
    sel.push(seat);
  }
  syncSeatTargets();
  renderActions();
}

function onConfirm() {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;

  if (pend.kind === 'play_action' && state.armedSkill) {
    const sk = state.armedSkill;
    const rc = skillCardCheck(sk);
    const info = targetInfo();
    if (!rc.ok) {
      const need = rc.min === rc.max ? String(rc.min) : `${rc.min}~${rc.max}`;
      showToast(rc.min > 0 ? `请选择 ${need} 张手牌` : '当前选择不合法', 'error');
      return;
    }
    if (info.active && !info.complete) {
      showToast(`请在牌桌或本人角色框选择 ${info.min === info.max ? info.min : `${info.min}~${info.max}`} 名目标`, 'error');
      return;
    }
    if (sk.conversion) {
      const matched = currentMatchedActions();
      const act = matchActionFromList(matched, state.selectedTargets);
      if (!act) {
        showToast(info.active ? '请选择合法目标' : '当前选择没有可执行的操作', 'error');
        return;
      }
      advance({
        type: act.type || 'play_card',
        skillId: act.skillId || sk.skillId || '',
        cardIds: [...(act.cardIds || [])],
        targetIds: [...(act.targetIds || [])],
      });
      return;
    }
    advance({
      type: sk.type || 'use_skill',
      skillId: sk.skillId || '',
      cardIds: [...state.selectedCards],
      targetIds: [...state.selectedTargets],
    });
    return;
  }

  switch (pend.kind) {
    case 'play_action': {
      if (!state.selectedCards.length) {
        showToast('请先选择要使用的手牌', 'error');
        return;
      }
      const matched = currentMatchedActions();
      if (!matched.length) {
        showToast('当前选择没有可执行的操作', 'error');
        return;
      }
      const info = targetInfo();
      if (info.active && !info.complete) {
        showToast(`请在牌桌或本人角色框选择 ${info.min === info.max ? info.min : `${info.min}~${info.max}`} 名目标`, 'error');
        return;
      }
      const act = matchActionFromList(matched, state.selectedTargets);
      if (!act) {
        showToast(info.active ? '请选择合法目标' : '当前选择没有可执行的操作', 'error');
        return;
      }
      advance({
        type: act.type || 'play_card',
        skillId: act.skillId || '',
        cardIds: [...(act.cardIds || [])],
        targetIds: [...(act.targetIds || [])],
      });
      break;
    }
    case 'ask_card': {
      if (!state.selectedCards.length) {
        showToast('请先选择要打出的牌', 'error');
        return;
      }
      const maxCards = Math.max(1, Number(pend.maxCards) || 1);
      if (state.selectedCards.length > maxCards) {
        showToast(`最多选择 ${maxCards} 张牌`, 'error');
        return;
      }
      advance({ type: 'respond_card', cardIds: [...state.selectedCards] });
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      if (state.selectedCards.length < minC || state.selectedCards.length > maxC) {
        showToast(`请选择 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌`, 'error');
        return;
      }
      advance({ type: 'choose', cardIds: [...state.selectedCards] });
      break;
    }
    case 'discard': {
      const minC = Number(pend.minCards) || 0;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      if (state.selectedCards.length < minC || state.selectedCards.length > maxC) {
        showToast(`请弃置 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌`, 'error');
        return;
      }
      advance({ type: 'discard', cardIds: [...state.selectedCards] });
      break;
    }
    case 'choose_target': {
      const info = targetInfo();
      if (!info.active || !info.complete) {
        const minT = Math.max(1, Number(pend.minTargets) || 1);
        showToast(`请在牌桌或本人角色框选择 ${minT} 名目标`, 'error');
        return;
      }
      advance({ type: 'choose', targetIds: [...state.selectedTargets] });
      break;
    }
    case 'arrange_top': {
      const ids = (pend.cards || []).map((c) => c.id);
      const top = state.arrangeTop.filter((id) => ids.includes(id));
      const bottom = ids.filter((id) => !top.includes(id));
      advance({ type: 'arrange', cardIds: top, bottomIds: bottom });
      break;
    }
    default:
      break;
  }
}

function onCancel() {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  if (pend.kind === 'play_action') {
    if (hasSelection()) clearSelection();
    return;
  }
  if (pend.canCancel) {
    advance({ type: 'pass' });
    return;
  }
  if (hasSelection()) clearSelection();
}

function onEndPlay() {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  if (pend.kind !== 'play_action' || !pend.canEndPlay) return;
  state.selectedCards = [];
  state.selectedTargets = [];
  state.armedSkill = null;
  state.arrangeTop = [];
  advance({ type: 'end_play' });
}

// ---------------------------------------------------------------------------
// 录像：导出 / 导入回放 / 倍速 / 暂停 / 单步
// ---------------------------------------------------------------------------

function exportReplay() {
  if (!state.bridge) {
    showToast('模块尚未就绪', 'error');
    return;
  }
  const text = state.bridge.exportReplayJson();
  if (!text || text === 'null') {
    showToast('当前没有可导出的对局', 'error');
    return;
  }
  try {
    const blob = new Blob([text], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `sgs-replay-${state.settings.seed}-${Date.now()}.json`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 2000);
    showToast('录像已导出为 JSON 文件', 'ok');
  } catch (err) {
    showToast(`导出失败：${err && err.message ? err.message : err}`, 'error');
  }
}

function beginReplay(text) {
  if (!state.bridge) return;
  const raw = (text || '').trim();
  if (!raw) {
    showToast('请先选择录像文件或粘贴录像 JSON', 'error');
    return;
  }
  const res = parseBridge(state.bridge.replayBeginJson(raw));
  if (!res || !res.ok) {
    showToast((res && res.error) || '录像校验失败', 'error');
    return;
  }
  stopAllTimers();
  state.replay.active = true;
  state.replay.paused = false;
  state.replay.text = raw;
  state.replay.total = Number(res.total) || 0;
  state.replay.cursor = 0;
  state.eventQueue = [];
  state.lastEventAt = 0;
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  state.armedSkill = null;
  state.finishedShown = false;
  clearFlyLayer();
  clearFeed();
  closeModal('replayModal');
  closeModal('gameOverModal');
  $('replayBar').classList.remove('hidden');
  $('replaySpeedSel').value = String(state.replay.speed);
  state.snapshot = res.snapshot || parseNullable(state.bridge.snapshotJson());
  state.pending = null;
  ingestEvents();
  renderAll();
  updateReplayControls();
  scheduleReplayStep();
  showToast('录像校验通过，开始回放', 'ok');
}

function stopReplay() {
  if (!state.replay.active) return;
  clearTimeout(state.replayTimer);
  state.replayTimer = 0;
  state.replay.active = false;
  state.replay.paused = false;
  if (state.bridge) state.bridge.leaveReplay();
  $('replayBar').classList.add('hidden');
  state.eventQueue = [];
  state.lastEventAt = 0;
  state.pending = null;
  state.selectedCards = [];
  state.selectedTargets = [];
  state.arrangeTop = [];
  state.armedSkill = null;
  state.finishedShown = false;
  clearFlyLayer();
  $('centerBanner').classList.add('hidden');
  refresh();
  if (!state.snapshot) {
    showToast('回放已退出，当前没有进行中的对局', 'ok');
  } else {
    showToast('已退出回放，返回当前对局', 'ok');
  }
}

function toggleReplayPause() {
  if (!state.replay.active) return;
  state.replay.paused = !state.replay.paused;
  if (state.replay.paused) {
    clearTimeout(state.replayTimer);
    state.replayTimer = 0;
  } else {
    scheduleReplayStep();
  }
  updateReplayControls();
  renderPrompt();
}

function stepReplayOnce() {
  if (!state.replay.active) return;
  clearTimeout(state.replayTimer);
  state.replayTimer = 0;
  state.replay.paused = true;
  updateReplayControls();
  replayStepOnce();
}

function updateReplayControls() {
  if (!state.replay.active) return;
  $('replayProgress').textContent = `${state.replay.cursor} / ${state.replay.total}`;
  $('btnReplayPause').textContent = state.replay.paused ? '继续' : '暂停';
  $('btnReplayStep').disabled = false;
}

function scheduleReplayStep() {
  clearTimeout(state.replayTimer);
  state.replayTimer = 0;
  if (!state.replay.active || state.replay.paused) return;
  const snap = state.snapshot;
  if (!snap || snap.finished) {
    finishReplay();
    return;
  }
  if (state.replay.cursor >= state.replay.total) {
    finishReplay();
    return;
  }
  const backlog = state.eventQueue.length;
  const speed = Math.max(0.25, Number(state.replay.speed) || 1);
  let delay = Math.max(40, BASE_STEP_DELAY / speed);
  if (backlog > 8) delay = Math.max(delay, Math.min(400, backlog * 10));
  state.replayTimer = setTimeout(() => {
    state.replayTimer = 0;
    if (!state.replay.active || state.replay.paused) return;
    replayStepOnce();
  }, delay);
}

function replayStepOnce() {
  if (!state.replay.active || !state.bridge) return;
  const res = parseBridge(state.bridge.replayStepJson(1));
  if (!res || res.ok === false) {
    showToast((res && res.error) || '回放中断', 'error');
    state.replay.paused = true;
    updateReplayControls();
    return;
  }
  state.replay.cursor = Number(res.cursor) || 0;
  state.replay.total = Number(res.total) || 0;
  state.snapshot = res.snapshot || parseNullable(state.bridge.snapshotJson());
  state.pending = null;
  ingestEvents();
  renderAll();
  updateReplayControls();

  if (res.finished || (state.snapshot && state.snapshot.finished)) {
    finishReplay();
    return;
  }
  if (state.replay.cursor >= state.replay.total) {
    finishReplay();
    return;
  }
  scheduleReplayStep();
}

function finishReplay() {
  clearTimeout(state.replayTimer);
  state.replayTimer = 0;
  state.replay.paused = true;
  updateReplayControls();
  const snap = state.snapshot;
  const tail = snap && snap.finished && snap.winnerText ? ` · ${snap.winnerText}` : '';
  showToast(`回放结束（共 ${state.replay.cursor} / ${state.replay.total} 步）${tail}`, 'ok');
  renderPrompt();
}

// ---------------------------------------------------------------------------
// 启动
// ---------------------------------------------------------------------------

boot().catch((err) => {
  showBootModal(err);
});
