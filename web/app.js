// ============================================================================
// 三国杀 · 规则引擎 —— 浏览器前端（ES Module）
//
// 架构（保持单文件 app.js）：
//   * 服务类：GameState（对局/界面状态）、GameBridge（WASM 桥接适配）、SettingsStore（设置表单与本地持久化）。
//   * 模板工具类：SgsTemplates（身份、判定角标、阶段、体力、牌堆等纯展示模板）。
//   * 原生 Web Components（light DOM 复用全局设计系统与既有 DOM 测试契约）：
//     <sgs-seat>、<sgs-card>、<sgs-event-feed>、<sgs-pile-badges>、<sgs-chain-overlay>。
//   * WASM 桥：所有接口输入 / 输出都是 JSON 字符串，桥内部维护唯一的 Engine。
//   * 引擎从不阻塞：每次需要决策时挂起协程，页面读取 pendingRequest，
//     收集人类操作或让内置 AI（只读快照与请求）给出响应，再提交回去。
//   * 事件流由引擎排队，页面用 requestAnimationFrame 分批消费，动画只改
//     transform / opacity，配合 CSS 合成层保持 60fps。
// ============================================================================

import { generalArtUrl, cardArtUrl } from './asset_map.js';

const $ = (id) => document.getElementById(id);

// 静态资源版本号：确保更新前端 / WASM 后浏览器不会继续使用旧的 app.js / sgs_wasm.*。
const ASSET_VERSION = '20261229-visual-unify';
// 卡背 URL 直接在 app.js 内计算，不依赖 asset_map.js 新增导出，避免旧缓存导致模块加载失败。
const CARD_BACK_URL = new URL('./assets/cards/card_back.png', import.meta.url).href;

function cardBackUrl() {
  return CARD_BACK_URL;
}

const CATEGORY_KEYS = ['Basic', 'Trick', 'DelayedTrick', 'Weapon', 'Armor', 'OffensiveHorse', 'DefensiveHorse', 'Treasure'];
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
  pindian: 'ev-pindian',
};

const STORAGE_KEY = 'sgs_stage1_settings_v1';
const FEED_LIMIT = 36;
const BASE_STEP_DELAY = 320; // 回放 1x 时每步的基础间隔（毫秒）
const LANE_HOLD_MS = 1400; // 中央单行出牌轨道：每张牌停留展示时长（毫秒）
const LANE_FADE_MS = 280; // 停留结束后的原地渐隐时长（毫秒）
const LANE_FLY_MS = 240; // 新牌从出牌者角色框飞入轨道最右侧的时长（毫秒）
const LANE_MAX = 6; // 轨道同时最多展示 6 张，超出提前淘汰最左侧旧牌
const laneCardEls = new Map(); // instanceId -> HTMLElement（出牌轨道 keyed DOM 映射）
let laneSeq = 0;

class GameState {
  constructor() {
    Object.assign(this, {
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
      suppressedHoverCardId: null,
      arrangeTop: [],
      arrangeBottom: [],
      pickerSel: [],
      pickerReqId: '',
      armedSkill: null,
      guesses: {},
      skillEntries: [],
      eventQueue: [],
      lastEventAt: 0,
      lastChainedSeats: {},
      selfWasChained: false,
      aiTimer: 0,
      replayTimer: 0,
      humanDeadline: 0,
      humanTimerTotal: 0,
      timerRaf: 0,
      finishedShown: false,
      feedOpen: true,
      feedCount: 0,
      laneEntries: [],
      huogongShowcaseKey: null,
      pindianReveal: null,
      pindianRevealSeq: 0,
      pindianRevealTimer: 0,
      pindianRevealHideTimer: 0,
      pindianPanelKey: '',
      settings: {
        players: 5,
        seed: 20261227,
        hero: '',
        deckMode: 'military',
        expansions: { wind: true, fire: true, forest: true, mountain: true },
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
    });
  }

  resetSelection() {
    this.selectedCards = [];
    this.selectedTargets = [];
    this.arrangeTop = [];
    this.arrangeBottom = [];
    this.armedSkill = null;
    this.pickerSel = [];
    this.pickerReqId = '';
    this.suppressedHoverCardId = null;
  }

  resetEventPump() {
    this.eventQueue = [];
    this.lastEventAt = 0;
  }

  resetGuesses() {
    this.guesses = {};
  }
}

const state = new GameState();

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


// WASM 桥接适配器：把 Emscripten embind 的 JSON 字符串接口收敛为强类型语义方法，
// 对局/录像/场景等所有 raw 调用只通过本类进入。
class GameBridge {
  constructor(RawBridge) {
    this.raw = new RawBridge();
  }

  meta() {
    return parseBridge(this.raw.metaJson()) || {};
  }

  initGame(config) {
    return parseBridge(this.raw.initGame(JSON.stringify(config)));
  }

  initScenario(scenarioJson) {
    return parseBridge(this.raw.initScenarioJson(scenarioJson));
  }

  submit(response) {
    return parseBridge(this.raw.submitResponseJson(JSON.stringify(response)));
  }

  snapshot() {
    return parseNullable(this.raw.snapshotJson());
  }

  pending() {
    return parseNullable(this.raw.pendingJson());
  }

  events() {
    const parsed = parseBridge(this.raw.drainEventsJson());
    return Array.isArray(parsed) ? parsed : [];
  }

  aiResponse() {
    return parseBridge(this.raw.aiResponseJson());
  }

  defaultResponse() {
    return parseBridge(this.raw.defaultResponseJson());
  }

  exportReplayText() {
    return this.raw.exportReplayJson();
  }

  beginReplay(rawText) {
    return parseBridge(this.raw.replayBeginJson(rawText));
  }

  stepReplay() {
    return parseBridge(this.raw.replayStepJson(1));
  }

  leaveReplay() {
    if (this.raw && typeof this.raw.leaveReplay === 'function') this.raw.leaveReplay();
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

class SettingsStore {
  constructor(gameState) {
    this.state = gameState;
  }

  load() {
    const s = this.state.settings;
    try {
      const raw = localStorage.getItem(STORAGE_KEY);
      if (!raw) return;
      const saved = JSON.parse(raw);
      if (!saved || typeof saved !== 'object') return;
      for (const key of Object.keys(s)) {
        if (key in saved) s[key] = saved[key];
      }
    } catch (err) {
      /* localStorage 不可用时静默使用默认值 */
    }
    s.players = Math.max(2, Math.min(8, Number(s.players) || 5));
    s.seed = Number(s.seed) >>> 0;
    s.hero = typeof s.hero === 'string' ? s.hero : '';
    s.deckMode = ['military', 'standard'].includes(s.deckMode) ? s.deckMode : 'military';
    const exp = s.expansions && typeof s.expansions === 'object' ? s.expansions : {};
    s.expansions = {
      wind: exp.wind !== false,
      fire: exp.fire !== false,
      forest: exp.forest !== false,
      mountain: exp.mountain !== false,
    };
    s.timerSeconds = Math.max(5, Math.min(300, Number(s.timerSeconds) || 30));
    s.timerLimited = Boolean(s.timerLimited);
    s.aiDelay = Math.max(0, Math.min(1500, Number(s.aiDelay) || 0));
    s.liveSpeed = [1, 2, 4].includes(Number(s.liveSpeed)) ? Number(s.liveSpeed) : 1;
  }

  save() {
    try {
      localStorage.setItem(STORAGE_KEY, JSON.stringify(this.state.settings));
    } catch (err) {
      /* 忽略写入失败 */
    }
  }

  packEnabled(pack) {
    if (!pack || pack === 'standard') return true;
    const ids = { wind: 'setWind', fire: 'setFire', forest: 'setForest', mountain: 'setMountain' };
    const el = ids[pack] ? $(ids[pack]) : null;
    if (el) return Boolean(el.checked);
    return !this.state.settings.expansions || this.state.settings.expansions[pack] !== false;
  }

  fillOptions() {
    const playersSel = $('setPlayers');
    playersSel.innerHTML = '';
    const counts = (this.state.meta && this.state.meta.playerCounts) || [2, 3, 4, 5, 6, 7, 8];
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
    const generals = (this.state.meta && this.state.meta.generals) || [];
    const kingdomOrder = ['魏', '蜀', '吴', '群'];
    for (const kingdom of kingdomOrder) {
      const group = document.createElement('optgroup');
      group.label = `${kingdom}势力`;
      for (const g of generals) {
        if (g.kingdomName !== kingdom) continue;
        if (!this.packEnabled(g.pack || 'standard')) continue;
        const opt = document.createElement('option');
        opt.value = g.id;
        opt.textContent = `${g.name} · ${g.maxHp} 体力 · ${g.title}`;
        group.appendChild(opt);
      }
      if (group.children.length) heroSel.appendChild(group);
    }
  }

  syncForm() {
    const s = this.state.settings;
    $('setPlayers').value = String(s.players);
    $('setSeed').value = String(s.seed);
    $('setHero').value = s.hero || '';
    if ($('setWind')) $('setWind').checked = s.expansions.wind !== false;
    if ($('setFire')) $('setFire').checked = s.expansions.fire !== false;
    if ($('setForest')) $('setForest').checked = s.expansions.forest !== false;
    if ($('setMountain')) $('setMountain').checked = s.expansions.mountain !== false;
    if ($('setDeckMode')) $('setDeckMode').value = s.deckMode === 'standard' ? 'standard' : 'military';
    $('setTimerLimited').checked = Boolean(s.timerLimited);
    $('setTimerSeconds').value = String(s.timerSeconds);
    $('setAiDelay').value = String(s.aiDelay);
    $('aiDelayVal').textContent = `${s.aiDelay} ms`;
    $('setLiveSpeed').value = String(s.liveSpeed);
    this.updateHeroInfo();
  }

  readForm() {
    const s = this.state.settings;
    s.players = Math.max(2, Math.min(8, Number($('setPlayers').value) || 5));
    const seedRaw = Math.floor(Number($('setSeed').value));
    s.seed = Number.isFinite(seedRaw) && seedRaw >= 0 ? seedRaw >>> 0 : 20261227;
    s.hero = $('setHero').value || '';
    s.deckMode = $('setDeckMode') && $('setDeckMode').value === 'standard' ? 'standard' : 'military';
    if ($('setWind')) {
      s.expansions = {
        wind: $('setWind').checked,
        fire: $('setFire').checked,
        forest: $('setForest').checked,
        mountain: $('setMountain').checked,
      };
    }
    s.timerLimited = Boolean($('setTimerLimited').checked);
    s.timerSeconds = Math.max(5, Math.min(300, Math.floor(Number($('setTimerSeconds').value)) || 30));
    s.aiDelay = Math.max(0, Math.min(1500, Math.floor(Number($('setAiDelay').value)) || 0));
    s.liveSpeed = [1, 2, 4].includes(Number($('setLiveSpeed').value)) ? Number($('setLiveSpeed').value) : 1;
  }

  updateHeroInfo() {
    const info = $('heroInfo');
    if (!info) return;
    const heroId = $('setHero') ? $('setHero').value : '';
    const generals = (this.state.meta && this.state.meta.generals) || [];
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
}

const settingsStore = new SettingsStore(state);

// ---------------------------------------------------------------------------
// 启动与模块加载
// ---------------------------------------------------------------------------

async function boot() {
  settingsStore.load();
  bindUi();
  requestAnimationFrame(mainFrame);
  await initModuleAndGame();
}

async function initModuleAndGame() {
  closeModal('bootModal');
  $('statusMode').textContent = '加载模块';
  try {
    const mod = await import(`./sgs_wasm.js?v=${ASSET_VERSION}`);
    const createSgsModule = mod.default || mod.createSgsModule;
    if (typeof createSgsModule !== 'function') {
      throw new Error('web/sgs_wasm.js 未导出 createSgsModule（请用 Emscripten 构建 sgs_wasm 目标）');
    }
    const instance = await createSgsModule({
      locateFile: (path) => `./${path}?v=${ASSET_VERSION}`,
    });
    if (!instance || typeof instance.SgsBridge !== 'function') {
      throw new Error('WASM 模块缺少 SgsBridge 绑定');
    }
    state.bridge = new GameBridge(instance.SgsBridge);
    state.meta = state.bridge.meta();
    buildMetaIndex();
    settingsStore.fillOptions();
    settingsStore.syncForm();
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
    settingsStore.readForm();
    settingsStore.save();
    closeModal('settingsModal');
    startNewGame();
  });
  $('btnDice').addEventListener('click', () => {
    const seed = Math.floor(Math.random() * 0xffffffff) >>> 0;
    $('setSeed').value = String(seed);
  });
  $('setHero').addEventListener('change', () => settingsStore.updateHeroInfo());
  const packToggleKeys = { setWind: 'wind', setFire: 'fire', setForest: 'forest', setMountain: 'mountain' };
  for (const id of Object.keys(packToggleKeys)) {
    const el = $(id);
    if (!el) continue;
    el.addEventListener('change', () => {
      state.settings.expansions[packToggleKeys[id]] = Boolean(el.checked);
      const currentHero = $('setHero').value;
      const currentPlayers = $('setPlayers').value;
      settingsStore.fillOptions();
      if (Array.from($('setPlayers').options).some((o) => o.value === currentPlayers)) $('setPlayers').value = currentPlayers;
      const still = Array.from($('setHero').options).some((o) => o.value === currentHero);
      $('setHero').value = still ? currentHero : '';
      settingsStore.updateHeroInfo();
      settingsStore.save();
    });
  }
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
  if ($('btnRecast')) $('btnRecast').addEventListener('click', onRecast);
  const pickerConfirm = $('btnPickerConfirm');
  if (pickerConfirm) pickerConfirm.addEventListener('click', onPickerConfirm);
  const pindianConfirm = $('btnPindianConfirm');
  if (pindianConfirm) {
    pindianConfirm.addEventListener('click', (ev) => {
      ev.stopPropagation();
      if (!state.pindianReveal) onConfirm();
    });
  }
  const pindianPanelEl = $('pindianPanel');
  if (pindianPanelEl) {
    pindianPanelEl.addEventListener('click', (ev) => {
      if (ev.target && ev.target.closest && ev.target.closest('button')) return;
      if (state.pindianReveal) dismissPindianReveal();
    });
  }
  window.addEventListener('resize', () => {
    scheduleHandLayout();
    scheduleSeatLayout();
    layoutLane();
  });
  initHandLayoutObserver();
  initSeatLayoutObserver();
  initCenterSafeObserver();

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
  bindHeroDetailPopover();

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
    if (state.feedOpen && !isDesktopFeedLayout()) {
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
    settingsStore.fillOptions();
    settingsStore.syncForm();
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
    deckMode: s.deckMode === 'standard' ? 'standard' : 'military',
    expansions: {
      wind: s.expansions.wind !== false,
      fire: s.expansions.fire !== false,
      forest: s.expansions.forest !== false,
      mountain: s.expansions.mountain !== false,
    },
    timerMode: s.timerLimited ? 'limited' : 'unlimited',
    turnTimeMs: Math.max(5, Number(s.timerSeconds) || 30) * 1000,
  };
  const res = state.bridge.initGame(config);
  if (!res || !res.ok) {
    showToast((res && res.error) || '开局失败', 'error');
    return;
  }
  state.finishedShown = false;
  state.resetEventPump();
  state.snapshot = null;
  state.pending = null;
  state.resetSelection();
  state.resetGuesses();
  clearFlyLayer();
  if ($('eventFeed') && typeof $('eventFeed').clear === 'function') $('eventFeed').clear();
  resetReplayMeta();
  ingestEvents();
  refresh();
}

// 自动化验收专用：通过 WASM 场景接口直接载入确定性牌局并刷新真实 UI（仅 ?laneDebug=1 暴露）。
function loadScenarioForAutomation(scenarioJson) {
  if (!state.bridge) return { ok: false, error: '尚未初始化桥接模块' };
  stopAllTimers();
  state.replay.active = false;
  state.replay.paused = false;
  state.replay.cursor = 0;
  state.replay.total = 0;
  $('replayBar').classList.add('hidden');
  closeModal('gameOverModal');
  const res = state.bridge.initScenario(JSON.stringify(scenarioJson));
  if (!res || !res.ok) return res || { ok: false, error: '场景加载失败' };
  state.finishedShown = false;
  state.resetEventPump();
  state.snapshot = null;
  state.pending = null;
  state.resetSelection();
  state.resetGuesses();
  clearFlyLayer();
  if ($('eventFeed') && typeof $('eventFeed').clear === 'function') $('eventFeed').clear();
  resetReplayMeta();
  ingestEvents();
  refresh();
  return res;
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
  const events = state.bridge.events();
  if (!events.length) return;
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
    const res = state.bridge.submit(response);
    if (res && res.ok === false) {
      showToast(res.error || '操作未被接受', 'error');
    }
  }
  ingestEvents();
  refresh();
}

function refresh(snapshotOverride) {
  if (!state.bridge) return;
  const snap = snapshotOverride !== undefined ? snapshotOverride : state.bridge.snapshot();
  const pend = state.replay.active ? null : state.bridge.pending();
  const previous = state.pending;
  const isNewRequest = !pend || !previous || pend.requestId !== previous.requestId || pend.player !== previous.player;

  state.snapshot = snap || null;
  state.pending = pend || null;

  if (isNewRequest) state.resetSelection();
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
    const resp = state.bridge.aiResponse();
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
      const resp = state.bridge.defaultResponse();
      if (resp && resp.type) advance(resp);
    }
    return;
  }
  state.timerRaf = requestAnimationFrame(timerFrame);
}

// ---------------------------------------------------------------------------
// 事件队列：requestAnimationFrame 批量消费 + 视觉反馈
// ---------------------------------------------------------------------------

// 战报流 Web Component：只负责条目渲染、上限裁剪、滚动与计数徽标同步。
class SgsEventFeedElement extends HTMLElement {
  appendEvent(ev) {
    const item = document.createElement('div');
    item.className = 'feed-item ' + (FEED_CLASS[ev.type] || 'ev-system');
    item.textContent = ev.text || '';
    this.appendChild(item);
    while (this.children.length > FEED_LIMIT) this.removeChild(this.firstChild);
    this.scrollTop = this.scrollHeight;
    state.feedCount += 1;
    this.updateCount();
  }

  clear() {
    this.innerHTML = '';
    state.feedCount = 0;
    this.updateCount();
  }

  updateCount() {
    const el = $('feedCount');
    if (el) el.textContent = String(state.feedCount);
  }
}

customElements.define('sgs-event-feed', SgsEventFeedElement);

function toggleFeed() {
  setFeedOpen(!state.feedOpen);
}

function setFeedOpen(open) {
  state.feedOpen = Boolean(open);
  applyFeedLayout();
}

// 桌面宽屏判定与 CSS 的桌面 @media (min-width: 1025px) and (min-height: 600px) 完全一致；
// 其余（横屏矮宽屏 / 竖屏窄高屏 / 平板）战报一律默认折叠为抽屉。
function isDesktopFeedLayout() {
  return window.matchMedia('(min-width: 1025px) and (min-height: 600px)').matches;
}

function initFeedLayout() {
  const mq = window.matchMedia('(min-width: 1025px) and (min-height: 600px)');
  state.feedOpen = isDesktopFeedLayout();
  applyFeedLayout();
  const onChange = () => {
    state.feedOpen = isDesktopFeedLayout();
    applyFeedLayout();
  };
  if (mq.addEventListener) mq.addEventListener('change', onChange);
  else if (mq.addListener) mq.addListener(onChange);
}

