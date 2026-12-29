#include "sgs/engine.hpp"

#include "sgs/packs/standard_pack.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace sgs {

namespace {

struct SuspendForHost {
    std::coroutine_handle<>* slot;
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> handle) const noexcept { *slot = handle; }
    void await_resume() const noexcept {}
};

template <typename T>
bool containsValue(const std::vector<T>& values, const T& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

int roleCountFor(int playerCount) {
    if (playerCount < 2) return 2;
    if (playerCount > 8) return 8;
    return playerCount;
}

}  // namespace

// ===========================================================================
// Construction / registration / host handshake
// ===========================================================================

Engine::Engine(const GameConfig& config, const IExpansionPack* pack) : config_(config) {
    config_.playerCount = roleCountFor(config_.playerCount);
    config_.humanSeats = config_.humanSeats > 0 ? 1 : 0;
    if (config_.turnTimeMs <= 0) config_.turnTimeMs = 30000;
    if (pack != nullptr) {
        pack->install(*this);
    } else {
        StandardPack standard;
        standard.install(*this);
    }
}

Engine::~Engine() {
    // Dropping the root task destroys every nested coroutine frame through
    // Task's RAII destructor, even if the game was paused waiting for input.
    waiter_ = nullptr;
    waiting_ = false;
    hasPending_ = false;
    gameTask_ = Task<void>{};
}

void Engine::registerSkill(std::unique_ptr<ISkill> skill) {
    if (!skill) return;
    const std::string id = skill->def().id;
    auto it = skillIndex_.find(id);
    if (it != skillIndex_.end()) {
        skills_[static_cast<std::size_t>(it->second)] = std::move(skill);
        return;
    }
    skillIndex_[id] = static_cast<int>(skills_.size());
    skills_.push_back(std::move(skill));
}

void Engine::registerGeneral(GeneralDef def) {
    auto it = generalIndex_.find(def.id);
    if (it != generalIndex_.end()) {
        generals_[static_cast<std::size_t>(it->second)] = std::move(def);
        return;
    }
    generalIndex_[def.id] = static_cast<int>(generals_.size());
    generals_.push_back(std::move(def));
}

bool Engine::start() {
    if (started_) return false;
    started_ = true;
    setupGame();
    gameTask_ = gameLoop();
    gameTask_.resume();
    return true;
}

bool Engine::beginScenario(const ScenarioSetup& setup) {
    if (started_) return false;
    const int n = static_cast<int>(setup.seats.size());
    if (n < 1 || n > 8) return false;
    const std::vector<Card> deckTemplate = buildGameDeck(config_.deckMode);
    const int cardCount = static_cast<int>(deckTemplate.size());

    // ---- validate every reference before touching engine state -----------
    std::vector<bool> used(deckTemplate.size(), false);
    auto takeCard = [&](int id) -> bool {
        if (id < 0 || id >= cardCount || used[static_cast<std::size_t>(id)]) return false;
        used[static_cast<std::size_t>(id)] = true;
        return true;
    };
    std::vector<int> chosenGenerals(static_cast<std::size_t>(n), -1);
    for (int seat = 0; seat < n; ++seat) {
        const ScenarioSeat& s = setup.seats[static_cast<std::size_t>(seat)];
        auto git = generalIndex_.find(s.generalId);
        if (git == generalIndex_.end()) return false;
        chosenGenerals[static_cast<std::size_t>(seat)] = git->second;
        for (int id : s.hand) {
            if (!takeCard(id)) return false;
        }
        for (int id : s.equips) {
            if (!takeCard(id)) return false;
        }
        for (int id : s.judge) {
            if (!takeCard(id)) return false;
        }
    }
    for (int id : setup.deck) {
        if (!takeCard(id)) return false;
    }

    // ---- reset all transient state (mirrors setupGame) -------------------
    config_.playerCount = n;
    rng_.seed(config_.seed);
    cards_ = deckTemplate;
    zones_.assign(cards_.size(), Zone::Removed);
    owners_.assign(cards_.size(), -1);
    delayedAs_.assign(cards_.size(), -1);
    deck_.clear();
    discard_.clear();
    table_.clear();
    revealed_.clear();
    events_.clear();
    log_.clear();
    actionLog_.clear();
    requestCounter_ = 0;
    tick_ = 0;
    winnerSide_ = -1;
    winnerText_.clear();
    finished_ = false;
    waiting_ = false;
    hasPending_ = false;
    gameOverEmitted_ = false;
    extraTurns_.clear();
    extraTurnResume_ = -1;
    deferredCardLoss_.clear();
    flushingDeferred_ = false;
    lastDiscardPhaseCards_.clear();
    players_.clear();
    players_.resize(static_cast<std::size_t>(n));
    skillUses_.assign(static_cast<std::size_t>(n), {});
    shaUsed_.assign(static_cast<std::size_t>(n), 0);
    skipMask_.assign(static_cast<std::size_t>(n), 0);

    for (int seat = 0; seat < n; ++seat) {
        const ScenarioSeat& s = setup.seats[static_cast<std::size_t>(seat)];
        PlayerState& p = players_[static_cast<std::size_t>(seat)];
        p.seat = seat;
        p.general = generals_.at(static_cast<std::size_t>(chosenGenerals[static_cast<std::size_t>(seat)]));
        p.generalId = p.general.id;
        p.role = s.role;
        p.maxHp = p.general.maxHp + ((p.role == Role::Lord && n >= 5) ? 1 : 0);
        p.hp = s.hp < 0 ? p.maxHp : std::min(s.hp, p.maxHp);
        if (p.hp <= 0) p.hp = 1;
        p.alive = true;
        p.chained = false;
        p.chained = s.chained;
        p.luoyi = false;
        p.drunk = false;
        p.turnedOver = s.turnedOver;
        p.fangquanSkipped = false;
        p.shuangxiongColor = -1;
        p.piles.clear();
        p.usedLimited.clear();
        p.activeHuashenGeneral.clear();
        p.activeHuashenSkill.clear();
        p.skills = p.general.skills;
        p.hand.clear();
        p.equips.clear();
        p.judge.clear();
        for (int id : s.hand) attachToZone(id, Zone::Hand, seat);
        for (int id : s.equips) attachToZone(id, Zone::Equip, seat);
        for (int id : s.judge) attachToZone(id, Zone::Judge, seat);
    }
    // setup.deck[0] is drawn first, so it must sit at deck_.back().
    for (auto it = setup.deck.rbegin(); it != setup.deck.rend(); ++it) {
        attachToZone(*it, Zone::Deck, -1);
        deck_.push_back(*it);
    }

    initExpansionState();
    started_ = true;
    currentPlayer_ = (setup.firstSeat >= 0 && setup.firstSeat < n) ? setup.firstSeat : 0;
    turnNumber_ = 0;
    phase_ = Phase::Start;
    emit(makeEvent(RenderEventType::GameStart, -1, "场景开始（" + std::to_string(n) + " 人）"));
    gameTask_ = gameLoop();
    gameTask_.resume();
    return true;
}

bool Engine::submitResponse(const ActionResponse& response) {
    if (finished_ || !waiting_ || !waiter_) {
        lastError_ = "当前没有等待响应的请求";
        return false;
    }
    waiting_ = false;
    delivered_ = response;
    responseReady_ = true;
    actionLog_.push_back(response);
    const std::coroutine_handle<> handle = waiter_;
    waiter_ = nullptr;
    handle.resume();
    return true;
}

bool Engine::submitDefault() {
    const ActionRequest* pending = pendingRequest();
    if (!pending) return false;
    const ActionRequest copy = *pending;
    return submitResponse(makeDefaultResponse(copy));
}

const ActionRequest* Engine::pendingRequest() const {
    if (!waiting_ || !hasPending_) return nullptr;
    return &pending_;
}

ActionResponse Engine::makeDefaultResponse(const ActionRequest& req) const {
    ActionResponse resp;
    resp.requestId = req.requestId;
    switch (req.kind) {
        case RequestKind::PlayAction:
            resp.type = ResponseType::EndPlay;
            break;
        case RequestKind::AskCard:
        case RequestKind::AskWuxie:
        case RequestKind::ResponsePlay:
            resp.type = ResponseType::Pass;
            break;
        case RequestKind::ChooseCards: {
            resp.type = ResponseType::Choose;
            const int n = req.minCards > 0 ? req.minCards : 0;
            for (int i = 0; i < n && i < static_cast<int>(req.cards.size()); ++i) resp.cardIds.push_back(req.cards[static_cast<std::size_t>(i)]);
            break;
        }
        case RequestKind::ChooseTarget: {
            resp.type = ResponseType::Choose;
            const int n = req.minTargets > 0 ? req.minTargets : 0;
            for (int i = 0; i < n && i < static_cast<int>(req.targets.size()); ++i) resp.targetIds.push_back(req.targets[static_cast<std::size_t>(i)]);
            break;
        }
        case RequestKind::ChooseOption:
            resp.type = ResponseType::Choose;
            if (!req.options.empty()) resp.option = 0;
            break;
        case RequestKind::Discard: {
            resp.type = ResponseType::Discard;
            const int n = req.minCards > 0 ? req.minCards : 0;
            const int total = static_cast<int>(req.cards.size());
            for (int i = 0; i < n && i < total; ++i) resp.cardIds.push_back(req.cards[static_cast<std::size_t>(total - 1 - i)]);
            break;
        }
        case RequestKind::ArrangeTop:
            resp.type = ResponseType::Arrange;
            resp.cardIds = req.cards;
            break;
    }
    return resp;
}

