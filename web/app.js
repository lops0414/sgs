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

// 装备区武器主动 / 转化技能：由左下角武器槽点亮发动，不进入右下角武将技能栏
const WEAPON_SKILLS = { '丈八蛇矛': 'zhangba' };
const WEAPON_SKILL_IDS = new Set(Object.values(WEAPON_SKILLS));

// 对手身份猜测循环：0 未知 → 1 忠 → 2 反 → 3 内（仅保存在前端本地，新开局重置）
const GUESS_ROLES = {
  1: { cls: 'loyalist', short: '忠', full: '忠臣' },
  2: { cls: 'rebel', short: '反', full: '反贼' },
  3: { cls: 'renegade', short: '内', full: '内奸' },
};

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
const QUEUE_HOLD_MS = 1200; // 中央出牌队列停留展示时长（毫秒）
const QUEUE_FADE_MS = 350; // 停留结束后的上浮渐隐时长（毫秒）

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
  pickerSel: [],
  pickerReqId: '',
  armedSkill: null,
  guesses: {},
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
  playQueue: [],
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
  const pickerConfirm = $('btnPickerConfirm');
  if (pickerConfirm) pickerConfirm.addEventListener('click', onPickerConfirm);
  window.addEventListener('resize', () => {
    scheduleHandLayout();
    scheduleSeatLayout();
  });
  initHandLayoutObserver();
  initSeatLayoutObserver();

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
  state.guesses = {};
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
    state.pickerSel = [];
    state.pickerReqId = '';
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

// 三边自适应流式座位（左列 + 顶行 + 右列）：
//   2 人(桌上1) 顶1；3 人(桌上2) 顶2；4 人 左1顶1右1；5 人 左1顶2右1；
//   6 人 左1顶3右1；7 人 左1顶4右1；8 人 左1顶5右1。
// 本人（rel === 0）固定渲染在底部控制区右下角的角色框内。
const SEAT_PLANS = {
  1: { left: 0, top: 1, right: 0 },
  2: { left: 0, top: 2, right: 0 },
  3: { left: 1, top: 1, right: 1 },
  4: { left: 1, top: 2, right: 1 },
  5: { left: 1, top: 3, right: 1 },
  6: { left: 1, top: 4, right: 1 },
  7: { left: 1, top: 5, right: 1 },
};

function seatPlanFor(others) {
  const key = Math.max(1, Math.min(7, Number(others) || 1));
  return SEAT_PLANS[key];
}

// 其他角色在牌桌上的相对坐标（%）：由实际 DOM 位置反推，供飘字 / 技能播报等浮层定位
function layoutFor(snap, seat) {
  const layer = $('seats');
  const el = seatElFor(seat);
  if (!snap || !layer || !el) return { x: 50, y: 28 };
  const lr = layer.getBoundingClientRect();
  const sr = el.getBoundingClientRect();
  if (!lr.width || !lr.height || !sr.width) return { x: 50, y: 28 };
  return {
    x: ((sr.left + sr.width / 2 - lr.left) / lr.width) * 100,
    y: ((sr.top + sr.height / 2 - lr.top) / lr.height) * 100,
  };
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
      if (ev.value > 0) {
        spawnFloat(ev.player, `摸 ${ev.value}`, 'draw');
        spawnDrawFx(ev.player, ev.value);
      }
      break;
    case 'gain':
      spawnGainFx(ev);
      break;
    case 'discard':
      spawnDiscardFx(ev);
      break;
    case 'skill':
      spawnSkillCallout(ev.player, skillNameFromEvent(ev));
      break;
    case 'use_card':
      enqueueEventCard(ev);
      break;
    case 'respond_card':
      enqueueEventCard(ev);
      break;
    case 'wuxie':
      enqueueEventCard(ev);
      break;
    case 'turn_start':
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
  const queue = $('playQueue');
  if (queue) queue.innerHTML = '';
  for (const entry of state.playQueue) {
    if (entry && entry.timer) clearTimeout(entry.timer);
  }
  state.playQueue = [];
  const fx = $('fxLayer');
  if (fx) fx.innerHTML = '';
}

function viewportRect(el) {
  if (!el) return null;
  const r = el.getBoundingClientRect();
  if (!r.width && !r.height) return null;
  return r;
}

function seatAnchor(seat) {
  const r = viewportRect(seatElFor(seat));
  if (r) return { x: r.left + r.width / 2, y: r.top + r.height / 2 };
  return { x: window.innerWidth / 2, y: window.innerHeight / 2 };
}

function handAnchor() {
  const r = viewportRect($('hand') || $('handZone'));
  if (r) return { x: r.left + r.width / 2, y: r.top + r.height * 0.5 };
  return { x: window.innerWidth / 2, y: window.innerHeight - 120 };
}

// 摸牌 / 获得牌的目的地：本人落到底部手牌区，其他角色落到各自角色框中心
function receiveAnchor(seat) {
  const snap = state.snapshot;
  if (snap && snap.humanSeat >= 0 && seat === snap.humanSeat) return handAnchor();
  return seatAnchor(seat);
}

function deckAnchor() {
  const el = document.querySelector('#hudDeckWrap .hud-deck-icon') || $('hudDeckWrap');
  const r = viewportRect(el);
  if (r) return { x: r.left + r.width / 2, y: r.top + r.height / 2 };
  return { x: window.innerWidth - 70, y: 70 };
}

function centerAnchor() {
  const r = viewportRect($('centerStage') || $('table'));
  if (r) return { x: r.left + r.width / 2, y: r.top + r.height / 2 };
  return { x: window.innerWidth / 2, y: window.innerHeight * 0.4 };
}

// 通用牌背飞行（摸牌 / 获得牌）：挂在顶层 #fxLayer，仅动画 transform / opacity
function spawnCardBacks(from, to, count, opts) {
  const layer = $('fxLayer');
  if (!layer || !from || !to) return;
  const cfg = opts || {};
  const n = Math.max(1, Math.min(4, Number(count) || 1));
  const duration = cfg.duration || 430;
  const stagger = cfg.stagger == null ? 60 : cfg.stagger;
  const spread = cfg.spread == null ? 8 : cfg.spread;
  const fan = cfg.fan == null ? 9 : cfg.fan;
  const s0 = cfg.scaleFrom == null ? 0.56 : cfg.scaleFrom;
  const s1 = cfg.scaleTo == null ? 0.64 : cfg.scaleTo;
  const sEnd = cfg.scaleEnd == null ? 0.48 : cfg.scaleEnd;
  const lift = cfg.lift == null ? 10 : cfg.lift;
  for (let i = 0; i < n; i += 1) {
    const el = document.createElement('div');
    el.className = 'fx-card-back' + (cfg.self ? ' fx-self' : '');
    layer.appendChild(el);
    const bw = el.offsetWidth || 34;
    const bh = el.offsetHeight || 48;
    const off = i - (n - 1) / 2;
    const x0 = from.x - bw / 2 + off * 2;
    const y0 = from.y - bh / 2 + off * 2;
    const dx = to.x - bw / 2 - x0 + off * spread;
    const dy = to.y - bh / 2 - y0 + Math.abs(off) * 3;
    const x1 = x0 + dx;
    const y1 = y0 + dy;
    const rotMid = (off * 4).toFixed(1);
    const rotEnd = (off * 6).toFixed(1);
    el.style.transform = `translate3d(${x0.toFixed(1)}px, ${y0.toFixed(1)}px, 0) scale(${s0})`;
    el.style.opacity = '0';
    const anim = el.animate(
      [
        { transform: `translate3d(${x0.toFixed(1)}px, ${y0.toFixed(1)}px, 0) scale(${s0})`, opacity: 0 },
        {
          transform: `translate3d(${(x0 + dx * 0.45 + off * fan).toFixed(1)}px, ${(y0 + dy * 0.38 - lift).toFixed(1)}px, 0) scale(1) rotate(${rotMid}deg)`,
          opacity: 1,
          offset: 0.45,
        },
        {
          transform: `translate3d(${x1.toFixed(1)}px, ${y1.toFixed(1)}px, 0) scale(${s1}) rotate(${rotEnd}deg)`,
          opacity: 0.92,
          offset: 0.88,
        },
        {
          transform: `translate3d(${x1.toFixed(1)}px, ${y1.toFixed(1)}px, 0) scale(${sEnd}) rotate(${rotEnd}deg)`,
          opacity: 0,
        },
      ],
      { duration, delay: i * stagger, easing: 'cubic-bezier(0.22, 0.9, 0.3, 1)', fill: 'backwards' }
    );
    const cleanup = () => el.remove();
    anim.onfinish = cleanup;
    anim.oncancel = cleanup;
  }
}

