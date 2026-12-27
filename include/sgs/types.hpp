#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sgs {

// ---------------------------------------------------------------------------
// Suit / Rank
// ---------------------------------------------------------------------------

enum class Suit : std::uint8_t { Spade = 0, Heart = 1, Club = 2, Diamond = 3, None = 4 };

inline bool isRed(Suit s) noexcept { return s == Suit::Heart || s == Suit::Diamond; }
inline bool isBlack(Suit s) noexcept { return s == Suit::Spade || s == Suit::Club; }

inline const char* suitName(Suit s) noexcept {
    switch (s) {
        case Suit::Spade: return "黑桃";
        case Suit::Heart: return "红桃";
        case Suit::Club: return "梅花";
        case Suit::Diamond: return "方块";
        case Suit::None: return "无色";
    }
    return "无色";
}

inline const char* suitSymbol(Suit s) noexcept {
    switch (s) {
        case Suit::Spade: return "♠";
        case Suit::Heart: return "♥";
        case Suit::Club: return "♣";
        case Suit::Diamond: return "♦";
        case Suit::None: return "◇";
    }
    return "◇";
}

inline const char* rankName(std::uint8_t rank) noexcept {
    static constexpr const char* kNames[14] = {"?", "A", "2", "3", "4", "5", "6", "7",
                                               "8", "9", "10", "J", "Q", "K"};
    return (rank >= 1 && rank <= 13) ? kNames[rank] : "?";
}

// ---------------------------------------------------------------------------
// Cards
// ---------------------------------------------------------------------------

enum class CardCategory : std::uint8_t {
    Basic,
    Trick,
    DelayedTrick,
    Weapon,
    Armor,
    OffensiveHorse,
    DefensiveHorse,
};

enum class CardType : std::uint16_t {
    Sha = 0,
    Shan,
    Tao,
    GuoHeChaiQiao,
    ShunShouQianYang,
    WuZhongShengYou,
    JueDou,
    NanManRuQin,
    WanJianQiFa,
    TaoYuanJieYi,
    WuGuFengDeng,
    JieDaoShaRen,
    WuXieKeJi,
    LeBuSiShu,
    ShanDian,
    ZhugeLianNu,
    CiXiongShuangGuJian,
    QingGangJian,
    QingLongYanYueDao,
    ZhangBaSheMao,
    GuanShiFu,
    FangTianHuaJi,
    QiLinGong,
    HanBingJian,
    BaGuaZhen,
    RenWangDun,
    ChiTu,
    DaYuan,
    ZiXing,
    DiLu,
    JueYing,
    ZhuaHuangFeiDian,
    // ---- 军争篇 EX 52 牌 ----
    HuoSha,
    LeiSha,
    Jiu,
    TieSuo,
    HuoGong,
    BingLiang,
    GuDingDao,
    ZhuQueFan,
    TengJia,
    BaiYinShiZi,
    HuaLiu,
    Count,
};

inline int cardTypeIndex(CardType t) noexcept { return static_cast<int>(t); }

