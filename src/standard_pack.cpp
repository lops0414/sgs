#include "sgs/packs/standard_pack.hpp"

#include "sgs/engine.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sgs {

// ---------------------------------------------------------------------------
// Standard 108-card deck (exact suit / rank / EX cards from the physical deck)
// ---------------------------------------------------------------------------

std::vector<Card> buildStandardDeck() {
    std::vector<Card> deck;
    deck.reserve(108);

    auto add = [&deck](Suit suit, std::uint8_t rank, CardType type) {
        Card c;
        c.id = static_cast<int>(deck.size());
        c.type = type;
        c.suit = suit;
        c.rank = rank;
        deck.push_back(c);
    };

    const Suit S = Suit::Spade;
    const Suit H = Suit::Heart;
    const Suit C = Suit::Club;
    const Suit D = Suit::Diamond;
    using CT = CardType;

    // ---- Spades (27) ------------------------------------------------------
    add(S, 1, CT::JueDou); add(S, 1, CT::ShanDian);
    add(S, 2, CT::CiXiongShuangGuJian); add(S, 2, CT::BaGuaZhen); add(S, 2, CT::HanBingJian);  // EX
    add(S, 3, CT::GuoHeChaiQiao); add(S, 3, CT::ShunShouQianYang);
    add(S, 4, CT::GuoHeChaiQiao); add(S, 4, CT::ShunShouQianYang);
    add(S, 5, CT::QingLongYanYueDao); add(S, 5, CT::JueYing);
    add(S, 6, CT::LeBuSiShu); add(S, 6, CT::QingGangJian);
    add(S, 7, CT::Sha); add(S, 7, CT::NanManRuQin);
    add(S, 8, CT::Sha); add(S, 8, CT::Sha);
    add(S, 9, CT::Sha); add(S, 9, CT::Sha);
    add(S, 10, CT::Sha); add(S, 10, CT::Sha);
    add(S, 11, CT::ShunShouQianYang); add(S, 11, CT::WuXieKeJi);
    add(S, 12, CT::GuoHeChaiQiao); add(S, 12, CT::ZhangBaSheMao);
    add(S, 13, CT::NanManRuQin); add(S, 13, CT::DaYuan);

    // ---- Hearts (27) ------------------------------------------------------
    add(H, 1, CT::TaoYuanJieYi); add(H, 1, CT::WanJianQiFa);
    add(H, 2, CT::Shan); add(H, 2, CT::Shan);
    add(H, 3, CT::Tao); add(H, 3, CT::WuGuFengDeng);
    add(H, 4, CT::Tao); add(H, 4, CT::WuGuFengDeng);
    add(H, 5, CT::QiLinGong); add(H, 5, CT::ChiTu);
    add(H, 6, CT::Tao); add(H, 6, CT::LeBuSiShu);
    add(H, 7, CT::Tao); add(H, 7, CT::WuZhongShengYou);
    add(H, 8, CT::Tao); add(H, 8, CT::WuZhongShengYou);
    add(H, 9, CT::Tao); add(H, 9, CT::WuZhongShengYou);
    add(H, 10, CT::Sha); add(H, 10, CT::Sha);
    add(H, 11, CT::Sha); add(H, 11, CT::WuZhongShengYou);
    add(H, 12, CT::Tao); add(H, 12, CT::GuoHeChaiQiao); add(H, 12, CT::ShanDian);  // EX
    add(H, 13, CT::Shan); add(H, 13, CT::ZhuaHuangFeiDian);

    // ---- Clubs (27) -------------------------------------------------------
    add(C, 1, CT::JueDou); add(C, 1, CT::ZhugeLianNu);
    add(C, 2, CT::Sha); add(C, 2, CT::BaGuaZhen); add(C, 2, CT::RenWangDun);  // EX
    add(C, 3, CT::Sha); add(C, 3, CT::GuoHeChaiQiao);
    add(C, 4, CT::Sha); add(C, 4, CT::GuoHeChaiQiao);
    add(C, 5, CT::Sha); add(C, 5, CT::DiLu);
    add(C, 6, CT::Sha); add(C, 6, CT::LeBuSiShu);
    add(C, 7, CT::Sha); add(C, 7, CT::NanManRuQin);
    add(C, 8, CT::Sha); add(C, 8, CT::Sha);
    add(C, 9, CT::Sha); add(C, 9, CT::Sha);
    add(C, 10, CT::Sha); add(C, 10, CT::Sha);
    add(C, 11, CT::Sha); add(C, 11, CT::Sha);
    add(C, 12, CT::JieDaoShaRen); add(C, 12, CT::WuXieKeJi);
    add(C, 13, CT::JieDaoShaRen); add(C, 13, CT::WuXieKeJi);

    // ---- Diamonds (27) ----------------------------------------------------
    add(D, 1, CT::ZhugeLianNu); add(D, 1, CT::JueDou);
    add(D, 2, CT::Shan); add(D, 2, CT::Shan);
    add(D, 3, CT::Shan); add(D, 3, CT::ShunShouQianYang);
    add(D, 4, CT::Shan); add(D, 4, CT::ShunShouQianYang);
    add(D, 5, CT::Shan); add(D, 5, CT::GuanShiFu);
    add(D, 6, CT::Sha); add(D, 6, CT::Shan);
    add(D, 7, CT::Sha); add(D, 7, CT::Shan);
    add(D, 8, CT::Sha); add(D, 8, CT::Shan);
    add(D, 9, CT::Sha); add(D, 9, CT::Shan);
    add(D, 10, CT::Sha); add(D, 10, CT::Shan);
    add(D, 11, CT::Shan); add(D, 11, CT::Shan);
    add(D, 12, CT::Tao); add(D, 12, CT::FangTianHuaJi); add(D, 12, CT::WuXieKeJi);  // EX
    add(D, 13, CT::Sha); add(D, 13, CT::ZiXing);

    return deck;
}

