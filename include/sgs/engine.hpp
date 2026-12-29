#pragma once

#include "sgs/coro.hpp"
#include "sgs/interfaces.hpp"
#include "sgs/skill.hpp"
#include "sgs/types.hpp"

#include <coroutine>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sgs {

struct DamageInfo {
    int source = -1;
    int cardType = -1;
    Suit suit = Suit::None;
    int rank = 0;
    std::vector<int> physical;
    DamageNature nature = DamageNature::Normal;
    bool isChainDamage = false;  // 连环传导伤害：视为连环伤害，不再继续触发连环
    bool ignoreArmor = false;    // 【青釭剑】/【陷阵】等：本次伤害无视目标防具
    bool noTianxiang = false;    // 已被【天香】转移过的伤害不再重复转移
};

struct CardUse {
    int user = -1;
    CardType type = CardType::Sha;
    Suit suit = Suit::None;
    int rank = 0;
    std::vector<int> physical;
    std::vector<int> targets;
    std::string skillId;
    int bonusDamage = 0;  // 【酒】等令此牌伤害值基数增加的数值
};

struct JudgeResult {
    int cardId = -1;
    Card card;
    bool red = false;
};
struct PindianResult {
    bool ok = false;
    int initiator = -1;
    int target = -1;
    int initiatorCard = -1;
    int targetCard = -1;
    int initiatorRank = 0;
    int targetRank = 0;
    bool initiatorWon = false;
    bool tie = false;
};

struct ShaProvision {
    bool ok = false;
    int provider = -1;
    std::vector<int> cardIds;
    std::string skillId;
};

// Scenario authoring (used by --selftest and future puzzle modes): allows the
// host to pin exact hands / equipment / judgement area / deck order and start
// the regular game loop from a chosen seat. Every card id refers to the card
// at that index of buildStandardDeck(); all ids must be used at most once.
struct ScenarioSeat {
    std::string generalId;
    Role role = Role::Rebel;
    int hp = -1;  // -1 = computed max HP
    std::vector<int> hand;
    std::vector<int> equips;
    std::vector<int> judge;
    bool chained = false;  // optional: start in chained (横置) state for puzzle/selftest scenarios
    bool turnedOver = false;  // optional: start face-down
};

struct ScenarioSetup {
    std::vector<ScenarioSeat> seats;
    std::vector<int> deck;  // index 0 is the top of the deck
    int firstSeat = 0;
};

struct PlayerState {
    int seat = 0;
    std::string generalId;
    GeneralDef general;
    Role role = Role::Rebel;
    int hp = 0;
    int maxHp = 0;
    bool alive = true;
    bool chained = false;  // 横置 / 连环状态
    bool luoyi = false;    // Xu Chu's Luoyi damage bonus until next turn
    bool drunk = false;    // 本回合内下一张【杀】伤害基数+1（酒）
    bool turnedOver = false;  // 武将牌背面朝上
    bool fangquanSkipped = false;  // 刘禅本回合发动过放权（跳过出牌阶段）
    int shuangxiongColor = -1;     // 颜良文丑本回合双雄判定牌颜色：0 黑 / 1 红 / -1 未发动
    std::vector<CardPile> piles;   // 武将牌上的牌堆（田 / 不屈 / 创 / 化身）
    std::unordered_set<std::string> usedLimited;  // 已发动的限定技 / 觉醒技
    std::string activeHuashenGeneral;             // 左慈当前化身武将 id
    std::string activeHuashenSkill;               // 当前声明获得的化身技能 id
    std::vector<int> hand;
    std::vector<int> equips;
    std::vector<int> judge;
    std::vector<std::string> skills;
};

// The whole rule engine. It never blocks: when a host decision is needed the
// game coroutine suspends and pendingRequest() becomes non-null. Submitting a
// response resumes the exact nested frame through the stored coroutine handle.
class Engine {
public:
    explicit Engine(const GameConfig& config, const IExpansionPack* pack = nullptr);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // ---- registration (called by IExpansionPack::install) ----------------
    void registerSkill(std::unique_ptr<ISkill> skill);
    void registerGeneral(GeneralDef def);