ActionResponse Engine::makeDefaultResponse() const {
    const ActionRequest* pending = pendingRequest();
    if (!pending) return ActionResponse{};
    return makeDefaultResponse(*pending);
}

Task<ActionResponse> Engine::request(ActionRequest req) {
    if (!flushingDeferred_ && !deferredCardLoss_.empty()) {
        co_await flushDeferredCardLosses();
        if (finished_) co_return ActionResponse{};
    }
    req.requestId = ++requestCounter_;
    pending_ = std::move(req);
    hasPending_ = true;
    waiting_ = true;
    responseReady_ = false;
    waiter_ = nullptr;
    co_await SuspendForHost{&waiter_};
    hasPending_ = false;
    waiting_ = false;
    responseReady_ = false;
    co_return delivered_;
}

std::vector<RenderEvent> Engine::drainEvents() {
    std::vector<RenderEvent> out;
    out.swap(events_);
    return out;
}

// ===========================================================================
// Setup
// ===========================================================================

void Engine::setupGame() {
    // Setup randomness uses a dedicated generator so that forcing heroes/roles
    // (replay verification) never shifts the gameplay RNG stream: the deck
    // order and every later random decision depend only on the seed.
    std::mt19937 setupRng(config_.seed);
    auto setupRand = [&setupRng](int n) {
        if (n <= 1) return 0;
        return static_cast<int>(setupRng() % static_cast<uint32_t>(n));
    };
    rng_.seed(config_.seed);
    cards_ = buildGameDeck(config_.deckMode);
    const int n = config_.playerCount;
    zones_.assign(cards_.size(), Zone::Removed);
    owners_.assign(cards_.size(), -1);
    delayedAs_.assign(cards_.size(), -1);

    deck_.clear();
    discard_.clear();
    table_.clear();
    revealed_.clear();
    events_.clear();
    log_.clear();
    actionLog_.clear();
    requestCounter_ = 0;
    tick_ = 0;
    winnerSide_ = -1;
    winnerText_.clear();
    finished_ = false;
    waiting_ = false;
    hasPending_ = false;
    gameOverEmitted_ = false;
    extraTurns_.clear();
    extraTurnResume_ = -1;
    deferredCardLoss_.clear();
    flushingDeferred_ = false;
    lastDiscardPhaseCards_.clear();

    for (const Card& c : cards_) deck_.push_back(c.id);
    // Deterministic Fisher-Yates using mt19937 raw values.
    for (int i = static_cast<int>(deck_.size()) - 1; i > 0; --i) {
        const int j = setupRand(i + 1);
        std::swap(deck_[static_cast<std::size_t>(i)], deck_[static_cast<std::size_t>(j)]);
    }

    // ---- roles -----------------------------------------------------------
    std::vector<Role> roles(static_cast<std::size_t>(n), Role::Rebel);
    bool useForcedRoles = static_cast<int>(config_.forcedRoles.size()) == n;
    if (useForcedRoles) {
        for (int i = 0; i < n; ++i) roles[static_cast<std::size_t>(i)] = config_.forcedRoles[static_cast<std::size_t>(i)];
    }
    if (!useForcedRoles) {
        roles[0] = Role::Lord;
        std::vector<Role> rest;
        int loyalists = 1;
        int rebels = 2;
        int renegades = 1;
        switch (n) {
            case 2: loyalists = 0; rebels = 1; renegades = 0; break;
            case 3: loyalists = 0; rebels = 1; renegades = 1; break;
            case 4: loyalists = 1; rebels = 1; renegades = 1; break;
            case 5: loyalists = 1; rebels = 2; renegades = 1; break;
            case 6: loyalists = 1; rebels = 3; renegades = 1; break;
            case 7: loyalists = 2; rebels = 3; renegades = 1; break;
            case 8: loyalists = 2; rebels = 4; renegades = 1; break;
            default: break;
        }
        for (int i = 0; i < loyalists; ++i) rest.push_back(Role::Loyalist);
        for (int i = 0; i < rebels; ++i) rest.push_back(Role::Rebel);
        for (int i = 0; i < renegades; ++i) rest.push_back(Role::Renegade);
        for (int i = static_cast<int>(rest.size()) - 1; i > 0; --i) {
            const int j = setupRand(i + 1);
            std::swap(rest[static_cast<std::size_t>(i)], rest[static_cast<std::size_t>(j)]);
        }
        for (int i = 1; i < n; ++i) roles[static_cast<std::size_t>(i)] = rest[static_cast<std::size_t>(i - 1)];
    }

    // ---- generals --------------------------------------------------------
    std::vector<int> heroPool;
    heroPool.reserve(generals_.size());
    for (int i = 0; i < static_cast<int>(generals_.size()); ++i) heroPool.push_back(i);
    for (int i = static_cast<int>(heroPool.size()) - 1; i > 0; --i) {
        const int j = setupRand(i + 1);
        std::swap(heroPool[static_cast<std::size_t>(i)], heroPool[static_cast<std::size_t>(j)]);
    }

    std::vector<int> chosen(static_cast<std::size_t>(n), -1);
    bool useForcedHeroes = false;
    if (static_cast<int>(config_.forcedHeroes.size()) == n) {
        useForcedHeroes = true;
        for (int i = 0; i < n; ++i) {
            auto it = generalIndex_.find(config_.forcedHeroes[static_cast<std::size_t>(i)]);
            if (it == generalIndex_.end()) {
                useForcedHeroes = false;
                break;
            }
            chosen[static_cast<std::size_t>(i)] = it->second;
        }
        if (useForcedHeroes) {
            for (int i = 0; i < n && useForcedHeroes; ++i) {
                for (int j = i + 1; j < n; ++j) {
                    if (chosen[static_cast<std::size_t>(i)] == chosen[static_cast<std::size_t>(j)]) useForcedHeroes = false;
                }
            }
        }
    }
    if (!useForcedHeroes) {
        int seatZeroHero = -1;
        if (config_.humanSeats > 0 && !config_.humanHero.empty()) {
            auto it = generalIndex_.find(config_.humanHero);
            if (it != generalIndex_.end()) seatZeroHero = it->second;
        }
        for (int idx : heroPool) {
            if (seatZeroHero >= 0) break;
            if (!generals_.empty()) {
                seatZeroHero = idx;
                break;
            }
        }
        if (seatZeroHero < 0 && !heroPool.empty()) seatZeroHero = heroPool.front();
        chosen[0] = seatZeroHero;
        int cursor = 0;
        for (int seat = 1; seat < n; ++seat) {
            while (cursor < static_cast<int>(heroPool.size()) && heroPool[static_cast<std::size_t>(cursor)] == seatZeroHero) ++cursor;
            if (cursor < static_cast<int>(heroPool.size())) {
                chosen[static_cast<std::size_t>(seat)] = heroPool[static_cast<std::size_t>(cursor++)];
            } else {
                chosen[static_cast<std::size_t>(seat)] = heroPool[static_cast<std::size_t>((seat) % std::max<int>(1, static_cast<int>(heroPool.size())))];
            }
        }
    }

    // ---- seats -----------------------------------------------------------
    players_.clear();
    players_.resize(static_cast<std::size_t>(n));
    skillUses_.assign(static_cast<std::size_t>(n), {});
    shaUsed_.assign(static_cast<std::size_t>(n), 0);
    skipMask_.assign(static_cast<std::size_t>(n), 0);
    for (int seat = 0; seat < n; ++seat) {
        PlayerState& p = players_[static_cast<std::size_t>(seat)];
        p.seat = seat;
        const int heroIndex = chosen[static_cast<std::size_t>(seat)];
        p.general = generals_.at(static_cast<std::size_t>(heroIndex < 0 ? 0 : heroIndex));
        p.generalId = p.general.id;
        p.role = roles[static_cast<std::size_t>(seat)];
        p.maxHp = p.general.maxHp + ((p.role == Role::Lord && n >= 5) ? 1 : 0);
        p.hp = p.maxHp;
        p.alive = true;
        p.chained = false;
        p.luoyi = false;
        p.drunk = false;
        p.turnedOver = false;
        p.fangquanSkipped = false;
        p.shuangxiongColor = -1;
        p.piles.clear();
        p.usedLimited.clear();
        p.activeHuashenGeneral.clear();
        p.activeHuashenSkill.clear();
        p.skills = p.general.skills;
        p.hand.clear();
        p.equips.clear();
        p.judge.clear();
    }

    // Initial hands: four cards each.
    for (int round = 0; round < 4; ++round) {
        for (int seat = 0; seat < n; ++seat) {
            if (!ensureDeck()) break;
            const int id = popDeckTop();
            if (id >= 0) attachToZone(id, Zone::Hand, seat);
        }
    }

    initExpansionState();
    currentPlayer_ = 0;
    turnNumber_ = 0;
    phase_ = Phase::Start;

    RenderEvent startEvent = makeEvent(RenderEventType::GameStart, -1,
                                        "游戏开始！" + std::string(config_.deckMode == DeckMode::Standard ? "标准版 108 牌" : "军争 160 牌") + " · " +
                                            std::to_string(generals_.size()) + " 武将");
    emit(startEvent);
}

