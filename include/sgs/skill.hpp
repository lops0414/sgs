#pragma once

#include "sgs/coro.hpp"
#include "sgs/interfaces.hpp"
#include "sgs/types.hpp"

#include <string>
#include <string_view>

namespace sgs {

class Engine;

enum class SkillCategory : std::uint8_t { Trigger, Active, ViewAs, Status, Lord };

enum class TriggerEvent : std::uint8_t {
    StartPhase,
    JudgeAboutTo,
    JudgeDone,
    DrawPhase,
    TargetSpecified,
    UseTrick,
    DamageDone,
    EndPhase,
    // ----- 扩展武将事件 -----
    BeforeJudgePhase,
    BeforeDrawPhase,
    BeforePlayPhase,
    BeforeDiscardPhase,
    BecomeTarget,
    ShanUsed,
    AfterDamage,
    ShaDodged,
    Death,
    DiscardPhaseEnd,
    Pindian,
};

struct TriggerContext {
    int source = -1;
    int target = -1;
    int cardId = -1;
    int cardType = -1;
    int amount = 0;
    int value = 0;
    bool flag = false;
    bool flag2 = false;
    Suit suit = Suit::None;
    std::string reason;
    std::vector<int> cardIds;
};

struct SkillDef {
    std::string id;
    std::string name;
    std::string description;
    SkillCategory category = SkillCategory::Trigger;
};

// ---------------------------------------------------------------------------
// Skill extension point.
//   Trigger  -> triggerable()/onTrigger() driven by the engine event pump
//   Active   -> activeAvailable()/onActive() driven from the PlayAction request
//   ViewAs   -> viewAs() consulted when building playable/response card sets
//   Status   -> passive/static facts queried by the engine (hasSkill)
//   Lord     -> same as Trigger/Status, only effective while the owner is lord
// ---------------------------------------------------------------------------
class ISkill {
public:
    virtual ~ISkill() = default;

    virtual const SkillDef& def() const = 0;

    virtual bool triggerable(const Engine&, int, TriggerEvent, const TriggerContext&) const { return false; }
    virtual Task<void> onTrigger(Engine&, int, TriggerEvent, TriggerContext&) { co_return; }

    // Returns a CardType cast to int, or -1 when this skill cannot view the card as requiredCard.
    virtual int viewAs(const Engine&, int, const Card&, ViewAsUse, int) const { return -1; }

    virtual bool activeAvailable(const Engine&, int) const { return false; }
    virtual Task<bool> onActive(Engine&, int, const ActionResponse&) { co_return false; }
};

class IExpansionPack {
public:
    virtual ~IExpansionPack() = default;
    virtual std::string name() const = 0;
    virtual std::string version() const { return "1.0"; }
    virtual void install(Engine& engine) const = 0;
};

}  // namespace sgs