// 军争篇 EX 52 牌（官方花色/点数；与标准 108 牌合并为 160 牌）。
std::vector<Card> buildMilitaryExpansion() {
    std::vector<Card> deck;
    deck.reserve(52);
    auto add = [&deck](Suit suit, std::uint8_t rank, CardType type) {
        Card c;
        c.id = static_cast<int>(deck.size());
        c.type = type;
        c.suit = suit;
        c.rank = rank;
        deck.push_back(c);
    };
    const Suit S = Suit::Spade;
    const Suit H = Suit::Heart;
    const Suit C = Suit::Club;
    const Suit D = Suit::Diamond;
    using CT = CardType;

    // Spades (13): A古锭刀 2藤甲 3酒 4-8雷杀 9酒 10兵粮寸断 J/Q铁索连环 K无懈可击
    add(S, 1, CT::GuDingDao); add(S, 2, CT::TengJia); add(S, 3, CT::Jiu);
    add(S, 4, CT::LeiSha); add(S, 5, CT::LeiSha); add(S, 6, CT::LeiSha); add(S, 7, CT::LeiSha); add(S, 8, CT::LeiSha);
    add(S, 9, CT::Jiu); add(S, 10, CT::BingLiang); add(S, 11, CT::TieSuo); add(S, 12, CT::TieSuo); add(S, 13, CT::WuXieKeJi);

    // Clubs (13): A白银狮子 2藤甲 3酒 4兵粮寸断 5-8雷杀 9酒 10-J-Q-K铁索连环
    add(C, 1, CT::BaiYinShiZi); add(C, 2, CT::TengJia); add(C, 3, CT::Jiu); add(C, 4, CT::BingLiang);
    add(C, 5, CT::LeiSha); add(C, 6, CT::LeiSha); add(C, 7, CT::LeiSha); add(C, 8, CT::LeiSha);
    add(C, 9, CT::Jiu); add(C, 10, CT::TieSuo); add(C, 11, CT::TieSuo); add(C, 12, CT::TieSuo); add(C, 13, CT::TieSuo);

    // Hearts (13): A无懈可击 2/3火攻 4/7/10火杀 5/6桃 8/9/J/Q闪 K无懈可击
    add(H, 1, CT::WuXieKeJi); add(H, 2, CT::HuoGong); add(H, 3, CT::HuoGong);
    add(H, 4, CT::HuoSha); add(H, 5, CT::Tao); add(H, 6, CT::Tao); add(H, 7, CT::HuoSha);
    add(H, 8, CT::Shan); add(H, 9, CT::Shan); add(H, 10, CT::HuoSha); add(H, 11, CT::Shan); add(H, 12, CT::Shan); add(H, 13, CT::WuXieKeJi);

    // Diamonds (13): A朱雀羽扇 2/3桃 4/5火杀 6/7/8/10/J闪 9酒 Q火攻 K骅骝
    add(D, 1, CT::ZhuQueFan); add(D, 2, CT::Tao); add(D, 3, CT::Tao); add(D, 4, CT::HuoSha); add(D, 5, CT::HuoSha);
    add(D, 6, CT::Shan); add(D, 7, CT::Shan); add(D, 8, CT::Shan); add(D, 9, CT::Jiu);
    add(D, 10, CT::Shan); add(D, 11, CT::Shan); add(D, 12, CT::HuoGong); add(D, 13, CT::HuaLiu);
    return deck;
}

std::vector<Card> buildGameDeck(DeckMode mode) {
    std::vector<Card> deck = buildStandardDeck();
    if (mode == DeckMode::Military) {
        const std::vector<Card> extra = buildMilitaryExpansion();
        for (const Card& c : extra) {
            Card copy = c;
            copy.id = static_cast<int>(deck.size());
            deck.push_back(copy);
        }
    }
    return deck;
}