// ===========================================================================
// Snapshot / events / lookup helpers
// ===========================================================================

RenderEvent Engine::makeEvent(RenderEventType type, int playerSeat, const std::string& text) const {
    RenderEvent ev;
    ev.type = type;
    ev.player = playerSeat;
    ev.text = text;
    return ev;
}

void Engine::addLog(const std::string& text) {
    if (text.empty()) return;
    log_.push_back(text);
    if (log_.size() > 120) log_.erase(log_.begin(), log_.begin() + 40);
}

void Engine::emit(RenderEvent event) {
    ++tick_;
    if (!event.text.empty()) addLog(event.text);
    events_.push_back(event);
    if (renderer_ != nullptr) renderer_->onEvent(event);
}

void Engine::emitInfo(const std::string& textOrEmpty, RenderEventType type) {
    if (textOrEmpty.empty()) return;
    emit(makeEvent(type, -1, textOrEmpty));
}

void Engine::emitSkill(int seat, const std::string& name, const std::string& text) {
    RenderEvent ev = makeEvent(RenderEventType::Skill, seat, text);
    if (text.empty()) {
        ev.text = player(seat).general.name + " 发动了【" + name + "】";
    }
    ev.value = static_cast<int>(name.size());
    emit(ev);
}

GameSnapshot Engine::snapshot() const {
    GameSnapshot s;
    s.tick = tick_;
    s.seed = config_.seed;
    s.playerCount = playerCount();
    s.humanSeat = humanSeat();
    s.currentPlayer = currentPlayer_;
    s.phase = phase_;
    s.phaseName = phaseName(phase_);
    s.turnNumber = turnNumber_;
    s.finished = finished_;
    s.waiting = waiting_;
    s.winnerSide = winnerSide_;
    s.winnerText = winnerText_;
    s.deckCount = static_cast<int>(deck_.size());
    s.discardCount = static_cast<int>(discard_.size());
    s.pendingRequestId = (waiting_ && hasPending_) ? pending_.requestId : 0;
    if (waiting_ && hasPending_) s.activeShowcase = pending_.showcaseCards;
    s.playerCountAlive = aliveCount();

    for (int seat = 0; seat < playerCount(); ++seat) {
        const PlayerState& p = players_[static_cast<std::size_t>(seat)];
        PlayerView v;
        v.seat = seat;
        v.generalId = p.generalId;
        v.generalName = p.general.name;
        v.title = p.general.title;
        v.kingdom = p.general.kingdom;
        v.kingdomName = kingdomName(p.general.kingdom);
        v.gender = p.general.gender;
        v.role = p.role;
        v.roleRevealed = (p.role == Role::Lord) || !p.alive || finished_;
        v.hp = p.hp;
        v.maxHp = p.maxHp;
        v.handCount = static_cast<int>(p.hand.size());
        v.alive = p.alive;
        v.chained = p.chained;
        v.drunk = p.drunk;
        v.turnedOver = p.turnedOver;
        v.piles = p.piles;
        v.activeHuashenGeneral = p.activeHuashenGeneral;
        v.activeHuashenSkill = p.activeHuashenSkill;
        if (!p.activeHuashenGeneral.empty()) {
            const int hgi = findGeneral(p.activeHuashenGeneral);
            if (hgi >= 0) v.activeHuashenGeneralName = generals_[static_cast<std::size_t>(hgi)].name;
        }
        if (!p.activeHuashenSkill.empty()) v.activeHuashenSkillName = skillName(p.activeHuashenSkill);
        for (const std::string& used : p.usedLimited) v.usedLimitedSkills.push_back(used);
        v.isCurrent = (seat == currentPlayer_) && p.alive;
        v.isLord = p.role == Role::Lord;
        v.attackRange = attackRangeOf(seat);
        for (const std::string& sid : p.skills) {
            v.skillIds.push_back(sid);
            v.skillNames.push_back(skillName(sid));
        }
        for (int id : p.hand) v.hand.push_back(card(id));
        for (int id : p.equips) v.equips.push_back(card(id));
        for (int id : p.judge) v.judgeZone.push_back(card(id));
        s.players.push_back(std::move(v));
    }
    const std::size_t discardStart = discard_.size() > 6 ? discard_.size() - 6 : 0;
    for (std::size_t i = discardStart; i < discard_.size(); ++i) s.discardTop.push_back(card(discard_[i]));
    for (int id : table_) s.tableCards.push_back(card(id));
    for (int id : revealed_) s.revealedCards.push_back(card(id));
    const std::size_t logStart = log_.size() > 40 ? log_.size() - 40 : 0;
    for (std::size_t i = logStart; i < log_.size(); ++i) s.log.push_back(log_[i]);
    return s;
}

bool Engine::alive(int seat) const {
    return seat >= 0 && seat < playerCount() && players_[static_cast<std::size_t>(seat)].alive;
}

bool Engine::isLord(int seat) const {
    return seat >= 0 && seat < playerCount() && players_[static_cast<std::size_t>(seat)].role == Role::Lord;
}

bool Engine::hasSkill(int seat, std::string_view skillId) const {
    if (seat < 0 || seat >= playerCount()) return false;
    for (const std::string& id : players_[static_cast<std::size_t>(seat)].skills) {
        if (id == skillId) return true;
    }
    return false;
}

int Engine::aliveCount() const {
    int count = 0;
    for (const PlayerState& p : players_) {
        if (p.alive) ++count;
    }
    return count;
}

int Engine::equipOfCategory(int seat, CardCategory category) const {
    if (seat < 0 || seat >= playerCount()) return -1;
    for (int id : players_[static_cast<std::size_t>(seat)].equips) {
        if (cardCategory(card(id).type) == category) return id;
    }
    return -1;
}

int Engine::weaponCardId(int seat) const {
    return equipOfCategory(seat, CardCategory::Weapon);
}

int Engine::attackRangeOf(int seat, int ignoredEquip) const {
    const int wid = weaponCardId(seat);
    if (wid < 0 || wid == ignoredEquip) return 1;
    return weaponRange(card(wid).type);
}

int Engine::cardCountInZones(int seat) const {
    if (seat < 0 || seat >= playerCount()) return 0;
    const PlayerState& p = players_[static_cast<std::size_t>(seat)];
    return static_cast<int>(p.hand.size() + p.equips.size() + p.judge.size());
}

bool Engine::isInHand(int seat, int cardId) const {
    return seat >= 0 && seat < playerCount() && containsValue(players_[static_cast<std::size_t>(seat)].hand, cardId);
}

bool Engine::isInEquip(int seat, int cardId) const {
    return seat >= 0 && seat < playerCount() && containsValue(players_[static_cast<std::size_t>(seat)].equips, cardId);
}

int Engine::distance(int from, int to, int ignoredFromEquip) const {
    const int n = playerCount();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to || !alive(from) || !alive(to)) return 0;
    const int total = aliveCount();
    if (total <= 1) return 0;
    int cw = 0;
    int cur = from;
    for (int step = 0; step < n; ++step) {
        cur = (cur + 1) % n;
        if (alive(cur)) {
            ++cw;
            if (cur == to) break;
        }
    }
    int ccw = total - cw;
    int d = std::min(cw, ccw);
    if (hasSkill(from, "mashu")) d -= 1;
    if (hasSkill(from, "tuntian")) d -= pileCount(from, "田");
    const int offensiveHorse = equipOfCategory(from, CardCategory::OffensiveHorse);
    if (offensiveHorse >= 0 && offensiveHorse != ignoredFromEquip) d -= 1;
    if (equipOfCategory(to, CardCategory::DefensiveHorse) >= 0) d += 1;
    return std::max(1, d);
}

