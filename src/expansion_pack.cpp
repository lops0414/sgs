#include "sgs/engine.hpp"

#include "sgs/packs/standard_pack.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sgs {
namespace {

using TriggerFn = std::function<bool(const Engine&, int, TriggerEvent, const TriggerContext&)>;
using TriggerRunFn = std::function<Task<void>(Engine&, int, TriggerEvent, TriggerContext&)>;
using ViewAsFn = std::function<int(const Engine&, int, const Card&, ViewAsUse, int)>;
using AvailableFn = std::function<bool(const Engine&, int)>;
using ActiveFn = std::function<Task<bool>(Engine&, int, const ActionResponse&)>;

class FnSkill final : public ISkill {
public:
    explicit FnSkill(SkillDef def) : def_(std::move(def)) {}
    FnSkill& onTrigger(TriggerFn can, TriggerRunFn run) { canTrigger_ = std::move(can); trigger_ = std::move(run); return *this; }
    FnSkill& onViewAs(ViewAsFn fn) { viewAs_ = std::move(fn); return *this; }
    FnSkill& onActive(AvailableFn avail, ActiveFn run) { available_ = std::move(avail); active_ = std::move(run); return *this; }
    const SkillDef& def() const override { return def_; }
    bool triggerable(const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) const override {
        return canTrigger_ ? canTrigger_(e, owner, ev, ctx) : false;
    }
    Task<void> onTrigger(Engine& e, int owner, TriggerEvent ev, TriggerContext& ctx) override {
        if (trigger_) co_await trigger_(e, owner, ev, ctx);
        co_return;
    }
    int viewAs(const Engine& e, int owner, const Card& c, ViewAsUse use, int required) const override {
        return viewAs_ ? viewAs_(e, owner, c, use, required) : -1;
    }
    bool activeAvailable(const Engine& e, int owner) const override { return available_ ? available_(e, owner) : false; }
    Task<bool> onActive(Engine& e, int owner, const ActionResponse& resp) override {
        co_return active_ ? co_await active_(e, owner, resp) : false;
    }
private:
    SkillDef def_;
    TriggerFn canTrigger_;
    TriggerRunFn trigger_;
    ViewAsFn viewAs_;
    AvailableFn available_;
    ActiveFn active_;
};

bool anyAliveOtherWith(const Engine& e, int owner, const std::function<bool(int)>& pred) {
    for (int t = 0; t < e.playerCount(); ++t) {
        if (t != owner && e.alive(t) && pred(t)) return true;
    }
    return false;
}

bool hasBlackCard(const Engine& e, int owner) {
    for (int id : e.player(owner).hand) {
        if (isBlack(e.effectiveSuit(owner, e.card(id)))) return true;
    }
    for (int id : e.player(owner).equips) {
        if (isBlack(e.effectiveSuit(owner, e.card(id)))) return true;
    }
    return false;
}

}  // namespace