function applyFeedLayout() {
  const ws = $('workspace');
  const btn = $('btnToggleFeed');
  if (!ws || !btn) return;
  const desktop = isDesktopFeedLayout();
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

// 全站唯一暗金 Tooltip：data-tip-title / data-tip-desc(或 data-tip-body) / data-tip-state。
// 桌面悬停或键盘聚焦显示，自动视口边界防溢出；触屏长按显示并在松手后自动消隐，绝不滞留。
function bindSkillTooltip() {
  const tip = $('sgs-tooltip');
  if (!tip) return;
  let touchTimer = 0;
  let hideTimer = 0;
  let activeTarget = null;

  const hide = () => {
    clearTimeout(hideTimer);
    hideTimer = 0;
    activeTarget = null;
    tip.classList.remove('show');
  };

  const position = (target) => {
    const rect = target.getBoundingClientRect();
    const tw = tip.offsetWidth;
    const th = tip.offsetHeight;
    const vw = window.innerWidth || document.documentElement.clientWidth || 1280;
    const vh = window.innerHeight || document.documentElement.clientHeight || 720;
    let x = rect.left + rect.width / 2 - tw / 2;
    x = Math.max(8, Math.min(Math.max(8, vw - tw - 8), x));
    let y = rect.top - th - 10;
    if (y < 8) y = rect.bottom + 10;
    y = Math.max(8, Math.min(Math.max(8, vh - th - 8), y));
    tip.style.left = `${Math.round(x)}px`;
    tip.style.top = `${Math.round(y)}px`;
  };

  const show = (target) => {
    if (!target || !target.dataset || !target.dataset.tipTitle) return;
    clearTimeout(hideTimer);
    hideTimer = 0;
    activeTarget = target;
    const title = target.dataset.tipTitle || '';
    const desc = target.dataset.tipBody || target.dataset.tipDesc || '';
    const stateText = target.dataset.tipState || '';
    const stateLocked = target.dataset.tipStateLocked === '1';
    tip.innerHTML =
      `<strong>${esc(title)}</strong>` +
      (desc ? `<span class="tip-desc">${esc(desc)}</span>` : '') +
      (stateText ? `<span class="tip-state${stateLocked ? ' locked' : ''}">${esc(stateText)}</span>` : '');
    tip.classList.add('show');
    position(target);
  };

  document.addEventListener('mouseover', (ev) => {
    if (!window.matchMedia || !window.matchMedia('(hover: hover) and (pointer: fine)').matches) return;
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (!target) return;
    if (activeTarget === target && tip.classList.contains('show')) return;
    show(target);
  });
  document.addEventListener('mouseout', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (!target) return;
    if (ev.relatedTarget && target.contains(ev.relatedTarget)) return;
    if (activeTarget === target) hide();
  });
  document.addEventListener('focusin', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (target) show(target);
  });
  document.addEventListener('focusout', (ev) => {
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (target && activeTarget === target) hide();
  });
  document.addEventListener('touchstart', (ev) => {
    clearTimeout(touchTimer);
    clearTimeout(hideTimer);
    hideTimer = 0;
    const target = ev.target && ev.target.closest ? ev.target.closest('[data-tip-title]') : null;
    if (!target) {
      hide();
      return;
    }
    touchTimer = setTimeout(() => show(target), 420);
  }, { passive: true });
  document.addEventListener('touchmove', () => {
    clearTimeout(touchTimer);
    touchTimer = 0;
  }, { passive: true });
  document.addEventListener('touchend', () => {
    clearTimeout(touchTimer);
    touchTimer = 0;
    if (activeTarget) {
      clearTimeout(hideTimer);
      hideTimer = setTimeout(hide, 1100);
    }
  }, { passive: true });
  document.addEventListener('touchcancel', () => {
    clearTimeout(touchTimer);
    touchTimer = 0;
    hide();
  }, { passive: true });
  window.addEventListener('scroll', hide, { passive: true, capture: true });
  window.addEventListener('resize', hide, { passive: true });
}

let hideHeroDetailPopover = () => {};

// 官方风角色详情浮窗：暗金统一视觉；桌面 hover 140ms 防抖，触屏长按 350ms 弹出、松手/点空白关闭。
// 定位优先 CSS Anchor Positioning（.hero-detail-anchor + position-try-fallbacks），不支持时 JS 回退翻转防出屏。
function bindHeroDetailPopover() {
  const pop = $('hero-detail-popover');
  if (!pop) return;
  const fineHover = () => Boolean(window.matchMedia && window.matchMedia('(hover: hover) and (pointer: fine)').matches);
  const anchorSupported = Boolean(window.CSS && CSS.supports && CSS.supports('top', 'anchor(bottom)'));
  let activeHost = null;
  let pendingHost = null;
  let hoverTimer = 0;
  let touchTimer = 0;
  let touchStart = null;
  let longPressed = false;
  let suppressClickUntil = 0;

  const seatHostFromEvent = (ev) => {
    if (!ev || !ev.target || !ev.target.closest) return null;
    if (ev.target.closest('[data-tip-title]')) return null;
    const host = ev.target.closest('#seats .seat, #selfHero');
    if (!host || !host.dataset || !host.dataset.seat) return null;
    return host;
  };

  const distanceToHuman = (seat) => {
    const snap = state.snapshot;
    if (!snap || !Array.isArray(snap.players) || snap.humanSeat < 0) return null;
    const humanSeat = snap.humanSeat;
    if (seat === humanSeat) return 0;
    const me = snap.players[humanSeat];
    const target = snap.players[seat];
    if (!me || !target || !me.alive || !target.alive) return null;
    const n = snap.players.length;
    let cw = 0;
    for (let step = 1; step <= n; step += 1) {
      const s = (humanSeat + step) % n;
      if (!snap.players[s] || !snap.players[s].alive) continue;
      if (s === seat) break;
      cw += 1;
    }
    const total = snap.players.filter((p) => p.alive).length;
    if (total <= 1) return 0;
    let d = Math.min(cw, total - cw);
    if ((me.skillIds || []).includes('mashu')) d -= 1;
    if ((me.equips || []).some((c) => Number(c.category) === 5)) d -= 1;
    if ((target.equips || []).some((c) => Number(c.category) === 6)) d += 1;
    return Math.max(1, d);
  };

  const buildHtml = (host) => {
    const snap = state.snapshot;
    const seat = Number(host && host.dataset ? host.dataset.seat : -1);
    const p = snap && Array.isArray(snap.players) && seat >= 0 ? snap.players[seat] : null;
    if (!p) return '';
    const humanSeat = snap.humanSeat;
    const roleKnown = p.seat === humanSeat || p.roleRevealed || !p.alive || snap.finished;
    const roleName = roleKnown ? (p.roleName || '未知') : '未知';
    const kg = KINGDOM_CLASS[p.kingdom] || 'kg-qun';
    const kingdomName = p.kingdomName || '群';
    const statuses = [];
    if (!p.alive) statuses.push({ text: '阵亡', cls: 'danger' });
    if (p.chained) statuses.push({ text: '横置', cls: 'warn' });
    if (p.turnedOver) statuses.push({ text: '翻面', cls: 'warn' });
    if (p.drunk) statuses.push({ text: '酒气', cls: 'warn' });
    if (!statuses.length) statuses.push({ text: '常态', cls: '' });
    const dist = distanceToHuman(p.seat);
    const range = Math.max(1, Number(p.attackRange) || 1);
    const equips = Array.isArray(p.equips) ? p.equips : [];
    const judges = Array.isArray(p.judgeZone) ? p.judgeZone : [];
    const equipText = equips.length
      ? equips.map((c) => `${c.typeName || '装备'}${c.suitSymbol || ''}${c.rankName || ''}`).join('、')
      : '无装备';
    const judgeText = judges.length
      ? judges.map((c) => `${c.typeName || '判定牌'}${c.suitSymbol || ''}${c.rankName || ''}`).join('、')
      : '无判定牌';
    const skills = (p.skillIds || []).map((sid, i) => {
      const name = (p.skillNames && p.skillNames[i]) || '';
      const meta = skillMeta(sid, name);
      return { name: meta.name || name || sid, desc: meta.desc || '暂无规则描述' };
    });
    const skillHtml = skills.length
      ? skills.map((s) => `<div class="hd-skill"><div class="hd-skill-name">【${esc(s.name)}】</div><div class="hd-skill-desc">${esc(s.desc)}</div></div>`).join('')
      : '<div class="hd-value">无技能</div>';
    return (
      `<div class="hd-head">` +
        `<span class="hd-name">${esc(p.generalName || '未知武将')}</span>` +
        `<span class="hd-kingdom ${kg}">${esc(kingdomName)}</span>` +
        `<span class="hd-role">${esc(roleName)}</span>` +
      `</div>` +
      `<div class="hd-meta">` +
        `<span class="hd-pill">势力：${esc(kingdomName)}</span>` +
        `<span class="hd-pill">体力：${esc(p.hp)}/${esc(p.maxHp)}</span>` +
        `<span class="hd-pill">攻击范围：${range}</span>` +
        `<span class="hd-pill">与您距离：${dist === null ? '—' : dist}${p.seat === humanSeat ? '（本人）' : ''}</span>` +
        statuses.map((s) => `<span class="hd-pill ${s.cls}">${esc(s.text)}</span>`).join('') +
      `</div>` +
      `<div class="hd-row"><span class="hd-label">装备</span><span class="hd-value hd-equips">${esc(equipText)}</span></div>` +
      `<div class="hd-row"><span class="hd-label">判定</span><span class="hd-value hd-judges">${esc(judgeText)}</span></div>` +
      `<div class="hd-section-title">武将技能</div>` +
      `<div class="hd-skills">${skillHtml}</div>`
    );
  };

  const fallbackPosition = (host) => {
    if (anchorSupported) return;
    const r = host.getBoundingClientRect();
    const pr = pop.getBoundingClientRect();
    let left = r.right + 12;
    if (left + pr.width > window.innerWidth - 8) left = r.left - pr.width - 12;
    left = Math.max(8, Math.min(window.innerWidth - pr.width - 8, left));
    let top = r.top;
    if (top + pr.height > window.innerHeight - 8) top = window.innerHeight - pr.height - 8;
    top = Math.max(8, top);
    pop.style.left = `${Math.round(left)}px`;
    pop.style.top = `${Math.round(top)}px`;
  };

  const hide = () => {
    clearTimeout(hoverTimer);
    hoverTimer = 0;
    pendingHost = null;
    if (activeHost) activeHost.classList.remove('hero-detail-anchor');
    if (touchStart && touchStart.host) touchStart.host.classList.remove('hero-detail-anchor');
    activeHost = null;
    pop.classList.add('hidden');
    pop.setAttribute('aria-hidden', 'true');
  };
  hideHeroDetailPopover = hide;

  const show = (host) => {
    if (!host || !host.isConnected) return;
    const html = buildHtml(host);
    if (!html) return;
    if (activeHost && activeHost !== host) activeHost.classList.remove('hero-detail-anchor');
    activeHost = host;
    host.classList.add('hero-detail-anchor');
    pop.innerHTML = html;
    pop.style.removeProperty('left');
    pop.style.removeProperty('top');
    pop.style.removeProperty('margin-left');
    pop.classList.remove('hidden');
    pop.setAttribute('aria-hidden', 'false');
    fallbackPosition(host);
    if (anchorSupported) {
      // CSS Anchor Positioning 优先定位；若浏览器在极端视口仍无法翻转，再以视口边界兜底，保证绝不裁切出屏。
      const pr = pop.getBoundingClientRect();
      const vw = window.innerWidth;
      const vh = window.innerHeight;
      const hostRect = host.getBoundingClientRect();
      const overflows = pr.left < 8 || pr.right > vw - 8 || pr.top < 8 || pr.bottom > vh - 8;
      // flip-inline 已自动翻到左侧，但浏览器会吞掉外侧 margin；补回 12px 呼吸间距，保持紧邻不贴边。
      const sideGapLeft = hostRect.left - pr.right;
      const sideGapRight = pr.left - hostRect.right;
      const tightSide = (sideGapLeft >= 0 && sideGapLeft < 8) || (sideGapRight >= 0 && sideGapRight < 8);
      if (overflows || tightSide) {
        const r = hostRect;
        let left = r.right + 12;
        if (left + pr.width > vw - 8) left = r.left - pr.width - 12;
        left = Math.max(8, Math.min(vw - pr.width - 8, left));
        let top = r.top;
        if (top + pr.height > vh - 8) top = vh - pr.height - 8;
        top = Math.max(8, top);
        pop.style.marginLeft = '0px';
        pop.style.left = `${Math.round(left)}px`;
        if (overflows) pop.style.top = `${Math.round(top)}px`;
      }
    }
  };

  document.addEventListener('pointerover', (ev) => {
    if (!fineHover() || ev.pointerType === 'touch') return;
    const host = seatHostFromEvent(ev);
    if (!host) return;
    if (ev.relatedTarget && host.contains(ev.relatedTarget)) return;
    if (activeHost === host) return;
    clearTimeout(hoverTimer);
    pendingHost = host;
    hoverTimer = setTimeout(() => {
      hoverTimer = 0;
      if (pendingHost === host) show(host);
    }, 140);
  });

  document.addEventListener('pointerout', (ev) => {
    const host = seatHostFromEvent(ev);
    if (!host) return;
    if (ev.relatedTarget && host.contains(ev.relatedTarget)) return;
    if (pendingHost === host) {
      clearTimeout(hoverTimer);
      hoverTimer = 0;
      pendingHost = null;
    }
    if (activeHost === host) hide();
  });

  // 移动端/触屏：长按约 350ms 弹出；阻止系统长按菜单；松手/轻触空白关闭，短按不拦截正常单击选目标。
  document.addEventListener('pointerdown', (ev) => {
    if (ev.pointerType === 'mouse') {
      if (fineHover()) {
        const host = seatHostFromEvent(ev);
        if (!host && activeHost) hide();
      }
      return;
    }
    const host = seatHostFromEvent(ev);
    if (!host) {
      hide();
      return;
    }
    if (activeHost) hide();
    touchStart = { x: ev.clientX, y: ev.clientY, host };
    longPressed = false;
    clearTimeout(touchTimer);
    touchTimer = setTimeout(() => {
      touchTimer = 0;
      if (!touchStart || touchStart.host !== host) return;
      longPressed = true;
      suppressClickUntil = Date.now() + 650;
      show(host);
    }, 350);
  }, { passive: true });

  document.addEventListener('pointermove', (ev) => {
    if (!touchStart) return;
    if (Math.hypot((ev.clientX || 0) - touchStart.x, (ev.clientY || 0) - touchStart.y) > 10) {
      clearTimeout(touchTimer);
      touchTimer = 0;
      touchStart = null;
      longPressed = false;
      hide();
    }
  }, { passive: true });

  const endTouch = () => {
    clearTimeout(touchTimer);
    touchTimer = 0;
    touchStart = null;
    if (longPressed) {
      longPressed = false;
      hide();
    }
  };
  document.addEventListener('pointerup', endTouch, { passive: true });
  document.addEventListener('pointercancel', () => {
    clearTimeout(touchTimer);
    touchTimer = 0;
    touchStart = null;
    longPressed = false;
    hide();
  }, { passive: true });

  document.addEventListener('contextmenu', (ev) => {
    if (ev.target && ev.target.closest && ev.target.closest('#seats .seat, #selfHero')) ev.preventDefault();
  });

  document.addEventListener('click', (ev) => {
    if (Date.now() < suppressClickUntil && ev.target && ev.target.closest && ev.target.closest('#seats .seat, #selfHero')) {
      ev.stopPropagation();
      ev.preventDefault();
      suppressClickUntil = 0;
    }
  }, true);

  window.addEventListener('scroll', hide, { passive: true, capture: true });
  window.addEventListener('resize', hide, { passive: true });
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
  if ($('eventFeed') && typeof $('eventFeed').appendEvent === 'function') $('eventFeed').appendEvent(ev);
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
      spawnTargetLines(ev);
      break;
    case 'use_card':
      enqueueEventCard(ev);
      spawnTargetLines(ev);
      break;
    case 'respond_card':
      enqueueEventCard(ev);
      spawnTargetLines(ev);
      break;
    case 'wuxie':
      enqueueEventCard(ev);
      spawnTargetLines(ev);
      break;
    case 'pindian':
      // 拼点亮牌统一由暗金拼点面板承载，禁止再叠加 #centerBanner 重复文字条
      showPindianReveal(ev);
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

function hideCenterBanner() {
  const el = $('centerBanner');
  if (!el) return;
  if (el.getAnimations) el.getAnimations().forEach((a) => a.cancel());
  el.classList.add('hidden');
}

function clearPindianRevealTimers() {
  if (state.pindianRevealTimer) {
    clearTimeout(state.pindianRevealTimer);
    state.pindianRevealTimer = 0;
  }
  if (state.pindianRevealHideTimer) {
    clearTimeout(state.pindianRevealHideTimer);
    state.pindianRevealHideTimer = 0;
  }
}

// 新开局 / 场景载入 / 回放切换：清空火攻展示牌与拼点浮层状态（含挂起计时器）。
function resetCenterOverlayState() {
  clearPindianRevealTimers();
  state.pindianReveal = null;
  state.pindianPanelKey = '';
  state.huogongShowcaseKey = null;
  state.pindianRevealSeq = 0;
  for (const id of ['huogongShowcase', 'pindianPanel']) {
    const el = $(id);
    if (el) {
      el.classList.add('hidden');
      el.classList.remove('pindian-reveal', 'pindian-selection', 'is-leaving');
    }
  }
  const host = $('huogongShownCard');
  if (host) host.innerHTML = '';
  const table = $('table');
  if (table) table.classList.remove('showcase-open', 'pindian-open');
}

function dismissPindianReveal() {
  if (!state.pindianReveal) return;
  clearPindianRevealTimers();
  const panel = $('pindianPanel');
  if (panel) panel.classList.add('is-leaving');
  state.pindianRevealHideTimer = setTimeout(() => {
    state.pindianRevealHideTimer = 0;
    state.pindianReveal = null;
    renderPindianPanel();
  }, 280);
}

// 拼点事件只进入统一暗金拼点面板（不再生成冷蓝 .pindian-fx，也不叠加 #centerBanner）。
function showPindianReveal(ev) {
  const snap = state.snapshot;
  if (!snap) return;
  const ids = Array.isArray(ev.cardIds) ? ev.cardIds : [];
  const c1 = cardInfoById(ids[0]);
  const c2 = cardInfoById(ids[1]);
  if (!c1 || !c2) return;
  const v1 = Number(ev.value) || 0;
  const v2 = Number(ev.value2) || 0;
  clearPindianRevealTimers();
  hideCenterBanner();
  state.pindianRevealSeq += 1;
  state.pindianReveal = {
    initiator: ev.player,
    target: ev.target,
    initiatorCard: c1,
    targetCard: c2,
    initiatorValue: v1,
    targetValue: v2,
    initiatorWon: v1 > v2,
    tie: v1 === v2,
    eventText: ev.text || '',
  };
  state.pindianPanelKey = '';
  renderPindianPanel();
  // 停留约 1.4s 后平滑淡出；点击面板可提前收起。
  state.pindianRevealTimer = setTimeout(() => {
    state.pindianRevealTimer = 0;
    if (state.pindianReveal) dismissPindianReveal();
  }, 1400);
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
  const lane = $('table-card-lane');
  if (lane) {
    lane.innerHTML = '';
    lane.style.removeProperty('--lane-step');
    lane.style.removeProperty('--lane-overlap');
  }
  for (const entry of state.laneEntries) {
    if (!entry) continue;
    if (entry.timer) clearTimeout(entry.timer);
    if (entry.fadeTimer) clearTimeout(entry.fadeTimer);
  }
  state.laneEntries = [];
  laneCardEls.clear();
  const fx = $('fxLayer');
  if (fx) fx.innerHTML = '';
  clearTargetLines();
  // 新开局 / 回放切换时重置中央展示与拼点浮层状态
  resetCenterOverlayState();
  // 新开局 / 回放切换时重置手牌 DOM 映射（正常快照更新绝不重建手牌）
  resetHandDom();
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

// 统一背面牌构造：所有暗置牌 / 飞行牌背都复用 .sgs-card.card-back + 100% 铺满的 card-back-img。
// caption 仅作为底部半透明渐变条叠在卡背底部（不套内层黑框、不缩成小卡背）。
function makeCardBackEl(tagName, extraClass, caption) {
  const face = document.createElement(tagName || 'span');
  face.className = `sgs-card card-back${extraClass ? ` ${extraClass}` : ''}`;
  const img = document.createElement('img');
  img.className = 'card-back-img';
  img.src = cardBackUrl();
  img.alt = '';
  img.draggable = false;
  img.setAttribute('aria-hidden', 'true');
  face.appendChild(img);
  if (caption) {
    const cap = document.createElement('span');
    cap.className = 'picker-caption card-back-caption';
    cap.textContent = caption;
    face.appendChild(cap);
  }
  return face;
}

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
    const el = makeCardBackEl('div', 'fx-card-back' + (cfg.self ? ' fx-self' : ''));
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
    nature: (meta && meta.nature) || (base && base.nature) || (typeName === '火杀' ? 'fire' : typeName === '雷杀' ? 'thunder' : 'normal'),
  };
}

// 卡牌 Web Component：手牌 / 出牌轨道 / 弃牌 / 选牌浮层共用同一牌面渲染与羽化水墨样式。
class SgsCardElement extends HTMLElement {
  constructor() {
    super();
    this._card = null;
    this._opts = {};
    this._rendered = false;
  }

  configure(card, opts = {}) {
    this._card = card;
    this._opts = opts;
    this._rendered = false;
    this.render();
    return this;
  }

  connectedCallback() {
    if (this._card && !this._rendered) this.render();
  }

  static create(card, opts = {}) {
    return document.createElement('sgs-card').configure(card, opts);
  }

  static entity(card, opts = {}) {
    return SgsCardElement.create(card, { ...opts, variant: 'played' });
  }

  static hand(card, opts = {}) {
    return SgsCardElement.create(card, { ...opts, variant: 'hand' });
  }

  static picker(card) {
    return SgsCardElement.create(card, { variant: 'picker' });
  }