bool Engine::inAttackRange(int from, int to, int ignoredFromEquip) const {
    return distance(from, to, ignoredFromEquip) <= attackRangeOf(from, ignoredFromEquip);
}

bool Engine::viewAsAllowsEquipZone(const std::string& skillId) {
    return skillId == "wusheng" || skillId == "jijiu" || skillId == "duanliang";
}

int Engine::nextAlive(int from) const {
    const int n = playerCount();
    if (n <= 0) return -1;
    int cur = from;
    for (int step = 0; step < n; ++step) {
        cur = (cur + 1) % n;
        if (alive(cur)) return cur;
    }
    return -1;
}

int Engine::advanceSeat(int from, int steps) const {
    const int n = playerCount();
    if (n <= 0) return -1;
    int cur = from;
    int moved = 0;
    int guard = 0;
    while (moved < steps && guard < n * 4) {
        cur = (cur + 1) % n;
        ++guard;
        if (alive(cur)) ++moved;
    }
    return cur;
}

int Engine::randInt(int n) {
    if (n <= 1) return 0;
    return static_cast<int>(rng_() % static_cast<uint32_t>(n));
}

std::string Engine::skillName(std::string_view skillId) const {
    auto it = skillIndex_.find(std::string(skillId));
    if (it == skillIndex_.end()) return std::string(skillId);
    return skills_[static_cast<std::size_t>(it->second)]->def().name;
}

std::string Engine::skillDescription(std::string_view skillId) const {
    auto it = skillIndex_.find(std::string(skillId));
    if (it == skillIndex_.end()) return {};
    return skills_[static_cast<std::size_t>(it->second)]->def().description;
}

std::vector<std::string> Engine::generalNames() const {
    std::vector<std::string> out;
    for (const GeneralDef& g : generals_) out.push_back(g.name);
    return out;
}

std::vector<std::string> Engine::generalIds() const {
    std::vector<std::string> out;
    for (const GeneralDef& g : generals_) out.push_back(g.id);
    return out;
}

int Engine::findGeneral(std::string_view id) const {
    auto it = generalIndex_.find(std::string(id));
    return it == generalIndex_.end() ? -1 : it->second;
}

int Engine::findSeatByGeneral(std::string_view id) const {
    for (int seat = 0; seat < playerCount(); ++seat) {
        if (players_[static_cast<std::size_t>(seat)].generalId == id && players_[static_cast<std::size_t>(seat)].alive) return seat;
    }
    return -1;
}

int Engine::skillUseCount(int seat, std::string_view key) const {
    if (seat < 0 || seat >= playerCount()) return 0;
    const auto& map = skillUses_[static_cast<std::size_t>(seat)];
    auto it = map.find(std::string(key));
    return it == map.end() ? 0 : it->second;
}

void Engine::markSkillUse(int seat, std::string_view key, int delta) {
    if (seat < 0 || seat >= playerCount()) return;
    skillUses_[static_cast<std::size_t>(seat)][std::string(key)] += delta;
}

void Engine::setLuoyi(int seat, bool value) {
    if (seat >= 0 && seat < playerCount()) players_[static_cast<std::size_t>(seat)].luoyi = value;
}

bool Engine::shaUnlimited(int seat) const {
    if (hasSkill(seat, "paoxiao")) return true;
    const int wid = weaponCardId(seat);
    return wid >= 0 && card(wid).type == CardType::ZhugeLianNu;
}

std::string Engine::cardLabel(const Card& c) const {
    if (c.suit == Suit::None) return std::string("【") + cardTypeName(c.type) + "】";
    return std::string(suitSymbol(c.suit)) + rankName(c.rank) + "【" + cardTypeName(c.type) + "】";
}

std::string Engine::cardLabel(int cardId) const {
    if (cardId < 0 || cardId >= static_cast<int>(cards_.size())) return "【?】";
    return cardLabel(card(cardId));
}

// ===========================================================================
// Deck and zone management
// ===========================================================================

bool Engine::ensureDeck() {
    if (!deck_.empty()) return true;
    if (discard_.empty()) return false;
    deck_.swap(discard_);
    for (int id : deck_) {
        zones_[static_cast<std::size_t>(id)] = Zone::Deck;
        owners_[static_cast<std::size_t>(id)] = -1;
    }
    for (int i = static_cast<int>(deck_.size()) - 1; i > 0; --i) {
        const int j = randInt(i + 1);
        std::swap(deck_[static_cast<std::size_t>(i)], deck_[static_cast<std::size_t>(j)]);
    }
    emit(makeEvent(RenderEventType::Shuffle, -1, "牌堆已空，弃牌堆洗混后成为新的牌堆"));
    return !deck_.empty();
}

int Engine::popDeckTop() {
    if (deck_.empty()) return -1;
    const int id = deck_.back();
    deck_.pop_back();
    zones_[static_cast<std::size_t>(id)] = Zone::Removed;
    owners_[static_cast<std::size_t>(id)] = -1;
    return id;
}

void Engine::attachToZone(int cardId, Zone zone, int owner) {
    detachCard(cardId);
    zones_[static_cast<std::size_t>(cardId)] = zone;
    owners_[static_cast<std::size_t>(cardId)] = owner;
    switch (zone) {
        case Zone::Hand:
            if (owner >= 0) players_[static_cast<std::size_t>(owner)].hand.push_back(cardId);
            break;
        case Zone::Equip:
            if (owner >= 0) players_[static_cast<std::size_t>(owner)].equips.push_back(cardId);
            break;
        case Zone::Judge:
            if (owner >= 0) players_[static_cast<std::size_t>(owner)].judge.push_back(cardId);
            break;
        case Zone::Discard: discard_.push_back(cardId); break;
        case Zone::Table: table_.push_back(cardId); break;
        case Zone::Revealed: revealed_.push_back(cardId); break;
        case Zone::Pile:
        case Zone::Deck:
        case Zone::Removed:
            break;
    }
}

void Engine::detachCard(int cardId) {
    if (cardId < 0 || cardId >= static_cast<int>(cards_.size())) return;
    const Zone z = zones_[static_cast<std::size_t>(cardId)];
    const int owner = owners_[static_cast<std::size_t>(cardId)];
    if ((z == Zone::Hand || z == Zone::Equip || z == Zone::Judge) && owner >= 0) {
        queueCardLossForTuntian(owner, cardId);
    }
    auto eraseFrom = [cardId](std::vector<int>& vec) {
        auto it = std::find(vec.begin(), vec.end(), cardId);
        if (it != vec.end()) vec.erase(it);
    };
    switch (z) {
        case Zone::Hand:
            if (owner >= 0) eraseFrom(players_[static_cast<std::size_t>(owner)].hand);
            break;
        case Zone::Equip:
            if (owner >= 0) eraseFrom(players_[static_cast<std::size_t>(owner)].equips);
            break;
        case Zone::Judge:
            if (owner >= 0) eraseFrom(players_[static_cast<std::size_t>(owner)].judge);
            break;
        case Zone::Discard: eraseFrom(discard_); break;
        case Zone::Table: eraseFrom(table_); break;
        case Zone::Revealed: eraseFrom(revealed_); break;
        case Zone::Pile:
            if (owner >= 0) {
                for (CardPile& pile : players_[static_cast<std::size_t>(owner)].piles) eraseFrom(pile.cardIds);
            }
            break;
        case Zone::Deck:
        case Zone::Removed:
            break;
    }
    zones_[static_cast<std::size_t>(cardId)] = Zone::Removed;
    owners_[static_cast<std::size_t>(cardId)] = -1;
    if (static_cast<std::size_t>(cardId) < delayedAs_.size()) {
        delayedAs_[static_cast<std::size_t>(cardId)] = -1;
    }
}

void Engine::finishTableCard(int cardId) {
    if (cardId < 0 || cardId >= static_cast<int>(cards_.size())) return;
    if (zones_[static_cast<std::size_t>(cardId)] == Zone::Table) {
        attachToZone(cardId, Zone::Discard, -1);
    }
}

void Engine::addToHandFromZone(int seat, int cardId) {
    attachToZone(cardId, Zone::Hand, seat);
}

void Engine::addToTableFromZone(int cardId) {
    attachToZone(cardId, Zone::Table, -1);
}

void Engine::addToDiscardFromZone(int cardId) {
    attachToZone(cardId, Zone::Discard, -1);
}