    // ---- lifecycle ---------------------------------------------------------
    bool start();
    bool beginScenario(const ScenarioSetup& setup);
    bool submitResponse(const ActionResponse& response);
    bool submitDefault();
    ActionResponse makeDefaultResponse(const ActionRequest& req) const;
    ActionResponse makeDefaultResponse() const;
    const ActionRequest* pendingRequest() const;
    const std::vector<ActionResponse>& actionLog() const { return actionLog_; }
    const std::string& lastError() const { return lastError_; }

    // ---- observation -------------------------------------------------------
    GameSnapshot snapshot() const;
    std::vector<RenderEvent> drainEvents();
    void setRenderer(IRenderer* renderer) { renderer_ = renderer; }
    bool finished() const { return finished_; }
    bool started() const { return started_; }
    bool waiting() const { return waiting_; }
    const GameConfig& config() const { return config_; }
    int playerCount() const { return static_cast<int>(players_.size()); }
    int currentPlayer() const { return currentPlayer_; }
    int turnNumber() const { return turnNumber_; }
    Phase phase() const { return phase_; }
    int humanSeat() const { return config_.humanSeats > 0 ? 0 : -1; }

    // ---- read-only helpers exposed to skills and hosts ---------------------
    const PlayerState& player(int seat) const { return players_.at(static_cast<std::size_t>(seat)); }
    PlayerState& player(int seat) { return players_.at(static_cast<std::size_t>(seat)); }
    const Card& card(int cardId) const { return cards_.at(static_cast<std::size_t>(cardId)); }
    int cardCount() const { return static_cast<int>(cards_.size()); }
    bool alive(int seat) const;
    bool isLord(int seat) const;
    bool hasSkill(int seat, std::string_view skillId) const;
    int aliveCount() const;
    // `ignoredFromEquip` pretends that equipment card owned by `from` is no
    // longer in the equipment zone (used when a view-as skill turns one of the
    // user's own equipment cards into a card that is being used right now).
    int distance(int from, int to, int ignoredFromEquip = -1) const;
    bool inAttackRange(int from, int to, int ignoredFromEquip = -1) const;
    int attackRangeOf(int seat, int ignoredEquip = -1) const;
    int nextAlive(int from) const;
    int weaponCardId(int seat) const;
    int equipOfCategory(int seat, CardCategory category) const;
    int cardCountInZones(int seat) const;
    bool isInHand(int seat, int cardId) const;
    bool isInEquip(int seat, int cardId) const;
    std::string skillName(std::string_view skillId) const;
    std::string skillDescription(std::string_view skillId) const;
    std::vector<std::string> generalNames() const;
    std::vector<std::string> generalIds() const;
    const std::vector<GeneralDef>& generalDefs() const { return generals_; }
    int findGeneral(std::string_view id) const;
    int findSeatByGeneral(std::string_view id) const;
    bool expansionEnabled(unsigned bit) const { return (config_.expansionMask & bit) != 0; }
    bool isTurnedOver(int seat) const;
    void setTurnedOver(int seat, bool value);
    void flipPlayer(int seat);
    Suit effectiveSuit(int owner, const Card& c) const;
    void addPlayerSkill(int seat, const std::string& skillId);
    void removePlayerSkill(int seat, const std::string& skillId);
    void loseAllSkills(int seat);
    bool isLimitedUsed(int seat, const std::string& id) const;
    void markLimitedUsed(int seat, const std::string& id);
    int pileCount(int seat, const std::string& name) const;
    std::vector<int> pileCards(int seat, const std::string& name) const;
    std::vector<std::string> pileLabels(int seat, const std::string& name) const;
    bool addCardToPile(int seat, const std::string& name, int cardId, bool faceUp = true);
    int addTopDeckToPile(int seat, const std::string& name, bool faceUp = true);
    void addPileLabel(int seat, const std::string& name, const std::string& label, bool faceUp = false);
    bool removePileCardToHand(int seat, const std::string& name, int cardId);
    bool removePileCardToDiscard(int seat, const std::string& name, int cardId);
    bool discardAllPiles(int seat, const std::string& name);
    int handLimitOf(int seat) const;
    bool gainDiscardCard(int taker, int cardId);
    bool discardZoneCard(int seat, int cardId, const std::string& reason);
    bool moveFieldCardTo(int cardId, int destSeat);
    bool placeEquipFromHand(int from, int cardId, int target);
    bool takeAllCards(int taker, int fromSeat);
    bool swapPlayersHands(int a, int b);
    void changeMaxHp(int seat, int delta);

