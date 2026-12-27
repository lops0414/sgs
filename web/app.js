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
  booted: false,
  snapshot: null,
  pending: null,
  selectedCards: [],
  selectedTargets: [],
  arrangeTop: [],
  activeSkill: null,
  eventQueue: [],
  lastEventAt: 0,
  aiTimer: 0,
  replayTimer: 0,
  humanDeadline: 0,
  humanTimerTotal: 0,
  timerRaf: 0,
  finishedShown: false,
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
  $('statusTurn').textContent = '未找到可用的 WASM 构建产物';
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

  $('btnClearSel').addEventListener('click', () => {
    state.selectedCards = [];
    state.selectedTargets = [];
    state.arrangeTop = [];
    state.activeSkill = null;
    renderAll();
  });
  $('btnPass').addEventListener('click', onPass);
  $('btnConfirm').addEventListener('click', onConfirm);
  $('btnEndPlay').addEventListener('click', onEndPlay);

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
  state.activeSkill = null;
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
    state.activeSkill = null;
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

function clearFeed() {
  const feed = $('eventFeed');
  if (feed) feed.innerHTML = '';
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
}

function layoutFor(snap, seat) {
  const n = snap.playerCount || 1;
  const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : 0;
  const rel = ((seat - humanSeat) % n + n) % n;
  if (rel === 0) return { x: 50, y: 80 };
  const angle = ((90 + (rel * 360) / n) * Math.PI) / 180;
  const rx = n <= 4 ? 33 : 37;
  const ry = 31;
  return { x: 50 + rx * Math.cos(angle), y: 50 + ry * Math.sin(angle) };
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
      shakeSeat(seat);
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
      shakeSeat(ev.player);
      break;
    case 'draw':
      if (ev.value > 0) spawnFloat(ev.player, `摸 ${ev.value}`, 'draw');
      break;
    case 'use_card':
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
  const pos = layoutFor(snap, seat);
  const el = document.createElement('div');
  el.className = 'float-num ' + (cls || 'info');
  el.textContent = text;
  el.style.left = `${pos.x}%`;
  el.style.top = `${pos.y}%`;
  $('floatLayer').appendChild(el);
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

function shakeSeat(seat) {
  const seatEl = $('seats').querySelector(`.seat[data-seat="${seat}"]`);
  if (!seatEl) return;
  const card = seatEl.querySelector('.seat-card');
  if (!card) return;
  card.animate(
    [
      { transform: 'translateX(0)' },
      { transform: 'translateX(-6px)' },
      { transform: 'translateX(5px)' },
      { transform: 'translateX(-3px)' },
      { transform: 'translateX(0)' },
    ],
    { duration: 360, easing: 'ease-out' }
  );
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
  renderCenter();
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

  if (state.replay.active) {
    $('statusTurn').textContent = `回放：第 ${state.replay.cursor} / ${state.replay.total} 步`;
    $('statusPhase').textContent = '';
    $('statusPile').textContent = '';
    return;
  }
  if (!snap) {
    $('statusTurn').textContent = '尚未开局';
    $('statusPhase').textContent = '';
    $('statusPile').textContent = '';
    return;
  }
  const cur = snap.players && snap.players[snap.currentPlayer];
  $('statusTurn').textContent = snap.finished
    ? snap.winnerText || '对局结束'
    : `第 ${snap.turnNumber} 回合 · ${cur ? cur.generalName : '—'}${cur && cur.isLord ? '（主公）' : ''}`;
  $('statusPhase').textContent = snap.finished ? '' : snap.phaseName || '';
  $('statusPile').textContent = `牌堆 ${snap.deckCount} / 弃牌 ${snap.discardCount}`;
}

function roleText(p, snap, humanSeat) {
  if (p.roleRevealed || p.seat === humanSeat || !p.alive || snap.finished) {
    return `<span class="seat-role ${ROLE_CLASS[p.role] || ''}">${esc(p.roleName)}</span>`;
  }
  return '<span class="seat-role unknown">身份未知</span>';
}

function seatHtml(p, snap, humanSeat) {
  const kg = KINGDOM_CLASS[p.kingdom] || 'kg-qun';
  const pips = [];
  for (let i = 0; i < p.maxHp; i += 1) {
    pips.push(`<span class="pip${i < p.hp ? '' : ' lost'}"></span>`);
  }
  const equips = p.equips
    .map((c) => {
      const cat = c.category === 4 ? 'armor' : c.category >= 5 ? 'horse' : 'weapon';
      return `<span class="equip-chip ${cat}" title="${esc(c.label)}">${esc(c.typeName)}${c.suitSymbol}${esc(c.rankName)}</span>`;
    })
    .join('');
  const judges = p.judgeZone
    .map((c) => `<span class="judge-chip" title="${esc(c.label)}">${esc(c.typeName)}${c.suitSymbol}${esc(c.rankName)}</span>`)
    .join('');
  const skills = (p.skillNames || []).map((n) => `<span class="skill-chip">${esc(n)}</span>`).join('');
  const flags = [];
  if (p.isCurrent && p.alive && !snap.finished) flags.push('<span class="seat-flag">当前回合</span>');
  if (!p.alive) flags.push('<span class="seat-flag dead-flag">阵亡</span>');

  return `
    <div class="seat-card">
      <div class="seat-badges">${flags.join('')}</div>
      <div class="seat-top">
        <span class="kingdom ${kg}">${esc(p.kingdomName)}</span>
        <span class="seat-name" title="${esc(p.title)}">${esc(p.generalName)}</span>
        ${roleText(p, snap, humanSeat)}
      </div>
      <div class="seat-hp">${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span></div>
      <div class="seat-stats">
        <span class="badge hand">手牌 ${p.handCount}</span>
        ${p.alive ? `<span class="badge">范围 ${p.attackRange}</span>` : ''}
      </div>
      ${equips ? `<div class="seat-equips">${equips}</div>` : ''}
      ${judges ? `<div class="seat-judge">${judges}</div>` : ''}
      ${skills ? `<div class="seat-skills">${skills}</div>` : ''}
    </div>`;
}

function targetMode() {
  const pend = state.pending;
  if (!pend || state.replay.active) return null;
  if (pend.kind === 'choose_target') {
    return {
      kind: 'choose_target',
      candidates: pend.targets || [],
      min: Number(pend.minTargets) || 1,
      max: Number(pend.maxTargets) || 1,
    };
  }
  if (state.activeSkill) {
    return {
      kind: 'skill',
      candidates: state.activeSkill.targetIds || [],
      min: Number(state.activeSkill.minTargets) || 1,
      max: Number(state.activeSkill.maxTargets) || 1,
    };
  }
  return null;
}

function renderSeats() {
  const layer = $('seats');
  const snap = state.snapshot;
  layer.innerHTML = '';
  if (!snap) return;
  const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : 0;
  const tm = targetMode();
  const candidateSet = new Set(tm ? tm.candidates : []);
  const selectedSet = new Set(state.selectedTargets);

  for (const p of snap.players) {
    const pos = layoutFor(snap, p.seat);
    const el = document.createElement('div');
    el.className = 'seat';
    el.dataset.seat = String(p.seat);
    if (p.seat === snap.humanSeat) el.classList.add('human');
    if (p.isCurrent && p.alive && !snap.finished) el.classList.add('current');
    if (!p.alive) el.classList.add('dead');
    if (p.alive && p.hp <= 1) el.classList.add('low-hp');
    const clickable = p.alive && candidateSet.has(p.seat);
    if (clickable) el.classList.add('targetable');
    if (clickable && selectedSet.has(p.seat)) el.classList.add('selected-target');
    el.style.setProperty('--x', `${pos.x.toFixed(2)}%`);
    el.style.setProperty('--y', `${pos.y.toFixed(2)}%`);
    el.innerHTML = seatHtml(p, snap, humanSeat);
    if (clickable) {
      el.addEventListener('click', () => onSeatClick(p.seat));
    }
    layer.appendChild(el);
  }
}

function renderCenter() {
  const snap = state.snapshot;
  const turnEl = $('centerTurn');
  const phaseEl = $('centerPhase');
  if (!snap) {
    turnEl.textContent = '等待开局';
    phaseEl.textContent = '';
    $('pileDeck').textContent = '0';
    $('pileDiscard').textContent = '0';
    $('pilePreview').innerHTML = '';
    $('revealedRow').innerHTML = '';
    $('tableCardsRow').innerHTML = '';
    return;
  }
  const cur = snap.players && snap.players[snap.currentPlayer];
  if (state.replay.active) {
    turnEl.textContent = `回放 · 第 ${snap.turnNumber} 回合`;
    phaseEl.textContent = snap.finished ? '回放结束' : `${cur ? cur.generalName : ''} · ${snap.phaseName}`;
  } else if (snap.finished) {
    turnEl.textContent = '对局结束';
    phaseEl.textContent = snap.winnerText || '';
  } else {
    turnEl.textContent = cur ? `${cur.generalName} 的回合` : '—';
    phaseEl.textContent = `第 ${snap.turnNumber} 回合 · ${snap.phaseName}`;
  }
  $('pileDeck').textContent = String(snap.deckCount);
  $('pileDiscard').textContent = String(snap.discardCount);
  const preview = (snap.discardTop || [])
    .slice(-3)
    .map((c) => `<span class="mini-card${c.suit === 1 || c.suit === 3 ? ' red' : ''}">${esc(c.typeName)}</span>`)
    .join('');
  $('pilePreview').innerHTML = preview;
  $('revealedRow').innerHTML = (snap.revealedCards || [])
    .map(
      (c) =>
        `<span class="mini-card${c.suit === 1 || c.suit === 3 ? ' red' : ''}">${esc(c.suitSymbol)}${esc(c.rankName)}${esc(c.typeName)}</span>`
    )
    .join('');
  $('tableCardsRow').innerHTML = (snap.tableCards || [])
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

function handDisplay() {
  const pend = state.pending;
  const snap = state.snapshot;
  const hand = humanHand();
  if (state.replay.active || !snap) return { cards: [], mode: 'empty' };
  if (!pend) return { cards: hand, mode: 'view' };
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
  const skillCards = new Set();
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action') return { playableCards, skillCards };
  for (const a of pend.actions || []) {
    for (const id of a.cardIds || []) playableCards.add(id);
  }
  for (const s of pend.skills || []) {
    for (const id of s.cardIds || []) skillCards.add(id);
  }
  return { playableCards, skillCards };
}

function makeCardEl(card, opts) {
  const btn = document.createElement('button');
  btn.type = 'button';
  const isRed = card.suit === 1 || card.suit === 3;
  btn.className = 'card ' + (isRed ? 'red' : 'black');
  btn.dataset.id = String(card.id);
  btn.dataset.category = CATEGORY_KEYS[card.category] || 'Basic';
  if (opts && opts.selected) btn.classList.add('selected');
  if (opts && opts.playable) btn.classList.add('playable');
  if (opts && opts.readonly) btn.classList.add('readonly');
  const orderIdx = opts && opts.orderIndex;
  btn.title = `${card.label || card.typeName} ${card.desc || ''}`;

  btn.innerHTML = `
    <span class="card-corner">
      <span class="card-rank">${esc(card.rankName)}</span>
      <span class="card-suit">${esc(card.suitSymbol)}</span>
    </span>
    <span class="card-name">${esc(card.typeName)}</span>
    <span class="card-type-hint">${esc(card.categoryName)}</span>
    ${orderIdx ? `<span class="card-order">${orderIdx}</span>` : ''}
  `;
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

  const { playableCards, skillCards } = playableSets();
  const interactive = ['play', 'ask_card', 'ask_wuxie', 'choose_cards', 'discard', 'arrange_top'].includes(display.mode);

  for (const card of display.cards) {
    const selected = state.selectedCards.includes(card.id);
    const orderIdx = display.mode === 'arrange_top' ? state.arrangeTop.indexOf(card.id) + 1 : 0;
    const playable = display.mode === 'play' && (playableCards.has(card.id) || skillCards.has(card.id));
    const el = makeCardEl(card, { selected, playable, orderIndex: orderIdx, readonly: !interactive });
    if (interactive) {
      el.addEventListener('click', () => onCardClick(card.id, display.mode));
    } else {
      el.tabIndex = -1;
    }
    handEl.appendChild(el);
  }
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
    extra = '选择手牌与可用操作，或结束出牌阶段。';
  }
  if (!isHuman) extra = `${extra}（AI 正在决策）`.trim();
  if (pend.kind === 'arrange_top' && isHuman) {
    extra = '按点击顺序把牌放到牌堆顶（带序号）；未选的牌会按原顺序置于牌堆底。';
  }
  textEl.textContent = extra;
}

function matchingActions() {
  const pend = state.pending;
  if (!pend || pend.kind !== 'play_action') return [];
  if (!state.selectedCards.length) return [];
  const selected = new Set(state.selectedCards);
  return (pend.actions || []).filter((a) => {
    const ids = a.cardIds || [];
    if (ids.length !== selected.size) return false;
    return ids.every((id) => selected.has(id));
  });
}

function actionLabel(a, snap) {
  const names = (a.targetIds || [])
    .map((t) => (snap && snap.players[t] ? snap.players[t].generalName : `座位${t}`))
    .join('、');
  if (a.skillId) {
    const base = a.label || `发动【${a.skillName || a.skillId}】`;
    return names ? `${base} → ${names}` : base;
  }
  const typeName = a.cardTypeName || '牌';
  const base = `使用【${typeName}】`;
  return names ? `${base} → ${names}` : base;
}

function baseLabel(a) {
  if (a.skillId) return a.skillName || a.skillId;
  return a.cardTypeName || '牌';
}

function renderActions() {
  const actionEl = $('actionButtons');
  const confirmBtn = $('btnConfirm');
  const passBtn = $('btnPass');
  const endBtn = $('btnEndPlay');
  const clearBtn = $('btnClearSel');

  actionEl.innerHTML = '';
  const pend = state.pending;
  const snap = state.snapshot;

  const hideAll = () => {
    for (const b of [confirmBtn, passBtn, endBtn, clearBtn]) b.classList.add('hidden');
  };
  hideAll();

  if (state.replay.active || !snap) return;
  if (snap.finished) return;
  if (!pend) return;

  const humanSeat = snap.humanSeat;
  const isHuman = humanSeat >= 0 && pend.player === humanSeat;
  if (!isHuman) {
    const hint = document.createElement('span');
    hint.className = 'action-hint';
    const actor = snap.players[pend.player] ? snap.players[pend.player].generalName : '';
    hint.textContent = actor ? `等待 ${actor} 行动…` : '等待行动…';
    actionEl.appendChild(hint);
    return;
  }

  const hasSelection =
    state.selectedCards.length > 0 ||
    state.selectedTargets.length > 0 ||
    state.arrangeTop.length > 0 ||
    Boolean(state.activeSkill);
  if (hasSelection) clearBtn.classList.remove('hidden');

  switch (pend.kind) {
    case 'play_action': {
      endBtn.classList.remove('hidden');
      endBtn.classList.toggle('pulse', !state.selectedCards.length && !state.activeSkill);

      if (state.activeSkill) {
        const sk = state.activeSkill.option;
        const banner = document.createElement('span');
        banner.className = 'target-banner';
        const label = sk.label || `【${sk.skillName || sk.skillId}】`;
        banner.textContent = `选择目标（${state.selectedTargets.length}/${state.activeSkill.maxTargets}）：${baseLabel(sk)}`;
        actionEl.appendChild(banner);
        const hint = document.createElement('span');
        hint.className = 'action-hint';
        hint.textContent = label;
        actionEl.appendChild(hint);
        confirmBtn.textContent = '发动技能';
        confirmBtn.classList.remove('hidden');
        const minT = state.activeSkill.minTargets;
        confirmBtn.classList.toggle('disabled', state.selectedTargets.length < minT);
        break;
      }

      const matched = matchingActions();
      if (state.selectedCards.length) {
        if (!matched.length) {
          const hint = document.createElement('span');
          hint.className = 'action-hint';
          hint.textContent = '当前选择没有可执行的操作';
          actionEl.appendChild(hint);
        }
        for (const a of matched) {
          const btn = document.createElement('button');
          btn.type = 'button';
          btn.className = 'act-btn';
          btn.textContent = actionLabel(a, snap);
          btn.addEventListener('click', () => {
            advance({
              type: a.type || 'play_card',
              skillId: a.skillId || '',
              cardIds: a.cardIds || [],
              targetIds: a.targetIds || [],
            });
          });
          actionEl.appendChild(btn);
        }
      } else {
        const hint = document.createElement('span');
        hint.className = 'action-hint';
        hint.textContent = '选择手牌后显示可用操作；也可以直接发动武将技能';
        actionEl.appendChild(hint);
      }

      for (const s of pend.skills || []) {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'skill-btn';
        btn.textContent = s.label || `【${s.skillName || s.skillId}】`;
        btn.title = s.label || '';
        btn.addEventListener('click', () => tryUseSkill(s));
        actionEl.appendChild(btn);
      }
      break;
    }
    case 'ask_card': {
      const methods = pend.methods || [];
      for (const m of methods) {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'method-btn';
        btn.textContent = m.label || `发动【${m.skillName || m.skillId}】`;
        btn.addEventListener('click', () => {
          advance({ type: m.type || 'use_skill', skillId: m.skillId || '' });
        });
        actionEl.appendChild(btn);
      }
      const maxCards = Math.max(1, Number(pend.maxCards) || 1);
      if (maxCards > 1) {
        confirmBtn.textContent = pend.requiredCardName ? `打出【${pend.requiredCardName}】` : '打出';
        confirmBtn.classList.remove('hidden');
        confirmBtn.classList.toggle('disabled', state.selectedCards.length < 1);
      } else {
        const hint = document.createElement('span');
        hint.className = 'action-hint';
        const req = pend.requiredCardName ? `需要【${pend.requiredCardName}】` : '请选择要打出的牌';
        hint.textContent = pend.cards && pend.cards.length ? `${req}：点击手牌直接打出` : `没有可用于响应的手牌`;
        actionEl.appendChild(hint);
      }
      if (pend.canCancel) {
        passBtn.textContent = '放弃';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'ask_wuxie': {
      const hint = document.createElement('span');
      hint.className = 'action-hint';
      hint.textContent = pend.cards && pend.cards.length ? '点击【无懈可击】立即打出，或放弃' : '没有无懈可击';
      actionEl.appendChild(hint);
      if (pend.canCancel) {
        passBtn.textContent = '放弃';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'choose_option': {
      const options = pend.options || [];
      options.forEach((label, idx) => {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'option-btn';
        btn.textContent = label;
        btn.addEventListener('click', () => advance({ type: 'choose', option: idx }));
        actionEl.appendChild(btn);
      });
      if (pend.canCancel) {
        passBtn.textContent = '取消';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Number(pend.maxCards) || minC;
      const autoSingle = minC === 1 && maxC === 1;
      if (!autoSingle) {
        confirmBtn.textContent = '确认选择';
        confirmBtn.classList.remove('hidden');
        confirmBtn.classList.toggle('disabled', state.selectedCards.length < minC);
      }
      const hint = document.createElement('span');
      hint.className = 'action-hint';
      hint.textContent = autoSingle ? '点击一张牌直接选择' : `请选择 ${minC === maxC ? minC : `${minC}~${maxC}`} 张（已选 ${state.selectedCards.length}）`;
      actionEl.appendChild(hint);
      if (pend.canCancel) {
        passBtn.textContent = '放弃';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'discard': {
      confirmBtn.textContent = '确认弃置';
      confirmBtn.classList.remove('hidden');
      const minC = Number(pend.minCards) || 0;
      const maxC = Number(pend.maxCards) || minC;
      confirmBtn.classList.toggle('disabled', state.selectedCards.length < minC || state.selectedCards.length > maxC);
      const hint = document.createElement('span');
      hint.className = 'action-hint';
      hint.textContent = `请弃置 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌（已选 ${state.selectedCards.length}）`;
      actionEl.appendChild(hint);
      if (pend.canCancel) {
        passBtn.textContent = '取消';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'choose_target': {
      confirmBtn.textContent = '确认目标';
      confirmBtn.classList.remove('hidden');
      const minT = Number(pend.minTargets) || 1;
      confirmBtn.classList.toggle('disabled', state.selectedTargets.length < minT);
      const hint = document.createElement('span');
      hint.className = 'action-hint';
      hint.textContent = `点击座位选择目标（已选 ${state.selectedTargets.length}/${pend.maxTargets || minT}）`;
      actionEl.appendChild(hint);
      if (pend.canCancel) {
        passBtn.textContent = '取消';
        passBtn.classList.remove('hidden');
      }
      break;
    }
    case 'arrange_top': {
      confirmBtn.textContent = '确认牌序';
      confirmBtn.classList.remove('hidden');
      const total = (pend.cards || []).length;
      const hint = document.createElement('span');
      hint.className = 'action-hint';
      hint.textContent = `置顶 ${state.arrangeTop.length} 张 / 置底 ${total - state.arrangeTop.length} 张`;
      actionEl.appendChild(hint);
      break;
    }
    default: {
      // response_play 等保留请求：提供放弃按钮。
      if (pend.canCancel) {
        passBtn.textContent = '放弃';
        passBtn.classList.remove('hidden');
      }
      break;
    }
  }
}

// ---------------------------------------------------------------------------
// 人类操作
// ---------------------------------------------------------------------------

function onCardClick(cardId, mode) {
  const pend = state.pending;
  if (!pend || state.replay.active) return;
  if (!state.pending) return;

  switch (mode) {
    case 'play': {
      toggleSelectedCard(cardId, 6);
      renderHand();
      renderActions();
      break;
    }
    case 'ask_card': {
      const maxCards = Math.max(1, Number(pend.maxCards) || 1);
      if (maxCards <= 1) {
        advance({ type: 'respond_card', cardIds: [cardId] });
        return;
      }
      toggleSelectedCard(cardId, maxCards);
      renderHand();
      renderActions();
      break;
    }
    case 'ask_wuxie': {
      advance({ type: 'respond_card', cardIds: [cardId] });
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Number(pend.maxCards) || minC;
      if (minC === 1 && maxC === 1) {
        advance({ type: 'choose', cardIds: [cardId] });
        return;
      }
      toggleSelectedCard(cardId, maxC);
      renderHand();
      renderActions();
      break;
    }
    case 'discard': {
      const maxC = Number(pend.maxCards) || Number(pend.minCards) || 1;
      toggleSelectedCard(cardId, maxC);
      renderHand();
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
  if (!pend || state.replay.active) return;
  const tm = targetMode();
  if (!tm) return;
  if (!tm.candidates.includes(seat)) return;

  const idx = state.selectedTargets.indexOf(seat);
  if (idx >= 0) {
    state.selectedTargets.splice(idx, 1);
  } else {
    if (state.selectedTargets.length >= tm.max) {
      if (tm.max <= 1) state.selectedTargets = [];
      else state.selectedTargets.shift();
    }
    state.selectedTargets.push(seat);
  }
  renderSeats();
  renderActions();

  // 当需要选满且一次选满即可确认时自动提交，减少一次点击。
  if (state.selectedTargets.length === tm.max && tm.min === tm.max && state.selectedTargets.length > 0) {
    onConfirm();
  }
}

function tryUseSkill(skill) {
  const pend = state.pending;
  if (!pend) return;
  const minCards = Number(skill.minCards) || 0;
  const maxCards = Number(skill.maxCards) || Math.max(0, (skill.cardIds || []).length);
  const needsCards = minCards > 0;
  const selected = state.selectedCards;

  if (needsCards) {
    if (selected.length < minCards || selected.length > maxCards) {
      showToast(minCards === maxCards ? `需要选择 ${minCards} 张手牌` : `需要选择 ${minCards}~${maxCards} 张手牌`, 'error');
      return;
    }
    const allowed = new Set(skill.cardIds || []);
    if (!selected.every((id) => allowed.has(id))) {
      showToast('所选牌不能用于该技能', 'error');
      return;
    }
  }

  const targets = skill.targetIds || [];
  const minTargets = Number(skill.minTargets) || 0;
  if (targets.length > 0 && minTargets > 0) {
    state.activeSkill = {
      option: skill,
      targetIds: targets,
      minTargets,
      maxTargets: Number(skill.maxTargets) || 1,
      cardIds: needsCards ? [...selected] : [],
    };
    state.selectedTargets = [];
    renderAll();
    return;
  }

  advance({
    type: skill.type || 'use_skill',
    skillId: skill.skillId || '',
    cardIds: needsCards ? [...selected] : [],
    targetIds: [],
  });
}

function onConfirm() {
  const pend = state.pending;
  if (!pend || state.replay.active) return;

  if (state.activeSkill) {
    const active = state.activeSkill;
    const count = state.selectedTargets.length;
    if (count < active.minTargets || count > active.maxTargets) {
      showToast(`需要选择 ${active.minTargets === active.maxTargets ? active.minTargets : `${active.minTargets}~${active.maxTargets}`} 个目标`, 'error');
      return;
    }
    const option = active.option;
    advance({
      type: option.type || 'use_skill',
      skillId: option.skillId || '',
      cardIds: active.cardIds || [],
      targetIds: [...state.selectedTargets],
    });
    return;
  }

  switch (pend.kind) {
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
      const maxC = Number(pend.maxCards) || minC;
      if (state.selectedCards.length < minC || state.selectedCards.length > maxC) {
        showToast(`请选择 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌`, 'error');
        return;
      }
      advance({ type: 'choose', cardIds: [...state.selectedCards] });
      break;
    }
    case 'discard': {
      const minC = Number(pend.minCards) || 0;
      const maxC = Number(pend.maxCards) || minC;
      if (state.selectedCards.length < minC || state.selectedCards.length > maxC) {
        showToast(`请弃置 ${minC === maxC ? minC : `${minC}~${maxC}`} 张牌`, 'error');
        return;
      }
      advance({ type: 'discard', cardIds: [...state.selectedCards] });
      break;
    }
    case 'choose_target': {
      const minT = Number(pend.minTargets) || 1;
      const maxT = Number(pend.maxTargets) || minT;
      if (state.selectedTargets.length < minT || state.selectedTargets.length > maxT) {
        showToast(`请选择 ${minT === maxT ? minT : `${minT}~${maxT}`} 个目标`, 'error');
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

function onPass() {
  const pend = state.pending;
  if (!pend || state.replay.active) return;
  if (!pend.canCancel && pend.kind !== 'play_action') return;
  advance({ type: 'pass' });
}

function onEndPlay() {
  const pend = state.pending;
  if (!pend || state.replay.active) return;
  if (pend.kind !== 'play_action' || !pend.canEndPlay) return;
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
  state.activeSkill = null;
  state.finishedShown = false;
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
  state.activeSkill = null;
  state.finishedShown = false;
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
  $('statusTurn').textContent = `回放：第 ${state.replay.cursor} / ${state.replay.total} 步`;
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