void Engine::placeInDiscard(int cardId) {
    attachToZone(cardId, Zone::Discard, -1);
}

void Engine::afterHandLoss(int seat) {
    if (!alive(seat) || !hasSkill(seat, "lianying")) return;
    if (!players_[static_cast<std::size_t>(seat)].hand.empty()) return;
    emitSkill(seat, "连营");
    drawCards(seat, 1);
}

void Engine::afterEquipLoss(int seat, int lostCardId) {
    if (!alive(seat)) return;
    // 【白银狮子②】失去装备区里的白银狮子后回复1点体力（被拆/顺/替换/弃置/转化使用均走这里）。
    if (lostCardId >= 0 && lostCardId < static_cast<int>(cards_.size()) && cards_[static_cast<std::size_t>(lostCardId)].type == CardType::BaiYinShiZi) {
        emitInfo(player(seat).general.name + " 失去【白银狮子】，回复1点体力");
        recover(seat, 1, seat);
    }
    if (!alive(seat) || !hasSkill(seat, "xiaoji")) return;
    emitSkill(seat, "枭姬");
    drawCards(seat, 2);
}

void Engine::loseEquip(int seat, int cardId) {
    if (!isInEquip(seat, cardId)) return;
    attachToZone(cardId, Zone::Discard, -1);
    afterEquipLoss(seat, cardId);
}

void Engine::moveHandCardsOut(int seat, const std::vector<int>& cardIds, Zone destZone, int destOwner) {
    const bool hadCards = !players_[static_cast<std::size_t>(seat)].hand.empty();
    for (int id : cardIds) {
        if (!isInHand(seat, id)) continue;
        if (destZone == Zone::Hand) {
            attachToZone(id, Zone::Hand, destOwner);
        } else if (destZone == Zone::Discard) {
            attachToZone(id, Zone::Discard, -1);
        } else if (destZone == Zone::Table) {
            attachToZone(id, Zone::Table, -1);
        } else if (destZone == Zone::Removed) {
            detachCard(id);
        }
    }
    if (hadCards && players_[static_cast<std::size_t>(seat)].hand.empty()) afterHandLoss(seat);
}

void Engine::moveOwnCardsOut(int seat, const std::vector<int>& cardIds, Zone destZone) {
    if (seat < 0 || seat >= playerCount()) return;
    if (destZone != Zone::Table && destZone != Zone::Discard) return;
    std::vector<int> handCards;
    std::vector<int> equipCards;
    for (int id : cardIds) {
        if (isInHand(seat, id)) handCards.push_back(id);
        else if (isInEquip(seat, id)) equipCards.push_back(id);
    }
    if (!handCards.empty()) moveHandCardsOut(seat, handCards, destZone, -1);
    for (int id : equipCards) {
        if (!isInEquip(seat, id)) continue;
        attachToZone(id, destZone, -1);
        afterEquipLoss(seat, id);
    }
}

int Engine::randomHandCard(int seat) {
    if (seat < 0 || seat >= playerCount()) return -1;
    auto& hand = players_[static_cast<std::size_t>(seat)].hand;
    if (hand.empty()) return -1;
    return hand[static_cast<std::size_t>(randInt(static_cast<int>(hand.size())))];
}

void Engine::drawCards(int seat, int count) {
    if (seat < 0 || seat >= playerCount() || count <= 0) return;
    if (!alive(seat)) return;
    std::vector<int> drawn;
    for (int i = 0; i < count; ++i) {
        if (!ensureDeck()) break;
        const int id = popDeckTop();
        if (id < 0) break;
        attachToZone(id, Zone::Hand, seat);
        drawn.push_back(id);
    }
    if (drawn.empty()) return;
    RenderEvent ev = makeEvent(RenderEventType::Draw, seat,
                               player(seat).general.name + " 摸了 " + std::to_string(drawn.size()) + " 张牌");
    ev.value = static_cast<int>(drawn.size());
    ev.cardIds = drawn;
    emit(ev);
}

int Engine::recover(int seat, int amount, int source) {
    if (seat < 0 || seat >= playerCount() || amount <= 0 || !alive(seat)) return 0;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    const int before = p.hp;
    p.hp = std::min(p.maxHp, p.hp + amount);
    const int healed = p.hp - before;
    if (hasSkill(seat, "buqu")) {
        for (CardPile& pile : p.piles) {
            if (pile.name != "不屈") continue;
            const int allowed = std::max(0, 1 - p.hp);
            while (static_cast<int>(pile.cardIds.size()) > allowed) {
                const int extra = pile.cardIds.back();
                pile.cardIds.pop_back();
                attachToZone(extra, Zone::Discard, -1);
                emitInfo(p.general.name + " 回复体力，弃置多余的“不屈”牌 " + cardLabel(extra));
            }
        }
        p.piles.erase(std::remove_if(p.piles.begin(), p.piles.end(), [](const CardPile& pile) {
                          return pile.cardIds.empty() && pile.labels.empty();
                      }),
                      p.piles.end());
    }
    if (healed > 0) {
        RenderEvent ev = makeEvent(RenderEventType::Heal, seat,
                                   p.general.name + " 回复了 " + std::to_string(healed) + " 点体力");
        ev.value = healed;
        ev.target = source;
        ev.targetHp = p.hp;
        ev.targetMaxHp = p.maxHp;
        emit(ev);
    }
    return healed;
}

bool Engine::discardHandCards(int seat, const std::vector<int>& cardIds, const std::string& reason) {
    if (seat < 0 || seat >= playerCount()) return false;
    std::vector<int> valid;
    for (int id : cardIds) {
        if (isInHand(seat, id) && !containsValue(valid, id)) valid.push_back(id);
    }
    if (valid.empty()) return false;
    RenderEvent ev = makeEvent(RenderEventType::Discard, seat,
                               player(seat).general.name + " 弃置了 " + std::to_string(valid.size()) + " 张手牌" +
                                   (reason.empty() ? "" : "（" + reason + "）"));
    ev.cardIds = valid;
    ev.value = static_cast<int>(valid.size());
    emit(ev);
    moveHandCardsOut(seat, valid, Zone::Discard, -1);
    return true;
}

bool Engine::discardEquipCard(int seat, int cardId, const std::string& reason) {
    if (!isInEquip(seat, cardId)) return false;
    RenderEvent ev = makeEvent(RenderEventType::Discard, seat,
                               player(seat).general.name + " 弃置了装备 " + cardLabel(cardId) +
                                   (reason.empty() ? "" : "（" + reason + "）"));
    ev.cardId = cardId;
    ev.cardType = static_cast<int>(card(cardId).type);
    ev.value = 1;
    emit(ev);
    loseEquip(seat, cardId);
    return true;
}

bool Engine::discardOwnCard(int seat, int cardId, const std::string& reason) {
    if (isInHand(seat, cardId)) return discardHandCards(seat, {cardId}, reason);
    if (isInEquip(seat, cardId)) return discardEquipCard(seat, cardId, reason);
    return false;
}

bool Engine::transferHandCards(int from, int to, const std::vector<int>& cardIds) {
    if (from < 0 || to < 0 || from >= playerCount() || to >= playerCount() || from == to) return false;
    std::vector<int> valid;
    for (int id : cardIds) {
        if (isInHand(from, id) && !containsValue(valid, id)) valid.push_back(id);
    }
    if (valid.empty()) return false;
    RenderEvent ev = makeEvent(RenderEventType::Gain, to,
                               player(to).general.name + " 获得了 " + std::to_string(valid.size()) + " 张牌");
    ev.value = static_cast<int>(valid.size());
    ev.cardIds = valid;
    emit(ev);
    moveHandCardsOut(from, valid, Zone::Hand, to);
    return true;
}

bool Engine::gainCard(int taker, int fromSeat, int cardId) {
    if (taker < 0 || taker >= playerCount() || !alive(taker)) return false;
    if (isInHand(fromSeat, cardId)) {
        RenderEvent ev = makeEvent(RenderEventType::Gain, taker,
                                   player(taker).general.name + " 获得了 " + player(fromSeat).general.name + " 的一张手牌");
        ev.cardId = cardId;
        ev.value = 1;
        emit(ev);
        moveHandCardsOut(fromSeat, {cardId}, Zone::Hand, taker);
        return true;
    }
    if (isInEquip(fromSeat, cardId)) {
        RenderEvent ev = makeEvent(RenderEventType::Gain, taker,
                                   player(taker).general.name + " 获得了 " + player(fromSeat).general.name + " 的 " +
                                       cardLabel(cardId));
        ev.cardId = cardId;
        ev.value = 1;
        emit(ev);
        detachCard(cardId);
        attachToZone(cardId, Zone::Hand, taker);
        afterEquipLoss(fromSeat, cardId);
        return true;
    }
    if (fromSeat >= 0 && fromSeat < playerCount() && containsValue(players_[static_cast<std::size_t>(fromSeat)].judge, cardId)) {
        RenderEvent ev = makeEvent(RenderEventType::Gain, taker,
                                   player(taker).general.name + " 获得了 " + player(fromSeat).general.name + " 判定区的 " +
                                       cardLabel(cardId));
        ev.cardId = cardId;
        ev.value = 1;
        emit(ev);
        attachToZone(cardId, Zone::Hand, taker);
        return true;
    }
    return false;
}