    // ---- skill-use bookkeeping --------------------------------------------
    int skillUseCount(int seat, std::string_view key) const;
    void markSkillUse(int seat, std::string_view key, int delta = 1);
    void setLuoyi(int seat, bool value);
    bool shaUnlimited(int seat) const;
    void markPhaseSkipped(int seat, Phase phase);
    void skipPlayByFangquan(int seat);
    void emitSkill(int seat, const std::string& name, const std::string& text = "");

    // ---- atomic game operations (safe for skills to call) ------------------
    void drawCards(int seat, int count);
    int recover(int seat, int amount, int source = -1);
    bool discardHandCards(int seat, const std::vector<int>& cardIds, const std::string& reason);
    bool discardEquipCard(int seat, int cardId, const std::string& reason);
    bool discardOwnCard(int seat, int cardId, const std::string& reason);
    bool transferHandCards(int from, int to, const std::vector<int>& cardIds);
    bool gainCard(int taker, int fromSeat, int cardId);
    bool gainTableCard(int taker, int cardId);
    void placeInDiscard(int cardId);
    void revealCard(int seat, int cardId, const std::string& text);
    std::string cardLabel(int cardId) const;
    std::string cardLabel(const Card& c) const;
    void emitInfo(const std::string& textOrEmpty, RenderEventType type = RenderEventType::Info);

    // ---- coroutine services (skills may co_await these) --------------------
    Task<ActionResponse> request(ActionRequest req);
    Task<bool> askYesNo(int seat, const std::string& title, const std::string& prompt,
                        const std::string& skillId, const std::string& purpose, int source = -1,
                        int target = -1, int cardType = -1);
    Task<int> chooseOption(int seat, const std::string& title, const std::string& prompt,
                           std::vector<std::string> options, std::vector<int> optionCards,
                           const std::string& skillId, const std::string& purpose, int source = -1,
                           int target = -1, int cardType = -1, bool canCancel = false);
    Task<std::vector<int>> askDiscard(int seat, int count, const std::string& title,
                                      const std::string& prompt, const std::string& skillId,
                                      const std::string& purpose, bool allowEquip, bool canCancel,
                                      int excludedEquipCard = -1);
    Task<void> loseHp(int seat, int amount);
    Task<PindianResult> performPindian(int initiator, int target, bool autoDiscard = true);
    Task<void> useVirtualCard(int user, std::vector<int> physical, CardType virtualType,
                              std::vector<int> targets, const std::string& skillId, const std::string& displayName = "");
    Task<void> performTuntian(int owner);
    Task<bool> performHuashen(int owner, bool isStart);
    Task<void> performYinghun(int owner);
    Task<bool> performZaiqi(int owner);
    Task<bool> performZhijian(int owner);
    Task<bool> performDimeng(int owner);
    Task<bool> performQiangxi(int owner, const ActionResponse& resp);
    Task<bool> performQuhu(int owner, const ActionResponse& resp);
    Task<bool> performTianyi(int owner, const ActionResponse& resp);
    Task<bool> performLuanji(int owner);
    Task<bool> performTiaoxin(int owner, const ActionResponse& resp);
    Task<bool> performLuanwu(int owner);
    Task<bool> performGuhuo(int owner);
    Task<bool> performQiaobianDraw(int owner);
    Task<bool> performQiaobianPlay(int owner);
    Task<void> performGuidao(int owner, int& judgeCardId, int judgedOwner, const std::string& reason);
    Task<void> performShensu(int owner, bool first);
    Task<bool> performHuangtian(int owner);
    Task<bool> performZhiba(int owner, const ActionResponse& resp);
    Task<void> performJixi(int owner);
    Task<int> chooseCardFromPlayer(int chooser, int victim, const std::string& title, const std::string& purpose,
                                   const std::string& skillId);
    // 返回本次伤害实际扣减的体力值（最终伤害值）；被防止/中止时返回 0。
    Task<int> dealDamage(int target, int amount, const DamageInfo& info);
    Task<JudgeResult> judge(int owner, const std::string& reason);
    Task<JudgeResult> judgeInternal(int owner, const std::string& reason, bool autoDiscard);
    Task<bool> askWuxie(const CardUse& use, int target);
    Task<void> triggerEvent(TriggerEvent event, TriggerContext& ctx, int ownerScope = -1);
    Task<void> resolveDuel(int duelUser, int duelTarget, CardUse use, bool allowWuxie);