  static faceHtml(card, opts = {}) {
    const o = opts || {};
    const artUrl = cardArtUrl(card);
    const corner =
      `<span class="card-corner"><span class="card-rank">${esc(card.rankName || '')}</span>` +
      `<span class="card-suit">${esc(card.suitSymbol || '')}</span></span>`;
    const title = esc(card.typeName || '牌');
    const nameBlock = card.nature === 'fire'
      ? `<div class="card-name card-name--fire">
  <span class="card-name-wrap">
    <span class="card-name-text">${title}</span>
    <svg class="card-nature-fx card-nature-fx--fire" viewBox="0 0 36 28" aria-hidden="true">
    <!-- 顶部中空大卷弧主焰：自字右腾空拱起，向右上方高昂收尖，下方留出通透宣纸弧空 -->
    <path d="M2 16.5 C3.5 9.5, 9 4.5, 17.5 4.2 C23.5 4, 28.5 2.5, 34 0.5 C29.5 5.8, 24 8.8, 17.5 8.8 C11.5 8.8, 7.2 11.8, 5 17.5 C3.8 19.2, 1.5 18.4, 2 16.5 Z" fill="#a81d13" fill-opacity="0.90"/>
    <!-- 中部内卷火舌：先微落再向上蹿卷，与主焰间保留宽敞负空间，彻底打破横条堆叠感 -->
    <path d="M6.5 19.5 C11 20.5, 15.5 18.5, 19.5 14.5 C22 12, 25 10.8, 28.5 10.8 C25 13.8, 22.8 17.5, 18.8 20.8 C14.5 24, 9.5 23.5, 5.8 21.5 C4.8 21, 5.2 19.2, 6.5 19.5 Z" fill="#c93616" fill-opacity="0.84"/>
    <!-- 底部跃动小飞焰：轻盈向上勾卷，点缀余势 -->
    <path d="M11.5 25 C15.5 25.2, 19.5 23.5, 23.5 19.8 C21.8 23.8, 18.2 26.8, 13.2 26.8 C11 26.8, 10 25.5, 11.5 25 Z" fill="#b82414" fill-opacity="0.72"/>
  </svg>
  </span>
</div>`
      : card.nature === 'thunder'
        ? `<div class="card-name card-name--thunder">
  <span class="card-name-wrap">
    <span class="card-name-text">${title}</span>
    <svg class="card-nature-fx card-nature-fx--thunder" viewBox="0 0 40 28" aria-hidden="true">
      <!-- 主裂雷：自字右劈出，折角利落饱满、尖端如矛 -->
      <path d="M1 17.5 L17.5 7.5 L15.8 12.2 L39 2 L11.5 19.2 L13.2 14.4 L2 20.5 Z" fill="#162f6e" fill-opacity="0.92"/>
      <!-- 同向伴生细雷锋：与主雷保持清晰留白，呼应劈裂动势 -->
      <path d="M4 23.2 L16.5 19.3 L15.5 21.3 L28.5 16.5 L12.5 24.4 L13.4 22.4 L4.5 25 Z" fill="#2f5eb8" fill-opacity="0.72"/>
    </svg>
  </span>
</div>`
        : `<span class="card-name"><span class="card-name-wrap"><span class="card-name-text">${title}</span></span></span>`;
    return (
      (artUrl
        ? `<span class="card-art-wrap"><img class="card-art" src="${artUrl}" alt="" draggable="false"${o.lazy ? ' loading="lazy"' : ''}></span>`
        : '') +
      corner +
      nameBlock +
      `<span class="card-type-hint">${esc(o.typeHint || card.categoryName || '牌')}</span>` +
      (o.orderIndex ? `<span class="card-order">${o.orderIndex}</span>` : '') +
      (o.badge ? `<span class="card-badge">${esc(o.badge)}</span>` : '')
    );
  }

  render() {
    const card = this._card;
    if (!card) return;
    const o = this._opts || {};
    const variant = o.variant || 'played';
    const isRed = card.suit === 1 || card.suit === 3;
    const artUrl = cardArtUrl(card);
    this.replaceChildren();
    if (variant === 'hand') {
      this.className = `sgs-card card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
      this.dataset.id = String(card.id);
      if (CATEGORY_KEYS[card.category]) this.dataset.category = CATEGORY_KEYS[card.category];
      if (card.nature) this.dataset.nature = card.nature;
      if (o.selected) this.classList.add('selected');
      if (o.playable) this.classList.add('playable');
      if (o.readonly) this.classList.add('readonly');
      this.setAttribute('role', 'button');
      this.tabIndex = 0;
      this.removeAttribute('title');
      this.dataset.tipTitle = card.typeName || card.label || '手牌';
      this.dataset.tipDesc = [card.label || '', card.desc || ''].filter(Boolean).join('\n');
      this.innerHTML = SgsCardElement.faceHtml(card, { orderIndex: o.orderIndex, lazy: true });
    } else if (variant === 'picker') {
      this.className = `sgs-card card picker-face ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}`;
      if (CATEGORY_KEYS[card.category]) this.dataset.category = CATEGORY_KEYS[card.category];
      if (card.nature) this.dataset.nature = card.nature;
      this.innerHTML = SgsCardElement.faceHtml(card, {});
    } else {
      this.className = `sgs-card card played-card ${isRed ? 'red' : 'black'}${artUrl ? ' has-art' : ''}${o.kind === 'discard' ? ' discard-card' : ''}`;
      if (CATEGORY_KEYS[card.category]) this.dataset.category = CATEGORY_KEYS[card.category];
      if (card.nature) this.dataset.nature = card.nature;
      this.removeAttribute('title');
      this.dataset.tipTitle = card.typeName || card.label || '牌';
      this.dataset.tipDesc = [card.label || '', card.desc || ''].filter(Boolean).join('\n');
      this.innerHTML = SgsCardElement.faceHtml(card, { typeHint: o.typeHint, badge: o.badge });
    }
    const art = this.querySelector('.card-art');
    if (art) art.addEventListener('error', () => this.classList.add('art-missing'));
    this._rendered = true;
  }
}

customElements.define('sgs-card', SgsCardElement);

function laneHost() {
  return $('table-card-lane');
}

function laneCardWidth() {
  const lane = laneHost();
  if (!lane) return 82;
  const v = parseFloat(getComputedStyle(lane).getPropertyValue('--lane-card-w'));
  return Number.isFinite(v) && v > 0 ? v : 82;
}

// 中央唯一单行出牌轨道：所有在轨卡牌（使用/打出/响应/判定/弃牌/亮出展示）按进入顺序左老右新，
// 绝对定位 + translate3d 单行居中；牌多或窄屏时按可用宽度收紧步进，绝不换行、不改变单牌尺寸。
function layoutLane() {
  const lane = laneHost();
  if (!lane) return;
  const items = state.laneEntries.filter((e) => e && e.el && e.el.isConnected);
  const n = items.length;
  if (!n) {
    lane.style.removeProperty('--lane-step');
    lane.style.removeProperty('--lane-overlap');
    return;
  }
  const laneW = lane.clientWidth || 600;
  const cardW = items[0].el.offsetWidth || laneCardWidth();
  const gap = Math.max(8, Math.min(14, laneW * 0.018));
  const avail = Math.max(cardW, laneW - 8);
  let step = cardW + gap;
  if (n > 1 && n * cardW + (n - 1) * gap > avail) {
    const fitStep = (avail - cardW) / (n - 1);
    // 优先保持轻微重叠的舒展步进；窄屏放不下时按可用宽度继续收紧，始终整行居中且不溢出轨道
    step = Math.max(4, Math.min(Math.round(cardW * 0.56), fitStep));
  }
  const total = cardW + (n - 1) * step;
  const startX = Math.max(4, (laneW - total) / 2);
  items.forEach((entry, i) => {
    entry.targetX = startX + i * step;
    if (entry.leaving) return; // 正在原地渐隐的牌不再位移，待移除后其余牌补位
    // 飞入中的牌也跟随最新排布目标（CSS transform 过渡会从当前飞行位置平滑修正落点）
    entry.el.style.transform = `translate3d(${entry.targetX.toFixed(2)}px, 0px, 0)`;
  });
  lane.style.setProperty('--lane-step', `${step.toFixed(2)}px`);
  lane.style.setProperty('--lane-overlap', `${Math.max(0, Math.round(cardW + gap - step))}px`);
}

// 销毁一个轨道条目（instanceId -> DOM 映射同步清理），其余牌通过 transform 过渡平滑补位
function finishLaneEntry(entry) {
  if (!entry) return;
  if (entry.timer) {
    clearTimeout(entry.timer);
    entry.timer = 0;
  }
  if (entry.fadeTimer) {
    clearTimeout(entry.fadeTimer);
    entry.fadeTimer = 0;
  }
  if (entry.flyTimer) {
    clearTimeout(entry.flyTimer);
    entry.flyTimer = 0;
  }
  const wasStatic = !!entry.static;
  const idx = state.laneEntries.indexOf(entry);
  if (idx >= 0) state.laneEntries.splice(idx, 1);
  laneCardEls.delete(entry.instanceId);
  if (entry.el && entry.el.isConnected) entry.el.remove();
  layoutLane();
  // 展示牌 / 桌面牌在临时出牌节点移除后再补入同一条轨道（节点始终唯一）
  if (!wasStatic && state.snapshot) renderCenter();
}

// 原地平滑渐隐：opacity 0 + translate3d(targetX, -10px, 0) scale(0.9)，280ms 后移除并补位
function startLaneFade(entry) {
  if (!entry || entry.leaving || !entry.el || !entry.el.isConnected) return;
  entry.leaving = true;
  if (entry.timer) {
    clearTimeout(entry.timer);
    entry.timer = 0;
  }
  const el = entry.el;
  const tx = Number.isFinite(entry.targetX) ? entry.targetX : 0;
  el.classList.add('lane-leaving');
  el.style.opacity = '0';
  el.style.transform = `translate3d(${tx.toFixed(2)}px, -10px, 0) scale(0.9)`;
  entry.fadeTimer = setTimeout(() => finishLaneEntry(entry), LANE_FADE_MS);
}

// 将快照中的亮出牌 / 桌面牌同步到同一条轨道（按 kind+cardId 复用节点，不重复生成）
function syncLaneStatic(kind, list, clsName) {
  const lane = laneHost();
  if (!lane) return;
  // 同一张牌正在作为临时出牌/弃牌节点展示时，不再生成静态节点，避免同牌重复出现
  const liveIds = new Set(
    state.laneEntries
      .filter((e) => e && !e.static && e.cardId >= 0 && e.el && e.el.isConnected)
      .map((e) => e.cardId)
  );
  const wanted = new Map();
  (list || []).forEach((c, i) => {
    if (c) wanted.set(String(c.id != null ? c.id : 'i' + i), c);
  });
  for (const entry of [...state.laneEntries]) {
    if (entry.static && entry.staticKind === kind && !wanted.has(entry.staticId)) finishLaneEntry(entry);
  }
  const added = [];
  for (const [id, c] of wanted) {
    const cid = Number.isInteger(c.id) ? c.id : -1;
    if (cid >= 0 && liveIds.has(cid)) continue;
    if (state.laneEntries.some((e) => e.static && e.staticKind === kind && e.staticId === id)) continue;
    const el = SgsCardElement.entity(c, {});
    el.classList.remove('played-card');
    el.classList.add('lane-card', 'reveal-card', 'lane-static');
    if (clsName) el.classList.add(clsName);
    el.style.transition = 'none';
    el.style.opacity = '0';
    lane.appendChild(el);
    const entry = {
      instanceId: ++laneSeq,
      cardId: Number.isInteger(c.id) ? c.id : -1,
      createdAt: Date.now(),
      el,
      timer: 0,
      fade: null,
      fadeTimer: 0,
      leaving: false,
      static: true,
      staticKind: kind,
      staticId: id,
      flying: false,
      targetX: 0,
    };
    state.laneEntries.push(entry);
    laneCardEls.set(entry.instanceId, el);
    added.push(entry);
  }
  layoutLane();
  if (added.length) {
    requestAnimationFrame(() => {
      for (const entry of added) {
        if (!entry.el || !entry.el.isConnected) continue;
        entry.el.style.transition = '';
        entry.el.style.opacity = '0.98';
      }
    });
  }
}

// 中央出牌轨道：实体卡牌从出牌者角色框中心飞入轨道最右侧目标坐标 targetX（240ms），
// 已有旧牌同时平滑向左让位；停留 1.4s 后原地渐隐（280ms）并移除，其余牌平滑补位。
function enqueueEntityCard(opts) {
  const snap = state.snapshot;
  const lane = laneHost();
  if (!snap || !lane || !opts || !opts.card) return;
  // 同一张牌在极短时间内的重复事件（连发 use_card / respond_card）只保留一个节点，避免双牌
  const cardId = Number.isInteger(opts.card.id) ? opts.card.id : -1;
  const now = Date.now();
  if (cardId >= 0) {
    const dup = state.laneEntries.find(
      (e) => e && !e.static && e.cardId === cardId && now - (e.createdAt || 0) < 480 && e.el && e.el.isConnected
    );
    if (dup) {
      if (dup.timer) clearTimeout(dup.timer);
      dup.timer = setTimeout(() => startLaneFade(dup), LANE_HOLD_MS);
      return;
    }
    // 该牌若正以静态桌面牌/展示牌形式在轨，先移除静态节点，由本次临时牌唯一展示
    for (const e of [...state.laneEntries]) {
      if (e && e.static && e.cardId === cardId) finishLaneEntry(e);
    }
  }
  // 同时最多 6 张临时牌（静态桌面牌/展示牌不计入）：超出时提前淘汰最左侧旧牌
  const live = state.laneEntries.filter((e) => e && !e.static && e.el && e.el.isConnected);
  while (live.length >= LANE_MAX) {
    const oldest = live.shift();
    if (oldest) finishLaneEntry(oldest);
  }
  const el = SgsCardElement.entity(opts.card, { kind: opts.kind, badge: opts.badge });
  el.classList.add('lane-card', 'lane-flying');
  el.style.transition = 'none';
  el.style.opacity = '1';
  lane.appendChild(el);
  const entry = {
    instanceId: ++laneSeq,
    cardId,
    createdAt: now,
    el,
    timer: 0,
    fade: null,
    fadeTimer: 0,
    flyTimer: 0,
    leaving: false,
    static: false,
    flying: true,
    targetX: 0,
  };
  state.laneEntries.push(entry);
  laneCardEls.set(entry.instanceId, el);
  layoutLane();

  const lr = lane.getBoundingClientRect();
  const cr = el.getBoundingClientRect();
  const cardW = cr.width || laneCardWidth();
  const cardH = cr.height || cardW * 1.4;
  const baseTop = el.offsetTop || 0;
  const fromSeat = Number.isInteger(opts.fromSeat) ? opts.fromSeat : -1;
  const from = fromSeat >= 0 ? seatAnchor(fromSeat) : { x: lr.left + lr.width / 2, y: lr.top - 46 };
  const startX = from.x - lr.left - cardW / 2;
  const startY = from.y - lr.top - baseTop - cardH / 2;
  el.style.transform = `translate3d(${startX.toFixed(1)}px, ${startY.toFixed(1)}px, 0) scale(0.62)`;
  // 强制提交起始帧，下一帧切到轨道最右侧目标坐标（transform 过渡 240ms 完成飞入）
  void el.offsetWidth;
  el.style.transition = '';
  el.style.transform = `translate3d(${entry.targetX.toFixed(2)}px, 0px, 0)`;
  entry.fade = () => startLaneFade(entry);
  entry.flyTimer = setTimeout(() => {
    entry.flyTimer = 0;
    entry.flying = false;
    if (!entry.el || !entry.el.isConnected) return;
    entry.el.classList.remove('lane-flying');
    // 飞入期间若有新牌加入导致目标点变化，落位后平滑补到最新 targetX
    if (!entry.leaving) entry.el.style.transform = `translate3d(${entry.targetX.toFixed(2)}px, 0px, 0)`;
    // 落位后停留展示约 1.4s，再原地渐隐（280ms）
    entry.timer = setTimeout(entry.fade, LANE_HOLD_MS);
  }, LANE_FLY_MS);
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

// ---------------------------------------------------------------------------
// 金色目标指示线：带目标的使用牌 / 技能 / 响应 / 武器结算事件，从发动者角色框中心以纯直线射向每个目标角色框中心
// （含右下角本人角色框）；200ms 沿直线延伸 → 停留 550ms → 250ms 渐隐并自动清理，绝不堆积残留
// ---------------------------------------------------------------------------
const TARGET_LINE_DRAW_MS = 200;
const TARGET_LINE_HOLD_MS = 550;
const TARGET_LINE_FADE_MS = 250;
const TARGET_LINE_TTL_MS = TARGET_LINE_DRAW_MS + TARGET_LINE_HOLD_MS + TARGET_LINE_FADE_MS;
const TARGET_LINE_TYPES = { use_card: 1, skill: 1, respond_card: 1, wuxie: 1 };
const SVG_NS = 'http://www.w3.org/2000/svg';

function targetLineHost() {
  return document.getElementById('target-line-layer');
}

function clearTargetLines() {
  const layer = targetLineHost();
  if (!layer) return;
  for (const g of [...layer.querySelectorAll('.target-line-group')]) g.remove();
}

function eventTargetSeats(ev) {
  const snap = state.snapshot;
  if (!snap || !ev) return [];
  const raw = Array.isArray(ev.targetIds) && ev.targetIds.length
    ? ev.targetIds
    : (Number.isInteger(ev.target) && ev.target >= 0 ? [ev.target] : []);
  const out = [];
  for (const t of raw) {
    const seat = Number(t);
    if (Number.isInteger(seat) && seat >= 0 && seat < snap.playerCount && !out.includes(seat)) out.push(seat);
  }
  return out;
}

function seatCenterInLayer(seat, hostRect) {
  const el = seatElFor(seat);
  if (!el) return null;
  const r = el.getBoundingClientRect();
  if (!r.width && !r.height) return null;
  return { x: r.left + r.width / 2 - hostRect.left, y: r.top + r.height / 2 - hostRect.top };
}

function drawTargetLine(source, target, opts) {
  const layer = targetLineHost();
  const snap = state.snapshot;
  if (!layer || !snap || !Number.isInteger(source) || !Number.isInteger(target)) return false;
  if (source < 0 || source >= snap.playerCount || target < 0 || target >= snap.playerCount) return false;
  const lr = layer.getBoundingClientRect();
  if (!lr.width || !lr.height) return false;
  const a = seatCenterInLayer(source, lr);
  const b = seatCenterInLayer(target, lr);
  if (!a || !b) return false;
  const group = document.createElementNS(SVG_NS, 'g');
  group.setAttribute('class', 'target-line-group');
  group.dataset.source = String(source);
  group.dataset.target = String(target);
  const dx = b.x - a.x;
  const dy = b.y - a.y;
  const dist = Math.hypot(dx, dy);
  let ray = null;
  if (dist >= 2) {
    // 纯粹直线：<line> 从发动者角色框中心 (x1,y1) 直指目标角色框中心 (x2,y2)，不再使用贝塞尔曲线
    ray = document.createElementNS(SVG_NS, 'line');
    ray.setAttribute('class', 'target-line-path');
    ray.setAttribute('x1', a.x.toFixed(1));
    ray.setAttribute('y1', a.y.toFixed(1));
    ray.setAttribute('x2', b.x.toFixed(1));
    ray.setAttribute('y2', b.y.toFixed(1));
    ray.setAttribute('stroke', '#ffd54f');
    ray.setAttribute('stroke-width', '3.5');
    ray.setAttribute('stroke-linecap', 'round');
    group.appendChild(ray);
  }
  const halo = document.createElementNS(SVG_NS, 'circle');
  halo.setAttribute('class', 'target-line-halo');
  halo.setAttribute('cx', b.x.toFixed(1));
  halo.setAttribute('cy', b.y.toFixed(1));
  halo.setAttribute('r', '20');
  const ring = document.createElementNS(SVG_NS, 'circle');
  ring.setAttribute('class', 'target-line-ring');
  ring.setAttribute('cx', b.x.toFixed(1));
  ring.setAttribute('cy', b.y.toFixed(1));
  ring.setAttribute('r', '11');
  const core = document.createElementNS(SVG_NS, 'circle');
  core.setAttribute('class', 'target-line-core');
  core.setAttribute('cx', b.x.toFixed(1));
  core.setAttribute('cy', b.y.toFixed(1));
  core.setAttribute('r', '3.6');
  group.append(halo, ring, core);
  layer.appendChild(group);
  // 并发上限 8 组：超出立即淘汰最早的分组，避免节点堆积
  const groups = [...layer.querySelectorAll('.target-line-group')];
  while (groups.length > 8) groups.shift().remove();

  let rayAnim = null;
  if (ray) {
    const len = Math.hypot(dx, dy);
    ray.style.strokeDasharray = `${len.toFixed(1)}`;
    ray.style.strokeDashoffset = `${len.toFixed(1)}`;
    rayAnim = ray.animate(
      [
        { strokeDashoffset: len, offset: 0 },
        { strokeDashoffset: 0, offset: TARGET_LINE_DRAW_MS / TARGET_LINE_TTL_MS },
        { strokeDashoffset: 0, offset: 1 },
      ],
      { duration: TARGET_LINE_TTL_MS, easing: 'linear', fill: 'forwards' }
    );
  }
  const ringAnim = ring.animate(
    [
      { transform: 'scale(0.35)', opacity: 0 },
      { transform: 'scale(1.12)', opacity: 1, offset: TARGET_LINE_DRAW_MS / TARGET_LINE_TTL_MS },
      { transform: 'scale(1)', opacity: 1, offset: 0.5 },
      { transform: 'scale(1.32)', opacity: 0, offset: 1 },
    ],
    { duration: TARGET_LINE_TTL_MS, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' }
  );
  const haloAnim = halo.animate(
    [
      { transform: 'scale(0.5)', opacity: 0.85 },
      { transform: 'scale(1.05)', opacity: 0.55, offset: TARGET_LINE_DRAW_MS / TARGET_LINE_TTL_MS },
      { transform: 'scale(1.35)', opacity: 0.25, offset: 0.5 },
      { transform: 'scale(1.8)', opacity: 0, offset: 1 },
    ],
    { duration: TARGET_LINE_TTL_MS, easing: 'ease-out' }
  );
  const fadeAnim = group.animate(
    [
      { opacity: 1, offset: 0 },
      { opacity: 1, offset: (TARGET_LINE_DRAW_MS + TARGET_LINE_HOLD_MS) / TARGET_LINE_TTL_MS },
      { opacity: 0, offset: 1 },
    ],
    { duration: TARGET_LINE_TTL_MS, easing: 'linear', fill: 'forwards' }
  );
  let cleaned = false;
  const cleanup = () => {
    if (cleaned) return;
    cleaned = true;
    if (rayAnim) rayAnim.cancel();
    ringAnim.cancel();
    haloAnim.cancel();
    fadeAnim.cancel();
    group.remove();
  };
  fadeAnim.onfinish = cleanup;
  setTimeout(cleanup, TARGET_LINE_TTL_MS + 80);
  return true;
}

function spawnTargetLines(ev) {
  if (!ev || !TARGET_LINE_TYPES[ev.type]) return 0;
  const snap = state.snapshot;
  if (!snap) return 0;
  const source = Number(ev.player);
  if (!Number.isInteger(source) || source < 0 || source >= snap.playerCount) return 0;
  const targets = eventTargetSeats(ev);
  if (!targets.length) return 0;
  let drawn = 0;
  targets.forEach((t, i) => {
    if (drawTargetLine(source, t, { arcDir: i % 2 === 0 ? 1 : -1 })) drawn += 1;
  });
  return drawn;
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
  // 拼点面板展示期间不叠加任何拼点文字横幅，避免信息重复。
  const pindianPanelEl = $('pindianPanel');
  if (pindianPanelEl && !pindianPanelEl.classList.contains('hidden') && /拼点/.test(String(text))) return;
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
  renderCenterOverlays();
}

function syncHudActorMarquee(el) {
  if (!el || !el.isConnected) return;
  el.classList.remove('is-marquee');
  el.style.removeProperty('--hud-mq-shift');
  const shift = el.scrollWidth - el.clientWidth;
  if (shift > 2) {
    el.style.setProperty('--hud-mq-shift', `${Math.min(120, shift)}px`);
    el.classList.add('is-marquee');
  }
}

function setHudActorText(el, text) {
  if (!el) return;
  const next = text || '';
  if (el.textContent !== next) el.textContent = next;
  el.classList.remove('is-marquee');
  el.style.removeProperty('--hud-mq-shift');
  requestAnimationFrame(() => syncHudActorMarquee(el));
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

  const deckWrap = $('hudDeckWrap');
  const updateDeckTip = (n) => {
    if (deckWrap) deckWrap.dataset.tipDesc = `牌堆剩余 ${n} 张`;
  };
  if (state.replay.active) {
    const rs = state.snapshot;
    deckEl.textContent = String(rs ? rs.deckCount : 0);
    updateDeckTip(rs ? rs.deckCount : 0);
    roundEl.textContent = `回放 ${state.replay.cursor}/${state.replay.total}`;
    const cur = rs && rs.players ? rs.players[rs.currentPlayer] : null;
    setHudActorText(actorEl, cur ? cur.generalName : '');
    phaseEl.textContent = rs ? (rs.finished ? '回放结束' : rs.phaseName || '') : '';
    return;
  }
  if (!snap) {
    deckEl.textContent = '0';
    updateDeckTip(0);
    roundEl.textContent = '等待开局';
    setHudActorText(actorEl, '');
    phaseEl.textContent = '';
    return;
  }
  deckEl.textContent = String(snap.deckCount ?? 0);
  updateDeckTip(snap.deckCount ?? 0);
  if (snap.finished) {
    roundEl.textContent = '对局结束';
    setHudActorText(actorEl, snap.winnerText || '');
    phaseEl.textContent = '';
    return;
  }
  const cur = snap.players && snap.players[snap.currentPlayer];
  roundEl.textContent = `第 ${snap.turnNumber} 回合`;
  setHudActorText(actorEl, cur ? `${cur.generalName}${cur.isLord ? '（主公）' : ''}` : '');
  phaseEl.textContent = snap.phaseName || '';
}

// 未知身份的对手右上角为可点击「猜测」按钮；已明置 / 阵亡 / 本人 / 终局显示真实身份且不可修改
// 纯展示模板工具类：座位身份、判定角标、阶段提示、体力色阶与手牌数 HTML。
const PHASE_KEYS = ['start', 'judge', 'draw', 'play', 'discard', 'end', 'finish'];

class SgsTemplates {
  static guessRoleHtml(seat, g) {
    const info = GUESS_ROLES[g];
    if (info) {
      return (
        `<button type="button" class="seat-role guess g-${info.cls}" data-guess-seat="${seat}"` +
        ` data-tip-title="身份猜测" data-tip-desc="点击切换身份猜测（当前：${info.full}）" aria-label="身份猜测：${info.full}，点击切换">` +
        `${info.short}<i class="guess-mark" aria-hidden="true">猜</i></button>`
      );
    }
    return (
      `<button type="button" class="seat-role guess g-unknown" data-guess-seat="${seat}"` +
      ` data-tip-title="身份未知" data-tip-desc="点击标记猜测（忠 / 反 / 内）" aria-label="身份未知，点击标记猜测">未知</button>`
    );
  }

  static roleText(p, snap, humanSeat) {
    if (p.roleRevealed || p.seat === humanSeat || !p.alive || snap.finished) {
      return `<span class="seat-role ${ROLE_CLASS[p.role] || ''}">${esc(p.roleName)}</span>`;
    }
    return SgsTemplates.guessRoleHtml(p.seat, Number(state.guesses[p.seat]) || 0);
  }

  static cycleGuess(seat) {
    const snap = state.snapshot;
    const p = snap && snap.players ? snap.players[seat] : null;
    if (!p || !snap || state.replay.active) return;
    if (seat === snap.humanSeat || !p.alive || p.roleRevealed || snap.finished) return;
    const next = ((Number(state.guesses[seat]) || 0) + 1) % 4;
    if (next === 0) delete state.guesses[seat];
    else state.guesses[seat] = next;
    const el = document.querySelector(`.seat[data-seat="${seat}"] .seat-role`);
    if (el) el.outerHTML = SgsTemplates.guessRoleHtml(seat, next);
  }


  static judgeBadgeChar(typeName) {
    const t = String(typeName || '');
    if (t.includes('乐')) return '乐';
    if (t.includes('兵')) return '兵';
    if (t.includes('闪电') || t === '电') return '电';
    return t ? t.slice(0, 1) : '判';
  }

  static judgeBadgeKind(typeName) {
    const t = String(typeName || '');
    if (t.includes('乐')) return 'le';
    if (t.includes('兵')) return 'bing';
    if (t.includes('闪电') || t === '电') return 'dian';
    return 'other';
  }

  static judgeBadgeHtml(c) {
    const name = c.typeName || '判定牌';
    const title = `${name} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
    const desc = c.label && c.label !== title ? c.label : `延时锦囊 · ${title}`;
    const kind = SgsTemplates.judgeBadgeKind(name);
    return (
      `<span class="judge-badge ${kind}" tabindex="0" role="img"` +
      ` data-tip-title="${esc(title)}" data-tip-desc="${esc(desc)}"` +
      ` aria-label="${esc(title)}">${esc(SgsTemplates.judgeBadgeChar(name))}</span>`
    );
  }