// 摸牌动画：对手落向角色框，本人落向底部手牌区中心（牌背略大 + 金色光晕 + 最多 4 张错峰）
function spawnDrawFx(seat, count) {
  const snap = state.snapshot;
  const isSelf = Boolean(snap && snap.humanSeat >= 0 && seat === snap.humanSeat);
  spawnCardBacks(deckAnchor(), receiveAnchor(seat), count, {
    duration: isSelf ? 500 : 440,
    stagger: isSelf ? 75 : 60,
    spread: isSelf ? 10 : 7,
    self: isSelf,
    scaleFrom: isSelf ? 0.74 : 0.56,
    scaleTo: isSelf ? 0.86 : 0.64,
    scaleEnd: isSelf ? 0.62 : 0.48,
    lift: isSelf ? 14 : 10,
  });
}

function spawnGainFx(ev) {
  const snap = state.snapshot;
  if (!snap) return;
  const taker = ev.player;
  if (taker < 0 || taker >= snap.playerCount) return;
  // 从事件文本里解析被拿牌的角色（"A 获得了 B 的 …"）；无法确定来源时从牌桌中央飞出
  let fromSeat = -1;
  const text = String(ev.text || '');
  const players = snap.players || [];
  const m = text.match(/获得了\s*(.+?)\s*的/);
  if (m) {
    const src = players.find((p) => p && p.seat !== taker && p.generalName === m[1]);
    if (src) fromSeat = src.seat;
  }
  const count = Math.max(1, Number(ev.value) || (Array.isArray(ev.cardIds) ? ev.cardIds.length : 1) || 1);
  const from = fromSeat >= 0 ? seatAnchor(fromSeat) : centerAnchor();
  const isSelf = Boolean(snap.humanSeat >= 0 && taker === snap.humanSeat);
  spawnCardBacks(from, receiveAnchor(taker), count, {
    duration: isSelf ? 500 : 460,
    stagger: isSelf ? 80 : 70,
    spread: isSelf ? 12 : 10,
    self: isSelf,
    scaleFrom: isSelf ? 0.74 : 0.56,
    scaleTo: isSelf ? 0.86 : 0.64,
    scaleEnd: isSelf ? 0.62 : 0.48,
    lift: isSelf ? 14 : 10,
  });
}

// 把事件里的牌解析为实体卡牌信息（花色点数取实体牌，牌名/类别取生效的虚拟牌）
function eventCardInfo(ev) {
  const pid = ev.cardId >= 0 ? ev.cardId : (Array.isArray(ev.cardIds) && ev.cardIds.length ? ev.cardIds[0] : -1);
  const base = cardInfoById(pid);
  const typeName = ev.cardTypeName || (base && base.typeName) || '';
  const meta = typeName ? state.metaIndex.cardByName.get(typeName) || null : null;
  return {
    id: pid,
    typeName: typeName || (base && base.typeName) || '牌',
    suit: base ? base.suit : undefined,
    suitSymbol: base ? base.suitSymbol : '',
    rankName: base ? base.rankName : '',
    category: meta ? meta.category : (base ? base.category : undefined),
    categoryName: meta ? meta.categoryName : (base ? base.categoryName : ''),
    label: base ? base.label : typeName,
    desc: base ? base.desc : '',
  };
}

// 统一的实体卡牌内部 HTML：真实卡牌插画 + 左上角 DOM 花色点数角标（红/黑分明）+ 底部牌名
function cardFaceHtml(card, opts) {
  const o = opts || {};
  const artUrl = cardArtUrl(card);
  const corner =
    `<span class="card-corner"><span class="card-rank">${esc(card.rankName || '')}</span>` +
    `<span class="card-suit">${esc(card.suitSymbol || '')}</span></span>`;
  return (
    (artUrl
      ? `<span class="card-art-wrap"><img class="card-art" src="${artUrl}" alt="" draggable="false"${o.lazy ? ' loading="lazy"' : ''}></span>`
      : '') +
    corner +
    `<span class="card-name">${esc(card.typeName || '牌')}</span>` +
    `<span class="card-type-hint">${esc(o.typeHint || card.categoryName || '牌')}</span>` +
    (o.orderIndex ? `<span class="card-order">${o.orderIndex}</span>` : '') +
    (o.badge ? `<span class="card-badge">${esc(o.badge)}</span>` : '')
  );
}

function makeEntityCardEl(card, opts) {
  const o = opts || {};
  const isRed = card.suit === 1 || card.suit === 3;
  const artUrl = cardArtUrl(card);
  const el = document.createElement('div');
  el.className = `card played-card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}${o.kind === 'discard' ? ' discard-card' : ''}`;
  if (CATEGORY_KEYS[card.category]) el.dataset.category = CATEGORY_KEYS[card.category];
  el.title = card.label || card.typeName || '';
  el.innerHTML = cardFaceHtml(card, { typeHint: o.typeHint, badge: o.badge });
  const art = el.querySelector('.card-art');
  if (art) art.addEventListener('error', () => el.classList.add('art-missing'));
  return el;
}

function queueSlotWidth() {
  const cs = getComputedStyle(document.documentElement);
  const v = parseFloat(cs.getPropertyValue('--queue-w'));
  return Number.isFinite(v) && v > 0 ? v : 76;
}

function queueMax() {
  const queue = $('playQueue');
  const avail = Math.max(1, (queue ? queue.clientWidth : 600) - 12);
  const gap = 8;
  const w = queueSlotWidth();
  return Math.max(1, Math.min(6, Math.floor((avail + gap) / (w + gap))));
}