inline const char* cardTypeName(CardType t) noexcept {
    switch (t) {
        case CardType::Sha: return "杀";
        case CardType::Shan: return "闪";
        case CardType::Tao: return "桃";
        case CardType::GuoHeChaiQiao: return "过河拆桥";
        case CardType::ShunShouQianYang: return "顺手牵羊";
        case CardType::WuZhongShengYou: return "无中生有";
        case CardType::JueDou: return "决斗";
        case CardType::NanManRuQin: return "南蛮入侵";
        case CardType::WanJianQiFa: return "万箭齐发";
        case CardType::TaoYuanJieYi: return "桃园结义";
        case CardType::WuGuFengDeng: return "五谷丰登";
        case CardType::JieDaoShaRen: return "借刀杀人";
        case CardType::WuXieKeJi: return "无懈可击";
        case CardType::LeBuSiShu: return "乐不思蜀";
        case CardType::ShanDian: return "闪电";
        case CardType::ZhugeLianNu: return "诸葛连弩";
        case CardType::CiXiongShuangGuJian: return "雌雄双股剑";
        case CardType::QingGangJian: return "青釭剑";
        case CardType::QingLongYanYueDao: return "青龙偃月刀";
        case CardType::ZhangBaSheMao: return "丈八蛇矛";
        case CardType::GuanShiFu: return "贯石斧";
        case CardType::FangTianHuaJi: return "方天画戟";
        case CardType::QiLinGong: return "麒麟弓";
        case CardType::HanBingJian: return "寒冰剑";
        case CardType::BaGuaZhen: return "八卦阵";
        case CardType::RenWangDun: return "仁王盾";
        case CardType::ChiTu: return "赤兔";
        case CardType::DaYuan: return "大宛";
        case CardType::ZiXing: return "紫骍";
        case CardType::DiLu: return "的卢";
        case CardType::JueYing: return "绝影";
        case CardType::ZhuaHuangFeiDian: return "爪黄飞电";
        case CardType::HuoSha: return "火杀";
        case CardType::LeiSha: return "雷杀";
        case CardType::Jiu: return "酒";
        case CardType::TieSuo: return "铁索连环";
        case CardType::HuoGong: return "火攻";
        case CardType::BingLiang: return "兵粮寸断";
        case CardType::GuDingDao: return "古锭刀";
        case CardType::ZhuQueFan: return "朱雀羽扇";
        case CardType::TengJia: return "藤甲";
        case CardType::BaiYinShiZi: return "白银狮子";
        case CardType::HuaLiu: return "骅骝";
        case CardType::Count: break;
    }
    return "?";
}

inline CardCategory cardCategory(CardType t) noexcept {
    switch (t) {
        case CardType::Sha:
        case CardType::Shan:
        case CardType::Tao:
        case CardType::HuoSha:
        case CardType::LeiSha:
        case CardType::Jiu:
            return CardCategory::Basic;
        case CardType::GuoHeChaiQiao:
        case CardType::ShunShouQianYang:
        case CardType::WuZhongShengYou:
        case CardType::JueDou:
        case CardType::NanManRuQin:
        case CardType::WanJianQiFa:
        case CardType::TaoYuanJieYi:
        case CardType::WuGuFengDeng:
        case CardType::JieDaoShaRen:
        case CardType::WuXieKeJi:
        case CardType::TieSuo:
        case CardType::HuoGong:
            return CardCategory::Trick;
        case CardType::LeBuSiShu:
        case CardType::ShanDian:
        case CardType::BingLiang:
            return CardCategory::DelayedTrick;
        case CardType::ZhugeLianNu:
        case CardType::CiXiongShuangGuJian:
        case CardType::QingGangJian:
        case CardType::QingLongYanYueDao:
        case CardType::ZhangBaSheMao:
        case CardType::GuanShiFu:
        case CardType::FangTianHuaJi:
        case CardType::QiLinGong:
        case CardType::HanBingJian:
        case CardType::GuDingDao:
        case CardType::ZhuQueFan:
            return CardCategory::Weapon;
        case CardType::BaGuaZhen:
        case CardType::RenWangDun:
        case CardType::TengJia:
        case CardType::BaiYinShiZi:
            return CardCategory::Armor;
        case CardType::ChiTu:
        case CardType::DaYuan:
        case CardType::ZiXing:
            return CardCategory::OffensiveHorse;
        case CardType::DiLu:
        case CardType::JueYing:
        case CardType::ZhuaHuangFeiDian:
        case CardType::HuaLiu:
            return CardCategory::DefensiveHorse;
        case CardType::Count:
            break;
    }
    return CardCategory::Basic;
}

inline const char* cardCategoryName(CardCategory c) noexcept {
    switch (c) {
        case CardCategory::Basic: return "基本牌";
        case CardCategory::Trick: return "锦囊牌";
        case CardCategory::DelayedTrick: return "延时锦囊";
        case CardCategory::Weapon: return "武器";
        case CardCategory::Armor: return "防具";
        case CardCategory::OffensiveHorse: return "进攻坐骑";
        case CardCategory::DefensiveHorse: return "防御坐骑";
    }
    return "牌";
}