  static phaseInfo(snap) {
    if (!snap || snap.finished || state.replay.active) return null;
    const idx = Number(snap.phase);
    const key = Number.isInteger(idx) && idx >= 0 && idx < PHASE_KEYS.length ? PHASE_KEYS[idx] : 'play';
    return { key, name: snap.phaseName || '出牌阶段', seat: snap.currentPlayer };
  }

  static phaseChipHtml(p, snap) {
    const info = SgsTemplates.phaseInfo(snap);
    if (!info || !p || !p.alive || p.seat !== info.seat) return '';
    return `<div class="seat-phase" data-phase="${info.key}" role="status">${esc(info.name)}</div>`;
  }

  // 官方动态血色：1 血及以下警示红 / 2 血或半血以下金黄 / 其余健康翠绿
  static hpStateClass(hp, maxHp) {
    const cur = Math.max(0, Number(hp) || 0);
    const max = Math.max(1, Number(maxHp) || 1);
    if (cur <= 1) return 'hp-critical';
    if (cur === 2 || cur / max <= 0.5) return 'hp-warn';
    return 'hp-healthy';
  }


  static handCountHtml(n) {
    return `<span class="hc-icon" aria-hidden="true"></span><strong class="hc-num">${esc(n == null ? 0 : n)}</strong>`;
  }
  static seatHtml(p, snap, humanSeat) {
    const kg = KINGDOM_CLASS[p.kingdom] || 'kg-qun';
    const pips = [];
    for (let i = 0; i < p.maxHp; i += 1) {
      pips.push(`<span class="pip${i < p.hp ? '' : ' lost'}"></span>`);
    }
    const equips = (p.equips || [])
      .map((c) => {
        const cat = c.category === 4 ? 'armor' : c.category >= 5 ? 'horse' : 'weapon';
        const label = `${c.typeName || ''} ${c.suitSymbol || ''}${c.rankName || ''}`.trim();
        return `<span class="equip-chip ${cat}" data-tip-title="${esc(c.typeName || '装备')}" data-tip-desc="${esc([c.desc || '', c.label || label].filter(Boolean).join('\n'))}">${esc(c.typeName || '')}</span>`;
      })
      .join('');
    const judges = (p.judgeZone || []).map((c) => SgsTemplates.judgeBadgeHtml(c)).join('');
    const flags = [];
    if (!p.alive) flags.push('<span class="seat-flag dead-flag">阵亡</span>');

    return `
      <div class="seat-card">
        <img class="seat-art" alt="" draggable="false" loading="lazy">
        <div class="seat-scrim" aria-hidden="true"></div>
        <sgs-chain-overlay class="chain-overlay" data-chain-id="seat-${p.seat}" aria-hidden="true"></sgs-chain-overlay>
        <sgs-pile-badges class="pile-badges" aria-label="武将牌上牌堆"></sgs-pile-badges>
        <div class="seat-head">
          <span class="kingdom ${kg}">${esc(p.kingdomName)}</span>
          <span class="seat-name">${esc(p.generalName)}</span>
        </div>
        ${SgsTemplates.roleText(p, snap, humanSeat)}
        <div class="seat-hp ${SgsTemplates.hpStateClass(p.hp, p.maxHp)}">${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span></div>
        ${equips ? `<div class="seat-equips">${equips}</div>` : ''}
      </div>
      <div class="hand-count" aria-label="手牌 ${p.handCount} 张">${SgsTemplates.handCountHtml(p.handCount)}</div>
      ${SgsTemplates.phaseChipHtml(p, snap)}
      ${judges ? `<div class="seat-judge-badges">${judges}</div>` : ''}
      <div class="seat-badges">${flags.join('')}</div>
      ${p.alive && p.drunk ? '<span class="state-badge state-drunk" data-tip-title="酒气" data-tip-desc="本回合下一张【杀】伤害基数+1">酒气</span>' : ''}
      ${p.turnedOver ? '<span class="state-badge state-flipped" data-tip-title="翻面" data-tip-desc="背面朝上，下次回合开始翻回正面并跳过整个回合">翻面</span>' : ''}
      <span class="seat-flash" aria-hidden="true"></span>
      <span class="target-check" aria-hidden="true"></span>`;
  }
}

// 武将牌上牌堆 Web Component（田 / 不屈 / 化身等角标，悬停显示牌名或武将名详情）。
class SgsPileBadgesElement extends HTMLElement {
    constructor() {
      super();
      this._player = null;
    }

    connectedCallback() {
      this.render();
    }

    set player(value) {
      this._player = value;
      this.render();
    }

    get player() {
      return this._player;
    }

    static detailText(pile) {
      const names = [];
      for (const id of pile.cardIds || []) {
        const c = cardInfoById(id);
        names.push(c ? `${c.typeName || '牌'}${c.suitSymbol || ''}${c.rankName || ''}` : `#${id}`);
      }
      for (const gid of pile.labels || []) {
        const g = ((state.meta && state.meta.generals) || []).find((x) => x.id === gid);
        names.push(g ? `${g.name}（${g.title || '化身'}）` : gid);
      }
      return names.length ? names.join('、') : '暂无牌';
    }

    render() {
      const p = this._player;
      if (!p || !Array.isArray(p.piles)) {
        this.innerHTML = '';
        return;
      }
      this.innerHTML = p.piles.map((pile) => {
        const count = Number(pile.count) || ((pile.cardIds || []).length + (pile.labels || []).length);
        if (!count) return '';
        const name = pile.name || '牌堆';
        const title = `${name}×${count}`;
        const desc = `${p.generalName || '该角色'}武将牌上的${name}牌堆：${SgsPileBadgesElement.detailText(pile)}`;
        const stateText = pile.faceUp === false ? '暗置' : '明置';
        return `<span class="pile-badge${pile.faceUp === false ? ' facedown' : ''}" tabindex="0" data-tip-title="${esc(title)}" data-tip-desc="${esc(desc)}" data-tip-state="${stateText}">${esc(title)}</span>`;
      }).join('');
    }
  }

customElements.define('sgs-pile-badges', SgsPileBadgesElement);

// 角色框模板（由 <sgs-seat> Web Component 调用）。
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