void installExpansionContent(Engine& engine) {
    auto addTrigger = [&engine](const std::string& id, const std::string& name, const std::string& desc, SkillCategory category, TriggerFn can, TriggerRunFn run) {
        SkillDef d{id, name, desc, category};
        auto s = std::make_unique<FnSkill>(d);
        s->onTrigger(std::move(can), std::move(run));
        engine.registerSkill(std::move(s));
    };
    auto addView = [&engine](const std::string& id, const std::string& name, const std::string& desc, SkillCategory category, ViewAsFn fn) {
        SkillDef d{id, name, desc, category};
        auto s = std::make_unique<FnSkill>(d);
        s->onViewAs(std::move(fn));
        engine.registerSkill(std::move(s));
    };
    auto addActive = [&engine](const std::string& id, const std::string& name, const std::string& desc, AvailableFn avail, ActiveFn run) {
        SkillDef d{id, name, desc, SkillCategory::Active};
        auto s = std::make_unique<FnSkill>(d);
        s->onActive(std::move(avail), std::move(run));
        engine.registerSkill(std::move(s));
    };
    auto addMeta = [&engine](const std::string& id, const std::string& name, const std::string& desc, SkillCategory category) {
        SkillDef d{id, name, desc, category};
        engine.registerSkill(std::make_unique<FnSkill>(d));
    };
    auto addGeneral = [&engine](const char* id, const char* name, const char* title, Kingdom k, Gender g, int hp, std::vector<std::string> skills, const char* pack) {
        GeneralDef def;
        def.id = id; def.name = name; def.title = title; def.kingdom = k; def.gender = g; def.maxHp = hp; def.skills = std::move(skills); def.pack = pack;
        engine.registerGeneral(std::move(def));
    };

    // =====================================================================
    // Wind 风 (8)
    // =====================================================================
    if (engine.expansionEnabled(ExpansionWind)) {
        addTrigger("shensu", "神速", "你可以跳过判定阶段和摸牌阶段，视为使用一张无距离限制的【杀】；你可以跳过出牌阶段并弃置一张装备牌，视为使用一张无距离限制的【杀】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                if (!e.alive(owner)) return false;
                if (ev == TriggerEvent::BeforeJudgePhase) return e.skillUseCount(owner, "shensu1") == 0;
                if (ev == TriggerEvent::BeforePlayPhase) return e.skillUseCount(owner, "shensu2") == 0;
                return false;
            },
            [](Engine& e, int owner, TriggerEvent ev, TriggerContext&) -> Task<void> {
                co_await e.performShensu(owner, ev == TriggerEvent::BeforeJudgePhase);
                co_return;
            });

        addTrigger("jushou", "据守", "结束阶段开始时，你可以摸三张牌，然后翻面。", SkillCategory::Trigger,
            [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::EndPhase; },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                const bool yes = co_await e.askYesNo(owner, "据守", "是否摸三张牌，然后翻面？", "jushou", "jushou", owner);
                if (!e.finished() && yes && e.alive(owner)) {
                    e.drawCards(owner, 3);
                    e.flipPlayer(owner);
                    e.emitSkill(owner, "据守", e.player(owner).general.name + " 摸三张牌并翻面");
                }
                co_return;
            });

        addTrigger("liegong", "烈弓", "每当你于出牌阶段内使用【杀】指定目标后，若其手牌数不小于你的体力值或不大于你的攻击范围，你可以令其不能使用【闪】响应此【杀】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::TargetSpecified && ctx.source == owner && ctx.cardType == static_cast<int>(CardType::Sha) && ctx.target >= 0 && e.alive(ctx.target);
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int target = ctx.target;
                if (!e.alive(target)) co_return;
                const int hand = static_cast<int>(e.player(target).hand.size());
                if (hand >= e.player(owner).hp || hand <= e.attackRangeOf(owner)) {
                    ctx.flag = true;
                    e.emitSkill(owner, "烈弓", e.player(owner).general.name + " 的【烈弓】生效，令 " + e.player(target).general.name + " 不能使用【闪】");
                }
                co_return;
            });

        addTrigger("kuanggu", "狂骨", "锁定技，每当你对距离不大于1的一名角色造成伤害后，你回复等量体力。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::AfterDamage && ctx.source == owner && ctx.amount > 0 && ctx.target >= 0 && e.alive(ctx.target) && e.distance(owner, ctx.target) <= 1;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int healed = e.recover(owner, ctx.amount, owner);
                if (healed > 0) e.emitSkill(owner, "狂骨", e.player(owner).general.name + " 回复 " + std::to_string(healed) + " 点体力");
                co_return;
            });

        addMeta("tianxiang", "天香", "每当你受到伤害时，你可以弃置一张红桃手牌并选择一名其他角色，将此伤害转移给该角色，然后其摸已损失体力值的牌。", SkillCategory::Trigger);
        addMeta("hongyan", "红颜", "锁定技，你的黑桃牌视为红桃牌。", SkillCategory::Status);
        addMeta("buqu", "不屈", "锁定技，当你体力扣至0或以下时亮出牌堆顶牌置于武将牌上；点数均不同则不进入濒死，否则进入濒死；回复体力时弃置多余的不屈牌。", SkillCategory::Trigger);

        addTrigger("leiji", "雷击", "每当你使用或打出【闪】时，你可以令一名角色判定，若结果为黑桃，你对其造成2点雷电伤害。", SkillCategory::Trigger,
            [](const Engine&, int owner, TriggerEvent ev, const TriggerContext& ctx) { return ev == TriggerEvent::ShanUsed && ctx.source == owner; },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                const bool yes = co_await e.askYesNo(owner, "雷击", "是否发动【雷击】，令一名角色判定？若为黑桃，你对其造成2点雷电伤害", "leiji", "leiji", owner);
                if (e.finished() || !yes || !e.alive(owner)) co_return;
                std::vector<std::string> opts;
                std::vector<int> seats;
                for (int p = 0; p < e.playerCount(); ++p) {
                    if (!e.alive(p)) continue;
                    opts.push_back(e.player(p).general.name);
                    seats.push_back(p);
                }
                const int idx = co_await e.chooseOption(owner, "雷击", "选择令其进行判定的一名角色", opts, seats, "leiji", "leiji_target", owner, -1, -1, false);
                if (e.finished() || idx < 0 || idx >= static_cast<int>(seats.size()) || !e.alive(owner)) co_return;
                const int target = seats[static_cast<std::size_t>(idx)];
                if (!e.alive(target)) co_return;
                const JudgeResult jr = co_await e.judge(target, "雷击");
                if (e.finished() || jr.cardId < 0) co_return;
                if (jr.card.suit == Suit::Spade) {
                    e.emitSkill(owner, "雷击", "雷击判定为黑桃，" + e.player(owner).general.name + " 对 " + e.player(target).general.name + " 造成2点雷电伤害");
                    DamageInfo info;
                    info.source = owner;
                    info.cardType = -1;
                    info.nature = DamageNature::Thunder;
                    co_await e.dealDamage(target, 2, info);
                } else {
                    e.emitInfo(e.player(owner).general.name + " 的【雷击】判定不为黑桃，未造成伤害");
                }
                co_return;
            });

        addTrigger("guidao", "鬼道", "每当一名角色的判定牌生效前，你可以打出一张黑色牌替换之，并获得原判定牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::JudgeAboutTo && ctx.cardId >= 0 && hasBlackCard(e, owner);
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                int jid = ctx.cardId;
                co_await e.performGuidao(owner, jid, ctx.target, ctx.reason);
                if (jid != ctx.cardId) ctx.cardId = jid;
                co_return;
            });

        addActive("huangtian", "黄天", "主公技，其他群势力角色的出牌阶段限一次，其可以将一张【闪】或【闪电】交给你。",
            [](const Engine& e, int owner) {
                if (!e.alive(owner) || e.player(owner).general.kingdom != Kingdom::Qun || e.isLord(owner)) return false;
                if (e.hasSkill(owner, "huangtian") || e.skillUseCount(owner, "huangtian.used") > 0) return false;
                bool hasLord = false;
                for (int p = 0; p < e.playerCount(); ++p) {
                    if (p != owner && e.alive(p) && e.isLord(p) && e.hasSkill(p, "huangtian")) hasLord = true;
                }
                if (!hasLord) return false;
                for (int id : e.player(owner).hand) {
                    if (e.card(id).type == CardType::Shan || e.card(id).type == CardType::ShanDian) return true;
                }
                return false;
            },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_return co_await e.performHuangtian(owner); });

        addActive("guhuo", "蛊惑", "你可以将一张手牌背面朝上扣置，声明为一张基本牌或非延时锦囊牌；其他角色依次选择是否质疑。若无人质疑，按声明结算；若被质疑则亮出验明：为真则质疑者各失去1点体力，为假则质疑者各摸一张牌；只有红桃且为真的被质疑牌仍进行结算，否则置入弃牌堆。",
            [](const Engine& e, int owner) { return e.alive(owner) && !e.player(owner).hand.empty(); },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_await e.performGuhuo(owner); co_return true; });

        addGeneral("xiahouyuan", "夏侯渊", "疾行的猎豹", Kingdom::Wei, Gender::Male, 4, {"shensu"}, "wind");
        addGeneral("caoren", "曹仁", "大将军", Kingdom::Wei, Gender::Male, 4, {"jushou"}, "wind");
        addGeneral("huangzhong", "黄忠", "老当益壮", Kingdom::Shu, Gender::Male, 4, {"liegong"}, "wind");
        addGeneral("weiyan", "魏延", "嗜血的独狼", Kingdom::Shu, Gender::Male, 4, {"kuanggu"}, "wind");
        addGeneral("xiaoqiao", "小乔", "矫情之花", Kingdom::Wu, Gender::Female, 3, {"tianxiang", "hongyan"}, "wind");
        addGeneral("zhoutai", "周泰", "历战之躯", Kingdom::Wu, Gender::Male, 4, {"buqu"}, "wind");
        addGeneral("zhangjiao", "张角", "天公将军", Kingdom::Qun, Gender::Male, 3, {"leiji", "guidao", "huangtian"}, "wind");
        addGeneral("yuji", "于吉", "太平道人", Kingdom::Qun, Gender::Male, 3, {"guhuo"}, "wind");
    }

    // =====================================================================
    // Fire 火 (8)
    // =====================================================================
    if (engine.expansionEnabled(ExpansionFire)) {
        addActive("qiangxi", "强袭", "出牌阶段限一次，你可以失去1点体力或弃置一张武器牌，并对你攻击范围内的一名角色造成1点伤害。",
            [](const Engine& e, int owner) {
                return e.alive(owner) && e.skillUseCount(owner, "qiangxi.used") == 0 &&
                       anyAliveOtherWith(e, owner, [&](int t) { return e.inAttackRange(owner, t); });
            },
            [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> { co_return co_await e.performQiangxi(owner, resp); });

        addActive("quhu", "驱虎", "出牌阶段限一次，你可以与一名体力值大于你的角色拼点：赢后其对其攻击范围内你选择的角色造成1点伤害；没赢则其对你造成1点伤害。",
            [](const Engine& e, int owner) {
                return e.alive(owner) && e.skillUseCount(owner, "quhu.used") == 0 && !e.player(owner).hand.empty() &&
                       anyAliveOtherWith(e, owner, [&](int t) { return e.player(t).hp > e.player(owner).hp && !e.player(t).hand.empty(); });
            },
            [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> { co_return co_await e.performQuhu(owner, resp); });

        addTrigger("jieming", "节命", "每当你受到1点伤害后，你可以令一名角色将手牌补至其体力上限（至多补至5张）。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::AfterDamage && ctx.target == owner && ctx.amount > 0 && e.alive(owner);
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                for (int point = 0; point < ctx.amount && !e.finished() && e.alive(owner); ++point) {
                    std::vector<std::string> opts;
                    std::vector<int> seats;
                    for (int t = 0; t < e.playerCount(); ++t) {
                        if (!e.alive(t)) continue;
                        opts.push_back(e.player(t).general.name);
                        seats.push_back(t);
                    }
                    const int idx = co_await e.chooseOption(owner, "节命", "选择令其将手牌补至体力上限（至多5张）的一名角色", opts, seats, "jieming", "jieming_target", owner, -1, -1, true);
                    if (e.finished() || idx < 0 || idx >= static_cast<int>(seats.size())) break;
                    const int target = seats[static_cast<std::size_t>(idx)];
                    if (!e.alive(target)) continue;
                    const int cap = std::min(5, e.player(target).maxHp);
                    const int need = cap - static_cast<int>(e.player(target).hand.size());
                    if (need > 0) {
                        e.drawCards(target, need);
                        e.emitSkill(owner, "节命", e.player(target).general.name + " 将手牌补至 " + std::to_string(cap) + " 张");
                    }
                }
                co_return;
            });

        addMeta("bazhen", "八阵", "锁定技，若你的装备区里没有防具牌，你视为装备着【八卦阵】。", SkillCategory::Status);
        addView("huoji", "火计", "你可以将一张红色手牌当【火攻】使用。", SkillCategory::ViewAs,
            [](const Engine& e, int owner, const Card& c, ViewAsUse use, int) -> int {
                if (use == ViewAsUse::Play && isRed(e.effectiveSuit(owner, c)) && c.type != CardType::HuoGong) return static_cast<int>(CardType::HuoGong);
                return -1;
            });
        addView("kanpo", "看破", "你可以将一张黑色手牌当【无懈可击】使用。", SkillCategory::ViewAs,
            [](const Engine& e, int owner, const Card& c, ViewAsUse use, int required) -> int {
                if (use == ViewAsUse::Response && required == static_cast<int>(CardType::WuXieKeJi) && isBlack(e.effectiveSuit(owner, c)) && c.type != CardType::WuXieKeJi) return static_cast<int>(CardType::WuXieKeJi);
                return -1;
            });
        addView("lianhuan", "连环", "你可以将一张梅花手牌当【铁索连环】使用；你能重铸梅花手牌。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse use, int) -> int {
                if (use == ViewAsUse::Play && c.suit == Suit::Club && c.type != CardType::TieSuo) return static_cast<int>(CardType::TieSuo);
                return -1;
            });
        addMeta("niepan", "涅槃", "限定技，当你处于濒死状态时，你可以弃置你区域里的所有牌，复原武将牌，摸三张牌，将体力回复至3点。", SkillCategory::Trigger);

        addActive("tianyi", "天义", "出牌阶段限一次，你可以与一名角色拼点：赢后本回合出【杀】无距离限制、可多使用一张且可多指定一个目标；没赢本回合不能使用【杀】。",
            [](const Engine& e, int owner) {
                return e.alive(owner) && e.skillUseCount(owner, "tianyi.used") == 0 && !e.player(owner).hand.empty() &&
                       anyAliveOtherWith(e, owner, [&](int t) { return !e.player(t).hand.empty(); });
            },
            [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> { co_return co_await e.performTianyi(owner, resp); });

        addTrigger("mengjin", "猛进", "每当你使用的【杀】被目标角色使用的【闪】抵消时，你可以弃置其一张牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::ShaDodged && ctx.source == owner && ctx.target >= 0 && e.alive(ctx.target) && e.cardCountInZones(ctx.target) > 0;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int target = ctx.target;
                const bool yes = co_await e.askYesNo(owner, "猛进", "是否弃置 " + e.player(target).general.name + " 的一张牌？", "mengjin", "mengjin", owner, target);
                if (e.finished() || !yes || !e.alive(owner) || !e.alive(target) || e.cardCountInZones(target) == 0) co_return;
                const int picked = co_await e.chooseCardFromPlayer(owner, target, "猛进", "mengjin", "mengjin");
                if (!e.finished() && picked >= 0 && e.alive(target)) {
                    e.discardZoneCard(target, picked, "猛进");
                    e.emitSkill(owner, "猛进", e.player(owner).general.name + " 弃置了 " + e.player(target).general.name + " 的一张牌");
                }
                co_return;
            });

        addActive("luanji", "乱击", "你可以将两张花色相同的手牌当【万箭齐发】使用。",
            [](const Engine& e, int owner) {
                if (!e.alive(owner)) return false;
                const auto& hand = e.player(owner).hand;
                for (std::size_t i = 0; i < hand.size(); ++i) {
                    for (std::size_t j = i + 1; j < hand.size(); ++j) {
                        if (e.effectiveSuit(owner, e.card(hand[i])) == e.effectiveSuit(owner, e.card(hand[j]))) return true;
                    }
                }
                return false;
            },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_return co_await e.performLuanji(owner); });

        addMeta("xueyi", "血裔", "主公技，锁定技，每有一名其他群雄角色，你的手牌上限+2。", SkillCategory::Lord);

        {
            SkillDef d{"shuangxiong", "双雄", "摸牌阶段，你可以放弃摸牌改为判定并获得判定牌；本回合你可以将一张与此判定牌颜色不同的手牌当【决斗】使用。", SkillCategory::ViewAs};
            auto s = std::make_unique<FnSkill>(d);
            s->onTrigger(
                [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::DrawPhase; },
                [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                    const bool yes = co_await e.askYesNo(owner, "双雄", "是否放弃摸牌，改为判定并获得判定牌，本回合可将异色手牌当【决斗】使用？", "shuangxiong", "shuangxiong", owner);
                    if (e.finished() || !yes || !e.alive(owner)) co_return;
                    ctx.flag = true;
                    const JudgeResult jr = co_await e.judgeInternal(owner, "双雄", false);
                    if (e.finished() || jr.cardId < 0) co_return;
                    e.player(owner).shuangxiongColor = isRed(jr.card.suit) ? 1 : 0;
                    if (e.gainTableCard(owner, jr.cardId)) {
                        e.emitSkill(owner, "双雄", e.player(owner).general.name + " 获得判定牌 " + e.cardLabel(jr.cardId) + "，本回合可用异色手牌当【决斗】使用");
                    }
                    co_return;
                });
            s->onViewAs([](const Engine& e, int owner, const Card& c, ViewAsUse use, int) -> int {
                if (use != ViewAsUse::Play) return -1;
                const int color = e.player(owner).shuangxiongColor;
                if (color < 0 || c.type == CardType::JueDou) return -1;
                const bool cardRed = isRed(e.effectiveSuit(owner, c));
                if ((color == 1 && !cardRed) || (color == 0 && cardRed)) return static_cast<int>(CardType::JueDou);
                return -1;
            });
            engine.registerSkill(std::move(s));
        }

        addGeneral("dianwei", "典韦", "古之恶来", Kingdom::Wei, Gender::Male, 4, {"qiangxi"}, "fire");
        addGeneral("xunyu", "荀彧", "王佐之才", Kingdom::Wei, Gender::Male, 3, {"quhu", "jieming"}, "fire");
        addGeneral("wolong", "卧龙诸葛亮", "卧龙", Kingdom::Shu, Gender::Male, 3, {"bazhen", "huoji", "kanpo"}, "fire");
        addGeneral("pangtong", "庞统", "凤雏", Kingdom::Shu, Gender::Male, 3, {"lianhuan", "niepan"}, "fire");
        addGeneral("taishici", "太史慈", "笃烈之士", Kingdom::Wu, Gender::Male, 4, {"tianyi"}, "fire");
        addGeneral("pangde", "庞德", "人马一体", Kingdom::Qun, Gender::Male, 4, {"mashu", "mengjin"}, "fire");
        addGeneral("yuanshao", "袁绍", "高贵的名门", Kingdom::Qun, Gender::Male, 4, {"luanji", "xueyi"}, "fire");
        addGeneral("yanliangwenchou", "颜良文丑", "虎狼兄弟", Kingdom::Qun, Gender::Male, 4, {"shuangxiong"}, "fire");
    }


    // =====================================================================
    // Forest 林 (8)
    // =====================================================================
    if (engine.expansionEnabled(ExpansionForest)) {
        addView("duanliang", "断粮", "你可以将一张黑色基本牌或黑色装备牌当【兵粮寸断】使用；你使用【兵粮寸断】的距离限制为2。", SkillCategory::ViewAs,
            [](const Engine& e, int owner, const Card& c, ViewAsUse use, int) -> int {
                if (use != ViewAsUse::Play) return -1;
                if (!isBlack(e.effectiveSuit(owner, c))) return -1;
                if (c.type == CardType::BingLiang) return -1;
                const CardCategory cat = cardCategory(c.type);
                if (cat == CardCategory::Basic || cat == CardCategory::Weapon || cat == CardCategory::Armor ||
                    cat == CardCategory::OffensiveHorse || cat == CardCategory::DefensiveHorse) return static_cast<int>(CardType::BingLiang);
                return -1;
            });

        addTrigger("xingshang", "行殇", "每当其他角色死亡时，你可以获得其所有牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::Death && ctx.target >= 0 && ctx.target != owner && e.alive(owner) && e.cardCountInZones(ctx.target) > 0;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int dead = ctx.target;
                const bool yes = co_await e.askYesNo(owner, "行殇", "是否发动【行殇】，获得阵亡角色 " + e.player(dead).general.name + " 的所有牌？", "xingshang", "xingshang", owner, dead);
                if (!e.finished() && yes && e.alive(owner)) {
                    if (e.takeAllCards(owner, dead)) e.emitSkill(owner, "行殇", e.player(owner).general.name + " 获得了 " + e.player(dead).general.name + " 的所有牌");
                }
                co_return;
            });

        addTrigger("fangzhu", "放逐", "每当你受到伤害后，你可以令一名其他角色摸X张牌（X为你已损失的体力值），然后其翻面。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::AfterDamage && ctx.target == owner && ctx.amount > 0 && e.alive(owner) && anyAliveOtherWith(e, owner, [](int) { return true; });
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const bool yes = co_await e.askYesNo(owner, "放逐", "是否发动【放逐】，令一名其他角色摸牌并翻面？", "fangzhu", "fangzhu", owner);
                if (e.finished() || !yes || !e.alive(owner)) co_return;
                std::vector<std::string> opts;
                std::vector<int> seats;
                for (int t = 0; t < e.playerCount(); ++t) {
                    if (t == owner || !e.alive(t)) continue;
                    opts.push_back(e.player(t).general.name);
                    seats.push_back(t);
                }
                if (seats.empty()) co_return;
                const int idx = co_await e.chooseOption(owner, "放逐", "选择令其摸牌并翻面的其他角色", opts, seats, "fangzhu", "fangzhu_target", owner, ctx.source, -1, false);
                if (e.finished() || idx < 0 || idx >= static_cast<int>(seats.size()) || !e.alive(owner)) co_return;
                const int target = seats[static_cast<std::size_t>(idx)];
                if (!e.alive(target)) co_return;
                const int lost = std::max(0, e.player(owner).maxHp - e.player(owner).hp);
                if (lost > 0) e.drawCards(target, lost);
                e.flipPlayer(target);
                e.emitSkill(owner, "放逐", e.player(target).general.name + (lost > 0 ? " 摸" + std::to_string(lost) + "张牌并翻面" : " 翻面"));
                co_return;
            });

        addMeta("songwei", "颂威", "主公技，每当其他魏势力角色的黑色判定牌生效后，其可以令你摸一张牌。", SkillCategory::Lord);
        addMeta("huoshou", "祸首", "锁定技，【南蛮入侵】对你无效；你是其他角色使用的【南蛮入侵】的伤害来源。", SkillCategory::Status);

        addTrigger("zaiqi", "再起", "摸牌阶段，若你已受伤，你可以放弃摸牌，亮出牌堆顶X张牌（X为你已损失的体力值），红桃牌回复体力，其余牌获得。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return ev == TriggerEvent::DrawPhase && e.alive(owner) && e.player(owner).hp < e.player(owner).maxHp;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                if (co_await e.performZaiqi(owner)) ctx.flag = true;
                co_return;
            });

        addMeta("juxiang", "巨象", "锁定技，【南蛮入侵】对你无效；其他角色使用的【南蛮入侵】结算完毕后，你获得之。", SkillCategory::Status);

        addTrigger("lieren", "烈刃", "每当你使用【杀】造成伤害后，你可以与目标角色拼点，若你赢，你获得其一张牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                const bool sha = ctx.cardType >= 0 && ctx.cardType < static_cast<int>(CardType::Count) && isShaType(static_cast<CardType>(ctx.cardType));
                return ev == TriggerEvent::AfterDamage && ctx.source == owner && sha && ctx.amount > 0 && ctx.target >= 0 && ctx.target != owner &&
                       e.alive(ctx.target) && !e.player(owner).hand.empty() && !e.player(ctx.target).hand.empty();
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int target = ctx.target;
                const bool yes = co_await e.askYesNo(owner, "烈刃", "是否与 " + e.player(target).general.name + " 拼点？若赢，获得其一张牌", "lieren", "lieren", owner, target);
                if (e.finished() || !yes || !e.alive(owner) || !e.alive(target)) co_return;
                if (e.player(owner).hand.empty() || e.player(target).hand.empty()) co_return;
                const PindianResult pr = co_await e.performPindian(owner, target);
                if (e.finished() || !pr.ok) co_return;
                if (pr.initiatorWon && e.alive(owner) && e.alive(target) && e.cardCountInZones(target) > 0) {
                    const int picked = co_await e.chooseCardFromPlayer(owner, target, "烈刃", "lieren", "lieren");
                    if (!e.finished() && picked >= 0 && e.alive(owner) && e.alive(target)) {
                        if (e.gainCard(owner, target, picked)) e.emitSkill(owner, "烈刃", e.player(owner).general.name + " 拼点赢，获得 " + e.player(target).general.name + " 的一张牌");
                    }
                }
                co_return;
            });

        addTrigger("yinghun", "英魂", "准备阶段开始时，若你已受伤，你可以选择一名其他角色：令其摸X张牌然后弃置1张牌，或令其摸1张牌然后弃置X张牌（X为你已损失的体力值）。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return ev == TriggerEvent::StartPhase && e.alive(owner) && e.player(owner).hp < e.player(owner).maxHp;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                co_await e.performYinghun(owner);
                co_return;
            });

        addTrigger("haoshi", "好施", "摸牌阶段，你可以多摸两张牌；然后若你的手牌数大于5，你将一半的手牌交给一名手牌数最少的其他角色。", SkillCategory::Trigger,
            [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::DrawPhase; },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const bool yes = co_await e.askYesNo(owner, "好施", "是否发动【好施】，额外多摸两张牌？若手牌大于5，须将一半交给手牌最少的其他角色", "haoshi", "haoshi", owner);
                if (e.finished() || !yes || !e.alive(owner)) co_return;
                ctx.flag = true;
                e.drawCards(owner, 4);
                if (e.finished() || !e.alive(owner) || static_cast<int>(e.player(owner).hand.size()) <= 5) co_return;
                int minHand = 1000000;
                std::vector<int> mins;
                for (int t = 0; t < e.playerCount(); ++t) {
                    if (t == owner || !e.alive(t)) continue;
                    const int hc = static_cast<int>(e.player(t).hand.size());
                    if (hc < minHand) { minHand = hc; mins.clear(); mins.push_back(t); }
                    else if (hc == minHand) mins.push_back(t);
                }
                if (mins.empty()) co_return;
                int receiver = mins.front();
                if (mins.size() > 1) {
                    std::vector<std::string> opts;
                    for (int t : mins) opts.push_back(e.player(t).general.name);
                    const int idx = co_await e.chooseOption(owner, "好施", "选择手牌数最少的其他角色作为交给目标", opts, mins, "haoshi", "haoshi_target", owner, -1, -1, false);
                    if (e.finished() || idx < 0 || idx >= static_cast<int>(mins.size())) co_return;
                    receiver = mins[static_cast<std::size_t>(idx)];
                }
                if (!e.alive(receiver)) co_return;
                const int give = static_cast<int>(e.player(owner).hand.size()) / 2;
                ActionRequest req;
                req.kind = RequestKind::ChooseCards;
                req.player = owner;
                req.title = "好施";
                req.prompt = "请选择 " + std::to_string(give) + " 张手牌交给 " + e.player(receiver).general.name;
                req.skillId = "haoshi";
                req.purpose = "haoshi_give";
                req.source = owner;
                req.target = receiver;
                req.cards = e.player(owner).hand;
                req.minCards = give;
                req.maxCards = give;
                req.canCancel = false;
                while (!e.finished() && e.alive(owner) && static_cast<int>(e.player(owner).hand.size()) >= give) {
                    const ActionResponse r = co_await e.request(req);
                    if (e.finished()) co_return;
                    if (static_cast<int>(r.cardIds.size()) != give) {
                        e.emitInfo("好施：请选择 " + std::to_string(give) + " 张手牌");
                        continue;
                    }
                    bool ok = true;
                    std::vector<int> picked;
                    for (int id : r.cardIds) {
                        if (!e.isInHand(owner, id) || std::find(picked.begin(), picked.end(), id) != picked.end()) { ok = false; break; }
                        picked.push_back(id);
                    }
                    if (!ok) { e.emitInfo("好施：手牌选择不合法，请重新选择"); continue; }
                    e.transferHandCards(owner, receiver, picked);
                    e.emitSkill(owner, "好施", e.player(owner).general.name + " 将 " + std::to_string(give) + " 张手牌交给了 " + e.player(receiver).general.name);
                    break;
                }
                co_return;
            });

        addActive("dimeng", "缔盟", "出牌阶段限一次，你可以选择两名其他角色并弃置等于其手牌数之差的牌，令两名角色交换手牌。",
            [](const Engine& e, int owner) { return e.alive(owner) && e.skillUseCount(owner, "dimeng.used") == 0 && e.aliveCount() >= 3; },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_return co_await e.performDimeng(owner); });

        addView("jiuchi", "酒池", "你可以将一张黑桃手牌当【酒】使用。", SkillCategory::ViewAs,
            [](const Engine& e, int owner, const Card& c, ViewAsUse use, int required) -> int {
                if (c.type == CardType::Jiu) return -1;
                if (!isRed(e.effectiveSuit(owner, c)) && e.effectiveSuit(owner, c) == Suit::Spade) {
                    if (use == ViewAsUse::Play) return static_cast<int>(CardType::Jiu);
                    if (use == ViewAsUse::Response && required == static_cast<int>(CardType::Jiu)) return static_cast<int>(CardType::Jiu);
                }
                return -1;
            });

        addMeta("roulin", "肉林", "锁定技，你对女性角色使用【杀】或女性角色对你使用【杀】时，其需依次使用两张【闪】才能抵消。", SkillCategory::Status);
        addTrigger("benghuai", "崩坏", "锁定技，结束阶段开始时，若你的体力值不是全场最少，你选择失去1点体力或减1点体力上限。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                if (ev != TriggerEvent::EndPhase || !e.alive(owner)) return false;
                for (int p = 0; p < e.playerCount(); ++p) {
                    if (p != owner && e.alive(p) && e.player(p).hp < e.player(owner).hp) return true;
                }
                return false;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                const int choice = co_await e.chooseOption(owner, "崩坏", "你的体力值不是全场最少：请选择失去1点体力，或减1点体力上限",
                                                            {"失去1点体力", "减1点体力上限"}, {-1, -1}, "benghuai", "benghuai_choice", owner, -1, -1, false);
                if (e.finished() || !e.alive(owner)) co_return;
                if (choice == 0) {
                    e.emitSkill(owner, "崩坏", e.player(owner).general.name + " 选择失去1点体力");
                    co_await e.loseHp(owner, 1);
                } else {
                    e.emitSkill(owner, "崩坏", e.player(owner).general.name + " 选择减1点体力上限");
                    e.changeMaxHp(owner, -1);
                }
                co_return;
            });

        addTrigger("baonue", "暴虐", "主公技，其他群雄角色造成伤害后，你可以进行判定，若为黑桃，你回复1点体力。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::AfterDamage && e.isLord(owner) && e.alive(owner) && ctx.source >= 0 && ctx.source != owner &&
                       e.alive(ctx.source) && e.player(ctx.source).general.kingdom == Kingdom::Qun;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                const bool yes = co_await e.askYesNo(owner, "暴虐", "其他群雄角色造成伤害后，是否发动【暴虐】进行判定？若为黑桃，回复1点体力", "baonue", "baonue", owner);
                if (e.finished() || !yes || !e.alive(owner)) co_return;
                const JudgeResult jr = co_await e.judge(owner, "暴虐");
                if (e.finished() || jr.cardId < 0) co_return;
                if (jr.card.suit == Suit::Spade) {
                    e.recover(owner, 1, owner);
                    e.emitSkill(owner, "暴虐", "暴虐判定为黑桃，" + e.player(owner).general.name + " 回复1点体力");
                }
                co_return;
            });

        addMeta("wansha", "完杀", "锁定技，你的回合内，除处于濒死状态的角色本人外，其他角色不能使用【桃】。", SkillCategory::Status);
        addActive("luanwu", "乱武", "限定技，出牌阶段，你可以令所有其他角色依次选择对与其距离最近的一名角色使用【杀】，否则失去1点体力。",
            [](const Engine& e, int owner) { return e.alive(owner) && !e.isLimitedUsed(owner, "luanwu"); },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_return co_await e.performLuanwu(owner); });
        addMeta("weimu", "帷幕", "锁定技，你不是黑色锦囊牌的合法目标。", SkillCategory::Status);

        addGeneral("xuhuang", "徐晃", "周亚夫之风", Kingdom::Wei, Gender::Male, 4, {"duanliang"}, "forest");
        addGeneral("caopi", "曹丕", "霸业的继承者", Kingdom::Wei, Gender::Male, 3, {"xingshang", "fangzhu", "songwei"}, "forest");
        addGeneral("menghuo", "孟获", "南蛮王", Kingdom::Shu, Gender::Male, 4, {"huoshou", "zaiqi"}, "forest");
        addGeneral("zhurong", "祝融", "野性的女王", Kingdom::Shu, Gender::Female, 4, {"juxiang", "lieren"}, "forest");
        addGeneral("sunjian", "孙坚", "武烈帝", Kingdom::Wu, Gender::Male, 4, {"yinghun"}, "forest");
        addGeneral("lusu", "鲁肃", "独断的外交家", Kingdom::Wu, Gender::Male, 3, {"haoshi", "dimeng"}, "forest");
        addGeneral("dongzhuo", "董卓", "魔王", Kingdom::Qun, Gender::Male, 8, {"jiuchi", "roulin", "benghuai", "baonue"}, "forest");
        addGeneral("jiaxu", "贾诩", "冷酷的毒士", Kingdom::Qun, Gender::Male, 3, {"wansha", "luanwu", "weimu"}, "forest");
    }


    // =====================================================================
    // Mountain 山 (8)
    // =====================================================================
    if (engine.expansionEnabled(ExpansionMountain)) {
        addTrigger("qiaobian", "巧变", "你可以弃置一张手牌跳过一个阶段（准备和结束阶段除外）；若跳过摸牌阶段，可获得至多两名其他角色各一张手牌；若跳过出牌阶段，可移动场上一张装备牌或判定牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                if (!e.alive(owner) || e.player(owner).hand.empty()) return false;
                return ev == TriggerEvent::BeforeJudgePhase || ev == TriggerEvent::BeforeDrawPhase ||
                       ev == TriggerEvent::BeforePlayPhase || ev == TriggerEvent::BeforeDiscardPhase;
            },
            [](Engine& e, int owner, TriggerEvent ev, TriggerContext&) -> Task<void> {
                std::string phaseText = "判定阶段";
                Phase ph = Phase::Judge;
                if (ev == TriggerEvent::BeforeDrawPhase) { phaseText = "摸牌阶段"; ph = Phase::Draw; }
                else if (ev == TriggerEvent::BeforePlayPhase) { phaseText = "出牌阶段"; ph = Phase::Play; }
                else if (ev == TriggerEvent::BeforeDiscardPhase) { phaseText = "弃牌阶段"; ph = Phase::Discard; }
                const bool yes = co_await e.askYesNo(owner, "巧变", "是否弃置一张手牌以跳过" + phaseText + "？", "qiaobian", "qiaobian_ask", owner);
                if (e.finished() || !yes || !e.alive(owner) || e.player(owner).hand.empty()) co_return;
                ActionRequest req;
                req.kind = RequestKind::ChooseCards;
                req.player = owner;
                req.title = "巧变";
                req.prompt = "弃置一张手牌以跳过" + phaseText;
                req.skillId = "qiaobian";
                req.purpose = "qiaobian_cost";
                req.cards = e.player(owner).hand;
                req.minCards = 1;
                req.maxCards = 1;
                req.canCancel = true;
                int discardId = -1;
                while (!e.finished() && e.alive(owner)) {
                    const ActionResponse r = co_await e.request(req);
                    if (e.finished()) co_return;
                    if (r.type == ResponseType::Pass) co_return;
                    if ((r.type == ResponseType::Choose || r.type == ResponseType::Discard || r.type == ResponseType::RespondCard) &&
                        r.cardIds.size() == 1 && e.isInHand(owner, r.cardIds[0])) {
                        discardId = r.cardIds[0];
                        break;
                    }
                    e.emitInfo("巧变：请选择一张手牌或取消");
                }
                if (discardId < 0 || !e.alive(owner)) co_return;
                e.discardHandCards(owner, {discardId}, "巧变");
                e.markPhaseSkipped(owner, ph);
                e.emitSkill(owner, "巧变", e.player(owner).general.name + " 弃置 " + e.cardLabel(discardId) + "，跳过" + phaseText);
                if (ev == TriggerEvent::BeforeDrawPhase) co_await e.performQiaobianDraw(owner);
                else if (ev == TriggerEvent::BeforePlayPhase) co_await e.performQiaobianPlay(owner);
                co_return;
            });

        addMeta("tuntian", "屯田", "每当你于回合外失去牌后，你可以进行判定，若不为红桃，将判定牌置于武将牌上称为“田”；每张“田”令你与其他角色的距离-1。", SkillCategory::Status);

        addTrigger("zaoxian", "凿险", "觉醒技，准备阶段开始时，若“田”数不小于3，你减1点体力上限，然后获得【急袭】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return ev == TriggerEvent::StartPhase && e.alive(owner) && !e.isLimitedUsed(owner, "zaoxian") && e.pileCount(owner, "田") >= 3;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                e.markLimitedUsed(owner, "zaoxian");
                e.changeMaxHp(owner, -1);
                e.addPlayerSkill(owner, "jixi");
                e.emitSkill(owner, "凿险", e.player(owner).general.name + " 觉醒：减1点体力上限并获得【急袭】");
                co_return;
            });

        addActive("jixi", "急袭", "你可以将一张“田”当【顺手牵羊】使用。",
            [](const Engine& e, int owner) {
                if (!e.alive(owner) || !e.hasSkill(owner, "jixi") || e.pileCards(owner, "田").empty()) return false;
                return anyAliveOtherWith(e, owner, [&](int t) {
                    return e.cardCountInZones(t) > 0 && !e.hasSkill(t, "qianxun") && e.distance(owner, t) <= 1;
                });
            },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> {
                co_await e.performJixi(owner);
                co_return true;
            });

        addActive("tiaoxin", "挑衅", "出牌阶段限一次，你可以令一名攻击范围内含有你的角色选择是否对你使用【杀】，否则你弃置其一张牌。",
            [](const Engine& e, int owner) {
                return e.alive(owner) && e.skillUseCount(owner, "tiaoxin.used") == 0 &&
                       anyAliveOtherWith(e, owner, [&](int t) { return e.inAttackRange(t, owner); });
            },
            [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> { co_return co_await e.performTiaoxin(owner, resp); });

        addTrigger("zhiji", "志继", "觉醒技，准备阶段开始时，若你没有手牌，你选择回复1点体力或摸两张牌，然后减1点体力上限并获得【观星】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return ev == TriggerEvent::StartPhase && e.alive(owner) && !e.isLimitedUsed(owner, "zhiji") && e.player(owner).hand.empty();
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                const int choice = co_await e.chooseOption(owner, "志继", "觉醒：请选择回复1点体力或摸两张牌，然后减1点体力上限并获得【观星】",
                                                            {"回复1点体力", "摸两张牌"}, {-1, -1}, "zhiji", "zhiji_choice", owner, -1, -1, false);
                if (e.finished() || !e.alive(owner)) co_return;
                e.markLimitedUsed(owner, "zhiji");
                if (choice == 0) e.recover(owner, 1, owner);
                else e.drawCards(owner, 2);
                e.changeMaxHp(owner, -1);
                e.addPlayerSkill(owner, "guanxing");
                e.emitSkill(owner, "志继", e.player(owner).general.name + " 觉醒：减1点体力上限并获得【观星】");
                co_return;
            });

        addMeta("xiangle", "享乐", "锁定技，每当你成为其他角色使用【杀】的目标时，其须弃置一张基本牌，否则此【杀】对你无效。", SkillCategory::Status);

        addActive("fangquan", "放权", "你可以跳过出牌阶段；若如此做，此回合结束时，你可以弃置一张手牌并令一名其他角色获得一个额外的回合。",
            [](const Engine& e, int owner) { return e.alive(owner) && e.phase() == Phase::Play; },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> {
                e.skipPlayByFangquan(owner);
                co_return true;
            });

        addTrigger("ruoyu", "若愚", "主公技，觉醒技，准备阶段开始时，若你的体力值为全场最少，你加1点体力上限，回复1点体力，并获得【激将】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                if (ev != TriggerEvent::StartPhase || !e.alive(owner) || !e.isLord(owner) || e.isLimitedUsed(owner, "ruoyu")) return false;
                for (int p = 0; p < e.playerCount(); ++p) {
                    if (p != owner && e.alive(p) && e.player(p).hp < e.player(owner).hp) return false;
                }
                return true;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                e.markLimitedUsed(owner, "ruoyu");
                e.changeMaxHp(owner, 1);
                e.recover(owner, 1, owner);
                e.addPlayerSkill(owner, "jijiang");
                e.emitSkill(owner, "若愚", e.player(owner).general.name + " 觉醒：加1点体力上限，回复1点体力，获得【激将】");
                co_return;
            });

        addTrigger("jiang", "激昂", "每当你使用或成为红色【杀】或【决斗】的目标后，你可以摸一张牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                if (!e.alive(owner)) return false;
                const bool redCard = isRed(ctx.suit);
                const bool isSha = ctx.cardType == static_cast<int>(CardType::Sha);
                const bool isDuel = ctx.cardType == static_cast<int>(CardType::JueDou);
                if (!(isSha || isDuel) || !redCard) return false;
                if (ev == TriggerEvent::TargetSpecified && ctx.source == owner) return true;
                if (ev == TriggerEvent::BecomeTarget && ctx.target == owner) return true;
                return false;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                e.drawCards(owner, 1);
                e.emitSkill(owner, "激昂", e.player(owner).general.name + " 摸一张牌");
                co_return;
            });

        addTrigger("hunzi", "魂姿", "觉醒技，准备阶段开始时，若你的体力值为1，你减1点体力上限，然后获得【英姿】和【英魂】。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return ev == TriggerEvent::StartPhase && e.alive(owner) && !e.isLimitedUsed(owner, "hunzi") && e.player(owner).hp == 1;
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
                e.markLimitedUsed(owner, "hunzi");
                e.changeMaxHp(owner, -1);
                e.addPlayerSkill(owner, "yingzi");
                e.addPlayerSkill(owner, "yinghun");
                e.emitSkill(owner, "魂姿", e.player(owner).general.name + " 觉醒：减1点体力上限并获得【英姿】和【英魂】");
                co_return;
            });

        addActive("zhiba", "制霸", "主公技，其他吴势力角色的出牌阶段限一次，其可以与你拼点；若你已觉醒，你可以拒绝；当其没赢后，你可以获得两张拼点的牌。",
            [](const Engine& e, int owner) {
                if (!e.alive(owner) || e.hasSkill(owner, "zhiba") || e.player(owner).general.kingdom != Kingdom::Wu) return false;
                if (e.skillUseCount(owner, "zhiba.used") > 0 || e.player(owner).hand.empty()) return false;
                for (int p = 0; p < e.playerCount(); ++p) {
                    if (p != owner && e.alive(p) && e.isLord(p) && e.hasSkill(p, "zhiba") && !e.player(p).hand.empty()) return true;
                }
                return false;
            },
            [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> { co_return co_await e.performZhiba(owner, resp); });

        addActive("zhijian", "直谏", "出牌阶段，你可以将手牌区里的一张装备牌置入一名其他角色的装备区，然后摸一张牌。",
            [](const Engine& e, int owner) {
                if (!e.alive(owner) || e.aliveCount() < 2) return false;
                for (int id : e.player(owner).hand) if (isEquipment(e.card(id).type)) return true;
                return false;
            },
            [](Engine& e, int owner, const ActionResponse&) -> Task<bool> { co_return co_await e.performZhijian(owner); });

        addTrigger("guzheng", "固政", "其他角色的弃牌阶段结束时，你可以将其中一张其于此阶段弃置的手牌交还给他，若如此做，你获得其余于此阶段因弃置进入弃牌堆的牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::DiscardPhaseEnd && ctx.target >= 0 && ctx.target != owner && e.alive(owner) && e.alive(ctx.target) && !ctx.cardIds.empty();
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int other = ctx.target;
                const std::vector<int> ids = ctx.cardIds;
                std::vector<std::string> opts;
                for (int id : ids) opts.push_back(e.cardLabel(id));
                const int idx = co_await e.chooseOption(owner, "固政", "是否将 " + e.player(other).general.name + " 弃置的一张牌交还给他？然后你获得其余弃牌",
                                                        opts, std::vector<int>(opts.size(), -1), "guzheng", "guzheng_pick", owner, other, -1, true);
                if (e.finished() || !e.alive(owner) || idx < 0 || idx >= static_cast<int>(ids.size())) co_return;
                const int returned = ids[static_cast<std::size_t>(idx)];
                const bool gave = e.gainDiscardCard(other, returned);
                int gained = 0;
                for (int id : ids) {
                    if (id == returned) continue;
                    if (e.gainDiscardCard(owner, id)) ++gained;
                }
                e.emitSkill(owner, "固政", e.player(owner).general.name + (gave ? " 将一张牌交还 " + e.player(other).general.name : "") + "，并获得其余 " + std::to_string(gained) + " 张弃牌");
                co_return;
            });

        addTrigger("huashen", "化身", "回合开始时和结束后，你可以更换化身牌并声明其一项非主公/非限定/非觉醒技能。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
                return (ev == TriggerEvent::StartPhase || ev == TriggerEvent::EndPhase) && e.alive(owner) && !e.pileLabels(owner, "化身").empty();
            },
            [](Engine& e, int owner, TriggerEvent ev, TriggerContext&) -> Task<void> {
                co_await e.performHuashen(owner, ev == TriggerEvent::StartPhase);
                co_return;
            });

        addTrigger("xinsheng", "新生", "每当你受到1点伤害后，你可以获得一张新的化身牌。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                return ev == TriggerEvent::AfterDamage && ctx.target == owner && ctx.amount > 0 && e.alive(owner);
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                std::vector<std::string> existing = e.pileLabels(owner, "化身");
                int added = 0;
                for (int point = 0; point < ctx.amount; ++point) {
                    std::vector<std::string> pool;
                    for (const GeneralDef& g : e.generalDefs()) {
                        if (g.id == "zuoci" || g.id == e.player(owner).generalId) continue;
                        bool used = std::find(existing.begin(), existing.end(), g.id) != existing.end();
                        if (!used) {
                            for (int p = 0; p < e.playerCount(); ++p) if (e.player(p).generalId == g.id) used = true;
                        }
                        if (!used) pool.push_back(g.id);
                    }
                    if (pool.empty()) break;
                    const std::string& pick = pool[0];
                    existing.push_back(pick);
                    e.addPileLabel(owner, "化身", pick, false);
                    ++added;
                }
                if (added > 0) e.emitSkill(owner, "新生", e.player(owner).general.name + " 获得 " + std::to_string(added) + " 张化身牌");
                co_return;
            });

        addTrigger("beige", "悲歌", "每当一名角色受到【杀】造成的伤害后，若其存活，你可以弃置一张牌并令其判定：红桃回复1点体力；方块摸两张牌；梅花伤害来源弃置两张牌；黑桃伤害来源翻面。", SkillCategory::Trigger,
            [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) {
                const bool sha = ctx.cardType >= 0 && ctx.cardType < static_cast<int>(CardType::Count) && isShaType(static_cast<CardType>(ctx.cardType));
                return ev == TriggerEvent::AfterDamage && e.alive(owner) && sha && ctx.amount > 0 && ctx.target >= 0 && e.alive(ctx.target) &&
                       !e.player(owner).hand.empty();
            },
            [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
                const int target = ctx.target;
                const int source = ctx.source;
                const bool yes = co_await e.askYesNo(owner, "悲歌", "是否发动【悲歌】，弃置一张牌令 " + e.player(target).general.name + " 判定？", "beige", "beige", owner, target);
                if (e.finished() || !yes || !e.alive(owner)) co_return;
                const std::vector<int> cost = co_await e.askDiscard(owner, 1, "悲歌", "弃置一张手牌作为悲歌代价", "beige", "beige_cost", false, true);
                if (e.finished() || cost.size() != 1 || !e.alive(owner) || !e.alive(target)) co_return;
                const JudgeResult jr = co_await e.judge(target, "悲歌");
                if (e.finished() || jr.cardId < 0 || !e.alive(owner) || !e.alive(target)) co_return;
                const Suit s = jr.card.suit;
                if (s == Suit::Heart) {
                    e.recover(target, 1, owner);
                    e.emitSkill(owner, "悲歌", "悲歌判定红桃，" + e.player(target).general.name + " 回复1点体力");
                } else if (s == Suit::Diamond) {
                    e.drawCards(target, 2);
                    e.emitSkill(owner, "悲歌", "悲歌判定方块，" + e.player(target).general.name + " 摸两张牌");
                } else if (s == Suit::Club) {
                    if (source >= 0 && source != target && e.alive(source)) {
                        const int avail = static_cast<int>(e.player(source).hand.size() + e.player(source).equips.size());
                        const int n = std::min(2, avail);
                        if (n > 0) co_await e.askDiscard(source, n, "悲歌", "悲歌：请弃置 " + std::to_string(n) + " 张牌", "beige", "beige_discard", true, false);
                    }
                    e.emitSkill(owner, "悲歌", "悲歌判定梅花，伤害来源弃置牌");
                } else if (s == Suit::Spade) {
                    if (source >= 0 && source != target && e.alive(source)) e.flipPlayer(source);
                    e.emitSkill(owner, "悲歌", "悲歌判定黑桃，伤害来源翻面");
                }
                co_return;
            });

        addMeta("duanchang", "断肠", "锁定技，当你死亡时，你令杀死你的角色失去所有武将技能。", SkillCategory::Status);

        addGeneral("zhanghe", "张郃", "料敌机先", Kingdom::Wei, Gender::Male, 4, {"qiaobian"}, "mountain");
        addGeneral("dengai", "邓艾", "矫然的壮士", Kingdom::Wei, Gender::Male, 4, {"tuntian", "zaoxian"}, "mountain");
        addGeneral("jiangwei", "姜维", "龙的衣钵", Kingdom::Shu, Gender::Male, 4, {"tiaoxin", "zhiji"}, "mountain");
        addGeneral("liushan", "刘禅", "无为的真命主", Kingdom::Shu, Gender::Male, 3, {"xiangle", "fangquan", "ruoyu"}, "mountain");
        addGeneral("sunce", "孙策", "江东的小霸王", Kingdom::Wu, Gender::Male, 4, {"jiang", "hunzi", "zhiba"}, "mountain");
        addGeneral("zhangzhaozhanghong", "张昭张纮", "经天纬地", Kingdom::Wu, Gender::Male, 3, {"zhijian", "guzheng"}, "mountain");
        addGeneral("zuoci", "左慈", "谜之仙人", Kingdom::Qun, Gender::Male, 3, {"huashen", "xinsheng"}, "mountain");
        addGeneral("caiwenji", "蔡文姬", "异乡的孤女", Kingdom::Qun, Gender::Female, 3, {"beige", "duanchang"}, "mountain");
    }
}

}  // namespace sgs