    // ---- skill-specific composite actions (keeps skill lambdas declarative) -
    Task<void> performGuanxing(int owner);
    Task<void> performLuoshen(int owner);
    Task<void> performGuicai(int simaYi, int& judgeCardId, int judgedOwner = -1, const std::string& reason = "");
    Task<bool> performTuxi(int owner);
    Task<void> performFankui(int owner, int damageSource);
    Task<void> performGanglie(int owner, int damageSource);
    Task<void> performYiji(int owner, int points);
    Task<void> performFanjian(int zhouYu, int target);
    Task<int> performLiuli(int daqiao, const CardUse& use, int originalTarget);

private:
    enum class Zone : std::uint8_t { Deck, Hand, Equip, Judge, Discard, Table, Revealed, Pile, Removed };

    // setup / bookkeeping
    void setupGame();
    void emit(RenderEvent event);
    void addLog(const std::string& text);
    RenderEvent makeEvent(RenderEventType type, int player, const std::string& text = "") const;
    void finishIfNeeded();
    void checkVictory();
    void finishGame(int winnerSide, const std::string& text);
    int advanceSeat(int from, int steps = 1) const;
    int randInt(int n);

    // deck / zones
    bool ensureDeck();
    int popDeckTop();
    void attachToZone(int cardId, Zone zone, int owner);
    void detachCard(int cardId);
    void finishTableCard(int cardId);
    void addToHandFromZone(int seat, int cardId);
    void addToTableFromZone(int cardId);
    void addToDiscardFromZone(int cardId);
    void loseEquip(int seat, int cardId);
    void afterHandLoss(int seat);
    void afterEquipLoss(int seat, int lostCardId = -1);
    void queueCardLossForTuntian(int seat, int cardId);
    Task<void> flushDeferredCardLosses();
    Task<bool> checkBuquAfterHpLoss(int seat);
    void initHuashen(int seat);
    void initExpansionState();
    void moveHandCardsOut(int seat, const std::vector<int>& cardIds, Zone destZone, int destOwner);
    // Moves a mix of hand and equipment cards owned by `seat` into destZone
    // (Table / Discard), running the leave-hand / leave-equip bookkeeping.
    void moveOwnCardsOut(int seat, const std::vector<int>& cardIds, Zone destZone);
    // True when the standard view-as skill may convert a physical card that
    // sits in the equipment zone (official rules: 武圣 / 急救 accept any red
    // card from hand or equipment; 倾国 only accepts black hand cards).
    static bool viewAsAllowsEquipZone(const std::string& skillId);
    int randomHandCard(int seat);

    // coroutine flow
    Task<void> gameLoop();
    Task<void> runTurn(int seat);
    Task<void> runStartPhase(int seat);
    Task<void> runJudgePhase(int seat);
    Task<void> runDrawPhase(int seat);
    Task<void> runPlayPhase(int seat);
    Task<void> runDiscardPhase(int seat);
    Task<void> runEndPhase(int seat);