// FLIP：队列成员位置变化时仅用 transform 平滑补间，不触发布局重排
function flipQueueSlots(prev) {
  for (const p of prev || []) {
    const el = p.el;
    if (!el || !el.isConnected) continue;
    el.getAnimations().forEach((a) => a.cancel());
    const nr = el.getBoundingClientRect();
    const dx = p.left - nr.left;
    if (Math.abs(dx) < 0.5) continue;
    const anim = el.animate(
      [{ transform: `translate3d(${dx.toFixed(2)}px, 0, 0)` }, { transform: 'translate3d(0, 0, 0)' }],
      { duration: 240, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' }
    );
    anim.id = 'queue-shift';
  }
}

function finishQueueEntry(entry) {
  if (!entry) return;
  if (entry.timer) clearTimeout(entry.timer);
  const idx = state.playQueue.indexOf(entry);
  if (idx >= 0) state.playQueue.splice(idx, 1);
  const queue = $('playQueue');
  if (!queue || !entry.slot || !entry.slot.isConnected) return;
  const prev = Array.from(queue.children)
    .filter((el) => el !== entry.slot)
    .map((el) => ({ el, left: el.getBoundingClientRect().left }));
  entry.slot.remove();
  flipQueueSlots(prev);
}

// 中央出牌队列：实体卡牌从出牌者角色框中心飞入队列 → 停留 1.2s → 上浮渐隐 350ms
function enqueueEntityCard(opts) {
  const snap = state.snapshot;
  const queue = $('playQueue');
  if (!snap || !queue || !opts || !opts.card) return;
  const limit = queueMax();
  while (queue.children.length >= limit) {
    const oldest = state.playQueue.shift();
    if (oldest) {
      if (oldest.timer) clearTimeout(oldest.timer);
      if (oldest.slot && oldest.slot.isConnected) oldest.slot.remove();
    }
  }
  const prev = Array.from(queue.children).map((el) => ({ el, left: el.getBoundingClientRect().left }));

  const slot = document.createElement('div');
  slot.className = 'queue-slot';
  const el = makeEntityCardEl(opts.card, { kind: opts.kind, badge: opts.badge });
  slot.appendChild(el);
  queue.appendChild(slot);
  flipQueueSlots(prev);

  const sr = slot.getBoundingClientRect();
  const fromSeat = Number.isInteger(opts.fromSeat) ? opts.fromSeat : -1;
  const from = fromSeat >= 0 ? seatAnchor(fromSeat) : { x: sr.left + sr.width / 2, y: sr.top - 46 };
  const dx = from.x - (sr.left + sr.width / 2);
  const dy = from.y - (sr.top + sr.height / 2);

  el.style.transform = `translate3d(${dx.toFixed(1)}px, ${dy.toFixed(1)}px, 0) scale(0.62)`;
  el.style.opacity = '0';

  const entry = { slot, el, timer: 0 };
  state.playQueue.push(entry);

  const fade = () => {
    if (!slot.isConnected) return;
    const out = el.animate(
      [
        { transform: 'translate3d(0, 0, 0) scale(1)', opacity: 1 },
        { transform: 'translate3d(0, -12px, 0) scale(0.9)', opacity: 0 },
      ],
      { duration: QUEUE_FADE_MS, easing: 'cubic-bezier(0.4, 0, 0.2, 1)', fill: 'forwards' }
    );
    const done = () => finishQueueEntry(entry);
    out.onfinish = done;
    out.oncancel = done;
  };

  const fly = el.animate(
    [
      { transform: `translate3d(${dx.toFixed(1)}px, ${dy.toFixed(1)}px, 0) scale(0.62)`, opacity: 0 },
      { transform: 'translate3d(0, 0, 0) scale(1)', opacity: 1 },
    ],
    { duration: 250, easing: 'cubic-bezier(0.22, 1, 0.36, 1)', fill: 'both' }
  );
  fly.onfinish = () => {
    el.style.transform = 'translate3d(0, 0, 0) scale(1)';
    el.style.opacity = '1';
    fly.cancel();
    entry.timer = setTimeout(fade, QUEUE_HOLD_MS);
  };
}

function enqueueEventCard(ev) {
  enqueueEntityCard({ card: eventCardInfo(ev), fromSeat: ev.player, kind: 'played' });
}

function spawnDiscardFx(ev) {
  const snap = state.snapshot;
  if (!snap) return;
  const seat = ev.player;
  if (seat < 0 || seat >= snap.playerCount) return;
  const ids = [];
  if (Array.isArray(ev.cardIds)) {
    for (const id of ev.cardIds) if (id >= 0) ids.push(id);
  }
  if (!ids.length && ev.cardId >= 0) ids.push(ev.cardId);
  if (!ids.length) ids.push(-1);
  ids.slice(0, 4).forEach((id, i) => {
    const base = cardInfoById(id);
    const card = base || {
      id,
      typeName: ev.cardTypeName || '牌',
      suit: undefined,
      suitSymbol: '',
      rankName: '',
      category: undefined,
      categoryName: '',
    };
    setTimeout(() => {
      if (!state.snapshot || state.replay.active) return;
      enqueueEntityCard({ card, fromSeat: seat, kind: 'discard', badge: '弃' });
    }, i * 65);
  });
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
      { opacity: 0, transform: 'translate3d(0, 6px, 0) scale(0.94)' },
      { opacity: 1, transform: 'translate3d(0, 0, 0) scale(1)', offset: 0.16 },
      { opacity: 1, transform: 'translate3d(0, 0, 0) scale(1)', offset: 0.76 },
      { opacity: 0, transform: 'translate3d(0, -6px, 0) scale(0.97)' },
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
  renderPicker();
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

// 未知身份的对手右上角为可点击「猜测」按钮；已明置 / 阵亡 / 本人 / 终局显示真实身份且不可修改
function guessRoleHtml(seat, g) {
  const info = GUESS_ROLES[g];
  if (info) {
    return (
      `<button type="button" class="seat-role guess g-${info.cls}" data-guess-seat="${seat}"` +
      ` title="点击切换身份猜测（当前：${info.full}）" aria-label="身份猜测：${info.full}，点击切换">` +
      `${info.short}<i class="guess-mark" aria-hidden="true">猜</i></button>`
    );
  }
  return (
    `<button type="button" class="seat-role guess g-unknown" data-guess-seat="${seat}"` +
    ` title="未知身份 · 点击标记猜测（忠 / 反 / 内）" aria-label="身份未知，点击标记猜测">未知</button>`
  );
}

function roleText(p, snap, humanSeat) {
  if (p.roleRevealed || p.seat === humanSeat || !p.alive || snap.finished) {
    return `<span class="seat-role ${ROLE_CLASS[p.role] || ''}">${esc(p.roleName)}</span>`;
  }
  return guessRoleHtml(p.seat, Number(state.guesses[p.seat]) || 0);
}

function cycleGuess(seat) {
  const snap = state.snapshot;
  const p = snap && snap.players ? snap.players[seat] : null;
  if (!p || !snap || state.replay.active) return;
  if (seat === snap.humanSeat || !p.alive || p.roleRevealed || snap.finished) return;
  const next = ((Number(state.guesses[seat]) || 0) + 1) % 4;
  if (next === 0) delete state.guesses[seat];
  else state.guesses[seat] = next;
  const el = document.querySelector(`.seat[data-seat="${seat}"] .seat-role`);
  if (el) el.outerHTML = guessRoleHtml(seat, next);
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

const PHASE_KEYS = ['start', 'judge', 'draw', 'play', 'discard', 'end', 'finish'];

function phaseInfo(snap) {
  if (!snap || snap.finished || state.replay.active) return null;
  const idx = Number(snap.phase);
  const key = Number.isInteger(idx) && idx >= 0 && idx < PHASE_KEYS.length ? PHASE_KEYS[idx] : 'play';
  return { key, name: snap.phaseName || '出牌阶段', seat: snap.currentPlayer };
}

function phaseChipHtml(p, snap) {
  const info = phaseInfo(snap);
  if (!info || !p || !p.alive || p.seat !== info.seat) return '';
  return `<div class="seat-phase" data-phase="${info.key}" role="status">${esc(info.name)}</div>`;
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
  if (!p.alive) flags.push('<span class="seat-flag dead-flag">阵亡</span>');
  const rangeChip =
    p.alive && Number(p.attackRange) > 1
      ? `<span class="seat-range" title="攻击范围 ${p.attackRange}">攻 ${p.attackRange}</span>`
      : '';

  return `
    <div class="seat-card">
      <img class="seat-art" alt="" draggable="false" loading="lazy">
      <div class="seat-scrim" aria-hidden="true"></div>
      <div class="seat-head">
        <span class="kingdom ${kg}">${esc(p.kingdomName)}</span>
        <span class="seat-name" title="${esc(p.generalName)} · ${esc(p.title)}">${esc(p.generalName)}</span>
      </div>
      ${roleText(p, snap, humanSeat)}
      <div class="seat-hp">${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span>${rangeChip}</div>
      ${skills ? `<div class="seat-skills">${skills}</div>` : ''}
      ${equips ? `<div class="seat-equips">${equips}</div>` : ''}
    </div>
    <div class="hand-count" title="手牌 ${p.handCount} 张" aria-label="手牌 ${p.handCount} 张">${handCountHtml(p.handCount)}</div>
    ${phaseChipHtml(p, snap)}
    ${judges ? `<div class="seat-judge-badges">${judges}</div>` : ''}
    <div class="seat-badges">${flags.join('')}</div>
    <span class="seat-flash" aria-hidden="true"></span>
    <span class="target-check" aria-hidden="true"></span>`;
}

function handCountHtml(n) {
  return `<span class="hc-icon" aria-hidden="true"></span><strong class="hc-num">${esc(n == null ? 0 : n)}</strong>`;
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

// 识别“选项即角色座位”的 SelectOption（遗计分牌、流离转移目标等）：
// optionCards 与 options 等长、每项都是存活的座位号且选项文字包含该武将名。
// 命中后不再渲染任何“武将名按钮”，统一映射为牌桌 / 本人角色框直接点选。
function seatOptionList(pend) {
  if (!pend || pend.kind !== 'choose_option') return null;
  const snap = state.snapshot;
  const opts = pend.options || [];
  const oc = pend.optionCards || [];
  if (!snap || !opts.length || oc.length !== opts.length) return null;
  const out = [];
  const seen = new Set();
  for (let i = 0; i < oc.length; i += 1) {
    const seat = Number(oc[i]);
    if (!Number.isInteger(seat) || seat < 0 || seat >= snap.playerCount) return null;
    const p = snap.players && snap.players[seat];
    if (!p || !p.alive) return null;
    const label = String(opts[i] || '');
    if (!label.includes(p.generalName)) return null;
    if (seen.has(seat)) return null;
    seen.add(seat);
    out.push({ index: i, seat, label });
  }
  return out;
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
  if (pend.kind === 'choose_option') {
    const list = seatOptionList(pend);
    if (!list) return inactive;
    const info = freeTargetInfo(list.map((o) => o.seat), 1, 1, sel);
    info.optionMode = true;
    return info;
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
  // 武器主动 / 转化技能不进入右下角武将技能栏：统一由左下角装备区武器槽点亮发动
  return entries.filter((e) => e.kind !== 'weapon' && !WEAPON_SKILL_IDS.has(e.id));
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

function seatRelIndex(seat, humanSeat, n) {
  return ((seat - humanSeat) % n + n) % n;
}

// 依据牌桌可用宽高计算角色框宽度：顶行 3~5 人 + 两侧列永不重叠，且给中央出牌区与 HUD 留白
function computeSeatWidth(others) {
  const layer = $('seats');
  if (!layer) return 0;
  const plan = seatPlanFor(others);
  const W = layer.clientWidth;
  const H = layer.clientHeight;
  if (!W || !H) return 0;
  const cs = getComputedStyle(layer);
  const padL = parseFloat(cs.paddingLeft) || 0;
  const padR = parseFloat(cs.paddingRight) || 0;
  const padT = parseFloat(cs.paddingTop) || 0;
  const padB = parseFloat(cs.paddingBottom) || 0;
  const colGap = parseFloat(cs.columnGap) || 0;
  const rowGap = parseFloat(cs.rowGap) || 0;
  const vw = window.innerWidth || 1440;
  const compact = others >= 5;
  // 基础上限与需求一致：一至五人 clamp(115px, 10vw, 148px)；六至八人 clamp(92px, 8.2vw, 124px)
  const cssCap = compact
    ? Math.min(124, Math.max(92, vw * 0.082))
    : Math.min(148, Math.max(115, vw * 0.1));
  const sideCols = (plan.left ? 1 : 0) + (plan.right ? 1 : 0);
  const topCount = Math.max(1, plan.top || 1);
  const topGap = Math.max(8, Math.min(18, vw * 0.012));
  const availW = W - padL - padR - sideCols * colGap;
  const fitW = (availW - (topCount - 1) * topGap) / (topCount + sideCols);
  const availH = H - padT - padB;
  // 顶行高度（3/4 比例）+ 下方阶段胶囊不超过可用高度的 46%，给中央出牌区留白
  const topMaxH = Math.max(96, availH * 0.46);
  const fitH = topMaxH / (4 / 3);
  const sideMaxH = Math.max(96, availH - topMaxH - rowGap - 24);
  const fitHSide = sideMaxH / (4 / 3);
  const w = Math.max(44, Math.min(cssCap, fitW, fitH, fitHSide));
  return Math.floor(w * 10) / 10;
}

function applySeatSizing(others) {
  const layer = $('seats');
  if (!layer) return;
  const w = computeSeatWidth(others);
  if (w > 0) layer.style.setProperty('--seat-w', `${w}px`);
  layer.classList.toggle('compact', others >= 5);
}

let seatLayoutRaf = 0;
let seatResizeObserver = null;

function scheduleSeatLayout() {
  if (seatLayoutRaf) return;
  seatLayoutRaf = requestAnimationFrame(() => {
    seatLayoutRaf = 0;
    const snap = state.snapshot;
    if (!snap) return;
    const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : -1;
    const total = snap.playerCount || (snap.players ? snap.players.length : 0) || 1;
    applySeatSizing(Math.max(0, total - (humanSeat >= 0 ? 1 : 0)));
  });
}

function initSeatLayoutObserver() {
  const host = $('seats');
  if (!host || seatResizeObserver || typeof ResizeObserver !== 'function') return;
  seatResizeObserver = new ResizeObserver(() => scheduleSeatLayout());
  seatResizeObserver.observe(host);
}

function createSeatEl(p, snap, humanSeat) {
  const el = document.createElement('div');
  el.className = 'seat';
  el.dataset.seat = String(p.seat);
  if (p.isCurrent && p.alive && !snap.finished) el.classList.add('current');
  if (!p.alive) el.classList.add('dead');
  if (p.alive && p.hp <= 1) el.classList.add('low-hp');
  const artUrl = generalArtUrl(p.generalId);
  if (!artUrl) el.classList.add('no-art');
  el.innerHTML = seatHtml(p, snap, humanSeat);
  const art = el.querySelector('.seat-art');
  if (art) {
    if (artUrl) {
      art.src = artUrl;
      art.addEventListener('error', () => el.classList.add('no-art'));
    } else {
      el.classList.add('no-art');
    }
  }
  el.addEventListener('click', (ev) => {
    const t = ev.target;
    if (t && t.closest) {
      // 身份猜测按钮优先：切换猜测，不触发目标选择
      if (t.closest('.seat-role.guess')) {
        ev.stopPropagation();
        cycleGuess(p.seat);
        return;
      }
      if (t.closest('.skill-chip, .judge-badge')) return;
    }
    onSeatClick(p.seat);
  });
  return el;
}

function renderSeats() {
  const layer = $('seats');
  const topZone = $('seatTop');
  const leftZone = $('seatLeft');
  const rightZone = $('seatRight');
  if (!layer || !topZone || !leftZone || !rightZone) return;
  topZone.innerHTML = '';
  leftZone.innerHTML = '';
  rightZone.innerHTML = '';
  const snap = state.snapshot;
  if (!snap) {
    layer.style.removeProperty('--seat-w');
    layer.classList.remove('compact');
    return;
  }
  const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : -1;
  const n = snap.playerCount || (snap.players ? snap.players.length : 0) || 1;
  // 其他角色按相对座次（本人下家起顺时针绕桌）排序，再按 左 / 顶 / 右 三边流式分区
  const others = (snap.players || [])
    .filter((p) => p && p.seat !== humanSeat)
    .sort((a, b) => seatRelIndex(a.seat, humanSeat, n) - seatRelIndex(b.seat, humanSeat, n));
  const plan = seatPlanFor(others.length);
  const leftList = plan.left ? others.slice(0, plan.left) : [];
  const rightList = plan.right ? others.slice(others.length - plan.right) : [];
  const topList = others.slice(plan.left, others.length - plan.right);
  const place = (list, zone) => {
    for (const p of list) zone.appendChild(createSeatEl(p, snap, humanSeat));
  };
  place(leftList, leftZone);
  place(topList, topZone);
  place(rightList, rightZone);
  applySeatSizing(others.length);
  scheduleSeatLayout();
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
    const inner =
      `<span class="slot-label">${slot.label}</span>` +
      `<span class="slot-card">${esc(card.typeName || '')}</span>` +
      `<span class="slot-meta">${esc(card.suitSymbol || '')}${esc(card.rankName || '')}</span>`;
    if (slot.key === 'weapon') {
      const info = weaponSkillInfo(card);
      if (info) {
        const cls = `self-equip filled weapon${info.usable ? ' usable' : ''}${info.active ? ' active' : ''}`;
        const stateText = info.active
          ? '已选中 · 请选择手牌与目标后点击【确认】，再次点击武器槽或【取消】退出'
          : info.usable
            ? '可发动 · 点击武器槽发动技能'
            : '当前不可发动 / 非当前时机';
        return (
          `<button type="button" class="${cls}" data-weapon-skill="${esc(info.id)}"` +
          ` data-tip-title="${esc(card.typeName || '武器')}" data-tip-desc="${esc(info.desc || '')}"` +
          ` data-tip-state="${esc(stateText)}" data-tip-state-locked="${info.usable ? '0' : '1'}"` +
          ` aria-pressed="${info.active ? 'true' : 'false'}" title="${esc(card.label || label)}">${inner}</button>`
        );
      }
    }
    return `<div class="self-equip filled ${slot.key}" title="${esc(card.label || label)}">${inner}</div>`;
  }).join('');
  // 武器槽点击：进入武器技能交互流程（再次点击或点取消退出）
  equipsEl.querySelectorAll('[data-weapon-skill]').forEach((btn) => {
    btn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      onWeaponSlotClick(btn.dataset.weaponSkill || '');
    });
  });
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
    const emptyHand = $('selfHand');
    if (emptyHand) {
      emptyHand.innerHTML = '';
      emptyHand.removeAttribute('title');
      emptyHand.removeAttribute('aria-label');
    }
    const emptyPhase = $('selfPhase');
    if (emptyPhase) emptyPhase.classList.add('hidden');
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
  const rangeChip =
    p.alive && Number(p.attackRange) > 1
      ? `<span class="seat-range" title="攻击范围 ${p.attackRange}">攻 ${p.attackRange}</span>`
      : '';
  $('selfHp').innerHTML = `${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span>${rangeChip}`;
  const handEl = $('selfHand');
  if (handEl) {
    handEl.innerHTML = handCountHtml(p.handCount);
    const tip = `手牌 ${p.handCount} 张`;
    handEl.title = tip;
    handEl.setAttribute('aria-label', tip);
  }
  const phaseEl = $('selfPhase');
  if (phaseEl) {
    const info = phaseInfo(snap);
    const showPhase = Boolean(info && p.alive && p.seat === info.seat);
    phaseEl.classList.toggle('hidden', !showPhase);
    if (showPhase) {
      phaseEl.dataset.phase = info.key;
      phaseEl.textContent = info.name;
    }
  }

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

function isRedCard(card) {
  return Boolean(card && (card.suit === 1 || card.suit === 3));
}

// 展示牌（五谷丰登 / 遗计观看等）：实体卡牌，不再使用文字小胶囊
function fillRevealRow(rowEl, list) {
  if (!rowEl) return;
  rowEl.innerHTML = '';
  for (const c of list || []) {
    const el = document.createElement('div');
    el.className = `card reveal-card ${isRedCard(c) ? 'red' : 'black'}`;
    if (cardArtUrl(c)) el.classList.add('has-art');
    if (CATEGORY_KEYS[c.category]) el.dataset.category = CATEGORY_KEYS[c.category];
    el.title = `${c.label || c.typeName || ''} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
    el.innerHTML = cardFaceHtml(c, {});
    const art = el.querySelector('.card-art');
    if (art) art.addEventListener('error', () => el.classList.add('art-missing'));
    rowEl.appendChild(el);
  }
}

function renderCenter() {
  const snap = state.snapshot;
  const revealedEl = $('revealedRow');
  const tableEl = $('tableCardsRow');
  if (!revealedEl || !tableEl) return;
  if (!snap) {
    fillRevealRow(revealedEl, []);
    fillRevealRow(tableEl, []);
    return;
  }
  fillRevealRow(revealedEl, snap.revealedCards || []);
  fillRevealRow(tableEl, snap.tableCards || []);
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

// 手牌区永远按固定顺序渲染本人完整手牌（selfPlayer.visible_hand）：任何响应阶段都不隐藏、
// 不移除其余手牌，避免手牌跳动丢失位置感；不满足当前请求条件的牌仅变灰（.card-disabled）。
function handDisplay() {
  const pend = state.pending;
  const snap = state.snapshot;
  const hand = humanHand();
  if (state.replay.active || !snap) return { cards: [], mode: 'empty', allowed: null, interactive: false };
  const base = { cards: hand, allowed: null, interactive: false };
  if (!pend || !isHumanPending()) return { ...base, mode: 'view' };
  if (pend.kind === 'play_action') return { ...base, mode: 'play', interactive: true };
  if (pend.kind === 'ask_card') {
    const maxCards = Math.max(1, Number(pend.maxCards) || 1);
    // 单张响应（杀/闪/桃/无懈等）仅候选牌可用；丈八蛇矛等允许两张组合时全部手牌可选
    const allowed = maxCards > 1 ? null : new Set((pend.cards || []).map((c) => c.id));
    return { ...base, mode: 'ask_card', allowed, interactive: true };
  }
  if (pend.kind === 'ask_wuxie') {
    return { ...base, mode: 'ask_wuxie', allowed: new Set((pend.cards || []).map((c) => c.id)), interactive: true };
  }
  if (pend.kind === 'choose_cards' || pend.kind === 'discard' || pend.kind === 'arrange_top') {
    // 五谷丰登选牌 / 观星排序由牌桌中央实体卡牌浮层处理，底部照常完整展示手牌（静默）
    if (pickerSpec(pend)) return { ...base, mode: 'view' };
    if (pend.kind === 'discard') return { ...base, mode: 'discard', interactive: true };
    return { ...base, mode: pend.kind, allowed: new Set((pend.cards || []).map((c) => c.id)), interactive: true };
  }
  return { ...base, mode: 'view' };
}

function handCardState(cardId, display) {
  if (!display || !display.interactive) return { playable: false, disabled: false };
  if (display.mode === 'play') {
    const armed = state.armedSkill;
    if (armed) {
      const ok = skillCardCheck(armed).allowed.has(cardId);
      return { playable: ok, disabled: !ok };
    }
    const ok = playableSets().playableCards.has(cardId);
    return { playable: ok, disabled: !ok };
  }
  if (display.mode === 'discard') return { playable: true, disabled: false };
  if (display.allowed) {
    const ok = display.allowed.has(cardId);
    return { playable: ok, disabled: !ok };
  }
  return { playable: true, disabled: false };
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
  const isRed = isRedCard(card);
  const artUrl = cardArtUrl(card);
  btn.className = `card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
  btn.dataset.id = String(card.id);
  if (CATEGORY_KEYS[card.category]) btn.dataset.category = CATEGORY_KEYS[card.category];
  if (opts && opts.selected) btn.classList.add('selected');
  if (opts && opts.playable) btn.classList.add('playable');
  if (opts && opts.readonly) btn.classList.add('readonly');
  const orderIdx = opts && opts.orderIndex;
  btn.title = `${card.label || card.typeName} ${card.desc || ''}`;
  btn.innerHTML = cardFaceHtml(card, { orderIndex: orderIdx, lazy: true });
  const art = btn.querySelector('.card-art');
  if (art) art.addEventListener('error', () => btn.classList.add('art-missing'));
  return btn;
}

let handLayoutRaf = 0;
let handResizeObserver = null;

function scheduleHandLayout() {
  if (handLayoutRaf) return;
  handLayoutRaf = requestAnimationFrame(() => {
    handLayoutRaf = 0;
    layoutHand();
  });
}

function initHandLayoutObserver() {
  const host = $('handZone') || $('hand');
  if (!host || handResizeObserver || typeof ResizeObserver !== 'function') return;
  handResizeObserver = new ResizeObserver(() => scheduleHandLayout());
  handResizeObserver.observe(host);
}

// 动态紧凑堆叠：根据手牌容器实际宽度、单张牌宽与手牌数计算负间距，任何张数都完整收拢在容器内，不滚动、不裁切
function layoutHand() {
  const handEl = $('hand');
  if (!handEl) return;
  const cards = Array.from(handEl.children).filter((el) => el.classList && el.classList.contains('card'));
  const cs = getComputedStyle(handEl);
  const innerW = Math.max(0, handEl.clientWidth - (parseFloat(cs.paddingLeft) || 0) - (parseFloat(cs.paddingRight) || 0));
  if (!cards.length || innerW <= 0) {
    handEl.style.setProperty('--hand-overlap', '0px');
    handEl.classList.remove('stacked');
    return;
  }
  const cardW = cards[0].offsetWidth || 70;
  const n = cards.length;
  const full = n * cardW;
  let overlap = 0;
  if (n > 1 && full > innerW) {
    overlap = Math.ceil((full - innerW) / (n - 1));
    overlap = Math.min(overlap, Math.max(0, cardW - 2));
  }
  handEl.style.setProperty('--hand-overlap', `${overlap}px`);
  handEl.classList.toggle('stacked', overlap > 0);
}

function renderHand() {
  const handEl = $('hand');
  handEl.innerHTML = '';
  const display = handDisplay();

  if (!display.cards.length) {
    handEl.classList.toggle('readonly', display.mode === 'view' || display.mode === 'empty');
    const empty = document.createElement('div');
    empty.className = 'hand-empty';
    if (state.replay.active) empty.textContent = '回放模式：手牌由录像重放驱动';
    else if (!state.snapshot) empty.textContent = '尚未开局';
    else empty.textContent = '没有手牌';
    handEl.appendChild(empty);
    handEl.style.setProperty('--hand-overlap', '0px');
    handEl.classList.remove('stacked');
    return;
  }

  let enabledCount = 0;
  for (const card of display.cards) {
    if (display.interactive && !handCardState(card.id, display).disabled) enabledCount += 1;
  }
  // 非本人操作回合 / 无任何可用牌（如响应时手里没有对应牌）：整排静默展示，不高亮不可点
  const readonly = display.mode === 'view' || display.mode === 'empty' || !enabledCount;
  handEl.classList.toggle('readonly', readonly);

  for (const card of display.cards) {
    const selected = state.selectedCards.includes(card.id);
    const orderIdx = display.mode === 'arrange_top' ? state.arrangeTop.indexOf(card.id) + 1 : 0;
    const st = handCardState(card.id, display);
    const el = makeCardEl(card, { selected, playable: st.playable && !st.disabled, orderIndex: orderIdx, readonly });
    if (st.disabled && !selected) el.classList.add('card-disabled');
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
    // 始终绑定点击：技能/响应/弃牌等状态切换只同步类名而不重建手牌，避免状态变化后按钮失效
    el.addEventListener('click', () => onCardClick(card.id, handDisplay().mode));
    if (!(display.interactive && (!st.disabled || selected))) el.tabIndex = -1;
    handEl.appendChild(el);
  }
  // 立即按容器宽度计算紧凑叠放，并在下一帧尺寸稳定后复核
  layoutHand();
  scheduleHandLayout();
}

function syncHandStates() {
  const display = handDisplay();
  const handEl = $('hand');
  let enabledCount = 0;
  for (const card of display.cards) {
    if (display.interactive && !handCardState(card.id, display).disabled) enabledCount += 1;
  }
  const readonly = display.mode === 'view' || display.mode === 'empty' || !enabledCount;
  if (handEl) handEl.classList.toggle('readonly', readonly);
  document.querySelectorAll('#hand .card').forEach((el) => {
    const id = Number(el.dataset.id);
    const selected = state.selectedCards.includes(id);
    const st = handCardState(id, display);
    el.classList.toggle('selected', selected);
    el.classList.toggle('playable', st.playable && !st.disabled && !selected);
    el.classList.toggle('card-disabled', st.disabled && !selected);
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
  });
}

function setPrompt(title, text) {
  const titleEl = $('promptTitle');
  const textEl = $('promptText');
  if (titleEl) titleEl.textContent = title || '';
  if (textEl) textEl.textContent = text || '';
  const bar = $('promptBar');
  if (bar) bar.classList.toggle('hidden', !title && !text);
}

function renderPrompt() {
  const snap = state.snapshot;
  const pend = state.pending;

  if (state.replay.active) {
    setPrompt(
      '录像回放',
      state.replay.paused
        ? `已暂停（第 ${state.replay.cursor} / ${state.replay.total} 步），可用“单步”逐条推进。`
        : `正在重放操作日志（第 ${state.replay.cursor} / ${state.replay.total} 步）。`
    );
    return;
  }
  if (!snap) {
    setPrompt('', '打开“设置”开始新对局，或在“录像”中导入一份 Event Sourcing 录像。');
    return;
  }
  if (snap.finished) {
    setPrompt('对局结束', snap.winnerText || '');
    return;
  }
  if (!pend) {
    setPrompt('', '');
    return;
  }
  const actor = (snap.players[pend.player] && snap.players[pend.player].generalName) || `座位 ${pend.player}`;
  const humanSeat = snap.humanSeat;
  const isHuman = humanSeat >= 0 && pend.player === humanSeat;
  const title = `${actor} · ${pend.title || '需要决策'}`;
  let extra = pend.prompt || '';
  if (pend.kind === 'play_action' && isHuman) {
    extra = state.armedSkill
      ? `已选择【${state.armedSkill.skillName || skillShortName(state.armedSkill)}】：完成选牌/目标后点击【确认】。`
      : '点击手牌、右下角技能按钮或左下角武器槽，再在牌桌或本人角色框点选目标，最后点击【确认】。';
  }
  if (pend.kind === 'choose_target' && isHuman) {
    extra = '在牌桌或其他角色、本人角色框上点击目标，再次点击可取消，选好后点击【确认】。';
  }
  if (pend.kind === 'choose_option' && isHuman && seatOptionList(pend)) {
    extra = '直接在牌桌或本人角色框上点击目标角色，再次点击已选角色或点【确认】提交。';
  }
  if (!isHuman) extra = `${extra}（AI 正在决策）`.trim();
  if (pend.kind === 'arrange_top' && isHuman) {
    extra = '按点击顺序把牌放到牌堆顶（带序号）；未选的牌会按原顺序置于牌堆底。';
  }
  setPrompt(title, extra);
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
  renderSelfZone();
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

// ---------------------------------------------------------------------------
// 牌桌中央实体卡牌选择浮层（五谷丰登选牌 / 观星排序 / 顺手牵羊·过河拆桥·反馈的区域选牌）
// ---------------------------------------------------------------------------

const PICKER_CARD_PURPOSES = new Set(['guohe', 'shunshou', 'fankui']);

// 仅当"候选是玩家座位"时走角色点选；这里的请求是"从公共牌/他人区域选牌"，统一走卡牌浮层。
// 响应格式严格按引擎约定：
//   choose_cards（purpose=wugu_pick）→ { type:'choose', cardIds:[牌 id] }
//   arrange_top（purpose=guanxing）     → { type:'arrange', cardIds:[顶], bottomIds:[底] }
//   choose_option（guohe/shunshou/fankui）→ { type:'choose', option: 选项下标 }
function pickerSpec(pend) {
  if (!pend) return null;
  if (pend.kind === 'choose_cards' && pend.purpose === 'wugu_pick') {
    const cards = Array.isArray(pend.cards) ? pend.cards : [];
    if (!cards.length) return null;
    const min = Math.max(1, Number(pend.minCards) || 1);
    const max = Math.max(min, Number(pend.maxCards) || min);
    return {
      mode: 'card',
      title: pend.title || '五谷丰登',
      prompt: pend.prompt || '请选择一张牌获得',
      min,
      max,
      items: cards.map((c) => ({ card: c, label: c.typeName || c.label || '牌' })),
    };
  }
  if (pend.kind === 'arrange_top') {
    const cards = Array.isArray(pend.cards) ? pend.cards : [];
    if (!cards.length) return null;
    return {
      mode: 'arrange',
      title: pend.title || '观星',
      prompt: pend.prompt || '点击卡牌按顺序置于牌堆顶，其余自动置于牌堆底',
      min: 0,
      max: cards.length,
      items: cards.map((c) => ({ card: c, label: c.typeName || c.label || '牌' })),
    };
  }
  if (pend.kind === 'choose_option' && seatOptionList(pend) === null && PICKER_CARD_PURPOSES.has(String(pend.purpose || ''))) {
    const opts = Array.isArray(pend.options) ? pend.options : [];
    const oc = Array.isArray(pend.optionCards) ? pend.optionCards : [];
    if (!opts.length) return null;
    return {
      mode: 'option',
      title: pend.title || '选择一张牌',
      prompt: pend.prompt || '请选择区域内的一张牌',
      min: 1,
      max: 1,
      items: opts.map((label, i) => {
        const cid = Number(oc[i]);
        const card = Number.isInteger(cid) && cid >= 0 ? cardInfoById(cid) : null;
        return { label: String(label || '一张牌'), optionIndex: i, card, concealed: !card };
      }),
    };
  }
  return null;
}

function pickerKey(spec, item) {
  return spec.mode === 'option' ? item.optionIndex : item.card.id;
}

function pickerState() {
  const pend = state.pending;
  const spec = pickerSpec(pend);
  if (!spec || !isHumanPending()) return { spec: null, selected: [] };
  const rid = String(pend.requestId || '');
  if (state.pickerReqId !== rid) {
    state.pickerReqId = rid;
    state.pickerSel = [];
    state.arrangeTop = [];
  }
  const keys = spec.items.map((it) => pickerKey(spec, it));
  const selected = state.pickerSel.filter((k) => keys.includes(k));
  return { spec, selected };
}

function renderPicker() {
  const el = $('cardPicker');
  const table = $('table');
  if (!el || !table) return;
  const { spec, selected } = pickerState();
  const active = Boolean(spec);
  table.classList.toggle('picker-open', active);
  el.classList.toggle('hidden', !active);
  const cardsEl = $('pickerCards');
  const titleEl = $('pickerTitle');
  const promptEl = $('pickerPrompt');
  const hintEl = $('pickerHint');
  const confirmBtn = $('btnPickerConfirm');
  if (!active) {
    cardsEl.innerHTML = '';
    el.classList.remove('arrange-mode');
    return;
  }
  el.classList.toggle('arrange-mode', spec.mode === 'arrange');
  titleEl.textContent = spec.title;
  promptEl.textContent = spec.prompt;
  cardsEl.innerHTML = '';
  cardsEl.dataset.mode = spec.mode;
  for (const item of spec.items) {
    const key = pickerKey(spec, item);
    const isSel = selected.includes(key);
    const order = spec.mode === 'arrange' ? state.arrangeTop.indexOf(item.card.id) + 1 : 0;
    const tile = document.createElement('button');
    tile.type = 'button';
    tile.className = 'picker-card' + (isSel ? ' picked' : '') + (item.card ? '' : ' concealed');
    tile.dataset.key = String(key);
    tile.setAttribute('aria-pressed', isSel ? 'true' : 'false');
    if (item.card) {
      const c = item.card;
      const isRed = isRedCard(c);
      const artUrl = cardArtUrl(c);
      const face = document.createElement('span');
      face.className = `card picker-face ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
      if (CATEGORY_KEYS[c.category]) face.dataset.category = CATEGORY_KEYS[c.category];
      face.innerHTML = cardFaceHtml(c, {});
      const art = face.querySelector('.card-art');
      if (art) art.addEventListener('error', () => face.classList.add('art-missing'));
      if (order > 0) {
        const badge = document.createElement('span');
        badge.className = 'picker-order';
        badge.textContent = String(order);
        face.appendChild(badge);
      }
      tile.appendChild(face);
      tile.title = `${c.label || c.typeName || ''} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
    } else {
      const back = document.createElement('span');
      back.className = 'picker-back';
      back.innerHTML = '<span class="picker-back-art" aria-hidden="true"></span>';
      tile.appendChild(back);
      const cap = document.createElement('span');
      cap.className = 'picker-caption';
      cap.textContent = item.label;
      tile.appendChild(cap);
      tile.title = item.label;
    }
    tile.addEventListener('click', () => onPickerTileClick(key));
    cardsEl.appendChild(tile);
  }
  if (spec.mode === 'arrange') {
    hintEl.textContent = `点击卡牌按顺序置于牌堆顶（先点先摸），其余 ${spec.items.length - selected.length} 张自动置于牌堆底`;
    confirmBtn.textContent = '确认牌序';
    confirmBtn.disabled = false;
  } else if (spec.mode === 'card') {
    hintEl.textContent = selected.length ? '再次点击该牌或点【确认】获得' : '点击一张牌选中';
    confirmBtn.textContent = '确认';
    confirmBtn.disabled = selected.length < spec.min || selected.length > spec.max;
  } else {
    hintEl.textContent = selected.length ? '再次点击该项或点【确认】提交' : '点击选择一项';
    confirmBtn.textContent = '确认';
    confirmBtn.disabled = selected.length !== 1;
  }
}

function onPickerTileClick(key) {
  const { spec, selected } = pickerState();
  if (!spec) return;
  const item = spec.items.find((it) => pickerKey(spec, it) === key);
  if (!item) return;
  if (spec.mode === 'arrange') {
    const id = item.card.id;
    const idx = state.arrangeTop.indexOf(id);
    if (idx >= 0) state.arrangeTop.splice(idx, 1);
    else state.arrangeTop.push(id);
    renderPicker();
    return;
  }
  const isSel = selected.includes(key);
  if (spec.mode === 'card') {
    if (isSel && spec.min === 1 && spec.max === 1) {
      submitPickerCards([item.card.id]);
      return;
    }
    if (isSel) state.pickerSel = state.pickerSel.filter((k) => k !== key);
    else if (spec.max <= 1) state.pickerSel = [key];
    else if (state.pickerSel.length < spec.max) state.pickerSel.push(key);
    else return;
    renderPicker();
    return;
  }
  // option 模式（单选）：再次点击已选项直接提交
  if (isSel) {
    submitPickerOption(item.optionIndex);
    return;
  }
  state.pickerSel = [key];
  renderPicker();
}

function submitPickerCards(cardIds) {
  // 引擎 choose_cards（五谷丰登）只认 cardIds（type=choose / respond_card），不接受 option 下标
  advance({ type: 'choose', cardIds: cardIds.slice() });
}

function submitPickerOption(optionIndex) {
  advance({ type: 'choose', option: Number(optionIndex) });
}

function onPickerConfirm() {
  const pend = state.pending;
  const { spec, selected } = pickerState();
  if (!spec) return;
  if (spec.mode === 'arrange') {
    const ids = spec.items.map((it) => it.card.id);
    const top = state.arrangeTop.filter((id) => ids.includes(id));
    const bottom = ids.filter((id) => !ids.includes(id));
    advance({ type: 'arrange', cardIds: top, bottomIds: bottom });
    return;
  }
  if (spec.mode === 'card') {
    if (selected.length < spec.min || selected.length > spec.max) {
      showToast(`请选择 ${spec.min === spec.max ? spec.min : `${spec.min}~${spec.max}`} 张牌`, 'error');
      return;
    }
    submitPickerCards(selected);
    return;
  }
  if (!selected.length) {
    showToast('请先选择一张牌', 'error');
    return;
  }
  submitPickerOption(selected[0]);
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

  // 卡牌选择浮层接管的操作：操作坞不再渲染任何按钮，仅保留提示文字
  const picker = pickerSpec(pend);
  if (picker) {
    updateActionFloat({
      hint: picker.mode === 'arrange' ? '请在牌桌中央选择并排序，然后点击【确认牌序】' : '请在牌桌中央的选牌浮层中选择，然后点击【确认】',
    });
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
      // 座位候选（遗计分牌 / 流离转移目标等）：不渲染任何按钮，直接在角色框上点选
      if (seatOptionList(pend)) {
        const info = targetInfo();
        const chosen = state.selectedTargets.length === 1 ? snap.players[state.selectedTargets[0]] : null;
        const hint =
          info.complete && chosen
            ? `已选择：${chosen.generalName} · 点击【确认】或再次点击该角色提交`
            : '请在牌桌或本人角色框上点击 1 名角色';
        updateActionFloat({
          confirmShow: true,
          confirmEnabled: Boolean(info.complete),
          ready: Boolean(info.complete),
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint,
        });
        break;
      }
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

function armViewAsSkill(id, name, desc, actions) {
  const eligible = [];
  for (const a of actions || []) {
    for (const cid of a.cardIds || []) {
      if (!eligible.includes(cid)) eligible.push(cid);
    }
  }
  state.armedSkill = {
    skillId: id,
    skillName: name,
    conversion: true,
    cardIds: eligible,
    minCards: 1,
    maxCards: 1,
    targetIds: [],
    minTargets: 0,
    maxTargets: 0,
    label: desc || '',
    actions: actions || [],
    type: 'play_card',
  };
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
  armViewAsSkill(entry.id, entry.name, entry.desc, entry.actions);
}

// 装备区武器主动 / 转化技能信息：是否可发动 / 是否已进入待选状态
function weaponSkillInfo(card) {
  const name = card ? card.typeName : '';
  const sid = WEAPON_SKILLS[name];
  if (!sid) return null;
  const snap = state.snapshot;
  const pend = state.pending;
  const meta = skillMeta(sid, name);
  const info = {
    id: sid,
    name,
    desc: meta.desc || '你可以将两张手牌当【杀】使用或打出。',
    usable: false,
    active: Boolean(state.armedSkill && state.armedSkill.skillId === sid),
    option: null,
    actions: [],
  };
  const isHumanPlay = Boolean(
    snap && pend && pend.kind === 'play_action' && pend.player === snap.humanSeat && !state.replay.active && !snap.finished
  );
  if (!isHumanPlay) return info;
  const option = (pend.skills || []).find((s) => s.skillId === sid);
  if (option) {
    info.usable = true;
    info.option = option;
    return info;
  }
  const actions = (pend.actions || []).filter((a) => a.skillId === sid);
  if (actions.length) {
    info.usable = true;
    info.actions = actions;
  }
  return info;
}

// 点击左下角装备区武器槽：进入武器技能交互流程；再次点击或点【取消】退出
function onWeaponSlotClick(skillId) {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action' || state.replay.active) return;
  const snap = state.snapshot;
  if (!snap || snap.humanSeat < 0 || pend.player !== snap.humanSeat || snap.finished) return;
  if (state.armedSkill && state.armedSkill.skillId === skillId) {
    clearSelection();
    return;
  }
  const human = snap.players && snap.players[snap.humanSeat];
  const weaponCard = human ? (human.equips || []).find((c) => WEAPON_SKILLS[c.typeName] === skillId) : null;
  const weaponName = (weaponCard && weaponCard.typeName) || skillMeta(skillId, skillId).name || skillId;
  const option = (pend.skills || []).find((s) => s.skillId === skillId);
  if (option) {
    // 武器主动技能选项：用装备牌名覆盖引擎技能 id（如 zhangba → 丈八蛇矛），提示文案统一显示中文武器名
    state.armedSkill = { ...option, skillName: weaponName, conversion: false };
    state.selectedCards = [];
    state.selectedTargets = [];
    state.arrangeTop = [];
    syncSelectionUi();
    return;
  }
  const actions = (pend.actions || []).filter((a) => a.skillId === skillId);
  if (!actions.length) return;
  const meta = skillMeta(skillId, weaponName);
  armViewAsSkill(skillId, weaponName, meta.desc || '', actions);
}

function onCardClick(cardId, mode) {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  if (handCardState(cardId, handDisplay()).disabled) return;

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
  if (isSel && pend.kind === 'choose_option' && info.optionMode) {
    // 单选座位选项：再次点击已选中的角色直接提交（等价于双击确认）
    onConfirm();
    return;
  }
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
    case 'choose_option': {
      const list = seatOptionList(pend);
      if (!list) break;
      if (state.selectedTargets.length !== 1) {
        showToast('请在牌桌或本人角色框上点击 1 名角色', 'error');
        return;
      }
      const hit = list.find((o) => o.seat === state.selectedTargets[0]);
      if (!hit) {
        showToast('请选择有效角色', 'error');
        return;
      }
      advance({ type: 'choose', option: hit.index });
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
  if (pickerSpec(pend)) return;
  if (pend.kind === 'play_action') {
    if (hasSelection()) clearSelection();
    return;
  }
  if (pend.kind === 'choose_option' && seatOptionList(pend)) {
    if (state.selectedTargets.length) {
      state.selectedTargets = [];
      syncSelectionUi();
      return;
    }
    if (pend.canCancel) advance({ type: 'pass' });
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