bool Engine::gainTableCard(int taker, int cardId) {
    if (taker < 0 || taker >= playerCount() || cardId < 0 || cardId >= static_cast<int>(cards_.size())) return false;
    if (zones_[static_cast<std::size_t>(cardId)] != Zone::Table) return false;
    RenderEvent ev = makeEvent(RenderEventType::Gain, taker, player(taker).general.name + " 获得了 " + cardLabel(cardId));
    ev.cardId = cardId;
    ev.value = 1;
    emit(ev);
    attachToZone(cardId, Zone::Hand, taker);
    return true;
}

void Engine::revealCard(int seat, int cardId, const std::string& text) {
    RenderEvent ev = makeEvent(RenderEventType::Info, seat,
                               text.empty() ? (player(seat).general.name + " 展示了 " + cardLabel(cardId)) : text);
    ev.cardId = cardId;
    ev.cardType = static_cast<int>(card(cardId).type);
    emit(ev);
}

// ===========================================================================
// Turn / phase flow
// ===========================================================================

Task<void> Engine::gameLoop() {
    if (finished_) co_return;
    if (currentPlayer_ < 0) currentPlayer_ = 0;
    while (!finished_) {
        if (!alive(currentPlayer_)) {
            currentPlayer_ = nextAlive(currentPlayer_);
            if (currentPlayer_ < 0) break;
        }
        co_await runTurn(currentPlayer_);
        if (finished_) break;
        const int normalNext = nextAlive(currentPlayer_);
        int next = -1;
        if (!extraTurns_.empty()) {
            next = extraTurns_.back();
            extraTurns_.pop_back();
            if (next < 0 || next >= playerCount() || !alive(next)) {
                next = normalNext;
            } else if (extraTurnResume_ < 0) {
                extraTurnResume_ = normalNext;
            }
        } else if (extraTurnResume_ >= 0) {
            next = extraTurnResume_;
            extraTurnResume_ = -1;
            if (next < 0 || next >= playerCount() || !alive(next)) next = normalNext;
        } else {
            next = normalNext;
        }
        if (next < 0) break;
        currentPlayer_ = next;
    }
    phase_ = Phase::Finish;
    if (!finished_) {
        // Defensive fallback; normally checkVictory() always finishes a game.
        finishGame(0, "游戏结束");
    }
}

Task<void> Engine::runTurn(int seat) {
    currentPlayer_ = seat;
    ++turnNumber_;
    phase_ = Phase::Start;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    p.luoyi = false;  // Luoyi lasts until the owner's next turn starts.
    p.drunk = false;  // 酒状态仅持续到本回合结束
    p.fangquanSkipped = false;
    p.shuangxiongColor = -1;
    skillUses_[static_cast<std::size_t>(seat)].clear();
    shaUsed_[static_cast<std::size_t>(seat)] = 0;
    skipMask_[static_cast<std::size_t>(seat)] = 0;
    lastDiscardPhaseCards_.clear();

    RenderEvent start = makeEvent(RenderEventType::TurnStart, seat,
                                  "第 " + std::to_string(turnNumber_) + " 回合 · " + p.general.name + " 的回合");
    start.value = turnNumber_;
    emit(start);

    // 翻面：回合开始前将背面朝上的武将牌翻回正面，并跳过整个回合。
    if (p.turnedOver) {
        p.turnedOver = false;
        emit(makeEvent(RenderEventType::Info, seat, p.general.name + " 的武将牌由背面翻回正面，跳过整个回合"));
        emit(makeEvent(RenderEventType::TurnEnd, seat, p.general.name + " 的回合结束（翻面跳过）"));
        co_return;
    }

    auto skipped = [&](Phase ph) {
        return (skipMask_[static_cast<std::size_t>(seat)] & (1u << static_cast<unsigned>(ph))) != 0;
    };
    co_await runStartPhase(seat);
    if (finished_ || !alive(seat)) co_return;
    {
        TriggerContext ctx;
        ctx.target = seat;
        co_await triggerEvent(TriggerEvent::BeforeJudgePhase, ctx, seat);
    }
    if (!finished_ && alive(seat) && !skipped(Phase::Judge)) co_await runJudgePhase(seat);
    if (!finished_ && alive(seat)) {
        TriggerContext ctx;
        ctx.target = seat;
        co_await triggerEvent(TriggerEvent::BeforeDrawPhase, ctx, seat);
    }
    if (!finished_ && alive(seat) && !skipped(Phase::Draw)) co_await runDrawPhase(seat);
    if (!finished_ && alive(seat)) {
        TriggerContext ctx;
        ctx.target = seat;
        co_await triggerEvent(TriggerEvent::BeforePlayPhase, ctx, seat);
    }
    if (!finished_ && alive(seat) && !skipped(Phase::Play)) co_await runPlayPhase(seat);
    if (!finished_ && alive(seat) && !skipped(Phase::Discard)) {
        TriggerContext ctx;
        ctx.target = seat;
        co_await triggerEvent(TriggerEvent::BeforeDiscardPhase, ctx, seat);
    }
    if (!finished_ && alive(seat) && !skipped(Phase::Discard)) co_await runDiscardPhase(seat);
    if (!finished_ && alive(seat)) co_await runEndPhase(seat);

    // 刘禅【放权】：本回合跳过出牌阶段后，回合结束时可以弃一张手牌令一名其他角色获得额外回合。
    if (!finished_ && alive(seat) && hasSkill(seat, "fangquan") && players_[static_cast<std::size_t>(seat)].fangquanSkipped &&
        !player(seat).hand.empty()) {
        const bool yes = co_await askYesNo(seat, "放权", "是否弃置一张手牌，令一名其他角色获得一个额外回合？", "fangquan",
                                           "fangquan_end", seat);
        if (!finished_ && yes && alive(seat) && !player(seat).hand.empty()) {
            const std::vector<int> cost = co_await askDiscard(seat, 1, "放权", "弃置一张手牌作为放权代价", "fangquan",
                                                              "fangquan_cost", false, true);
            if (!finished_ && cost.size() == 1 && alive(seat)) {
                std::vector<std::string> options;
                std::vector<int> optionCards;
                for (int t = 0; t < playerCount(); ++t) {
                    if (t == seat || !alive(t)) continue;
                    options.push_back(player(t).general.name);
                    optionCards.push_back(t);
                }
                if (!options.empty()) {
                    const int idx = co_await chooseOption(seat, "放权", "选择获得额外回合的其他角色", options, optionCards,
                                                          "fangquan", "fangquan_target", seat, -1, -1, false);
                    if (!finished_ && idx >= 0 && idx < static_cast<int>(optionCards.size())) {
                        const int target = optionCards[static_cast<std::size_t>(idx)];
                        if (alive(target)) {
                            extraTurns_.push_back(target);
                            emitSkill(seat, "放权", player(seat).general.name + " 弃置 " + cardLabel(cost[0]) +
                                                        "，令 " + player(target).general.name + " 获得一个额外回合");
                        }
                    }
                }
            }
        }
    }
    players_[static_cast<std::size_t>(seat)].drunk = false;
    players_[static_cast<std::size_t>(seat)].shuangxiongColor = -1;

    emit(makeEvent(RenderEventType::TurnEnd, seat, players_[static_cast<std::size_t>(seat)].general.name + " 的回合结束"));
}

Task<void> Engine::runStartPhase(int seat) {
    phase_ = Phase::Start;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 准备阶段"));
    TriggerContext ctx;
    co_await triggerEvent(TriggerEvent::StartPhase, ctx, seat);
}