    // requests / play
    std::vector<ActionOption> collectPlayActions(int seat) const;
    std::vector<ActionOption> collectActiveSkills(int seat) const;
    void appendPlayActions(std::vector<ActionOption>& out, int seat, const std::vector<int>& physical,
                           CardType type, Suit suit, int rank, const std::string& skillId,
                           std::size_t handAfter, int removedEquipCard = -1) const;
    bool interpretSelection(int seat, const std::vector<int>& cardIds, int requiredType, ViewAsUse use,
                            bool allowZhangba, std::string& skillId) const;
    bool isValidResponseCard(int seat, int cardId, int requiredType) const;
    std::vector<int> responseCandidates(int seat, int requiredType, bool& allowZhangba) const;

    // core resolutions
    Task<void> executePlayAction(int seat, const ActionOption& option);
    Task<void> executeCardUse(CardUse use);
    Task<void> resolveShaUse(CardUse use);
    Task<void> resolveShaTarget(const CardUse& use, int target);
    Task<void> resolveBasicTao(CardUse use);
    Task<void> resolveTrick(CardUse use);
    Task<void> resolveEquipment(CardUse use);
    Task<void> settleDying(int dying, int killer);
    Task<void> killPlayer(int victim, int killer);
    Task<bool> wuxieWindow(const CardUse& use, int target, int startSeat, int depth);
    Task<bool> requestShan(int seat, const CardUse& contra, const std::string& prompt,
                           const std::string& purpose, bool allowHujia);
    Task<bool> askPlaySha(int seat, int shaTarget, const CardUse* contra, const std::string& prompt,
                          const std::string& purpose, bool allowCancel, bool allowJijiang, bool allowOwnCards);
    Task<ShaProvision> requestShaProvision(int seat, int shaTarget, const CardUse* contra, const std::string& prompt,
                                           const std::string& purpose, bool allowCancel, bool allowJijiang,
                                           bool allowOwnCards);
    Task<bool> performJijiangUse(int liuBei, int target);
    void buildWuguCardOptions(const std::vector<int>& cards, std::vector<std::string>& options) const;

    // state
    GameConfig config_;
    std::mt19937 rng_;
    std::vector<std::unique_ptr<ISkill>> skills_;
    std::unordered_map<std::string, int> skillIndex_;
    std::vector<GeneralDef> generals_;
    std::unordered_map<std::string, int> generalIndex_;

    std::vector<PlayerState> players_;
    std::vector<Card> cards_;
    std::vector<Zone> zones_;
    std::vector<int> owners_;

    std::vector<int> deck_;      // back() is the top card
    std::vector<int> discard_;
    std::vector<int> table_;
    std::vector<int> revealed_;

    int currentPlayer_ = -1;
    Phase phase_ = Phase::Start;
    int turnNumber_ = 0;
    std::uint64_t tick_ = 0;
    int requestCounter_ = 0;
    int winnerSide_ = -1;
    std::string winnerText_;
    bool started_ = false;
    bool finished_ = false;
    bool gameOverEmitted_ = false;

    std::vector<std::uint8_t> skipMask_;  // bit (1 << Phase) for current turn
    // Effective type of a delayed trick sitting in a judge zone: view-as
    // skills (e.g. Guo Se turning a diamond card into Le Bu Si Shu) keep
    // their virtual type while the physical card stays unchanged.
    std::vector<int> delayedAs_;
    std::vector<int> shaUsed_;
    std::vector<std::unordered_map<std::string, int>> skillUses_;
    std::vector<int> extraTurns_;  // reserved for expansion extra-turn skills
    int extraTurnResume_ = -1;
    std::vector<std::pair<int, int>> deferredCardLoss_;
    bool flushingDeferred_ = false;
    std::vector<int> lastDiscardPhaseCards_;

    std::vector<std::string> log_;
    std::vector<RenderEvent> events_;
    IRenderer* renderer_ = nullptr;

    // coroutine handshake
    Task<void> gameTask_;
    std::coroutine_handle<> waiter_;
    ActionRequest pending_;
    bool hasPending_ = false;
    bool waiting_ = false;
    ActionResponse delivered_;
    bool responseReady_ = false;
    std::vector<ActionResponse> actionLog_;
    std::string lastError_;
};

}  // namespace sgs