inline bool isBasic(CardType t) noexcept { return cardCategory(t) == CardCategory::Basic; }
inline bool isTrick(CardType t) noexcept { return cardCategory(t) == CardCategory::Trick; }
inline bool isDelayedTrick(CardType t) noexcept { return cardCategory(t) == CardCategory::DelayedTrick; }
inline bool isEquipment(CardType t) noexcept {
    const CardCategory c = cardCategory(t);
    return c == CardCategory::Weapon || c == CardCategory::Armor || c == CardCategory::OffensiveHorse ||
           c == CardCategory::DefensiveHorse;
}
inline bool isWeapon(CardType t) noexcept { return cardCategory(t) == CardCategory::Weapon; }
inline bool isArmor(CardType t) noexcept { return cardCategory(t) == CardCategory::Armor; }
inline bool isOffensiveHorse(CardType t) noexcept { return cardCategory(t) == CardCategory::OffensiveHorse; }
inline bool isDefensiveHorse(CardType t) noexcept { return cardCategory(t) == CardCategory::DefensiveHorse; }

inline int weaponRange(CardType t) noexcept {
    switch (t) {
        case CardType::ZhugeLianNu: return 1;
        case CardType::CiXiongShuangGuJian: return 2;
        case CardType::QingGangJian: return 2;
        case CardType::HanBingJian: return 2;
        case CardType::QingLongYanYueDao: return 3;
        case CardType::ZhangBaSheMao: return 3;
        case CardType::GuanShiFu: return 3;
        case CardType::FangTianHuaJi: return 4;
        case CardType::QiLinGong: return 5;
        case CardType::GuDingDao: return 2;
        case CardType::ZhuQueFan: return 4;
        default: return 1;
    }
}

inline const char* cardDescription(CardType t) noexcept {
    switch (t) {
        case CardType::Sha: return "出牌阶段，对攻击范围内一名角色使用，造成1点伤害，每阶段限一次。";
        case CardType::Shan: return "当你需要使用或打出【闪】时使用，抵消一张【杀】。";
        case CardType::Tao: return "出牌阶段对自己使用回复1点体力；或在濒死时对濒死角色使用。";
        case CardType::GuoHeChaiQiao: return "弃置一名其他角色区域内的一张牌。";
        case CardType::ShunShouQianYang: return "获得距离1以内一名其他角色区域内的一张牌。";
        case CardType::WuZhongShengYou: return "摸两张牌。";
        case CardType::JueDou: return "与一名其他角色轮流打出【杀】，先不出者受到1点伤害。";
        case CardType::NanManRuQin: return "所有其他角色需打出一张【杀】，否则受到1点伤害。";
        case CardType::WanJianQiFa: return "所有其他角色需打出一张【闪】，否则受到1点伤害。";
        case CardType::TaoYuanJieYi: return "所有角色各回复1点体力。";
        case CardType::WuGuFengDeng: return "亮出牌堆顶X张牌，所有角色依次获得其中一张。";
        case CardType::JieDaoShaRen: return "令有武器的一名角色对其攻击范围内你指定的角色使用【杀】，否则获得其武器。";
        case CardType::WuXieKeJi: return "抵消一张锦囊牌对一名角色产生的效果，可被无懈可击嵌套抵消。";
        case CardType::LeBuSiShu: return "判定：若结果不为红桃，跳过出牌阶段。";
        case CardType::ShanDian: return "判定：若结果为黑桃2~9，受到3点雷电伤害；否则移动到下家。";
        case CardType::ZhugeLianNu: return "攻击范围1。锁定技，出牌阶段使用【杀】无次数限制。";
        case CardType::CiXiongShuangGuJian: return "攻击范围2。使用【杀】指定异性目标后，可令其弃一张手牌或令你摸一张牌。";
        case CardType::QingGangJian: return "攻击范围2。锁定技，你使用【杀】时无视目标防具。";
        case CardType::QingLongYanYueDao: return "攻击范围3。使用的【杀】被【闪】抵消时，可对相同目标再使用一张【杀】。";
        case CardType::ZhangBaSheMao: return "攻击范围3。你可以将两张手牌当【杀】使用或打出。";
        case CardType::GuanShiFu: return "攻击范围3。使用的【杀】被【闪】抵消时，可弃两张牌令此【杀】依然造成伤害。";
        case CardType::FangTianHuaJi: return "攻击范围4。使用的【杀】是你最后的手牌时，可额外选择至多两个目标。";
        case CardType::QiLinGong: return "攻击范围5。使用【杀】造成伤害时，可弃置目标装备区里的坐骑牌。";
        case CardType::HanBingJian: return "攻击范围2。使用【杀】造成伤害时，可防止此伤害并弃置目标两张牌。";
        case CardType::BaGuaZhen: return "当你需要使用或打出【闪】时，可判定，若为红色则视为使用或打出【闪】。";
        case CardType::RenWangDun: return "锁定技，黑色【杀】对你无效。";
        case CardType::ChiTu: return "进攻坐骑：你计算与其他角色的距离-1。";
        case CardType::DaYuan: return "进攻坐骑：你计算与其他角色的距离-1。";
        case CardType::ZiXing: return "进攻坐骑：你计算与其他角色的距离-1。";
        case CardType::DiLu: return "防御坐骑：其他角色计算与你的距离+1。";
        case CardType::JueYing: return "防御坐骑：其他角色计算与你的距离+1。";
        case CardType::ZhuaHuangFeiDian: return "防御坐骑：其他角色计算与你的距离+1。";
        case CardType::HuoSha: return "火【杀】：造成火焰伤害的【杀】。";
        case CardType::LeiSha: return "雷【杀】：造成雷电伤害的【杀】。";
        case CardType::Jiu: return "出牌阶段使用：每回合限一次，本回合下一张【杀】伤害基数+1；或于濒死时使用，回复1点体力。";
        case CardType::TieSuo: return "出牌阶段，对一至两名角色使用：目标横置或重置；此牌可重铸（置入弃牌堆并摸一张牌）。";
        case CardType::HuoGong: return "对一名有手牌的角色使用：其展示一张手牌，你可以弃置一张与其花色相同的手牌，若如此做，对其造成1点火焰伤害。";
        case CardType::BingLiang: return "距离1以内的一名其他角色判定：若结果不为梅花，其跳过摸牌阶段。";
        case CardType::GuDingDao: return "攻击范围2。锁定技，你使用【杀】对目标造成伤害时，若其没有手牌，此伤害+1。";
        case CardType::ZhuQueFan: return "攻击范围4。你可以将一张普通【杀】当火【杀】使用。";
        case CardType::TengJia: return "锁定技，【南蛮入侵】、【万箭齐发】和普通【杀】对你无效；你受到火焰伤害时，此伤害+1。";
        case CardType::BaiYinShiZi: return "锁定技，当你受到大于1点的伤害时，将伤害值改为1点；当你失去装备区里的白银狮子后，回复1点体力。";
        case CardType::HuaLiu: return "防御坐骑：其他角色计算与你的距离+1。";
        case CardType::Count: break;
    }
    return "";
}