Task<void> Engine::runJudgePhase(int seat) {
    phase_ = Phase::Judge;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 判定阶段"));

    int guard = 0;
    while (!finished_ && alive(seat) && !player(seat).judge.empty() && guard < 16) {
        ++guard;
        const int delayedId = player(seat).judge.back();
        const Card delayed = card(delayedId);
        const CardType delayedType =
            (static_cast<std::size_t>(delayedId) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(delayedId)] >= 0)
                ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(delayedId)])
                : delayed.type;
        const std::string dname = cardTypeName(delayedType);
        emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 判定区里的【" + dname + "】开始结算"));

        // 延时类锦囊在判定阶段的使用结算：先于“生效前”时机询问【无懈可击】，
        // 若被抵消则直接置入弃牌堆，不亮出判定牌；否则才进行判定（鬼才/天妒）。
        CardUse use;
        use.user = seat;
        use.type = delayedType;
        use.suit = delayed.suit;
        use.rank = delayed.rank;
        use.physical = {delayedId};
        use.targets = {seat};
        const bool negated = co_await askWuxie(use, seat);
        if (finished_ || !alive(seat)) co_return;
        if (!containsValue(player(seat).judge, delayedId)) continue;
        if (negated) {
            attachToZone(delayedId, Zone::Discard, -1);
            continue;
        }

        JudgeResult jr = co_await judge(seat, dname);
        if (finished_ || !alive(seat)) co_return;
        if (!containsValue(player(seat).judge, delayedId)) continue;

        if (delayedType == CardType::LeBuSiShu) {
            if (!jr.red) {
                skipMask_[static_cast<std::size_t>(seat)] |= static_cast<std::uint8_t>(1u << static_cast<unsigned>(Phase::Play));
                emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 的【乐不思蜀】判定不为红桃，跳过出牌阶段"));
            } else {
                emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 的【乐不思蜀】判定为红桃，无效"));
            }
            attachToZone(delayedId, Zone::Discard, -1);
        } else if (delayedType == CardType::ShanDian) {
            const bool hit = (jr.card.suit == Suit::Spade && jr.card.rank >= 2 && jr.card.rank <= 9);
            if (hit) {
                emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 的【闪电】命中！受到3点雷电伤害"));
                attachToZone(delayedId, Zone::Discard, -1);
                DamageInfo info;
                info.source = -1;
                info.cardType = static_cast<int>(CardType::ShanDian);
                info.suit = delayed.suit;
                info.rank = delayed.rank;
                info.nature = DamageNature::Thunder;
                co_await dealDamage(seat, 3, info);
            } else {
                int targetSeat = -1;
                int cursor = seat;
                for (int step = 0; step < playerCount(); ++step) {
                    cursor = nextAlive(cursor);
                    if (cursor < 0 || cursor == seat) break;
                    bool hasLightning = false;
                    for (int jid : player(cursor).judge) {
                        const CardType jt =
                            (static_cast<std::size_t>(jid) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(jid)] >= 0)
                                ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(jid)])
                                : card(jid).type;
                        if (jt == CardType::ShanDian) hasLightning = true;
                    }
                    if (!hasLightning) {
                        targetSeat = cursor;
                        break;
                    }
                }
                if (targetSeat >= 0) {
                    attachToZone(delayedId, Zone::Judge, targetSeat);
                    if (static_cast<std::size_t>(delayedId) < delayedAs_.size()) {
                        delayedAs_[static_cast<std::size_t>(delayedId)] = static_cast<int>(CardType::ShanDian);
                    }
                    emit(makeEvent(RenderEventType::Info, targetSeat,
                                   "【闪电】从 " + player(seat).general.name + " 移动到 " + player(targetSeat).general.name + " 的判定区"));
                } else {
                    attachToZone(delayedId, Zone::Discard, -1);
                }
            }
        } else if (delayedType == CardType::BingLiang) {
            // 【兵粮寸断】：判定结果不为梅花时跳过摸牌阶段；为梅花则无效。
            if (jr.card.suit != Suit::Club) {
                skipMask_[static_cast<std::size_t>(seat)] |= static_cast<std::uint8_t>(1u << static_cast<unsigned>(Phase::Draw));
                emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 的【兵粮寸断】判定不为梅花，跳过摸牌阶段"));
            } else {
                emit(makeEvent(RenderEventType::Info, seat, player(seat).general.name + " 的【兵粮寸断】判定为梅花，无效"));
            }
            attachToZone(delayedId, Zone::Discard, -1);
        } else {
            attachToZone(delayedId, Zone::Discard, -1);
        }
    }
}

Task<void> Engine::runDrawPhase(int seat) {
    phase_ = Phase::Draw;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 摸牌阶段"));
    TriggerContext ctx;
    ctx.target = seat;
    co_await triggerEvent(TriggerEvent::DrawPhase, ctx, seat);
    if (finished_ || !alive(seat)) co_return;
    if (!ctx.flag) {
        const int count = std::max(0, 2 + ctx.value);
        drawCards(seat, count);
    }
}

