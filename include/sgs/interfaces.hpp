#pragma once

#include "sgs/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sgs {

// ---------------------------------------------------------------------------
// Host <-> Engine input protocol
// ---------------------------------------------------------------------------

enum class RequestKind : std::uint8_t {
    PlayAction,     // Play phase command: PlayCard / UseSkill / EndPlay
    AskCard,        // Need one card of requiredCard (with view-as / Zhangba support)
    AskWuxie,       // Nullification window: play WuXieKeJi or pass
    ChooseCards,    // Generic card selection (active skill costs, discard costs...)
    ChooseTarget,   // Generic target-only selection (e.g. Tuxi)
    ChooseOption,   // Pick one option by index
    Discard,        // Discard exactly minCards cards from candidates
    ArrangeTop,     // Guanxing: order top cards and split top / bottom
    ResponsePlay,   // Weapon follow-up asking to play a Sha on the same target
};

enum class ResponseType : std::uint8_t {
    None = 0,
    PlayCard,
    UseSkill,
    RespondCard,
    Pass,
    Choose,
    Discard,
    Arrange,
    EndPlay,
    Recast,         // 重铸：将带重铸标识的手牌置入处理区/弃牌堆并摸一张牌（不视为使用）
};

struct ActionOption {
    ResponseType type = ResponseType::PlayCard;
    std::string skillId;
    std::vector<int> cardIds;
    std::vector<int> targetIds;
    std::string label;
    int cardType = -1;  // virtual card type for card-play options
    int minCards = 0;
    int maxCards = 0;
    int minTargets = 0;
    int maxTargets = 0;
};

struct ActionRequest {
    int requestId = 0;
    RequestKind kind = RequestKind::PlayAction;
    int player = -1;
    std::string title;
    std::string prompt;
    std::string skillId;   // originating skill / weapon / card key
    std::string purpose;   // AI context token
    std::string context;   // free-form context (e.g. judgement reason for Guicai)
    int source = -1;
    int target = -1;
    int cardType = -1;     // -1 = none
    int requiredCard = -1; // CardType as int
    int cardId = -1;
    int depth = 0;         // Wuxie nesting depth

    std::vector<int> cards;       // candidate card ids (in hand order unless stated otherwise)
    std::vector<int> targets;     // candidate target seats
    std::vector<int> optionCards; // parallel to options: related card / seat / enum, -1 if none

    int minCards = 0;
    int maxCards = 0;
    int minTargets = 0;
    int maxTargets = 0;
    bool canCancel = false;
    bool canEndPlay = false;

    std::vector<std::string> options;
    std::vector<ActionOption> actions;  // every legal play for PlayAction
    std::vector<ActionOption> skills;   // usable active skill buttons in PlayAction
    std::vector<ActionOption> methods;  // special response methods (bagua / hujia / jijiang)
    std::vector<int> recastable;        // PlayAction: hand card ids carrying the Recast keyword
    // 持续展示牌（如【火攻】目标亮出的手牌）：随当前请求存活，完整实体随桥接透传到结算完成。
    std::vector<Card> showcaseCards;
};

struct ActionResponse {
    ResponseType type = ResponseType::None;
    int requestId = 0;
    std::vector<int> cardIds;
    std::vector<int> targetIds;
    std::vector<int> bottomIds;  // Guanxing: cards sent to bottom in order
    std::string skillId;
    int option = -1;
};

// ---------------------------------------------------------------------------
// Read-only snapshot (AI + renderer + WASM bridge)
// ---------------------------------------------------------------------------

struct PlayerView {
    int seat = 0;
    std::string generalId;
    std::string generalName;
    std::string title;
    std::string kingdomName;
    Kingdom kingdom = Kingdom::Qun;
    Gender gender = Gender::Male;
    Role role = Role::Rebel;
    bool roleRevealed = true;
    int hp = 0;
    int maxHp = 0;
    int handCount = 0;
    bool alive = true;
    bool chained = false;  // reserved for ties (expansion)
    bool drunk = false;    // 酒（使用方法Ⅰ）标记：本回合下一张【杀】伤害基数+1
    bool turnedOver = false;  // 武将牌背面朝上：下次回合开始时翻回正面并跳过整个回合
    std::vector<CardPile> piles;       // 武将牌上的牌堆（田 / 不屈 / 化身 等）
    std::string activeHuashenGeneral; // 左慈当前选定化身武将 id
    std::string activeHuashenGeneralName;
    std::string activeHuashenSkill;   // 当前声明获得的化身技能 id
    std::string activeHuashenSkillName;
    std::vector<std::string> usedLimitedSkills;
    bool isCurrent = false;
    bool isLord = false;
    int attackRange = 1;
    std::vector<std::string> skillIds;
    std::vector<std::string> skillNames;
    std::vector<Card> hand;       // full info for AI; bridge masks for UI
    std::vector<Card> equips;
    std::vector<Card> judgeZone;
};