namespace {

using TriggerFn = std::function<bool(const Engine&, int, TriggerEvent, const TriggerContext&)>;
using TriggerRunFn = std::function<Task<void>(Engine&, int, TriggerEvent, TriggerContext&)>;
using ViewAsFn = std::function<int(const Engine&, int, const Card&, ViewAsUse, int)>;
using AvailableFn = std::function<bool(const Engine&, int)>;
using ActiveFn = std::function<Task<bool>(Engine&, int, const ActionResponse&)>;

class FnSkill final : public ISkill {
public:
    explicit FnSkill(SkillDef def) : def_(std::move(def)) {}

    FnSkill& onTrigger(TriggerFn can, TriggerRunFn run) {
        canTrigger_ = std::move(can);
        trigger_ = std::move(run);
        return *this;
    }
    FnSkill& onViewAs(ViewAsFn fn) {
        viewAs_ = std::move(fn);
        return *this;
    }
    FnSkill& onActive(AvailableFn avail, ActiveFn run) {
        available_ = std::move(avail);
        active_ = std::move(run);
        return *this;
    }

    const SkillDef& def() const override { return def_; }

    bool triggerable(const Engine& e, int owner, TriggerEvent ev, const TriggerContext& ctx) const override {
        return canTrigger_ ? canTrigger_(e, owner, ev, ctx) : false;
    }
    Task<void> onTrigger(Engine& e, int owner, TriggerEvent ev, TriggerContext& ctx) override {
        if (trigger_) co_return co_await trigger_(e, owner, ev, ctx);
        co_return;
    }
    int viewAs(const Engine& e, int owner, const Card& c, ViewAsUse use, int requiredCard) const override {
        return viewAs_ ? viewAs_(e, owner, c, use, requiredCard) : -1;
    }
    bool activeAvailable(const Engine& e, int owner) const override {
        return available_ ? available_(e, owner) : false;
    }
    Task<bool> onActive(Engine& e, int owner, const ActionResponse& resp) override {
        if (active_) co_return co_await active_(e, owner, resp);
        co_return false;
    }

private:
    SkillDef def_;
    TriggerFn canTrigger_;
    TriggerRunFn trigger_;
    ViewAsFn viewAs_;
    AvailableFn available_;
    ActiveFn active_;
};

bool uniqueValidHandCards(const Engine& e, int owner, const std::vector<int>& cardIds) {
    if (cardIds.empty()) return false;
    for (std::size_t i = 0; i < cardIds.size(); ++i) {
        if (!e.isInHand(owner, cardIds[i])) return false;
        for (std::size_t j = i + 1; j < cardIds.size(); ++j) {
            if (cardIds[i] == cardIds[j]) return false;
        }
    }
    return true;
}

// 制衡等“弃置任意张牌”的技能：每张牌必须属于发动者本人的手牌或装备区，且不得重复。
bool uniqueValidOwnedCards(const Engine& e, int owner, const std::vector<int>& cardIds) {
    if (cardIds.empty()) return false;
    for (std::size_t i = 0; i < cardIds.size(); ++i) {
        if (!e.isInHand(owner, cardIds[i]) && !e.isInEquip(owner, cardIds[i])) return false;
        for (std::size_t j = i + 1; j < cardIds.size(); ++j) {
            if (cardIds[i] == cardIds[j]) return false;
        }
    }
    return true;
}

bool validTargetList(const Engine& e, const std::vector<int>& targets, std::size_t count) {
    if (targets.size() != count) return false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (targets[i] < 0 || targets[i] >= e.playerCount() || !e.alive(targets[i])) return false;
        for (std::size_t j = i + 1; j < targets.size(); ++j) {
            if (targets[i] == targets[j]) return false;
        }
    }
    return true;
}

}  // namespace