Task<void> Engine::runPlayPhase(int seat) {
    phase_ = Phase::Play;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 出牌阶段"));
    int guard = 0;
    while (!finished_ && alive(seat) && guard < 500) {
        ++guard;
        ActionRequest req;
        req.kind = RequestKind::PlayAction;
        req.player = seat;
        req.title = "出牌阶段";
        req.prompt = "选择要使用的牌、技能，或结束出牌阶段";
        req.canEndPlay = true;
        req.cards = player(seat).hand;
        req.actions = collectPlayActions(seat);
        req.skills = collectActiveSkills(seat);
        for (int id : player(seat).hand) {
            if (card(id).type == CardType::TieSuo || (hasSkill(seat, "lianhuan") && card(id).suit == Suit::Club)) {
                req.recastable.push_back(id);
            }
        }

        ActionResponse resp = co_await request(req);
        if (finished_ || !alive(seat)) co_return;
        if (resp.type == ResponseType::EndPlay) break;
        if (resp.type == ResponseType::Recast) {
            // 重铸：声明此牌并置入处理区，然后置入弃牌堆，最后摸一张牌。
            // 不视为使用锦囊，不触发集智等使用类技能，也不可被无懈可击响应。
            const int rid = resp.cardIds.size() == 1 ? resp.cardIds[0] : -1;
            const bool lianhuanRecast = rid >= 0 && isInHand(seat, rid) && hasSkill(seat, "lianhuan") && card(rid).suit == Suit::Club;
            if (rid < 0 || !isInHand(seat, rid) || (card(rid).type != CardType::TieSuo && !lianhuanRecast)) {
                lastError_ = "只能重铸手牌区里带重铸标识的【铁索连环】或【连环】的梅花手牌";
                emit(makeEvent(RenderEventType::Error, seat, "只能重铸手牌区里的【铁索连环】或梅花手牌"));
                continue;
            }
            moveHandCardsOut(seat, {rid}, Zone::Table, -1);
            attachToZone(rid, Zone::Discard, -1);
            RenderEvent recastEv = makeEvent(RenderEventType::Discard, seat,
                                              player(seat).general.name + " 重铸了 " + cardLabel(rid) + "，摸一张牌");
            recastEv.cardId = rid;
            recastEv.cardType = static_cast<int>(CardType::TieSuo);
            recastEv.value = 1;
            if (lianhuanRecast) recastEv.skillId = "lianhuan";
            emit(recastEv);
            drawCards(seat, 1);
            continue;
        }
        if (resp.type == ResponseType::PlayCard) {
            bool found = false;
            ActionOption chosen;
            for (const ActionOption& opt : req.actions) {
                if (opt.type == ResponseType::PlayCard && opt.cardIds == resp.cardIds && opt.targetIds == resp.targetIds &&
                    opt.skillId == resp.skillId) {
                    chosen = opt;
                    found = true;
                    break;
                }
            }
            if (!found) {
                // Allow clients that only send cardIds + targetIds (skillId omitted) to match a unique option.
                for (const ActionOption& opt : req.actions) {
                    if (opt.cardIds == resp.cardIds && opt.targetIds == resp.targetIds && resp.skillId.empty()) {
                        chosen = opt;
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                lastError_ = "无效的出牌选择";
                RenderEvent err = makeEvent(RenderEventType::Error, seat, "无效的出牌选择，请重新选择");
                emit(err);
                continue;
            }
            co_await executePlayAction(seat, chosen);
        } else if (resp.type == ResponseType::UseSkill) {
            bool listed = false;
            for (const ActionOption& skillOpt : req.skills) {
                if (skillOpt.skillId == resp.skillId) {
                    listed = true;
                    break;
                }
            }
            if (!listed) {
                lastError_ = "当前无法发动该技能";
                emit(makeEvent(RenderEventType::Error, seat, "当前无法发动该技能"));
                continue;
            }
            bool ok = false;
            if (resp.skillId == "zhangba") {
                const int wid = weaponCardId(seat);
                ok = false;
                if (wid >= 0 && card(wid).type == CardType::ZhangBaSheMao && resp.cardIds.size() == 2 &&
                    resp.cardIds[0] != resp.cardIds[1] && isInHand(seat, resp.cardIds[0]) && isInHand(seat, resp.cardIds[1]) &&
                    resp.targetIds.size() == 1 && resp.targetIds[0] != seat && alive(resp.targetIds[0])) {
                    const int target = resp.targetIds[0];
                    const bool kongcheng = hasSkill(target, "kongcheng") && player(target).hand.empty();
                    if (!kongcheng && inAttackRange(seat, target) && (shaUnlimited(seat) || shaUsed_[static_cast<std::size_t>(seat)] == 0)) {
                        ok = true;
                        const std::vector<int> cards = resp.cardIds;
                        moveHandCardsOut(seat, cards, Zone::Table, -1);
                        ++shaUsed_[static_cast<std::size_t>(seat)];
                        CardUse use;
                        use.user = seat;
                        use.type = CardType::Sha;
                        use.suit = Suit::None;
                        use.rank = 0;
                        use.physical = cards;
                        use.targets = {target};
                        use.skillId = "zhangba";
                        if (players_[static_cast<std::size_t>(seat)].drunk) {
                            use.bonusDamage = 1;
                            players_[static_cast<std::size_t>(seat)].drunk = false;
                        }
                        RenderEvent ev = makeEvent(RenderEventType::UseCard, seat,
                                                   player(seat).general.name + " 发动【丈八蛇矛】，将两张手牌当【杀】对 " +
                                                       player(target).general.name + " 使用");
                        ev.cardId = cards[0];
                        ev.cardIds = cards;
                        ev.cardType = static_cast<int>(CardType::Sha);
                        ev.skillId = "zhangba";
                        ev.target = target;
                        ev.targetIds = {target};
                        emit(ev);
                        co_await resolveShaUse(use);
                        for (int id : cards) finishTableCard(id);
                    }
                }
            } else if (resp.skillId == "jijiang") {
                ok = false;
                if (hasSkill(seat, "jijiang") && isLord(seat) && resp.cardIds.empty() && resp.targetIds.size() == 1) {
                    const int target = resp.targetIds[0];
                    const bool kongcheng = hasSkill(target, "kongcheng") && player(target).hand.empty();
                    if (target != seat && alive(target) && !kongcheng && inAttackRange(seat, target) &&
                        (shaUnlimited(seat) || shaUsed_[static_cast<std::size_t>(seat)] == 0)) {
                        const bool used = co_await performJijiangUse(seat, target);
                        if (used) {
                            ++shaUsed_[static_cast<std::size_t>(seat)];
                            ok = true;
                        }
                    }
                }
            } else {
                auto it = skillIndex_.find(resp.skillId);
                const bool crossLordSkill = resp.skillId == "huangtian" || resp.skillId == "zhiba";
                if (it != skillIndex_.end() && (hasSkill(seat, resp.skillId) || crossLordSkill)) {
                    ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
                    if (sk.activeAvailable(*this, seat)) ok = co_await sk.onActive(*this, seat, resp);
                }
            }
            if (!ok && !finished_) {
                lastError_ = "技能发动失败或参数不合法";
                emit(makeEvent(RenderEventType::Error, seat, "技能发动失败或参数不合法"));
            }
            if (players_[static_cast<std::size_t>(seat)].fangquanSkipped) break;
        } else {
            lastError_ = "出牌阶段仅接受出牌、发动技能或结束出牌";
            emit(makeEvent(RenderEventType::Error, seat, "无效操作"));
        }
    }
}

Task<void> Engine::runDiscardPhase(int seat) {
    phase_ = Phase::Discard;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 弃牌阶段"));
    if (hasSkill(seat, "keji") && shaUsed_[static_cast<std::size_t>(seat)] == 0) {
        emitSkill(seat, "克己", player(seat).general.name + " 发动【克己】，跳过弃牌阶段");
        skipMask_[static_cast<std::size_t>(seat)] |= static_cast<std::uint8_t>(1u << static_cast<unsigned>(Phase::Discard));
        co_return;
    }
    lastDiscardPhaseCards_.clear();
    const int limit = handLimitOf(seat);
    if (static_cast<int>(player(seat).hand.size()) <= limit) co_return;
    int guard = 0;
    while (!finished_ && alive(seat) && guard < 20) {
        ++guard;
        if (static_cast<int>(player(seat).hand.size()) <= limit) break;
        ActionRequest req;
        req.kind = RequestKind::Discard;
        req.player = seat;
        req.title = "弃牌阶段";
        req.prompt = "请弃置 " + std::to_string(static_cast<int>(player(seat).hand.size()) - limit) + " 张手牌（手牌上限 " +
                     std::to_string(limit) + "）";
        req.cards = player(seat).hand;
        req.minCards = static_cast<int>(player(seat).hand.size()) - limit;
        req.maxCards = req.minCards;
        ActionResponse resp = co_await request(req);
        if (finished_ || !alive(seat)) co_return;
        std::vector<int> valid;
        bool ok = true;
        for (int id : resp.cardIds) {
            if (!isInHand(seat, id) || containsValue(valid, id)) {
                ok = false;
                break;
            }
            valid.push_back(id);
        }
        if (!ok || static_cast<int>(valid.size()) != req.minCards) {
            emit(makeEvent(RenderEventType::Error, seat, "弃牌数量或选择不合法，请重新弃牌"));
            continue;
        }
        discardHandCards(seat, valid, "弃牌阶段");
        for (int id : valid) {
            if (!containsValue(lastDiscardPhaseCards_, id)) lastDiscardPhaseCards_.push_back(id);
        }
        break;
    }
    if (!finished_ && !lastDiscardPhaseCards_.empty()) {
        TriggerContext ctx;
        ctx.source = seat;
        ctx.target = seat;
        ctx.value = static_cast<int>(lastDiscardPhaseCards_.size());
        ctx.cardIds = lastDiscardPhaseCards_;
        co_await triggerEvent(TriggerEvent::DiscardPhaseEnd, ctx, -1);
    }
}

Task<void> Engine::runEndPhase(int seat) {
    phase_ = Phase::End;
    emit(makeEvent(RenderEventType::PhaseChange, seat, player(seat).general.name + " · 结束阶段"));
    TriggerContext ctx;
    ctx.target = seat;
    co_await triggerEvent(TriggerEvent::EndPhase, ctx, seat);
}

// ===========================================================================
// Victory / finish
// ===========================================================================

void Engine::finishIfNeeded() {}

void Engine::finishGame(int winnerSide, const std::string& text) {
    if (finished_) return;
    finished_ = true;
    winnerSide_ = winnerSide;
    winnerText_ = text;
    phase_ = Phase::Finish;
    waiting_ = false;
    hasPending_ = false;
    if (!gameOverEmitted_) {
        gameOverEmitted_ = true;
        RenderEvent ev = makeEvent(RenderEventType::GameOver, -1, "游戏结束：" + text);
        ev.value = winnerSide;
        emit(ev);
    }
}

void Engine::checkVictory() {
    if (finished_) return;
    bool lordAlive = false;
    bool rebelAlive = false;
    bool renegadeAlive = false;
    int aliveTotal = 0;
    for (const PlayerState& p : players_) {
        if (!p.alive) continue;
        ++aliveTotal;
        if (p.role == Role::Lord) lordAlive = true;
        if (p.role == Role::Rebel) rebelAlive = true;
        if (p.role == Role::Renegade) renegadeAlive = true;
    }
    if (!lordAlive) {
        if (aliveTotal == 1 && renegadeAlive) {
            finishGame(2, "内奸获胜");
        } else {
            finishGame(1, "反贼获胜");
        }
        return;
    }
    if (!rebelAlive && !renegadeAlive) {
        finishGame(0, "主公与忠臣获胜");
    }
}

// ===========================================================================
// Trigger dispatch
// ===========================================================================

Task<void> Engine::triggerEvent(TriggerEvent event, TriggerContext& ctx, int ownerScope) {
    if (finished_) co_return;
    std::vector<int> order;
    if (ownerScope >= 0) {
        if (alive(ownerScope)) order.push_back(ownerScope);
    } else {
        int cursor = currentPlayer_;
        if (cursor < 0) cursor = 0;
        for (int step = 0; step < playerCount(); ++step) {
            const int p = (cursor + step) % playerCount();
            if (alive(p)) order.push_back(p);
        }
    }
    for (int p : order) {
        if (finished_) co_return;
        if (!alive(p)) continue;
        const std::vector<std::string> skillIds = players_[static_cast<std::size_t>(p)].skills;
        for (const std::string& sid : skillIds) {
            if (finished_) co_return;
            if (!hasSkill(p, sid)) continue;  // 同一事件结算中可能已被动态移除（如化身换技能/断肠）
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (!sk.triggerable(*this, p, event, ctx)) continue;
            co_await sk.onTrigger(*this, p, event, ctx);
        }
    }
}

}  // namespace sgs