struct Card {
    int id = -1;
    CardType type = CardType::Sha;
    Suit suit = Suit::Spade;
    std::uint8_t rank = 1;
    bool faceDown = false;  // reserved for expansion packs
};

// ---------------------------------------------------------------------------
// Generals / players / game configuration
// ---------------------------------------------------------------------------

enum class Kingdom : std::uint8_t { Wei = 0, Shu = 1, Wu = 2, Qun = 3 };

inline const char* kingdomName(Kingdom k) noexcept {
    switch (k) {
        case Kingdom::Wei: return "魏";
        case Kingdom::Shu: return "蜀";
        case Kingdom::Wu: return "吴";
        case Kingdom::Qun: return "群";
    }
    return "?";
}

enum class Gender : std::uint8_t { Male = 0, Female = 1 };

enum class Role : std::uint8_t { Lord = 0, Loyalist = 1, Rebel = 2, Renegade = 3 };

inline const char* roleName(Role r) noexcept {
    switch (r) {
        case Role::Lord: return "主公";
        case Role::Loyalist: return "忠臣";
        case Role::Rebel: return "反贼";
        case Role::Renegade: return "内奸";
    }
    return "?";
}

inline const char* roleGoal(Role r) noexcept {
    switch (r) {
        case Role::Lord: return "消灭所有反贼与内奸";
        case Role::Loyalist: return "保护主公，消灭反贼与内奸";
        case Role::Rebel: return "杀死主公";
        case Role::Renegade: return "成为最后的生还者";
    }
    return "";
}