void StandardPack::install(Engine& engine) const {
    auto addTrigger = [&engine](const std::string& id, const std::string& name, const std::string& desc,
                                SkillCategory category, TriggerFn can, TriggerRunFn run) {
        SkillDef d{id, name, desc, category};
        auto s = std::make_unique<FnSkill>(d);
        s->onTrigger(std::move(can), std::move(run));
        engine.registerSkill(std::move(s));
    };
    auto addView = [&engine](const std::string& id, const std::string& name, const std::string& desc,
                             SkillCategory category, ViewAsFn fn) {
        SkillDef d{id, name, desc, category};
        auto s = std::make_unique<FnSkill>(d);
        s->onViewAs(std::move(fn));
        engine.registerSkill(std::move(s));
    };
    auto addActive = [&engine](const std::string& id, const std::string& name, const std::string& desc,
                               AvailableFn avail, ActiveFn run) {
        SkillDef d{id, name, desc, SkillCategory::Active};
        auto s = std::make_unique<FnSkill>(d);
        s->onActive(std::move(avail), std::move(run));
        engine.registerSkill(std::move(s));
    };
    auto addMeta = [&engine](const std::string& id, const std::string& name, const std::string& desc,
                             SkillCategory category) {
        SkillDef d{id, name, desc, category};
        engine.registerSkill(std::make_unique<FnSkill>(d));
    };

    // =====================================================================
    // Wei
    // =====================================================================
    addTrigger(
        "jianxiong", "奸雄", "当你受到伤害后，你可以获得对你造成伤害的牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::DamageDone && !ctx.cardIds.empty();
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            for (int id : ctx.cardIds) e.gainTableCard(owner, id);
            co_return;
        });

    addMeta("hujia", "护驾", "主公技，当你需要使用或打出一张【闪】时，你可以令其他魏势力角色依次选择是否打出一张【闪】。",
            SkillCategory::Lord);

    addTrigger(
        "fankui", "反馈", "当你受到伤害后，你可以获得伤害来源的一张牌。", SkillCategory::Trigger,
        [](const Engine& e, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::DamageDone && ctx.source >= 0 && ctx.source != ctx.target &&
                   e.alive(ctx.source) && e.cardCountInZones(ctx.source) > 0;
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            co_await e.performFankui(owner, ctx.source);
            co_return;
        });

    addTrigger(
        "guicai", "鬼才", "在任意角色的判定牌生效前，你可以打出一张手牌代替之。", SkillCategory::Trigger,
        [](const Engine& e, int owner, TriggerEvent ev, const TriggerContext&) {
            return ev == TriggerEvent::JudgeAboutTo && !e.player(owner).hand.empty();
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            co_await e.performGuicai(owner, ctx.cardId, ctx.target, ctx.reason);
            co_return;
        });

    addTrigger(
        "ganglie", "刚烈", "当你受到伤害后，你可以进行判定，若结果不为红桃，伤害来源选择弃置两张手牌或受到1点伤害。",
        SkillCategory::Trigger,
        [](const Engine& e, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::DamageDone && ctx.source >= 0 && ctx.source != ctx.target &&
                   e.alive(ctx.source);
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            co_await e.performGanglie(owner, ctx.source);
            co_return;
        });

    addTrigger(
        "tuxi", "突袭", "摸牌阶段，你可以放弃摸牌，改为获得至多两名其他角色各一张手牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) {
            return ev == TriggerEvent::DrawPhase;
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            if (co_await e.performTuxi(owner)) ctx.flag = true;
            co_return;
        });

    addTrigger(
        "luoyi", "裸衣", "摸牌阶段，你可以少摸一张牌，若如此做，直到你的下回合开始，你使用【杀】或【决斗】造成的伤害+1。",
        SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::DrawPhase; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            if (e.skillUseCount(owner, "luoyi") > 0) co_return;
            const bool yes = co_await e.askYesNo(owner, "裸衣", "是否少摸一张牌，令本回合【杀】与【决斗】伤害+1？",
                                                 "luoyi", "luoyi");
            if (yes) {
                e.markSkillUse(owner, "luoyi");
                e.setLuoyi(owner, true);
                ctx.value -= 1;
                e.emitSkill(owner, "裸衣", e.player(owner).general.name + " 发动了【裸衣】，伤害蓄势待发");
            }
            co_return;
        });

    addTrigger(
        "tiandu", "天妒", "在你的判定牌生效后，你可以获得此牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::JudgeDone && ctx.cardId >= 0;
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            if (e.gainTableCard(owner, ctx.cardId)) {
                e.emitSkill(owner, "天妒", "郭嘉获得判定牌 " + e.cardLabel(ctx.cardId));
            }
            co_return;
        });

    addTrigger(
        "yiji", "遗计", "每当你受到1点伤害后，你可以观看牌堆顶两张牌，将其中的任意张交给任意角色。",
        SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::DamageDone && ctx.amount > 0;
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            co_await e.performYiji(owner, ctx.amount);
            co_return;
        });

    addView("qingguo", "倾国", "你可以将一张黑色手牌当【闪】使用或打出。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse, int) -> int {
                if (isBlack(c.suit) && c.type != CardType::Shan) return static_cast<int>(CardType::Shan);
                return -1;
            });

    addTrigger(
        "luoshen", "洛神", "准备阶段，你可以进行判定：若为黑色，你获得之，然后可以重复此流程。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::StartPhase; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
            co_await e.performLuoshen(owner);
            co_return;
        });

    // =====================================================================
    // Shu
    // =====================================================================
    addActive(
        "rende", "仁德", "出牌阶段，你可以将任意张手牌交给一名其他角色；当你于此阶段给出的牌首次达到两张时，你回复1点体力。",
        [](const Engine& e, int owner) {
            if (e.phase() != Phase::Play || !e.player(owner).alive || e.player(owner).hand.empty()) return false;
            return e.aliveCount() > 1;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (!uniqueValidHandCards(e, owner, resp.cardIds)) co_return false;
            if (!validTargetList(e, resp.targetIds, 1) || resp.targetIds[0] == owner) co_return false;
            const int target = resp.targetIds[0];
            const int count = static_cast<int>(resp.cardIds.size());
            e.emitSkill(owner, "仁德", e.player(owner).general.name + " 将 " + std::to_string(count) + " 张手牌交给了 " +
                                         e.player(target).general.name);
            e.transferHandCards(owner, target, resp.cardIds);
            e.markSkillUse(owner, "rende.cards", count);
            if (e.skillUseCount(owner, "rende.cards") >= 2 && e.skillUseCount(owner, "rende.healed") == 0) {
                e.markSkillUse(owner, "rende.healed");
                e.recover(owner, 1, owner);
            }
            co_return true;
        });

    addMeta("jijiang", "激将", "主公技，当你需要使用或打出一张【杀】时，你可以令其他蜀势力角色依次选择是否打出一张【杀】。",
            SkillCategory::Lord);

    addView("wusheng", "武圣", "你可以将一张红色牌当【杀】使用或打出。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse, int) -> int {
                if (isRed(c.suit) && !isShaType(c.type)) return static_cast<int>(CardType::Sha);
                return -1;
            });

    addMeta("paoxiao", "咆哮", "锁定技，出牌阶段你使用【杀】无次数限制。", SkillCategory::Status);

    addTrigger(
        "guanxing", "观星", "准备阶段，你可以观看牌堆顶X张牌（X为存活角色数且至多为5），将任意张置于牌堆顶、其余置于牌堆底。",
        SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::StartPhase; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
            co_await e.performGuanxing(owner);
            co_return;
        });

    addMeta("kongcheng", "空城", "锁定技，若你没有手牌，你不能成为【杀】或【决斗】的目标。", SkillCategory::Status);

    addView("longdan", "龙胆", "你可以将【杀】当【闪】、【闪】当【杀】使用或打出。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse, int) -> int {
                if (c.type == CardType::Shan) return static_cast<int>(CardType::Sha);
                if (isShaType(c.type)) return static_cast<int>(CardType::Shan);
                return -1;
            });

    addMeta("mashu", "马术", "锁定技，你计算与其他角色的距离时始终-1。", SkillCategory::Status);

    addTrigger(
        "tieji", "铁骑", "当你使用【杀】指定目标后，你可以进行判定，若结果为红色，该角色不能使用【闪】响应此【杀】。",
        SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext& ctx) {
            return ev == TriggerEvent::TargetSpecified && ctx.cardType == static_cast<int>(CardType::Sha);
        },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            const bool yes = co_await e.askYesNo(owner, "铁骑", "是否发动铁骑？判定为红色则目标无法使用【闪】。",
                                                 "tieji", "tieji", owner, ctx.target, ctx.cardType);
            if (yes) {
                e.emitSkill(owner, "铁骑");
                JudgeResult jr = co_await e.judge(owner, "铁骑");
                if (jr.red) {
                    ctx.flag = true;
                    e.emitInfo(e.player(owner).general.name + " 的铁骑判定为红色，目标无法使用【闪】",
                               RenderEventType::Info);
                }
            }
            co_return;
        });

    addTrigger(
        "jizhi", "集智", "当你使用非延时类锦囊牌时，你可以摸一张牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::UseTrick; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
            e.emitSkill(owner, "集智");
            e.drawCards(owner, 1);
            co_return;
        });

    addMeta("qicai", "奇才", "锁定技，你使用【顺手牵羊】无距离限制。", SkillCategory::Status);

    // =====================================================================
    // Wu
    // =====================================================================
    addActive(
        "zhiheng", "制衡", "出牌阶段限一次，你可以弃置任意张牌，然后摸等量的牌。",
        [](const Engine& e, int owner) {
            const PlayerState& p = e.player(owner);
            return e.phase() == Phase::Play && p.alive && (!p.hand.empty() || !p.equips.empty()) &&
                   e.skillUseCount(owner, "zhiheng") == 0;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (e.skillUseCount(owner, "zhiheng") > 0) co_return false;
            if (!uniqueValidOwnedCards(e, owner, resp.cardIds) || !resp.targetIds.empty()) co_return false;
            e.markSkillUse(owner, "zhiheng");
            const int n = static_cast<int>(resp.cardIds.size());
            e.emitSkill(owner, "制衡", e.player(owner).general.name + " 弃置 " + std::to_string(n) + " 张牌并摸 " +
                                         std::to_string(n) + " 张牌");
            // 官方规则：可弃置任意张牌（手牌与装备区可混选），全部弃置后摸等量的牌。
            std::vector<int> handChosen;
            std::vector<int> equipChosen;
            for (int id : resp.cardIds) {
                if (e.isInHand(owner, id)) handChosen.push_back(id);
                else if (e.isInEquip(owner, id)) equipChosen.push_back(id);
            }
            if (!handChosen.empty()) e.discardHandCards(owner, handChosen, "制衡");
            for (int id : equipChosen) e.discardEquipCard(owner, id, "制衡");
            e.drawCards(owner, n);
            co_return true;
        });

    addMeta("jiuyuan", "救援", "主公技，其他吴势力角色对濒死的你使用【桃】时，你额外回复1点体力。",
            SkillCategory::Lord);

    addView("qixi", "奇袭", "你可以将一张黑色牌当【过河拆桥】使用。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse use, int) -> int {
                if (use == ViewAsUse::Play && isBlack(c.suit) && c.type != CardType::GuoHeChaiQiao) {
                    return static_cast<int>(CardType::GuoHeChaiQiao);
                }
                return -1;
            });

    addMeta("keji", "克己", "若你于出牌阶段内未使用或打出过【杀】，你可以跳过弃牌阶段。", SkillCategory::Status);

    addActive(
        "kurou", "苦肉", "出牌阶段，你可以失去1点体力，然后摸两张牌。",
        [](const Engine& e, int owner) { return e.phase() == Phase::Play && e.player(owner).alive; },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (!resp.cardIds.empty() || !resp.targetIds.empty()) co_return false;
            e.emitSkill(owner, "苦肉");
            co_await e.loseHp(owner, 1);
            if (e.alive(owner)) e.drawCards(owner, 2);
            co_return true;
        });

    addTrigger(
        "yingzi", "英姿", "摸牌阶段，你可以多摸一张牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::DrawPhase; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext& ctx) -> Task<void> {
            ctx.value += 1;
            e.emitSkill(owner, "英姿");
            co_return;
        });

    addActive(
        "fanjian", "反间", "出牌阶段限一次，你可以令一名其他角色选择一种花色，然后获得你的一张手牌并展示之，若花色不同，其受到你造成的1点伤害。",
        [](const Engine& e, int owner) {
            return e.phase() == Phase::Play && e.player(owner).alive && !e.player(owner).hand.empty() &&
                   e.skillUseCount(owner, "fanjian") == 0 && e.aliveCount() > 1;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (e.skillUseCount(owner, "fanjian") > 0 || !resp.cardIds.empty()) co_return false;
            if (!validTargetList(e, resp.targetIds, 1) || resp.targetIds[0] == owner) co_return false;
            if (e.player(owner).hand.empty()) co_return false;
            e.markSkillUse(owner, "fanjian");
            e.emitSkill(owner, "反间", e.player(owner).general.name + " 对 " + e.player(resp.targetIds[0]).general.name +
                                         " 发动了【反间】");
            co_await e.performFanjian(owner, resp.targetIds[0]);
            co_return true;
        });

    addView("guose", "国色", "你可以将一张方块牌当【乐不思蜀】使用。", SkillCategory::ViewAs,
            [](const Engine&, int, const Card& c, ViewAsUse use, int) -> int {
                if (use == ViewAsUse::Play && c.suit == Suit::Diamond && c.type != CardType::LeBuSiShu) {
                    return static_cast<int>(CardType::LeBuSiShu);
                }
                return -1;
            });

    // Liuli is resolved inside the Sha targeting pipeline (resolveShaTarget ->
    // performLiuli) because it replaces the target before any other effect.
    addMeta("liuli", "流离", "当你成为【杀】的目标时，你可以弃置一张牌，将此【杀】转移给你攻击范围内的一名其他角色（不能是此【杀】的使用者）。",
            SkillCategory::Trigger);

    addMeta("qianxun", "谦逊", "锁定技，你不能成为【顺手牵羊】和【乐不思蜀】的目标。", SkillCategory::Status);

    addMeta("lianying", "连营", "当你失去最后的手牌时，你可以摸一张牌。", SkillCategory::Status);

    addActive(
        "jieyin", "结姻", "出牌阶段限一次，你可以弃置两张手牌并选择一名已受伤的男性角色，你与其各回复1点体力。",
        [](const Engine& e, int owner) {
            if (e.phase() != Phase::Play || !e.player(owner).alive || e.skillUseCount(owner, "jieyin") > 0) return false;
            if (e.player(owner).hand.size() < 2) return false;
            for (int p = 0; p < e.playerCount(); ++p) {
                if (p != owner && e.alive(p) && e.player(p).general.gender == Gender::Male &&
                    e.player(p).hp < e.player(p).maxHp) {
                    return true;
                }
            }
            return false;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (e.skillUseCount(owner, "jieyin") > 0) co_return false;
            if (resp.cardIds.size() != 2 || !uniqueValidHandCards(e, owner, resp.cardIds)) co_return false;
            if (!validTargetList(e, resp.targetIds, 1)) co_return false;
            const int target = resp.targetIds[0];
            if (target == owner || e.player(target).general.gender != Gender::Male ||
                e.player(target).hp >= e.player(target).maxHp) {
                co_return false;
            }
            e.markSkillUse(owner, "jieyin");
            e.emitSkill(owner, "结姻", e.player(owner).general.name + " 与 " + e.player(target).general.name +
                                         " 结姻，各回复1点体力");
            e.discardHandCards(owner, resp.cardIds, "结姻");
            e.recover(target, 1, owner);
            e.recover(owner, 1, owner);
            co_return true;
        });

    addMeta("xiaoji", "枭姬", "当你失去装备区里的一张牌后，你可以摸两张牌。", SkillCategory::Status);

    addTrigger(
        "biyue", "闭月", "结束阶段，你可以摸一张牌。", SkillCategory::Trigger,
        [](const Engine&, int, TriggerEvent ev, const TriggerContext&) { return ev == TriggerEvent::EndPhase; },
        [](Engine& e, int owner, TriggerEvent, TriggerContext&) -> Task<void> {
            e.emitSkill(owner, "闭月");
            e.drawCards(owner, 1);
            co_return;
        });

    // =====================================================================
    // Qun
    // =====================================================================
    addView("jijiu", "急救", "你的回合外，你可以将一张红色牌当【桃】使用。", SkillCategory::ViewAs,
            [](const Engine& e, int owner, const Card& c, ViewAsUse use, int requiredCard) -> int {
                if (use == ViewAsUse::Response && requiredCard == static_cast<int>(CardType::Tao) &&
                    e.currentPlayer() != owner && isRed(c.suit) && c.type != CardType::Tao) {
                    return static_cast<int>(CardType::Tao);
                }
                return -1;
            });

    addActive(
        "qingnang", "青囊", "出牌阶段限一次，你可以弃置一张手牌，令一名已受伤的角色回复1点体力。",
        [](const Engine& e, int owner) {
            if (e.phase() != Phase::Play || !e.player(owner).alive || e.skillUseCount(owner, "qingnang") > 0 ||
                e.player(owner).hand.empty()) {
                return false;
            }
            for (int p = 0; p < e.playerCount(); ++p) {
                if (e.alive(p) && e.player(p).hp < e.player(p).maxHp) return true;
            }
            return false;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (e.skillUseCount(owner, "qingnang") > 0) co_return false;
            if (resp.cardIds.size() != 1 || !e.isInHand(owner, resp.cardIds[0])) co_return false;
            if (!validTargetList(e, resp.targetIds, 1)) co_return false;
            const int target = resp.targetIds[0];
            if (e.player(target).hp >= e.player(target).maxHp) co_return false;
            e.markSkillUse(owner, "qingnang");
            e.emitSkill(owner, "青囊", e.player(owner).general.name + " 为 " + e.player(target).general.name +
                                         " 疗伤，回复1点体力");
            e.discardHandCards(owner, resp.cardIds, "青囊");
            e.recover(target, 1, owner);
            co_return true;
        });

    addMeta("wushuang", "无双", "锁定技，你使用的【杀】需目标连续使用两张【闪】才能抵消；与你决斗的角色每次需连续打出两张【杀】。",
            SkillCategory::Status);

    addActive(
        "lijian", "离间", "出牌阶段限一次，你可以弃置一张牌并选择两名男性角色，视为其中一名男性角色对另一名男性角色使用一张【决斗】，此【决斗】不能被【无懈可击】抵消。",
        [](const Engine& e, int owner) {
            if (e.phase() != Phase::Play || !e.player(owner).alive || e.skillUseCount(owner, "lijian") > 0) return false;
            int males = 0;
            for (int p = 0; p < e.playerCount(); ++p) {
                if (p != owner && e.alive(p) && e.player(p).general.gender == Gender::Male) ++males;
            }
            return males >= 2 && e.player(owner).hand.size() + e.player(owner).equips.size() > 0;
        },
        [](Engine& e, int owner, const ActionResponse& resp) -> Task<bool> {
            if (e.skillUseCount(owner, "lijian") > 0) co_return false;
            if (resp.cardIds.size() != 1) co_return false;
            const int cost = resp.cardIds[0];
            if (!e.isInHand(owner, cost) && !e.isInEquip(owner, cost)) co_return false;
            if (!validTargetList(e, resp.targetIds, 2)) co_return false;
            const int duelUser = resp.targetIds[0];
            const int duelTarget = resp.targetIds[1];
            if (duelUser == owner || duelTarget == owner) co_return false;
            if (e.player(duelUser).general.gender != Gender::Male || e.player(duelTarget).general.gender != Gender::Male) {
                co_return false;
            }
            e.markSkillUse(owner, "lijian");
            e.emitSkill(owner, "离间", e.player(owner).general.name + " 离间 " + e.player(duelUser).general.name +
                                         " 与 " + e.player(duelTarget).general.name);
            e.discardOwnCard(owner, cost, "离间");
            CardUse use;
            use.user = duelUser;
            use.type = CardType::JueDou;
            use.suit = Suit::None;
            use.rank = 0;
            use.targets = {duelTarget};
            use.skillId = "lijian";
            co_await e.resolveDuel(duelUser, duelTarget, use, false);
            co_return true;
        });

    // =====================================================================
    // Generals (25)
    // =====================================================================
    engine.registerGeneral({"caocao", "曹操", "魏武帝", Kingdom::Wei, Gender::Male, 4, {"jianxiong", "hujia"}});
    engine.registerGeneral({"simayi", "司马懿", "狼顾之鬼", Kingdom::Wei, Gender::Male, 3, {"fankui", "guicai"}});
    engine.registerGeneral({"xiahoudun", "夏侯惇", "独眼的罗刹", Kingdom::Wei, Gender::Male, 4, {"ganglie"}});
    engine.registerGeneral({"zhangliao", "张辽", "前将军", Kingdom::Wei, Gender::Male, 4, {"tuxi"}});
    engine.registerGeneral({"xuchu", "许褚", "虎痴", Kingdom::Wei, Gender::Male, 4, {"luoyi"}});
    engine.registerGeneral({"guojia", "郭嘉", "早终的先知", Kingdom::Wei, Gender::Male, 3, {"tiandu", "yiji"}});
    engine.registerGeneral({"zhenji", "甄姬", "薄幸的美人", Kingdom::Wei, Gender::Female, 3, {"qingguo", "luoshen"}});

    engine.registerGeneral({"liubei", "刘备", "乱世的枭雄", Kingdom::Shu, Gender::Male, 4, {"rende", "jijiang"}});
    engine.registerGeneral({"guanyu", "关羽", "美髯公", Kingdom::Shu, Gender::Male, 4, {"wusheng"}});
    engine.registerGeneral({"zhangfei", "张飞", "万夫不当", Kingdom::Shu, Gender::Male, 4, {"paoxiao"}});
    engine.registerGeneral({"zhugeliang", "诸葛亮", "迟暮的丞相", Kingdom::Shu, Gender::Male, 3, {"guanxing", "kongcheng"}});
    engine.registerGeneral({"zhaoyun", "赵云", "少年将军", Kingdom::Shu, Gender::Male, 4, {"longdan"}});
    engine.registerGeneral({"machao", "马超", "一骑当千", Kingdom::Shu, Gender::Male, 4, {"mashu", "tieji"}});
    engine.registerGeneral({"huangyueying", "黄月英", "归隐的杰女", Kingdom::Shu, Gender::Female, 3, {"jizhi", "qicai"}});

    engine.registerGeneral({"sunquan", "孙权", "年轻的贤君", Kingdom::Wu, Gender::Male, 4, {"zhiheng", "jiuyuan"}});
    engine.registerGeneral({"ganning", "甘宁", "锦帆游侠", Kingdom::Wu, Gender::Male, 4, {"qixi"}});
    engine.registerGeneral({"lvmeng", "吕蒙", "白衣渡江", Kingdom::Wu, Gender::Male, 4, {"keji"}});
    engine.registerGeneral({"huanggai", "黄盖", "轻身为国", Kingdom::Wu, Gender::Male, 4, {"kurou"}});
    engine.registerGeneral({"zhouyu", "周瑜", "大都督", Kingdom::Wu, Gender::Male, 3, {"yingzi", "fanjian"}});
    engine.registerGeneral({"daqiao", "大乔", "矜持之花", Kingdom::Wu, Gender::Female, 3, {"guose", "liuli"}});
    engine.registerGeneral({"luxun", "陆逊", "儒生雄才", Kingdom::Wu, Gender::Male, 3, {"qianxun", "lianying"}});
    engine.registerGeneral({"sunshangxiang", "孙尚香", "弓腰姬", Kingdom::Wu, Gender::Female, 3, {"jieyin", "xiaoji"}});

    engine.registerGeneral({"huatuo", "华佗", "神医", Kingdom::Qun, Gender::Male, 3, {"jijiu", "qingnang"}});
    engine.registerGeneral({"lvbu", "吕布", "武的化身", Kingdom::Qun, Gender::Male, 4, {"wushuang"}});
    engine.registerGeneral({"diaochan", "貂蝉", "绝世的舞姬", Kingdom::Qun, Gender::Female, 3, {"lijian", "biyue"}});

    installExpansionContent(engine);
}

}  // namespace sgs