struct GameSnapshot {
    std::uint64_t tick = 0;
    std::uint32_t seed = 0;
    int playerCount = 0;
    int humanSeat = -1;  // 0 when one human controls the lord, -1 for all-AI
    int currentPlayer = -1;
    Phase phase = Phase::Start;
    std::string phaseName;
    int turnNumber = 0;
    bool finished = false;
    bool waiting = false;
    int winnerSide = -1;  // 0 lord side, 1 rebel side, 2 renegade
    std::string winnerText;
    int deckCount = 0;
    int discardCount = 0;
    int pendingRequestId = 0;
    int playerCountAlive = 0;
    std::vector<PlayerView> players;
    std::vector<Card> discardTop;  // up to last 6 discards for UI
    std::vector<Card> tableCards;
    std::vector<Card> revealedCards;  // Guanxing / Yiji / Wugu pool
    std::vector<Card> activeShowcase; // 当前活跃请求持续展示的实体牌（火攻展示牌等）
    std::vector<std::string> log;
};

// ---------------------------------------------------------------------------
// Streaming render events
// ---------------------------------------------------------------------------

enum class RenderEventType : std::uint8_t {
    GameStart,
    TurnStart,
    TurnEnd,
    PhaseChange,
    Draw,
    Gain,
    Discard,
    UseCard,
    RespondCard,
    Wuxie,
    Nullify,
    Damage,
    Heal,
    LoseHp,
    Dying,
    Saved,
    Death,
    Judge,
    Guicai,
    Equip,
    Skill,
    Shuffle,
    GameOver,
    Error,
    Info,
    Pindian,       // 拼点亮牌：cardIds = {发起者拼点牌, 目标拼点牌}，value/value2 = 点数
};

inline const char* renderEventTypeName(RenderEventType t) noexcept {
    switch (t) {
        case RenderEventType::GameStart: return "game_start";
        case RenderEventType::TurnStart: return "turn_start";
        case RenderEventType::TurnEnd: return "turn_end";
        case RenderEventType::PhaseChange: return "phase_change";
        case RenderEventType::Draw: return "draw";
        case RenderEventType::Gain: return "gain";
        case RenderEventType::Discard: return "discard";
        case RenderEventType::UseCard: return "use_card";
        case RenderEventType::RespondCard: return "respond_card";
        case RenderEventType::Wuxie: return "wuxie";
        case RenderEventType::Nullify: return "nullify";
        case RenderEventType::Damage: return "damage";
        case RenderEventType::Heal: return "heal";
        case RenderEventType::LoseHp: return "lose_hp";
        case RenderEventType::Dying: return "dying";
        case RenderEventType::Saved: return "saved";
        case RenderEventType::Death: return "death";
        case RenderEventType::Judge: return "judge";
        case RenderEventType::Guicai: return "guicai";
        case RenderEventType::Equip: return "equip";
        case RenderEventType::Skill: return "skill";
        case RenderEventType::Shuffle: return "shuffle";
        case RenderEventType::GameOver: return "game_over";
        case RenderEventType::Error: return "error";
        case RenderEventType::Info: return "info";
        case RenderEventType::Pindian: return "pindian";
    }
    return "info";
}

struct RenderEvent {
    RenderEventType type = RenderEventType::Info;
    int player = -1;
    int target = -1;
    int value = 0;
    int value2 = 0;
    int cardId = -1;
    int cardType = -1;
    int targetHp = 0;
    int targetMaxHp = 0;
    std::vector<int> cardIds;
    std::vector<int> targetIds;
    std::string skillId;
    std::string text;
};

class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual void onEvent(const RenderEvent& event) = 0;
};

}  // namespace sgs