// 铁索连环等“1~2 名任意存活角色（含自己）”的无序目标集合：
// 引擎会枚举所有单目标与两两组合，但前端不能用有序前缀模板限制加选。
function actionTargetInfo(list, sel) {
  if (!list || !list.length) return null;
  if (list.every((a) => a && a.cardTypeName === '铁索连环')) {
    const allArr = Array.from(new Set(list.flatMap((a) => a.targetIds || []))).sort((a, b) => a - b);
    const info = freeTargetInfo(allArr, 1, 2, sel);
    info.tieSuo = true;
    info.matched = list;
    return info;
  }
  return buildTemplateTargetInfo(list.map((a) => a.targetIds || []), sel, list);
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
      return actionTargetInfo(matched, sel);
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
  return actionTargetInfo(matched, sel);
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
// 官方布局预留宝物槽（木牛流马等扩展牌）：检测到宝物牌时在 4 栏基础上追加第 5 行，
// CSS .equip-has-treasure 自动把第 3 栏切换为 1fr 1fr【+1马 | -1马】左右均分、第 4 栏为通栏【宝物】。
const TREASURE_SLOT = { key: 'treasure', label: '宝物', cats: [7] };

function isTreasureCard(card) {
  if (!card) return false;
  return Number(card.category) === 7 || card.typeName === '木牛流马' || card.typeName === '宝物';
}

function activeEquipSlots(equips) {
  return (equips || []).some(isTreasureCard) ? [...EQUIP_SLOTS, TREASURE_SLOT] : EQUIP_SLOTS;
}

function seatRelIndex(seat, humanSeat, n) {
  return ((seat - humanSeat) % n + n) % n;
}

function hudMetrics() {
  const table = $('table');
  const layer = $('seats');
  const hud = $('tableHud');
  if (!table || !layer || !hud) return null;
  const tr = table.getBoundingClientRect();
  const lr = layer.getBoundingClientRect();
  const hr = hud.getBoundingClientRect();
  if (!tr.width || !tr.height || !lr.width || !hr.width) return null;
  return {
    left: hr.left - lr.left,
    top: hr.top - tr.top,
    bottom: hr.bottom - tr.top,
    width: hr.width,
  };
}

// 依据牌桌可用宽高计算角色框宽度与顶行布局方案：
// - 顶部角色行距牌桌上边缘 == 左右列角色距牌桌左右边缘（统一 --table-edge-gap）
// - 桌面宽屏：顶行落在左列右侧与右上角 HUD 左侧之间的水平安全带上，避免遮挡 HUD
// - 牌桌过窄放不下可读顶行 / 窄屏（<=700px）：统一抬高四边边距到 HUD 下沿之下，顶行居中于列间
function seatLayoutMetrics(others) {
  const layer = $('seats');
  if (!layer) return null;
  const plan = seatPlanFor(others);
  const W = layer.clientWidth;
  const H = layer.clientHeight;
  if (!W || !H) return null;
  const cs = getComputedStyle(layer);
  const padL = parseFloat(cs.paddingLeft) || 0;
  const padR = parseFloat(cs.paddingRight) || 0;
  const padT = parseFloat(cs.paddingTop) || 0;
  const padB = parseFloat(cs.paddingBottom) || 0;
  const colGap = parseFloat(cs.columnGap) || 0;
  const rowGap = parseFloat(cs.rowGap) || 0;
  const vw = window.innerWidth || 1440;
  const compact = others >= 5;
  // 角色框宽度上限统一读取 :root --seat-w（桌面 / 横屏 / 竖屏由 CSS 变量下发），
  // JS 仅按可用空间收缩以避免多人或窄屏重叠，不再自行硬编码像素上限。
  // :root --seat-w 在媒体查询里是 clamp() 表达式，getPropertyValue 返回原始 token；
  // 这里用真实读取该变量的 #selfHero 计算宽度获得浏览器解析后的像素上限（与 #seats 共用同一 CSS 变量）。
  let cssCap = NaN;
  const selfProbe = $('selfHero');
  if (selfProbe) {
    const resolvedW = parseFloat(getComputedStyle(selfProbe).width);
    if (Number.isFinite(resolvedW) && resolvedW > 0) cssCap = resolvedW;
  }
  if (!Number.isFinite(cssCap) || cssCap <= 0) {
    const raw = parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--seat-w'));
    cssCap = Number.isFinite(raw) && raw > 0 ? raw : (compact ? 124 : 148);
  }
  const sideCols = (plan.left ? 1 : 0) + (plan.right ? 1 : 0);
  const topCount = Math.max(1, plan.top || 1);
  const topZone = $('seatTop');
  const gapCss = topZone ? parseFloat(getComputedStyle(topZone).columnGap) || 0 : 0;
  const topGap = gapCss > 0 ? gapCss : Math.max(8, Math.min(18, vw * 0.012));
  const fitHeightW = (availH) => {
    const topMaxH = Math.max(96, availH * 0.46);
    const fitH = topMaxH / (4 / 3);
    const sideMaxH = Math.max(96, availH - topMaxH - rowGap - 24);
    const fitHSide = sideMaxH / (4 / 3);
    return Math.min(fitH, fitHSide);
  };
  const contentW = Math.max(0, W - padL - padR);
  const needW = topCount * 60 + (topCount - 1) * topGap;
  const solveW = (padX, topRowW, availH) => {
    const fitHW = fitHeightW(availH);
    const availW = W - padX * 2 - sideCols * colGap;
    const fitW = (availW - (topCount - 1) * topGap) / (topCount + sideCols);
    const fitTopW = topRowW > 0 ? (topRowW - (topCount - 1) * topGap) / topCount : fitW;
    const w = Math.max(44, Math.min(cssCap, fitW, fitTopW, fitHW));
    return Math.floor(w * 10) / 10;
  };
  // 窄屏同样走 HUD 安全区测算：顶行放不下时自动把四边边距统一抬到 HUD 下沿之下，
  // 避免竖屏下顶行角色与右上角 HUD 重叠。
  const hud = hudMetrics();
  const desiredTopW = Math.min(760, contentW * 0.86);
  if (hud) {
    // 顶行绝对居中 => 左右各占 W/2；右侧必须避开紧凑 HUD 左边界 12px
    const halfLimit = hud.left - 12 - W / 2;
    const allowedW = Math.max(0, Math.min(desiredTopW, halfLimit * 2));
    if (allowedW >= needW) {
      const topW = Math.max(1, Math.floor(allowedW));
      const w = solveW(padL, topW, H - padT - padB);
      return { w, mode: 'top', edgeGap: null, topW };
    }
    // 牌桌过窄放不下居中顶行：四边统一抬高到紧凑 HUD 下沿 + 10px（仍严格相等），顶行在 HUD 下方横跨内容宽度居中
    const edgeGap = Math.ceil(hud.bottom + 10);
    const topW = Math.floor(Math.min(760, W - edgeGap * 2));
    const w = solveW(edgeGap, topW, H - edgeGap - edgeGap);
    return { w, mode: 'below-hud', edgeGap, topW };
  }
  const topW = Math.max(1, Math.floor(desiredTopW));
  const w = solveW(padL, topW, H - padT - padB);
  return { w, mode: 'top', edgeGap: null, topW };
}

function applySeatSizing(others) {
  const layer = $('seats');
  const table = $('table');
  const topZone = $('seatTop');
  if (!layer || !table) return;
  // 复位上一轮 JS 写入的内联覆盖，按基础 --table-edge-gap / CSS --seat-w 重新测算，防止窗口放大后被旧值锁死
  table.style.removeProperty('--table-edge-gap');
  document.documentElement.style.removeProperty('--seat-w');
  layer.style.removeProperty('--seat-w');
  if (topZone) {
    topZone.style.width = '';
    topZone.style.marginLeft = '';
    topZone.style.justifySelf = '';
    topZone.style.gridColumn = '';
  }
  let m = seatLayoutMetrics(others);
  if (!m) return;
  if (m.mode === 'below-hud' && m.edgeGap > 0) {
    table.style.setProperty('--table-edge-gap', `${m.edgeGap}px`);
    m = seatLayoutMetrics(others) || m;
  }
  if (m.w > 0) {
    // 写入 :root：牌桌全部 .seat-card、#selfHero、#bottom-dock 避让宽度与 --hero-protrude 共享同一 --seat-w，全桌角色框严格等大。
    document.documentElement.style.setProperty('--seat-w', `${m.w}px`);
    layer.style.removeProperty('--seat-w');
  }
  const compact = others >= 5;
  layer.classList.toggle('compact', compact);
  const selfHeroHost = $('selfHero');
  if (selfHeroHost) selfHeroHost.classList.toggle('compact', compact);
  if (topZone) {
    // 顶行始终横跨三列（HUD 之下 / 牌桌中轴线居中），JS 只写入精确宽度（避开紧凑 HUD 或精确居中）
    topZone.style.gridColumn = '1 / -1';
    topZone.style.justifySelf = 'center';
    topZone.style.marginLeft = '0';
    if (m.topW > 0) topZone.style.width = `${m.topW}px`;
  }
}

let seatLayoutRaf = 0;
let seatResizeObserver = null;

// 中央出牌轨道与横幅舞台统一采用固定 CSS 几何（left 50% / top 53% / min(82%, 680px) × 122px），
// 不再随座位或操作条变化重算 top / width，避免轨道在连续出牌时产生任何像素抖动
function layoutCenterStage() {
  const stage = $('centerStage');
  if (!stage) return;
  if (stage.style.top) stage.style.removeProperty('top');
  if (stage.style.width) stage.style.removeProperty('width');
}

function scheduleSeatLayout() {
  if (seatLayoutRaf) return;
  seatLayoutRaf = requestAnimationFrame(() => {
    seatLayoutRaf = 0;
    const snap = state.snapshot;
    if (!snap) return;
    const humanSeat = snap.humanSeat >= 0 ? snap.humanSeat : -1;
    const total = snap.playerCount || (snap.players ? snap.players.length : 0) || 1;
    applySeatSizing(Math.max(0, total - (humanSeat >= 0 ? 1 : 0)));
    layoutCenterStage();
    layoutLane();
  });
}

function initSeatLayoutObserver() {
  const host = $('seats');
  if (!host || seatResizeObserver || typeof ResizeObserver !== 'function') return;
  seatResizeObserver = new ResizeObserver(() => scheduleSeatLayout());
  seatResizeObserver.observe(host);
  // 底部操作条显隐 / 文案变化时同步重算中央安全带
  for (const el of [$('dockOverlay'), $('table')]) {
    if (el) seatResizeObserver.observe(el);
  }
}

// 横置锁链 Web Component：纯 SVG 金属环链，自带实链 / 蓝色预览虚影 / 金色解链虚影三层。
class SgsChainOverlayElement extends HTMLElement {
  connectedCallback() {
    this.render();
  }

  static svgHtml(unique, variant) {
    // 官方横置铁索：严格水平、纤细暗银/青铁环链；不使用斜向粗环。
    const palettes = {
      solid: ['#1b282c', '#7f989e', '#eef8f7', '#8ba4a9', '#2b3c41', '#a9c0c4', '#162226'],
      ghost: ['#1a2e3a', '#89b7cf', '#e3f5ff', '#5f95b0', '#183343', '#9acbe0', '#0f202a'],
      untie: ['#332415', '#d2a864', '#fff0c5', '#ad7f3a', '#33230f', '#ebc57d', '#211407'],
    };
    const stops = palettes[variant] || palettes.solid;
    const gradientId = `${unique}-${variant}-steel`;
    const grad = `<linearGradient id="${gradientId}" x1="0" y1="0" x2="0" y2="1">` +
      stops.map((c, i) => `<stop offset="${Math.round((i / (stops.length - 1)) * 100)}%" stop-color="${c}"/>`).join('') +
      '</linearGradient>';
    const links = [];
    for (let i = 0; i < 20; i += 1) {
      const cx = 6 + i * 12;
      const cy = 22 + Math.sin(i * 0.55) * 0.45;
      const horizontal = i % 2 === 0;
      const rx = horizontal ? 9.0 : 4.5;
      const ry = horizontal ? 4.7 : 6.8;
      links.push(
        `<g transform="translate(${cx.toFixed(1)} ${cy.toFixed(1)})">` +
          `<ellipse rx="${rx}" ry="${ry}" fill="none" stroke="#071014" stroke-opacity=".78" stroke-width="3.1"/>` +
          `<ellipse rx="${rx}" ry="${ry}" fill="none" stroke="url(#${gradientId})" stroke-width="1.95"/>` +
          `<ellipse rx="${(rx * 0.72).toFixed(1)}" ry="${(ry * 0.62).toFixed(1)}" fill="none" stroke="rgba(255,255,255,.48)" stroke-width=".65" stroke-dasharray="7 22" stroke-dashoffset="-1.5" transform="rotate(${horizontal ? -8 : 8})"/>` +
        '</g>'
      );
    }
    return `<svg class="chain-svg" viewBox="0 0 240 44" preserveAspectRatio="none" aria-hidden="true" focusable="false"><defs>${grad}</defs><g class="chain-links">${links.join('')}</g></svg>`;
  }

  render() {
    const unique = this.dataset.chainId || 'chain';
    this.innerHTML =
      `<div class="chain-layer chain-solid" aria-hidden="true">${SgsChainOverlayElement.svgHtml(unique, 'solid')}</div>` +
      `<div class="chain-layer chain-ghost" aria-hidden="true">${SgsChainOverlayElement.svgHtml(unique, 'ghost')}</div>` +
      `<div class="chain-layer chain-untie-ghost" aria-hidden="true">${SgsChainOverlayElement.svgHtml(unique, 'untie')}</div>` +
      '<span class="chain-caption chain-caption-preview">铁索连环</span>' +
      '<span class="chain-caption chain-caption-untie">解除连环</span>';
  }

  static fadeSeq = 0;

  static spawnFadeGhost(rect) {
    if (!rect || !rect.width || !rect.height) return;
    const el = document.createElement('div');
    el.className = 'chain-out-ghost';
    el.style.left = `${rect.left}px`;
    el.style.top = `${rect.top}px`;
    el.style.width = `${rect.width}px`;
    el.style.height = `${rect.height}px`;
    SgsChainOverlayElement.fadeSeq += 1;
    el.innerHTML = `<sgs-chain-overlay data-chain-id="out-${SgsChainOverlayElement.fadeSeq}" aria-hidden="true"></sgs-chain-overlay>`;
    document.body.appendChild(el);
    setTimeout(() => el.remove(), 520);
  }
}

customElements.define('sgs-chain-overlay', SgsChainOverlayElement);

// 牌桌座位 Web Component：封装角色框模板、立绘加载、状态类与点击委托（身份猜测 / 目标选择）。
class SgsSeatElement extends HTMLElement {
  configure(p, snap, humanSeat, wasChained = false) {
    this.replaceChildren();
    this.className = 'seat';
    this.dataset.seat = String(p.seat);
    this._seat = p.seat;
    if (p.isCurrent && p.alive && !snap.finished) this.classList.add('current', 'is-active-turn');
    if (!p.alive) this.classList.add('dead');
    if (p.alive && p.hp <= 1) this.classList.add('low-hp');
    if (p.alive && p.chained) {
      this.classList.add('chained');
      if (!wasChained) this.classList.add('chain-lock-enter');
    }
    if (p.alive && p.drunk) this.classList.add('drunk');
    if (p.turnedOver) this.classList.add('turned-over');
    const artUrl = generalArtUrl(p.generalId);
    if (!artUrl) this.classList.add('no-art');
    this.innerHTML = SgsTemplates.seatHtml(p, snap, humanSeat);
    const pileBadgesEl = this.querySelector('sgs-pile-badges');
    if (pileBadgesEl) pileBadgesEl.player = p;
    const art = this.querySelector('.seat-art');
    if (art) {
      if (artUrl) {
        art.alt = `${p.generalName || ''}立绘`;
        art.src = artUrl;
        art.addEventListener('error', () => this.classList.add('no-art'));
      } else {
        this.classList.add('no-art');
      }
    }
    this.addEventListener('click', (ev) => this.handleClick(ev));
    return this;
  }

  static create(p, snap, humanSeat, wasChained = false) {
    return document.createElement('sgs-seat').configure(p, snap, humanSeat, wasChained);
  }

  handleClick(ev) {
    const t = ev.target;
    if (t && t.closest) {
      if (t.closest('.seat-role.guess')) {
        ev.stopPropagation();
        SgsTemplates.cycleGuess(this._seat);
        return;
      }
      if (t.closest('.judge-badge')) return;
    }
    onSeatClick(this._seat);
  }
}

customElements.define('sgs-seat', SgsSeatElement);

function renderSeats() {
  const layer = $('seats');
  const topZone = $('seatTop');
  const leftZone = $('seatLeft');
  const rightZone = $('seatRight');
  if (!layer || !topZone || !leftZone || !rightZone) return;
  const oldChainRects = [];
  document.querySelectorAll('#seats .seat.chained').forEach((el) => {
    const card = el.querySelector('.seat-card');
    const seat = Number(el.dataset.seat);
    if (!card || !Number.isInteger(seat)) return;
    const r = card.getBoundingClientRect();
    if (r.width > 0 && r.height > 0) oldChainRects.push({ seat, left: r.left, top: r.top, width: r.width, height: r.height });
  });
  const prevChained = Object.assign({}, state.lastChainedSeats || {});
  topZone.innerHTML = '';
  topZone.removeAttribute('data-count');
  leftZone.innerHTML = '';
  rightZone.innerHTML = '';
  const snap = state.snapshot;
  if (!snap) {
    layer.style.removeProperty('--seat-w');
    layer.classList.remove('compact');
    const tableEl = $('table');
    if (tableEl) tableEl.style.removeProperty('--table-edge-gap');
    topZone.style.width = '';
    topZone.style.marginLeft = '';
    topZone.style.justifySelf = '';
    topZone.style.gridColumn = '';
    for (const old of oldChainRects) SgsChainOverlayElement.spawnFadeGhost(old);
    state.lastChainedSeats = {};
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
    for (const p of list) zone.appendChild(SgsSeatElement.create(p, snap, humanSeat, Boolean(prevChained[p.seat])));
  };
  place(leftList, leftZone);
  place(topList, topZone);
  place(rightList, rightZone);
  topZone.dataset.count = String(topList.length);
  const newChained = {};
  for (const p of snap.players || []) {
    if (p && p.alive && p.chained) newChained[p.seat] = true;
  }
  for (const old of oldChainRects) {
    if (!newChained[old.seat]) SgsChainOverlayElement.spawnFadeGhost(old);
  }
  state.lastChainedSeats = newChained;
  applySeatSizing(others.length);
  scheduleSeatLayout();
  syncSeatTargets();
}

// 左下角：本人装备区（纯 4 行：武器/防具/+1马/-1马）与独立判定区（乐/兵/闪电徽章）
// 左下角本人装备区：按槽位 key 复用持久 DOM 节点，选中/取消只切换 class，
// 从而让金色高亮、微右移与选中角标只走 transform / opacity 合成动画。
const equipSlotEls = new Map(); // slot.key -> { el, sig, card }

function createEquipSlotEl(slot) {
  const el = document.createElement('div');
  el.dataset.slotKey = slot.key;
  el.addEventListener('click', (ev) => {
    ev.stopPropagation();
    onEquipSlotClick(slot.key);
  });
  el.addEventListener('keydown', (ev) => {
    if (ev.key !== 'Enter' && ev.key !== ' ') return;
    if (el.tagName === 'BUTTON' || !el.classList.contains('equip-selectable')) return;
    ev.preventDefault();
    onEquipSlotClick(slot.key);
  });
  el.addEventListener('pointerenter', () => {
    if (state.suppressedHoverCardId !== null) clearSuppressedHoverCard();
  });
  el.addEventListener('pointerleave', () => {
    const raw = el.dataset.cardId;
    if (raw !== undefined && state.suppressedHoverCardId === Number(raw)) clearSuppressedHoverCard();
  });
  return el;
}

function renderSelfZone() {
  const equipsEl = $('selfEquips');
  const judgeEl = $('selfJudges');
  if (!equipsEl) return;
  const snap = state.snapshot;
  const p = snap && snap.humanSeat >= 0 ? snap.players[snap.humanSeat] : null;
  if (!p) {
    equipSlotEls.clear();
    equipsEl.classList.remove('equip-has-treasure');
    const zoneEl = $('selfZone');
    if (zoneEl) zoneEl.classList.remove('equip-has-treasure');
    equipsEl.innerHTML = EQUIP_SLOTS.map(
      (slot) =>
        `<div class="self-equip empty" data-slot-key="${slot.key}"><span class="slot-label">${slot.label}</span><span class="slot-card">—</span>${slot.key === 'weapon' ? '<span class="weapon-range">攻1</span>' : ''}</div>`
    ).join('');
    if (judgeEl) {
      judgeEl.innerHTML = '';
      judgeEl.classList.add('hidden');
    }
    return;
  }
  const equips = p.equips || [];
  const slots = activeEquipSlots(equips);
  const hasTreasure = slots.length > EQUIP_SLOTS.length;
  equipsEl.classList.toggle('equip-has-treasure', hasTreasure);
  const zoneEl = $('selfZone');
  if (zoneEl) zoneEl.classList.toggle('equip-has-treasure', hasTreasure);
  slots.forEach((slot, idx) => {
    const card = equips.find((c) => slot.cats.includes(Number(c.category))) || null;
    const info = card && slot.key === 'weapon' ? weaponSkillInfo(card) : null;
    // sig 仅标识实体牌与可用性；active 状态通过 class 动态切换，保证节点持久以平滑播放闸进/缩回 transform。
    const sig = `${card ? card.id : 'empty'}|${info ? (info.usable ? 'u' : '-') : ''}`;
    let entry = equipSlotEls.get(slot.key);
    if (!entry || entry.sig !== sig || entry.isButton !== Boolean(info)) {
      // 槽位内容变化（装备/替换/被弃置）时先移除旧节点，避免残留旧装备的选中态 DOM。
      if (entry && entry.el) entry.el.remove();
      const el = createEquipSlotEl(slot);
      el.dataset.slotKey = slot.key;
      if (info) el.type = 'button';
      const rangeNow = Math.max(1, Number(p.attackRange) || 1);
      const weaponRangeHtml = slot.key === 'weapon'
        ? `<span class="weapon-range" aria-label="攻击范围 ${rangeNow}" data-tip-title="攻击范围" data-tip-desc="武器栏当前攻击范围 ${rangeNow}">攻${rangeNow}</span>`
        : '';
      if (!card) {
        delete el.dataset.cardId;
        delete el.dataset.weaponSkill;
        el.removeAttribute('title');
        el.removeAttribute('data-tip-title');
        el.removeAttribute('data-tip-desc');
        el.removeAttribute('data-tip-state');
        el.removeAttribute('data-tip-state-locked');
        el.className = 'self-equip empty';
        el.innerHTML = `<span class="slot-label">${slot.label}</span><span class="slot-card">—</span>${weaponRangeHtml}`;
      } else {
        const label = `${card.typeName || ''} ${card.suitSymbol || ''}${card.rankName || ''}`.trim();
        el.dataset.cardId = String(card.id);
        const inner =
          `<span class="slot-label">${slot.label}</span>` +
          `<span class="slot-card">${esc(card.typeName || '')}</span>` +
          weaponRangeHtml +
          `<span class="slot-meta">${esc(card.suitSymbol || '')}${esc(card.rankName || '')}</span>`;
        if (info) {
          const stateText = info.active
            ? '已选中 · 请选择手牌或目标后点击【确认】，再次点击武器槽或【取消】退出'
            : info.usable
              ? '可发动 · 点击武器槽发动技能'
              : '当前不可发动 / 非当前时机';
          el.className = `self-equip filled weapon${info.usable ? ' usable' : ''}${info.active ? ' active' : ''}`;
          el.dataset.weaponSkill = info.id;
          el.setAttribute('data-tip-title', card.typeName || '武器');
          el.setAttribute('data-tip-desc', info.desc || '');
          el.setAttribute('data-tip-state', stateText);
          el.setAttribute('data-tip-state-locked', info.usable ? '0' : '1');
          el.setAttribute('aria-pressed', info.active ? 'true' : 'false');
          el.removeAttribute('title');
        } else {
          delete el.dataset.weaponSkill;
          el.setAttribute('data-tip-title', card.typeName || '装备');
          el.setAttribute('data-tip-desc', [card.desc || '', label].filter(Boolean).join('\n'));
          el.setAttribute('data-tip-state', '已装备');
          el.removeAttribute('data-tip-state-locked');
          el.className = `self-equip filled ${slot.key}`;
          el.removeAttribute('title');
        }
        el.innerHTML = inner;
      }
      entry = { el, sig, card, isButton: Boolean(info) };
      equipSlotEls.set(slot.key, entry);
    } else {
      entry.card = card;
    }
    const at = equipsEl.children[idx];
    if (at !== entry.el) equipsEl.insertBefore(entry.el, at || null);
  });
  for (const [key, entry] of Array.from(equipSlotEls.entries())) {
    if (slots.some((s) => s.key === key)) continue;
    entry.el.remove();
    equipSlotEls.delete(key);
  }
  // 只保留当前槽位节点（keepEls：默认 4 个，含宝物时为 5 个），任何历史残留 / 重复节点一律移除，
  // 确保每个装备类别永远只有一行，不会出现重复槽位。
  const keepEls = new Set();
  for (const entry of equipSlotEls.values()) keepEls.add(entry.el);
  for (const child of Array.from(equipsEl.children)) {
    if (!keepEls.has(child)) child.remove();
  }
  applyEquipSlotStates();
  // 判定区完全独立于装备区：有延时锦囊时显示独立图标徽章，无判定牌时整体隐藏。
  if (judgeEl) {
    const judges = p.judgeZone || [];
    if (judges.length) {
      judgeEl.innerHTML = judges.map((c) => SgsTemplates.judgeBadgeHtml(c)).join('');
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
    host.classList.remove('current', 'dead', 'low-hp', 'is-active-turn', 'chained', 'drunk', 'turned-over', 'chain-lock-enter', 'chain-preview', 'chain-untie');
    state.selfWasChained = false;
    if ($('selfChain')) $('selfChain').classList.add('hidden');
    if ($('selfDrunk')) $('selfDrunk').classList.add('hidden');
    if ($('selfFlipped')) $('selfFlipped').classList.add('hidden');
    if ($('selfPiles')) $('selfPiles').player = null;
    if (art) art.removeAttribute('src');
    $('selfKingdom').className = 'kingdom';
    $('selfKingdom').textContent = '';
    $('selfName').textContent = '未上阵';
    $('selfRole').className = 'seat-role unknown';
    $('selfRole').textContent = '—';
    $('selfHp').className = 'seat-hp hero-hp';
    $('selfHp').innerHTML = '';
    const emptyHand = $('selfHand');
    if (emptyHand) {
      emptyHand.innerHTML = '';
      emptyHand.removeAttribute('title');
      emptyHand.removeAttribute('data-tip-title');
      emptyHand.removeAttribute('data-tip-desc');
      emptyHand.removeAttribute('aria-label');
    }
    const emptyPhase = $('selfPhase');
    if (emptyPhase) emptyPhase.classList.add('hidden');
    return;
  }
  host.classList.remove('empty');
  host.dataset.seat = String(p.seat);
  const isActiveTurn = Boolean(p.isCurrent && p.alive && !snap.finished);
  host.classList.toggle('current', isActiveTurn);
  host.classList.toggle('is-active-turn', isActiveTurn);
  host.classList.toggle('dead', !p.alive);
  host.classList.toggle('low-hp', Boolean(p.alive && p.hp <= 1));
  const nowSelfChained = Boolean(p.alive && p.chained);
  const wasSelfChained = Boolean(state.selfWasChained);
  host.classList.toggle('chained', nowSelfChained);
  if (nowSelfChained && !wasSelfChained) host.classList.add('chain-lock-enter');
  else if (!nowSelfChained) host.classList.remove('chain-lock-enter');
  state.selfWasChained = nowSelfChained;
  host.classList.toggle('drunk', Boolean(p.alive && p.drunk));
  host.classList.toggle('turned-over', Boolean(p.alive && p.turnedOver));
  if ($('selfChain')) $('selfChain').classList.toggle('hidden', !(p.alive && p.chained));
  if ($('selfDrunk')) $('selfDrunk').classList.toggle('hidden', !(p.alive && p.drunk));
  if ($('selfFlipped')) $('selfFlipped').classList.toggle('hidden', !(p.alive && p.turnedOver));
  if ($('selfPiles')) $('selfPiles').player = p;
  host.classList.remove('human');
  host.removeAttribute('title');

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
  const selfHpEl = $('selfHp');
  selfHpEl.className = `seat-hp hero-hp ${SgsTemplates.hpStateClass(p.hp, p.maxHp)}`;
  selfHpEl.innerHTML = `${pips.join('')}<span class="seat-hp-text">${p.hp}/${p.maxHp}</span>`;
  const handEl = $('selfHand');
  if (handEl) {
    handEl.innerHTML = SgsTemplates.handCountHtml(p.handCount);
    const tip = `手牌 ${p.handCount} 张`;
    handEl.removeAttribute('title');
    handEl.setAttribute('aria-label', tip);
  }
  const phaseEl = $('selfPhase');
  if (phaseEl) {
    const info = SgsTemplates.phaseInfo(snap);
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
  const snap = state.snapshot;
  const selected = new Set(state.selectedTargets);
  const candidates = new Set(info.active ? info.candidates : []);
  const all = info.active ? info.all : null;
  const multi = info.active && info.max > 1;
  document.querySelectorAll('#seats .seat, #selfHero').forEach((el) => {
    if (!el.dataset.seat) return;
    const seat = Number(el.dataset.seat);
    const isHero = el.id === 'selfHero';
    el.classList.remove('target-selectable', 'target-selected', 'target-dimmed', 'chain-preview', 'chain-untie');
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
    if (info.tieSuo && isSel) {
      el.classList.add('chain-preview');
      const sp = snap && snap.players ? snap.players[seat] : null;
      if (sp && sp.alive && sp.chained) el.classList.add('chain-untie');
    }
    if (mark && isSel) mark.textContent = multi ? String(state.selectedTargets.indexOf(seat) + 1) : '✓';
    if (isHero && canClick) {
      const myName = snap && snap.players && snap.players[seat] ? snap.players[seat].generalName : '';
      el.setAttribute('aria-label', `我的角色 ${myName}（可点击选择为目标）`);
    }
  });
}

function isRedCard(card) {
  return Boolean(card && (card.suit === 1 || card.suit === 3));
}

// 卡牌完整牌面文案（供火攻展示/拼点结论使用，与引擎 cardLabel 对齐）。
function cardFaceLabel(c) {
  if (!c) return '牌';
  return `${c.suitSymbol || ''}${c.rankName || ''}【${c.typeName || c.name || '牌'}】`;
}

function playerSeatName(snap, seat) {
  return (snap && snap.players && snap.players[seat] && snap.players[seat].generalName) || `座位${seat}`;
}

// 【火攻】常驻展示：在“是否弃置同花色手牌”决策期间，把目标亮出的完整实体牌渲染为 .sgs-card。
function renderHuogongShowcase() {
  const el = $('huogongShowcase');
  const host = $('huogongShownCard');
  const table = $('table');
  if (!el || !host) return;
  const snap = state.snapshot;
  const pend = state.pending;
  const activeHuman = Boolean(snap && pend && !state.replay.active && isHumanPending() && pend.purpose === 'huogong_discard');
  let cards = [];
  if (activeHuman) {
    if (Array.isArray(pend.showcaseCards) && pend.showcaseCards.length) cards = pend.showcaseCards;
    else if (Array.isArray(pend.activeShowcase) && pend.activeShowcase.length) cards = pend.activeShowcase;
    else if (pend.huogongShownCard) cards = [pend.huogongShownCard];
    else if (Array.isArray(snap.activeShowcase) && snap.activeShowcase.length) cards = snap.activeShowcase;
  }
  const active = activeHuman && cards.length > 0;
  if (table) table.classList.toggle('showcase-open', active);
  el.classList.toggle('hidden', !active);
  if (!active) {
    if (state.huogongShowcaseKey !== null) {
      host.innerHTML = '';
      state.huogongShowcaseKey = null;
    }
    return;
  }
  const shown = cards[0];
  const targetName = playerSeatName(snap, pend.target);
  const titleEl = $('huogongShowcaseTitle');
  const promptEl = $('huogongShowcasePrompt');
  if (titleEl) titleEl.textContent = `火攻 · ${targetName} 展示了此牌`;
  if (promptEl) promptEl.textContent = `请弃置一张同花色手牌（${shown.suitSymbol || ''}${shown.suitName || ''}）`;
  const key = `${pend.requestId}|${shown.id}`;
  if (state.huogongShowcaseKey !== key) {
    state.huogongShowcaseKey = key;
    host.innerHTML = '';
    const face = SgsCardElement.entity(shown, {});
    face.classList.add('showcase-card-face');
    host.appendChild(face);
  }
}

// 当前是否处于【拼点】暗选阶段（人类作为发起者或目标）。
function pindianPendingInfo() {
  const pend = state.pending;
  const snap = state.snapshot;
  if (!snap || !pend || state.replay.active || !isHumanPending()) return null;
  if (pend.kind !== 'choose_cards') return null;
  if (pend.purpose !== 'pindian_initiator' && pend.purpose !== 'pindian_target') return null;
  const initiator = Number.isInteger(Number(pend.source)) ? Number(pend.source) : pend.player;
  const target = Number.isInteger(Number(pend.target)) ? Number(pend.target) : pend.player;
  return { pend, snap, initiator, target, chooser: pend.player };
}

function makePindianSide(className, seat, name, role, faceEl) {
  const side = document.createElement('div');
  side.className = `pindian-side ${className}`;
  side.dataset.seat = String(seat);
  const nameEl = document.createElement('div');
  nameEl.className = 'pindian-side-name';
  nameEl.textContent = name;
  const roleEl = document.createElement('span');
  roleEl.className = 'pindian-side-role';
  roleEl.textContent = role;
  nameEl.appendChild(roleEl);
  const slot = document.createElement('div');
  slot.className = 'pindian-slot';
  slot.appendChild(faceEl);
  side.appendChild(nameEl);
  side.appendChild(slot);
  return side;
}

function makePindianEntity(seat, card) {
  const face = SgsCardElement.entity(card, {});
  face.classList.add('pindian-card-face');
  face.dataset.seat = String(seat);
  return face;
}

// 【拼点】统一暗金面板：暗选阶段双方槽位/己方实时预览；亮牌阶段双方完整实体 .sgs-card + 胜方金光。
function renderPindianPanel() {
  const panel = $('pindianPanel');
  const arena = $('pindianArena');
  const table = $('table');
  if (!panel || !arena) return;
  const snap = state.snapshot;
  const sel = pindianPendingInfo();
  const reveal = state.pindianReveal;
  const mode = sel ? 'selection' : reveal ? 'reveal' : null;
  const active = Boolean(mode);
  if (table) table.classList.toggle('pindian-open', active);
  panel.classList.toggle('hidden', !active);
  if (!active) {
    panel.classList.remove('is-leaving', 'pindian-reveal', 'pindian-selection');
    state.pindianPanelKey = '';
    return;
  }
  const titleEl = $('pindianTitle');
  const promptEl = $('pindianPrompt');
  const resultEl = $('pindianResult');
  const hintEl = $('pindianHint');
  const footEl = $('pindianFoot');
  const btnEl = $('btnPindianConfirm');

  if (mode === 'selection') {
    // 暗选阶段若残留上一次亮牌计时器，先清空，避免淡出类干扰新面板。
    if (state.pindianReveal) {
      clearPindianRevealTimers();
      state.pindianReveal = null;
    }
    const inName = playerSeatName(snap, sel.initiator);
    const tName = playerSeatName(snap, sel.target);
    const mySeat = sel.chooser;
    const allowed = new Set((sel.pend.cards || []).map((c) => c.id));
    const chosenId = state.selectedCards.length === 1 ? state.selectedCards[0] : null;
    const chosen = chosenId !== null && allowed.has(chosenId) ? cardInfoById(chosenId) : null;
    const key = `sel|${sel.pend.requestId}|${mySeat}|${chosen ? chosen.id : '-'}|${inName}|${tName}`;
    if (state.pindianPanelKey !== key || !panel.classList.contains('pindian-selection')) {
      state.pindianPanelKey = key;
      panel.classList.remove('is-leaving', 'pindian-reveal');
      panel.classList.add('pindian-selection');
      hideCenterBanner();
      if (titleEl) titleEl.textContent = `拼点 · ${inName} vs ${tName}`;
      if (promptEl) promptEl.textContent = chosen ? '已暗选拼点牌，确认后同时亮牌' : '请点选底部一张手牌暗选拼点';
      arena.replaceChildren();
      const leftFace = mySeat === sel.initiator
        ? (chosen ? makePindianEntity(mySeat, chosen) : makeCardBackEl('span', 'pindian-back', '待选牌'))
        : makeCardBackEl('span', 'pindian-back', '待亮牌');
      const rightFace = mySeat === sel.target
        ? (chosen ? makePindianEntity(mySeat, chosen) : makeCardBackEl('span', 'pindian-back', '待选牌'))
        : makeCardBackEl('span', 'pindian-back', '待亮牌');
      arena.appendChild(makePindianSide('pindian-side--initiator', sel.initiator, inName, '发起者', leftFace));
      const vs = document.createElement('span');
      vs.className = 'pindian-vs';
      vs.textContent = 'VS';
      arena.appendChild(vs);
      arena.appendChild(makePindianSide('pindian-side--target', sel.target, tName, '目标', rightFace));
      if (resultEl) {
        resultEl.textContent = '';
        resultEl.classList.add('hidden');
      }
      if (footEl) footEl.classList.remove('hidden');
      if (btnEl) {
        btnEl.classList.remove('hidden');
        btnEl.disabled = !chosen;
        btnEl.textContent = '确认拼点';
      }
      if (hintEl) hintEl.textContent = chosen ? `已暗选 ${cardFaceLabel(chosen)} · 点击【确认拼点】提交` : '暗选一张底部手牌，点击【确认拼点】提交';
    }
    return;
  }

  const r = state.pindianReveal;
  const inName = playerSeatName(snap, r.initiator);
  const tName = playerSeatName(snap, r.target);
  const key = `rev|${state.pindianRevealSeq}`;
  if (state.pindianPanelKey === key && panel.classList.contains('pindian-reveal')) return;
  state.pindianPanelKey = key;
  panel.classList.remove('pindian-selection', 'is-leaving');
  panel.classList.add('pindian-reveal');
  hideCenterBanner();
  if (titleEl) titleEl.textContent = `拼点 · ${inName} vs ${tName}`;
  if (promptEl) promptEl.textContent = '亮牌结算';
  arena.replaceChildren();
  const initWon = r.initiatorWon && !r.tie;
  const targWon = !r.initiatorWon && !r.tie;
  const leftSide = makePindianSide('pindian-side--initiator' + (initWon ? ' winner' : targWon ? ' loser' : ''), r.initiator, inName, '发起者', makePindianEntity(r.initiator, r.initiatorCard));
  const rightSide = makePindianSide('pindian-side--target' + (targWon ? ' winner' : initWon ? ' loser' : ''), r.target, tName, '目标', makePindianEntity(r.target, r.targetCard));
  const vs = document.createElement('span');
  vs.className = 'pindian-vs';
  vs.textContent = 'VS';
  arena.appendChild(leftSide);
  arena.appendChild(vs);
  arena.appendChild(rightSide);
  const outcome = r.tie ? '平点 · 发起者没赢' : r.initiatorWon ? '拼点赢' : '拼点没赢';
  if (resultEl) {
    resultEl.textContent = `${inName} ${cardFaceLabel(r.initiatorCard)} vs ${tName} ${cardFaceLabel(r.targetCard)} · ${outcome}`;
    resultEl.classList.remove('hidden');
  }
  if (footEl) footEl.classList.add('hidden');
  if (btnEl) btnEl.classList.add('hidden');
  if (hintEl) hintEl.textContent = '';
}

function renderCenterOverlays() {
  renderHuogongShowcase();
  renderPindianPanel();
}

// 中央唯一轨道：亮出牌（五谷丰登 / 遗计观看等）与桌面牌同样进入同一条单行轨道展示，不再使用独立展示行
function renderCenter() {
  const snap = state.snapshot;
  if (!laneHost()) return;
  if (!snap) {
    syncLaneStatic('revealed', []);
    syncLaneStatic('table', []);
    return;
  }
  syncLaneStatic('revealed', snap.revealedCards || []);
  syncLaneStatic('table', snap.tableCards || []);
}

function humanHand() {
  const snap = state.snapshot;
  if (!snap || snap.humanSeat < 0) return [];
  const p = snap.players[snap.humanSeat];
  return (p && p.hand) || [];
}

function humanEquips() {
  const snap = state.snapshot;
  if (!snap || snap.humanSeat < 0) return [];
  const p = snap.players[snap.humanSeat];
  return (p && p.equips) || [];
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

// ---------------------------------------------------------------------------
// 本人装备区（左下角 4 个装备槽）统一选牌：与底部手牌共用同一份 state.selectedCards
// ---------------------------------------------------------------------------
// 返回 null 表示当前不是可选择装备区牌的请求；allowed 为当前合法候选牌 ID 集合。
function equipSelectionContext() {
  const pend = state.pending;
  const snap = state.snapshot;
  if (state.replay.active || !snap || snap.finished || !pend || !isHumanPending()) return null;
  if (pend.kind === 'play_action') {
    if (state.armedSkill) {
      const sk = state.armedSkill;
      const allowed = sk.conversion ? skillCardCheck(sk).allowed : new Set(sk.cardIds || []);
      return { mode: 'play', allowed, armed: true };
    }
    return { mode: 'play', allowed: playableSets().playableCards, armed: false };
  }
  if (pend.kind === 'ask_card') {
    const maxCards = Math.max(1, Number(pend.maxCards) || 1);
    return {
      mode: 'ask_card',
      allowed: new Set((pend.cards || []).map((c) => c.id)),
      armed: false,
      multi: maxCards > 1,
    };
  }
  if (pend.kind === 'choose_cards' || pend.kind === 'discard') {
    // 五谷丰登 / 观星等由牌桌中央浮层接管，底部手牌静默展示，装备槽不参与。
    if (pickerSpec(pend)) return null;
    return { mode: pend.kind, allowed: new Set((pend.cards || []).map((c) => c.id)), armed: false };
  }
  return null;
}

function equipSlotIsSelectable(card, slot, ctx) {
  if (!card || !ctx || !ctx.allowed || !ctx.allowed.has(card.id)) return false;
  // 空闲出牌阶段：可发动的武器主动技拥有点击优先权（由 onEquipSlotClick 触发武器技能）。
  if (ctx.mode === 'play' && !ctx.armed && slot.key === 'weapon') {
    const info = weaponSkillInfo(card);
    if (info && info.usable) return false;
  }
  return true;
}

// 只切换 class / ARIA，不重建节点：选中微偏移与金色角标由 CSS transform / opacity 完成。
function applyEquipSlotStates() {
  syncCardSelectionContainers();
  const ctx = equipSelectionContext();
  const selecting = Boolean(ctx && ctx.allowed);
  const pend = state.pending;
  // 无懈可击等纯手牌响应：装备槽整体压暗，明确不可选。
  const handOnlyPick = Boolean(pend && pend.kind === 'ask_wuxie' && isHumanPending());
  for (const [slotKey, entry] of equipSlotEls.entries()) {
    const slot = EQUIP_SLOTS.find((s) => s.key === slotKey) || (slotKey === TREASURE_SLOT.key ? TREASURE_SLOT : null);
    if (!slot || !entry) continue;
    const el = entry.el;
    const card = entry.card || null;
    if (!card) {
      el.classList.remove('equip-selectable', 'equip-selected', 'equip-locked', 'equip-active-slide', 'active', 'hover-suppressed');
      continue;
    }
    const info = slot.key === 'weapon' ? weaponSkillInfo(card) : null;
    const selectable = equipSlotIsSelectable(card, slot, ctx);
    const selected = selectable && state.selectedCards.includes(card.id);
    const usableIdleWeapon = Boolean(info && info.usable && ctx && ctx.mode === 'play' && !ctx.armed);
    const activeWeapon = Boolean(info && info.active);
    // 常态（空闲出牌阶段 / 回合外 / 等待他人行动）装备一律全亮；
    // 仅在明确限制选牌的请求中（弃牌、纯手牌响应、转化/代价选牌）才将不在合法候选集合内的装备克制降明。
    const explicitRestriction = Boolean(
      handOnlyPick ||
        (ctx && ctx.mode !== 'play') ||
        (ctx && ctx.mode === 'play' && ctx.armed)
    );
    const locked = !selectable && !selected && !usableIdleWeapon && !activeWeapon && explicitRestriction;
    el.classList.toggle('equip-selectable', selectable);
    el.classList.toggle('equip-selected', selected);
    el.classList.toggle('equip-locked', locked);
    el.classList.toggle('active', activeWeapon);
    el.classList.toggle('equip-active-slide', Boolean(activeWeapon && slot.key === 'weapon'));
    el.classList.toggle('hover-suppressed', state.suppressedHoverCardId === card.id);
    if (info) {
      const stateText = activeWeapon
        ? '已选中 · 请选择手牌或目标后点击【确认】，再次点击武器槽或【取消】退出'
        : info.usable
          ? '可发动 · 点击武器槽发动技能'
          : '当前不可发动 / 非当前时机';
      el.dataset.tipState = stateText;
      el.dataset.tipStateLocked = info.usable ? '0' : '1';
    }
    if (el.tagName !== 'BUTTON') {
      if (selectable) {
        el.setAttribute('role', 'button');
        el.tabIndex = 0;
      } else {
        el.removeAttribute('role');
        el.removeAttribute('tabindex');
      }
    }
    el.setAttribute('aria-pressed', selected || activeWeapon ? 'true' : 'false');
  }
}

let handLayoutRaf = 0;
let handResizeObserver = null;
let handFresh = true; // 首次落位（开局/进入或退出回放后的第一份手牌）直接到位，后续新增牌播放滑入
const handCardEls = new Map(); // cardId -> { id, el, hovered, entering, card }（Keyed 持久化 DOM 映射）

// 当前是否处于需要点选卡牌的交互态：技能选牌 / 弃牌 / 火攻弃牌 / 手牌或装备区已有选中牌。
function isCardSelectingState() {
  if (state.replay.active || !state.pending || !isHumanPending()) return false;
  if (state.selectedCards.length > 0 || state.armedSkill) return true;
  const kind = state.pending.kind;
  if (kind === 'play_action' || kind === 'arrange_top') return false;
  if (kind === 'discard' || kind === 'choose_cards') {
    if (pickerSpec(state.pending)) return false;
    return true;
  }
  return kind === 'ask_card' || kind === 'ask_wuxie';
}

// 状态驱动的选牌容器类：手牌区与装备区共享同一份选牌态，CSS 据此分离 hover 与 selected。
function syncCardSelectionContainers() {
  const selecting = isCardSelectingState();
  for (const id of ['hand-area', 'selfEquips', 'selfZone']) {
    const el = $(id);
    if (el) el.classList.toggle('is-selecting-cards', selecting);
  }
}

// 反选瞬间的 hover 抑制：仅记录一个 cardId，局部/全量重绘后依然准确。
function setSuppressedHoverCard(cardId) {
  state.suppressedHoverCardId = cardId === null || cardId === undefined ? null : Number(cardId);
  syncSuppressedHoverClasses();
}

function clearSuppressedHoverCard() {
  if (state.suppressedHoverCardId === null) return;
  state.suppressedHoverCardId = null;
  syncSuppressedHoverClasses();
}

function syncSuppressedHoverClasses() {
  const id = state.suppressedHoverCardId;
  for (const [cardId, entry] of handCardEls.entries()) {
    if (!entry || !entry.el) continue;
    entry.el.classList.toggle('hover-suppressed', id !== null && Number(cardId) === id);
  }
  for (const entry of equipSlotEls.values()) {
    if (!entry || !entry.el) continue;
    const raw = entry.card ? entry.card.id : entry.el.dataset.cardId;
    const cid = raw === undefined || raw === null || raw === '' ? null : Number(raw);
    entry.el.classList.toggle('hover-suppressed', id !== null && cid === id);
  }
}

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

let centerSafeResizeObserver = null;
function initCenterSafeObserver() {
  const host = $('centerSafe') || laneHost();
  if (!host || centerSafeResizeObserver || typeof ResizeObserver !== 'function') return;
  centerSafeResizeObserver = new ResizeObserver(() => layoutLane());
  centerSafeResizeObserver.observe(host);
  const lane = laneHost();
  if (lane && lane !== host) centerSafeResizeObserver.observe(lane);
}

// 清空手牌 DOM 映射（新开局 / 进入或退出回放时由 clearFlyLayer 统一调用，绝不用于每次快照更新）
function resetHandDom() {
  const handEl = $('hand');
  if (handEl) handEl.innerHTML = '';
  handCardEls.clear();
  handFresh = true;
}

// 纵向抬升仅归属已选中：--ty = -16px（未选中恒为 0px，悬停仅由 CSS 微亮/淡金边提示）。
// 反选后的 hover 抑制同样由状态驱动，局部/全量重绘后仍保持 .hover-suppressed。
function updateHandLift(entry) {
  if (!entry || !entry.el) return;
  const el = entry.el;
  const selected = state.selectedCards.includes(entry.id);
  el.style.setProperty('--ty', selected ? '-16px' : '0px');
  el.classList.toggle('hover-suppressed', state.suppressedHoverCardId === entry.id);
}

// 动态紧凑布局：自动居中 + 牌多时负间距叠放；统一写入 --tx，CSS transform 过渡负责平滑位移
function layoutHand() {
  const handEl = $('hand');
  if (!handEl) return;
  const cards = Array.from(handEl.children).filter(
    (el) => el.classList && el.classList.contains('card') && !el.classList.contains('hand-leaving')
  );
  const cs = getComputedStyle(handEl);
  const padL = parseFloat(cs.paddingLeft) || 0;
  const padR = parseFloat(cs.paddingRight) || 0;
  const innerW = Math.max(0, handEl.clientWidth - padL - padR);
  if (!cards.length || innerW <= 0) {
    handEl.style.setProperty('--hand-overlap', '0px');
    handEl.classList.remove('stacked');
    return;
  }
  const cardW = cards[0].offsetWidth || 92;
  const n = cards.length;
  let overlap = 0;
  let gap = 0;
  if (n > 1 && n * cardW > innerW) {
    overlap = Math.ceil((n * cardW - innerW) / (n - 1));
    overlap = Math.min(overlap, Math.max(0, cardW - 2));
  } else if (n > 1) {
    gap = Math.min(8, (innerW - n * cardW) / (n + 1));
  }
  const step = cardW + gap - overlap;
  const totalW = cardW + step * (n - 1);
  const startX = padL + Math.max(0, (innerW - totalW) / 2);
  handEl.style.setProperty('--hand-overlap', `${overlap}px`);
  handEl.classList.toggle('stacked', overlap > 0);
  for (let i = 0; i < n; i += 1) {
    const x = Math.round((startX + i * step) * 10) / 10;
    cards[i].style.setProperty('--tx', `${x}px`);
  }
}

function showHandEmpty(handEl, display) {
  let empty = handEl.querySelector('.hand-empty');
  if (!empty) {
    empty = document.createElement('div');
    empty.className = 'hand-empty';
    handEl.appendChild(empty);
  }
  let text = '没有手牌';
  if (state.replay.active) text = '回放模式：手牌由录像重放驱动';
  else if (!state.snapshot) text = '尚未开局';
  if (empty.textContent !== text) empty.textContent = text;
}

// 出牌 / 弃牌：仅对移除的卡牌播放上浮渐隐 150ms 后销毁，其余卡牌平滑补位
function leaveHandCard(handEl, entry) {
  const el = entry && entry.el;
  if (!el || !el.isConnected) return;
  entry.hovered = false;
  el.classList.remove('hand-entering', 'selected', 'playable');
  el.classList.add('hand-leaving');
  el.style.setProperty('--ty', '0px');
  el.style.pointerEvents = 'none';
  el.tabIndex = -1;
  window.setTimeout(() => {
    if (el.parentElement === handEl) el.remove();
  }, 165);
}

function renderHand() {
  const handEl = $('hand');
  if (!handEl) return;
  const display = handDisplay();
  const cards = display.cards || [];
  const desired = new Set(cards.map((c) => c.id));

  // 1) 可用牌数量与只读状态
  let enabledCount = 0;
  for (const card of cards) {
    if (display.interactive && !handCardState(card.id, display).disabled) enabledCount += 1;
  }
  const readonly = display.mode === 'view' || display.mode === 'empty' || !enabledCount;
  handEl.classList.toggle('readonly', readonly);
  syncCardSelectionContainers();

  // 2) 已不在手牌中的旧牌：不清空容器，仅逐张上浮渐隐后销毁
  for (const [id, entry] of Array.from(handCardEls.entries())) {
    if (desired.has(id)) continue;
    handCardEls.delete(id);
    leaveHandCard(handEl, entry);
  }
  const leavingEls = Array.from(handEl.children).filter(
    (el) => el.classList && el.classList.contains('hand-leaving')
  );

  // 3) 空手牌占位
  if (!cards.length) {
    handEl.style.setProperty('--hand-overlap', '0px');
    handEl.classList.remove('stacked');
    showHandEmpty(handEl, display);
    handFresh = false;
    return;
  }
  const emptyEl = handEl.querySelector('.hand-empty');
  if (emptyEl) emptyEl.remove();

  // 4) 按 card.id 复用已有 DOM，仅为新增的牌创建节点
  const activeEls = [];
  const newEntries = [];
  for (const card of cards) {
    let entry = handCardEls.get(card.id);
    if (!entry) {
      const el = SgsCardElement.hand(card, {});
      el.style.setProperty('--tx', '0px');
      el.style.setProperty('--ty', '0px');
      const created = { id: card.id, el, hovered: false, entering: false, card };
      el.addEventListener('click', () => onCardClick(card.id, handDisplay().mode));
      el.addEventListener('keydown', (ev) => {
        if (ev.key !== 'Enter' && ev.key !== ' ') return;
        ev.preventDefault();
        onCardClick(card.id, handDisplay().mode);
      });
      el.addEventListener('pointerenter', () => {
        created.hovered = true;
        // 移入另一张牌（或重新移入）即恢复普通悬停反馈。
        if (state.suppressedHoverCardId !== null) clearSuppressedHoverCard();
        updateHandLift(created);
      });
      el.addEventListener('pointerleave', () => {
        created.hovered = false;
        if (state.suppressedHoverCardId === created.id) clearSuppressedHoverCard();
        updateHandLift(created);
      });
      handCardEls.set(card.id, created);
      entry = created;
      newEntries.push(created);
    }
    entry.card = card;
    if (entry.el.dataset.id !== String(card.id)) entry.el.dataset.id = String(card.id);
    activeEls.push(entry.el);
  }

  // 5) 首次落位直接到位；后续摸牌 / 获得新牌从右侧 +36px 上方 -24px 微缩淡入
  const skipEnter = handFresh && newEntries.length === activeEls.length;
  handFresh = false;
  if (skipEnter) handEl.classList.add('hand-instant');
  for (const entry of newEntries) {
    if (!skipEnter) {
      entry.entering = true;
      entry.el.classList.add('hand-entering');
    }
    handEl.appendChild(entry.el);
  }

  // 6) DOM 顺序与手牌顺序保持一致（顺序未变时不重排，避免打断正在进行的位移动画）
  const currentActive = Array.from(handEl.children).filter(
    (el) => el.classList && el.classList.contains('card') && !el.classList.contains('hand-leaving')
  );
  const sameOrder = currentActive.length === activeEls.length && currentActive.every((el, i) => el === activeEls[i]);
  if (!sameOrder) {
    for (const el of activeEls) handEl.appendChild(el);
    for (const el of leavingEls) if (el.isConnected) handEl.appendChild(el);
  }

  // 7) 同步状态类名 / 顺序角标 / 可访问性（只改属性，不重建节点）
  for (const card of cards) {
    const entry = handCardEls.get(card.id);
    if (!entry) continue;
    const el = entry.el;
    const selected = state.selectedCards.includes(card.id);
    const orderIdx = display.mode === 'arrange_top' ? state.arrangeTop.indexOf(card.id) + 1 : 0;
    const st = handCardState(card.id, display);
    el.classList.toggle('selected', selected);
    el.classList.toggle('selectable', display.interactive && !readonly && (!st.disabled || selected));
    el.classList.toggle('hover-suppressed', state.suppressedHoverCardId === card.id);
    el.classList.toggle('playable', st.playable && !st.disabled && !selected);
    el.classList.toggle('card-disabled', st.disabled && !selected);
    el.classList.toggle('readonly', readonly);
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
    let orderEl = el.querySelector('.card-order');
    if (orderIdx) {
      if (!orderEl) {
        orderEl = document.createElement('span');
        orderEl.className = 'card-order';
        el.appendChild(orderEl);
      }
      if (orderEl.textContent !== String(orderIdx)) orderEl.textContent = String(orderIdx);
    } else if (orderEl) {
      orderEl.remove();
    }
    if (display.interactive && (!st.disabled || selected)) el.tabIndex = 0;
    else el.tabIndex = -1;
    updateHandLift(entry);
  }

  // 8) 计算全部手牌目标水平坐标：新牌就位、老牌自动平滑让位
  layoutHand();
  if (skipEnter) {
    requestAnimationFrame(() => handEl.classList.remove('hand-instant'));
  }
  if (newEntries.some((e) => e.entering)) {
    // 强制提交进入初始态（右侧 +36px / 上方 -24px / 0.88 倍 / 透明），下一帧切到目标位
    void handEl.offsetWidth;
    requestAnimationFrame(() => {
      for (const entry of newEntries) {
        if (!entry.entering) continue;
        entry.entering = false;
        entry.el.classList.remove('hand-entering');
      }
    });
  }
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
  syncCardSelectionContainers();
  for (const card of display.cards) {
    const entry = handCardEls.get(card.id);
    if (!entry) continue;
    const el = entry.el;
    const selected = state.selectedCards.includes(card.id);
    const st = handCardState(card.id, display);
    el.classList.toggle('selected', selected);
    el.classList.toggle('selectable', display.interactive && !readonly && (!st.disabled || selected));
    el.classList.toggle('hover-suppressed', state.suppressedHoverCardId === card.id);
    el.classList.toggle('playable', st.playable && !st.disabled && !selected);
    el.classList.toggle('card-disabled', st.disabled && !selected);
    el.classList.toggle('readonly', readonly);
    el.setAttribute('aria-pressed', selected ? 'true' : 'false');
    updateHandLift(entry);
  }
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
      : '点击手牌或左下角装备槽选牌、右下角技能按钮或可发动的武器槽，再在牌桌或本人角色框点选目标，最后点击【确认】。';
  }
  if (pend.kind === 'choose_target' && isHuman) {
    extra = '在牌桌或其他角色、本人角色框上点击目标，再次点击可取消，选好后点击【确认】。';
  }
  if (pend.kind === 'choose_option' && isHuman && seatOptionList(pend)) {
    extra = '直接在牌桌或本人角色框上点击目标角色，再次点击已选角色或点【确认】提交。';
  }
  if (!isHuman) extra = `${extra}（AI 正在决策）`.trim();
  if (pend.kind === 'arrange_top' && isHuman) {
    extra = '在观星面板中把卡牌分配到牌堆顶（从左到右依次摸取）或牌堆底，点击【确认牌序】生效。';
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
  state.arrangeBottom = [];
  state.armedSkill = null;
  state.suppressedHoverCardId = null;
  syncSelectionUi();
}

function syncSelectionUi() {
  renderSkillBar();
  renderSelfZone();
  syncHandStates();
  syncSeatTargets();
  renderActions();
  renderCenterOverlays();
}

function updateActionFloat(opts) {
  const confirmBtn = $('btnConfirm');
  const recastBtn = $('btnRecast');
  const cancelBtn = $('btnCancel');
  const endBtn = $('btnEndPlay');
  const hintEl = $('floatHint');
  const bar = $('actionFloat');
  confirmBtn.classList.toggle('hidden', !opts.confirmShow);
  confirmBtn.disabled = !opts.confirmEnabled;
  confirmBtn.classList.toggle('ready', Boolean(opts.confirmShow && opts.confirmEnabled));
  if (recastBtn) {
    recastBtn.classList.toggle('hidden', !opts.recastShow);
    recastBtn.disabled = !opts.recastEnabled;
    recastBtn.classList.toggle('ready', Boolean(opts.recastShow && opts.recastEnabled));
  }
  cancelBtn.classList.toggle('hidden', !opts.cancelShow);
  cancelBtn.disabled = !opts.cancelEnabled;
  endBtn.classList.toggle('hidden', !opts.endShow);
  endBtn.disabled = opts.endEnabled === false;
  endBtn.classList.toggle('pulse', Boolean(opts.endPulse));
  bar.classList.toggle('hidden', !(opts.confirmShow || opts.cancelShow || opts.endShow || opts.recastShow));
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
//   arrange_top（purpose=guanxing）     → 顶行与底行牌序的完整划分（牌堆顶在前、牌堆底在后）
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
      prompt: pend.prompt || '观星：将卡牌分配至牌堆顶（从左到右依次摸取）或牌堆底',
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

function arrangeCandidateIds(spec) {
  const out = [];
  for (const it of (spec && spec.items) || []) {
    const id = Number(pickerKey(spec, it));
    if (Number.isInteger(id) && id >= 0 && !out.includes(id)) out.push(id);
  }
  return out;
}

// 保证 牌堆顶列表 + 牌堆底列表 始终是候选牌的完整划分：不重不漏、全部为数值型牌 id
function ensureArrangeState(spec, pend) {
  const ids = arrangeCandidateIds(spec);
  const valid = new Set(ids);
  const top = [];
  const bottom = [];
  for (const raw of state.arrangeTop || []) {
    const id = Number(raw);
    if (valid.has(id) && !top.includes(id)) top.push(id);
  }
  for (const raw of state.arrangeBottom || []) {
    const id = Number(raw);
    if (valid.has(id) && !bottom.includes(id) && !top.includes(id)) bottom.push(id);
  }
  for (const id of ids) {
    if (!top.includes(id) && !bottom.includes(id)) top.push(id);
  }
  state.arrangeTop = top;
  state.arrangeBottom = bottom;
  return { ids, top, bottom };
}

function buildArrangeResponse(pend) {
  const spec = pickerSpec(pend);
  if (!spec || spec.mode !== 'arrange') return null;
  const a = ensureArrangeState(spec, pend);
  // 顶 + 底完整划分：cardIds 为牌堆顶（从左到右，先摸到的在前），bottomIds 为牌堆底
  return { type: 'arrange', cardIds: a.top.slice(), bottomIds: a.bottom.slice() };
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
    state.arrangeBottom = [];
    if (spec.mode === 'arrange') {
      // 初始默认所有观星牌位于牌堆顶（从左到右依次摸取），牌堆底为空
      state.arrangeTop = arrangeCandidateIds(spec);
    }
  }
  const keys = spec.items.map((it) => pickerKey(spec, it));
  const selected = state.pickerSel.filter((k) => keys.includes(k));
  const arrange = spec.mode === 'arrange' ? ensureArrangeState(spec, pend) : null;
  return { spec, selected, arrange };
}

let arrangeDragState = null;
let arrangeSuppressClick = 0;

function cancelArrangeDrag() {
  const st = arrangeDragState;
  arrangeDragState = null;
  if (!st) return;
  window.removeEventListener('pointermove', onArrangeDragMove);
  window.removeEventListener('pointerup', onArrangeDragEnd);
  window.removeEventListener('pointercancel', onArrangeDragEnd);
  if (st.ghost) st.ghost.remove();
  if (st.marker) st.marker.remove();
  if (st.tile) st.tile.classList.remove('drag-source');
  for (const z of document.querySelectorAll('#pickerCards .arrange-zone')) z.classList.remove('is-drop-target');
}

function onArrangeTilePointerDown(ev, tile, key) {
  if (ev.isPrimary === false) return;
  if (ev.pointerType === 'mouse' && ev.button !== 0) return;
  if (ev.target && ev.target.closest && ev.target.closest('.picker-move-btn')) return;
  if (Date.now() < arrangeSuppressClick) return;
  cancelArrangeDrag();
  const rect = tile.getBoundingClientRect();
  arrangeDragState = {
    pointerId: ev.pointerId,
    key,
    tile,
    rect,
    startX: ev.clientX,
    startY: ev.clientY,
    offX: ev.clientX - rect.left,
    offY: ev.clientY - rect.top,
    active: false,
    ghost: null,
    marker: null,
    target: null,
  };
  window.addEventListener('pointermove', onArrangeDragMove, { passive: false });
  window.addEventListener('pointerup', onArrangeDragEnd);
  window.addEventListener('pointercancel', onArrangeDragEnd);
}

function onArrangeDragMove(ev) {
  const st = arrangeDragState;
  if (!st) return;
  if (st.pointerId != null && ev.pointerId !== st.pointerId) return;
  const dx = ev.clientX - st.startX;
  const dy = ev.clientY - st.startY;
  if (!st.active) {
    if (Math.hypot(dx, dy) < 7) return;
    st.active = true;
    const ghost = st.tile.cloneNode(true);
    ghost.classList.add('arrange-ghost');
    ghost.classList.remove('drag-source');
    ghost.removeAttribute('data-key');
    ghost.removeAttribute('tabindex');
    ghost.setAttribute('aria-hidden', 'true');
    ghost.style.left = `${st.rect.left}px`;
    ghost.style.top = `${st.rect.top}px`;
    ghost.style.width = `${st.rect.width}px`;
    ghost.style.height = `${st.rect.height}px`;
    document.body.appendChild(ghost);
    st.ghost = ghost;
    st.tile.classList.add('drag-source');
  }
  if (ev.cancelable) ev.preventDefault();
  st.ghost.style.transform = `translate3d(${dx}px, ${dy}px, 0) rotate(1.4deg) scale(1.04)`;
  updateArrangeDropTarget(ev.clientX, ev.clientY);
}

function updateArrangeDropTarget(cx, cy) {
  const st = arrangeDragState;
  if (!st) return;
  const cardsEl = $('pickerCards');
  if (!cardsEl) return;
  const zones = [...cardsEl.querySelectorAll('.arrange-zone')];
  if (!zones.length) return;
  let best = null;
  let bestD = Infinity;
  for (const z of zones) {
    const row = z.querySelector('.arrange-row');
    if (!row) continue;
    const r = row.getBoundingClientRect();
    const d = cy < r.top ? r.top - cy : cy > r.bottom ? cy - r.bottom : 0;
    if (d < bestD) {
      bestD = d;
      best = { z, row };
    }
  }
  if (!best) return;
  const others = [...best.row.querySelectorAll('.picker-card[data-key]')].filter((el) => !el.classList.contains('drag-source'));
  let idx = others.length;
  for (let i = 0; i < others.length; i++) {
    const r = others[i].getBoundingClientRect();
    if (cx < r.left + r.width / 2) {
      idx = i;
      break;
    }
  }
  const zone = best.z.dataset.zone;
  if (!st.target || st.target.zone !== zone || st.target.index !== idx) {
    st.target = { zone, index: idx };
    if (!st.marker) {
      const m = document.createElement('span');
      m.className = 'arrange-marker';
      m.setAttribute('aria-hidden', 'true');
      st.marker = m;
    }
    const ref = others[idx] || null;
    if (ref) best.row.insertBefore(st.marker, ref);
    else best.row.appendChild(st.marker);
    for (const z of zones) z.classList.toggle('is-drop-target', z === best.z);
  }
}

function onArrangeDragEnd(ev) {
  const st = arrangeDragState;
  if (!st) return;
  if (st.pointerId != null && ev && ev.pointerId !== st.pointerId) return;
  arrangeDragState = null;
  window.removeEventListener('pointermove', onArrangeDragMove);
  window.removeEventListener('pointerup', onArrangeDragEnd);
  window.removeEventListener('pointercancel', onArrangeDragEnd);
  if (!st.active) return;
  arrangeSuppressClick = Date.now() + 280;
  if (st.ghost) st.ghost.remove();
  if (st.marker) st.marker.remove();
  if (st.tile) st.tile.classList.remove('drag-source');
  for (const z of document.querySelectorAll('#pickerCards .arrange-zone')) z.classList.remove('is-drop-target');
  const spec = pickerSpec(state.pending);
  if (!spec || spec.mode !== 'arrange' || !st.target) return;
  const a = ensureArrangeState(spec, state.pending);
  const id = Number(st.key);
  const top = a.top.filter((x) => x !== id);
  const bottom = a.bottom.filter((x) => x !== id);
  const targetArr = st.target.zone === 'top' ? top : bottom;
  const k = Math.max(0, Math.min(st.target.index, targetArr.length));
  targetArr.splice(k, 0, id);
  state.arrangeTop = top;
  state.arrangeBottom = bottom;
  renderPicker();
}

function refreshArrangePicker() {
  renderPicker();
}

function moveArrangeToZone(key, zone) {
  const spec = pickerSpec(state.pending);
  if (!spec || spec.mode !== 'arrange') return;
  const a = ensureArrangeState(spec, state.pending);
  const id = Number(key);
  const fromTop = a.top.includes(id);
  if ((zone === 'top' && fromTop) || (zone === 'bottom' && !fromTop)) return;
  const top = a.top.filter((x) => x !== id);
  const bottom = a.bottom.filter((x) => x !== id);
  if (zone === 'top') top.push(id);
  else bottom.push(id);
  state.arrangeTop = top;
  state.arrangeBottom = bottom;
  refreshArrangePicker();
}

function toggleArrangeZone(key) {
  const spec = pickerSpec(state.pending);
  if (!spec || spec.mode !== 'arrange') return;
  const a = ensureArrangeState(spec, state.pending);
  const id = Number(key);
  moveArrangeToZone(key, a.top.includes(id) ? 'bottom' : 'top');
}

function moveArrangeWithinRow(key, dir) {
  const spec = pickerSpec(state.pending);
  if (!spec || spec.mode !== 'arrange') return;
  const a = ensureArrangeState(spec, state.pending);
  const id = Number(key);
  const arr = a.top.includes(id) ? a.top : a.bottom;
  const i = arr.indexOf(id);
  const j = i + dir;
  if (i < 0 || j < 0 || j >= arr.length) return;
  const tmp = arr[i];
  arr[i] = arr[j];
  arr[j] = tmp;
  state.arrangeTop = a.top;
  state.arrangeBottom = a.bottom;
  refreshArrangePicker();
}

function onArrangeTileKeydown(ev, key) {
  if (ev.key === 'Enter' || ev.key === ' ') {
    ev.preventDefault();
    toggleArrangeZone(key);
  } else if (ev.key === 'ArrowLeft') {
    ev.preventDefault();
    moveArrangeWithinRow(key, -1);
  } else if (ev.key === 'ArrowRight') {
    ev.preventDefault();
    moveArrangeWithinRow(key, 1);
  } else if (ev.key === 'ArrowUp') {
    ev.preventDefault();
    moveArrangeToZone(key, 'top');
  } else if (ev.key === 'ArrowDown') {
    ev.preventDefault();
    moveArrangeToZone(key, 'bottom');
  }
}

function buildArrangeTile(spec, item, order, zone) {
  const key = pickerKey(spec, item);
  const tile = document.createElement('div');
  tile.className = 'picker-card arrange-tile';
  tile.dataset.key = String(key);
  tile.dataset.zone = zone;
  tile.setAttribute('role', 'button');
  tile.tabIndex = 0;
  if (item.card) {
    const c = item.card;
    const face = SgsCardElement.picker(c);
    face.appendChild(Object.assign(document.createElement('span'), { className: 'picker-order', textContent: String(order) }));
    tile.appendChild(face);
    tile.removeAttribute('title');
    tile.dataset.tipTitle = c.typeName || c.label || '牌';
    tile.dataset.tipDesc = [c.label || '', c.desc || ''].filter(Boolean).join('\n');
    tile.setAttribute('aria-label', `${c.typeName || c.label || '牌'}：${zone === 'top' ? '牌堆顶' : '牌堆底'}第 ${order} 张，单击切换区域，左右方向键调整顺序`);
  } else {
    tile.appendChild(makeCardBackEl('span', 'picker-face', item.label));
    tile.removeAttribute('title');
    tile.dataset.tipTitle = item.label || '暗置牌';
  }
  const move = document.createElement('span');
  move.className = 'picker-move';
  move.innerHTML = '<button type="button" class="picker-move-btn" data-dir="-1" aria-label="左移一位" data-tip-title="左移一位">‹</button><button type="button" class="picker-move-btn" data-dir="1" aria-label="右移一位" data-tip-title="右移一位">›</button>';
  move.querySelectorAll('.picker-move-btn').forEach((btn) => {
    btn.addEventListener('pointerdown', (e) => e.stopPropagation());
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      e.preventDefault();
      if (Date.now() < arrangeSuppressClick) return;
      moveArrangeWithinRow(key, Number(btn.dataset.dir));
    });
  });
  tile.appendChild(move);
  tile.addEventListener('click', (e) => {
    if (Date.now() < arrangeSuppressClick) return;
    if (e.target && e.target.closest && e.target.closest('.picker-move-btn')) return;
    toggleArrangeZone(key);
  });
  tile.addEventListener('keydown', (e) => onArrangeTileKeydown(e, key));
  tile.addEventListener('pointerdown', (e) => onArrangeTilePointerDown(e, tile, key));
  return tile;
}

function renderArrangeRows(cardsEl, spec, prevRects) {
  const a = ensureArrangeState(spec, state.pending);
  const byKey = new Map();
  for (const it of spec.items) byKey.set(String(pickerKey(spec, it)), it);
  const wrap = document.createElement('div');
  wrap.className = 'arrange-rows';
  const makeZone = (zone, title, sub, ids, emptyText) => {
    const zoneEl = document.createElement('section');
    zoneEl.className = `arrange-zone arrange-${zone}`;
    zoneEl.dataset.zone = zone;
    const label = document.createElement('div');
    label.className = 'arrange-label';
    const t = document.createElement('span');
    t.className = 'arrange-label-title';
    t.textContent = title;
    const s = document.createElement('span');
    s.className = 'arrange-label-sub';
    s.textContent = sub;
    label.append(t, s);
    const row = document.createElement('div');
    row.className = 'arrange-row';
    row.dataset.zone = zone;
    if (!ids.length) {
      const empty = document.createElement('div');
      empty.className = 'arrange-empty';
      empty.textContent = emptyText;
      row.appendChild(empty);
    } else {
      ids.forEach((id, idx) => {
        const item = byKey.get(String(id));
        if (item) row.appendChild(buildArrangeTile(spec, item, idx + 1, zone));
      });
    }
    zoneEl.append(label, row);
    return zoneEl;
  };
  wrap.append(
    makeZone('top', '牌堆顶', '从左到右依次摸取', a.top, '暂无卡牌（单击下方卡牌可移至牌堆顶）'),
    makeZone('bottom', '牌堆底', '置于牌堆底部', a.bottom, '暂无卡牌（单击上方卡牌可移至牌堆底）')
  );
  cardsEl.appendChild(wrap);
  // FLIP：位置变化通过 transform 平滑过渡
  for (const tile of cardsEl.querySelectorAll('.picker-card[data-key]')) {
    const old = prevRects.get(tile.dataset.key);
    if (!old) continue;
    const now = tile.getBoundingClientRect();
    const dx = old.left - now.left;
    const dy = old.top - now.top;
    if (Math.abs(dx) > 1 || Math.abs(dy) > 1) {
      tile.animate(
        [{ transform: `translate3d(${dx.toFixed(1)}px, ${dy.toFixed(1)}px, 0)` }, { transform: 'translate3d(0, 0, 0)' }],
        { duration: 200, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' }
      );
    }
  }
  return a;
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
    cancelArrangeDrag();
    cardsEl.innerHTML = '';
    cardsEl.style.removeProperty('--picker-cols');
    el.classList.remove('arrange-mode');
    return;
  }
  el.classList.toggle('arrange-mode', spec.mode === 'arrange');
  titleEl.textContent = spec.title;
  promptEl.textContent = spec.prompt;
  const prevRects = new Map();
  if (spec.mode === 'arrange') {
    for (const t of cardsEl.querySelectorAll('.picker-card[data-key]')) prevRects.set(t.dataset.key, t.getBoundingClientRect());
  }
  cancelArrangeDrag();
  cardsEl.innerHTML = '';
  cardsEl.dataset.mode = spec.mode;
  if (spec.mode === 'arrange') {
    cardsEl.style.removeProperty('--picker-cols');
    const a = renderArrangeRows(cardsEl, spec, prevRects);
    hintEl.textContent = `单击卡牌可在牌堆顶 / 牌堆底之间切换，拖拽可跨区移动或调整左右顺序 · 牌堆顶 ${a.top.length} 张 / 牌堆底 ${a.bottom.length} 张`;
    confirmBtn.textContent = '确认牌序';
    confirmBtn.disabled = false;
    return;
  }
  // 单行选牌：通知 CSS Grid 按实际牌数等分宽度，确保整张实体牌完整可见、不换行、不产生纵向滚动。
  cardsEl.style.setProperty('--picker-cols', String(Math.max(1, spec.items.length)));
  for (const item of spec.items) {
    const key = pickerKey(spec, item);
    const isSel = selected.includes(key);
    const tile = document.createElement('button');
    tile.type = 'button';
    tile.className = 'picker-card' + (isSel ? ' picked' : '') + (item.card ? '' : ' concealed');
    tile.dataset.key = String(key);
    tile.setAttribute('aria-pressed', isSel ? 'true' : 'false');
    if (item.card) {
      const c = item.card;
      const face = SgsCardElement.picker(c);
      tile.appendChild(face);
      tile.removeAttribute('title');
    tile.dataset.tipTitle = c.typeName || c.label || '牌';
    tile.dataset.tipDesc = [c.label || '', c.desc || ''].filter(Boolean).join('\n');
    } else {
      tile.appendChild(makeCardBackEl('span', 'picker-face', item.label));
      tile.removeAttribute('title');
    tile.dataset.tipTitle = item.label || '暗置牌';
    }
    tile.addEventListener('click', () => onPickerTileClick(key));
    cardsEl.appendChild(tile);
  }
  if (spec.mode === 'card') {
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
    toggleArrangeZone(key);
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
    const payload = buildArrangeResponse(pend);
    if (payload) advance(payload);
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
    // 选牌模态自带标题/提示/确认按钮，底部不再重复渲染任何文字条或操作按钮。
    updateActionFloat({ confirmShow: false, cancelShow: false, endShow: false, hint: '' });
    return;
  }

  const pname = (seat) => (snap.players && snap.players[seat] ? snap.players[seat].generalName : `座位${seat}`);
  const addContextBtn = (cls, text, title, onClick) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = cls;
    b.textContent = text;
    if (title && title !== text) {
      b.dataset.tipTitle = text;
      b.dataset.tipDesc = title;
    }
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
      const recastIds = Array.isArray(pend.recastable) ? pend.recastable : [];
      const canRecast =
        state.selectedCards.length === 1 && recastIds.includes(state.selectedCards[0]);

      if (state.armedSkill) {
        const sk = state.armedSkill;
        const rc = skillCardCheck(sk);
        if (!rc.ok) {
          if (rc.min > 0) {
            const need = rc.min === rc.max ? String(rc.min) : `${rc.min}~${rc.max}`;
            const equipChoices = humanEquips().some((c) => rc.allowed.has(c.id));
            hint = `请选择 ${need} 张${equipChoices ? '牌（手牌或左下角装备槽）' : '手牌'}${state.selectedCards.length ? `（已选 ${state.selectedCards.length}）` : ''} · 【${sk.skillName || skillShortName(sk)}】`;
          } else {
            hint = `点击【确认】发动【${sk.skillName || skillShortName(sk)}】`;
          }
        } else if (info.active && !info.complete) {
          const sid = sk.skillId || '';
          const pindianTarget = sid === 'tianyi' || sid === 'quhu' || sid === 'zhiba';
          if (state.selectedTargets.length === 0) {
            hint = pindianTarget ? '请选择拼点目标，再点击【确认】' : '请选择技能目标，再点击【确认】';
          } else {
            hint = targetProgressHint(info, pname);
          }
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
        hint = '点击手牌或左下角可选的装备槽选择要使用的牌，或点击右下角技能按钮';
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
      if (canRecast) {
        hint = `已选 ${state.selectedTargets.length}/2 名目标，点【确认】使用，或点【重铸】摸 1 张牌`;
      }
      updateActionFloat({
        confirmShow: true,
        confirmEnabled,
        ready,
        recastShow: canRecast,
        recastEnabled: canRecast,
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
          hint: ok ? `已选择 ${n} 张 · 点击【确认】打出${req}` : `请选择 1~${maxCards} 张牌打出${req}${n ? `（已选 ${n}）` : ''}`,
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
      if (pend.purpose === 'pindian_initiator' || pend.purpose === 'pindian_target') {
        const ok = n === 1;
        updateActionFloat({
          confirmShow: true,
          confirmEnabled: ok,
          ready: ok,
          cancelShow: false,
          cancelEnabled: false,
          hint: ok ? '已暗选拼点牌 · 点击【确认】提交拼点' : `请点选底部一张手牌作为拼点牌${n ? `（已选 ${n}）` : ''}`,
        });
        break;
      }
      if (minC === 1 && maxC === 1) {
        updateActionFloat({
          confirmShow: false,
          cancelShow: Boolean(pend.canCancel),
          cancelEnabled: Boolean(pend.canCancel),
          hint:
            pend.purpose === 'huogong_show'
              ? '火攻：请点击一张手牌展示给使用者'
              : pend.purpose === 'huogong_discard'
                ? '火攻：点击高亮的同花色手牌弃置并造成1点火焰伤害，或点【取消】放弃'
                : '点击一张牌直接选择',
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
      const bottom = state.arrangeBottom.length;
      updateActionFloat({
        confirmShow: true,
        confirmEnabled: true,
        ready: true,
        cancelShow: Boolean(pend.canCancel),
        cancelEnabled: Boolean(pend.canCancel),
        hint: `牌堆顶 ${top} 张 / 牌堆底 ${bottom} 张（共 ${total} 张）· 点击【确认】`,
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
  state.arrangeBottom = [];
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
  state.arrangeBottom = [];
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
    state.suppressedHoverCardId = null;
    state.selectedTargets = [];
    state.arrangeTop = [];
    state.arrangeBottom = [];
    syncSelectionUi();
    return;
  }
  const actions = (pend.actions || []).filter((a) => a.skillId === skillId);
  if (!actions.length) return;
  const meta = skillMeta(skillId, weaponName);
  armViewAsSkill(skillId, weaponName, meta.desc || '', actions);
}

// 点击左下角装备槽：统一入口。
// 1) 空闲出牌阶段且该武器可发动主动技（如丈八蛇矛）→ 触发武器技能；
// 2) 已激活武器主动技时再次点击该槽 → 退出技能状态；
// 3) 其余情况只作为统一选牌：仅当卡牌位于当前合法候选集合中，才加入/移出 state.selectedCards。
function onEquipSlotClick(slotKey) {
  const snap = state.snapshot;
  const pend = state.pending;
  if (!snap || !pend || state.replay.active || snap.finished || snap.humanSeat < 0) return;
  if (pend.player !== snap.humanSeat) return;
  const human = snap.players && snap.players[snap.humanSeat];
  if (!human) return;
  const slot = EQUIP_SLOTS.find((s) => s.key === slotKey);
  if (!slot) return;
  const card = (human.equips || []).find((c) => slot.cats.includes(Number(c.category)));
  if (!card) return;
  const ctx = equipSelectionContext();
  if (pend.kind === 'play_action' && ctx && ctx.mode === 'play') {
    if (!ctx.armed) {
      const info = weaponSkillInfo(card);
      if (info && info.usable) {
        onWeaponSlotClick(info.id);
        return;
      }
    } else if (slot.key === 'weapon') {
      const info = weaponSkillInfo(card);
      if (info && info.active) {
        onWeaponSlotClick(info.id);
        return;
      }
    }
  }
  if (!equipSlotIsSelectable(card, slot, ctx)) return;
  // 丈八蛇矛的“两张手牌当杀”不可混入装备牌：此时点击合法装备牌直接按单张响应提交。
  if (ctx.mode === 'ask_card' && ctx.multi) {
    advance({ type: 'respond_card', cardIds: [card.id] });
    return;
  }
  onCardClick(card.id, ctx.mode);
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
            state.suppressedHoverCardId = cardId;
          } else if (state.selectedCards.length >= rc.max) {
            if (rc.max <= 1) {
              state.selectedCards = [cardId];
              state.suppressedHoverCardId = null;
            } else {
        showToast(`最多选择 ${rc.max} 张牌`, 'error');
              return;
            }
          } else {
            state.selectedCards.push(cardId);
            state.suppressedHoverCardId = null;
          }
          if (sk.conversion) state.selectedTargets = [];
          syncSelectionUi();
          return;
        }
        // 无需牌成本的技能：点击手牌自动转回普通出牌选择
        state.armedSkill = null;
      }
      const idx = state.selectedCards.indexOf(cardId);
      if (idx >= 0) {
        state.selectedCards.splice(idx, 1);
        state.suppressedHoverCardId = cardId;
      } else {
        state.selectedCards = [cardId];
        state.suppressedHoverCardId = null;
      }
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
      syncSelectionUi();
      break;
    }
    case 'ask_wuxie': {
      advance({ type: 'respond_card', cardIds: [cardId] });
      break;
    }
    case 'choose_cards': {
      const minC = Number(pend.minCards) || 1;
      const maxC = Math.max(minC, Number(pend.maxCards) || minC);
      const isPindianPick = pend.purpose === 'pindian_initiator' || pend.purpose === 'pindian_target';
      // 拼点暗选：先选中并在统一面板预览，点击【确认拼点】再提交，不再点牌即走。
      if (minC === 1 && maxC === 1 && !isPindianPick) {
        advance({ type: 'choose', cardIds: [cardId] });
        return;
      }
      toggleSelectedCard(cardId, maxC);
      syncSelectionUi();
      break;
    }
    case 'discard': {
      const maxC = Math.max(1, Number(pend.maxCards) || Number(pend.minCards) || 1);
      toggleSelectedCard(cardId, maxC);
      syncSelectionUi();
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
    state.suppressedHoverCardId = cardId;
    return;
  }
  if (state.selectedCards.length >= maxCount) {
    state.selectedCards.shift();
  }
  state.selectedCards.push(cardId);
  state.suppressedHoverCardId = null;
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
    sel.splice(idx, 1);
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
      showToast(rc.min > 0 ? `请选择 ${need} 张牌` : '当前选择不合法', 'error');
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
      const payload = buildArrangeResponse(pend);
      if (payload) advance(payload);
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

function onRecast() {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  if (pend.kind !== 'play_action') return;
  const recastable = Array.isArray(pend.recastable) ? pend.recastable : [];
  if (state.selectedCards.length !== 1) return;
  const cardId = state.selectedCards[0];
  if (!recastable.includes(cardId)) return;
  advance({ type: 'recast', cardIds: [cardId] });
}

function onEndPlay() {
  const pend = state.pending;
  if (!pend || !isHumanPending()) return;
  if (pend.kind !== 'play_action' || !pend.canEndPlay) return;
  state.selectedCards = [];
  state.selectedTargets = [];
  state.armedSkill = null;
  state.arrangeTop = [];
  state.arrangeBottom = [];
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
  const text = state.bridge.exportReplayText();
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
  const res = state.bridge.beginReplay(raw);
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
  state.arrangeBottom = [];
  state.armedSkill = null;
  state.finishedShown = false;
  clearFlyLayer();
  if ($('eventFeed') && typeof $('eventFeed').clear === 'function') $('eventFeed').clear();
  closeModal('replayModal');
  closeModal('gameOverModal');
  $('replayBar').classList.remove('hidden');
  $('replaySpeedSel').value = String(state.replay.speed);
  state.snapshot = res.snapshot || state.bridge.snapshot();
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
  state.arrangeBottom = [];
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
  const res = state.bridge.stepReplay();
  if (!res || res.ok === false) {
    showToast((res && res.error) || '回放中断', 'error');
    state.replay.paused = true;
    updateReplayControls();
    return;
  }
  state.replay.cursor = Number(res.cursor) || 0;
  state.replay.total = Number(res.total) || 0;
  state.snapshot = res.snapshot || state.bridge.snapshot();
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

// 自动化验收钩子：仅在 URL 带 ?laneDebug=1 时暴露轨道内部接口（正常页面不生效）
if (new URLSearchParams(location.search).has('laneDebug')) {
  window.__sgsLane = { enqueueEntityCard, layoutLane, startLaneFade, spawnTargetLines, drawTargetLine, clearTargetLines, hpStateClass: (hp, maxHp) => SgsTemplates.hpStateClass(hp, maxHp), renderSeats, renderSelfHero, renderStatus, setHudActorText, state, loadScenario: loadScenarioForAutomation };
}