struct GeneralDef {
    std::string id;
    std::string name;
    std::string title;
    Kingdom kingdom = Kingdom::Qun;
    Gender gender = Gender::Male;
    int maxHp = 4;
    std::vector<std::string> skills;
    std::string pack = "standard";  // standard / wind / fire / forest / mountain
};

enum class DamageNature : std::uint8_t { Normal = 0, Fire = 1, Thunder = 2 };

enum class Phase : std::uint8_t { Start = 0, Judge = 1, Draw = 2, Play = 3, Discard = 4, End = 5, Finish = 6 };

inline const char* phaseName(Phase p) noexcept {
    switch (p) {
        case Phase::Start: return "准备阶段";
        case Phase::Judge: return "判定阶段";
        case Phase::Draw: return "摸牌阶段";
        case Phase::Play: return "出牌阶段";
        case Phase::Discard: return "弃牌阶段";
        case Phase::End: return "结束阶段";
        case Phase::Finish: return "回合结束";
    }
    return "";
}

enum class TurnTimerMode : std::uint8_t { Unlimited = 0, Limited = 1 };

// 牌库模式：军争 160 牌为默认；标准 108 牌保留用于回归 / 兼容。
enum class DeckMode : std::uint8_t { Standard = 0, Military = 1 };

// 扩展武将包位掩码（GameConfig::expansionMask）：默认全开 = 标准25 + 风火林山32 = 57 将。
enum ExpansionBit : unsigned { ExpansionWind = 1u, ExpansionFire = 2u, ExpansionForest = 4u, ExpansionMountain = 8u };
inline const char* expansionPackName(unsigned bit) noexcept {
    switch (bit) {
        case ExpansionWind: return "wind";
        case ExpansionFire: return "fire";
        case ExpansionForest: return "forest";
        case ExpansionMountain: return "mountain";
        default: return "standard";
    }
}

// 武将牌上的独立牌堆（田 / 不屈 / 创 等）：物理牌以 cardIds 记录，武将牌化身等非牌面身份以 labels 记录。
struct CardPile {
    std::string name;
    bool faceUp = true;
    std::vector<int> cardIds;
    std::vector<std::string> labels;
};

inline const char* deckModeKey(DeckMode m) noexcept { return m == DeckMode::Military ? "military" : "standard"; }
inline DeckMode deckModeFromKey(std::string_view key) noexcept { return key == "standard" ? DeckMode::Standard : DeckMode::Military; }
inline int deckSizeForMode(DeckMode m) noexcept { return m == DeckMode::Military ? 160 : 108; }

struct GameConfig {
    std::uint32_t seed = 20261227u;
    int playerCount = 5;
    DeckMode deckMode = DeckMode::Military;  // 默认军争篇 160 牌；可选 Standard 108 牌
    unsigned expansionMask = 0xFu;          // 风/火/林/山 扩展武将开关（默认全开 57 将）
    int humanSeats = 1;            // 0 = all-AI spectacle, 1 = human controls seat 0 (the lord)
    std::string humanHero;         // empty = random hero for seat 0 (only used when humanSeats > 0)
    TurnTimerMode timerMode = TurnTimerMode::Unlimited;
    int turnTimeMs = 30000;        // host-side soft timer, engine never blocks
    std::vector<std::string> forcedHeroes;  // optional, used by replay verification
    std::vector<Role> forcedRoles;          // optional, used by replay verification
};

enum class ViewAsUse : std::uint8_t { Play, Response };

inline const char* damageNatureName(DamageNature n) noexcept {
    switch (n) {
        case DamageNature::Normal: return "普通";
        case DamageNature::Fire: return "火焰";
        case DamageNature::Thunder: return "雷电";
    }
    return "普通";
}

inline const char* damageNatureKey(DamageNature n) noexcept {
    switch (n) {
        case DamageNature::Normal: return "normal";
        case DamageNature::Fire: return "fire";
        case DamageNature::Thunder: return "thunder";
    }
    return "normal";
}

inline bool isShaType(CardType t) noexcept { return t == CardType::Sha || t == CardType::HuoSha || t == CardType::LeiSha; }
inline DamageNature shaNature(CardType t) noexcept {
    if (t == CardType::HuoSha) return DamageNature::Fire;
    if (t == CardType::LeiSha) return DamageNature::Thunder;
    return DamageNature::Normal;
}

}  // namespace sgs
