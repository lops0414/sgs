#include "sgs/ai.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sgs {

namespace {

constexpr int kAlly = 1;
constexpr int kNeutral = 0;
constexpr int kEnemy = -1;

struct Ctx {
    const GameSnapshot& s;
    const ActionRequest& req;
    std::unordered_map<int, const Card*> cards;
    int self = -1;
    const PlayerView* me = nullptr;

    Ctx(const GameSnapshot& snap, const ActionRequest& r) : s(snap), req(r), self(r.player) {
        for (const PlayerView& p : s.players) {
            for (const Card& c : p.hand) cards[c.id] = &c;
            for (const Card& c : p.equips) cards[c.id] = &c;
            for (const Card& c : p.judgeZone) cards[c.id] = &c;
        }
        for (const Card& c : s.discardTop) cards[c.id] = &c;
        for (const Card& c : s.tableCards) cards[c.id] = &c;
        for (const Card& c : s.revealedCards) cards[c.id] = &c;
        me = player(self);
    }

    const PlayerView* player(int seat) const {
        if (seat < 0 || seat >= static_cast<int>(s.players.size())) return nullptr;
        return &s.players[static_cast<std::size_t>(seat)];
    }
    const Card* card(int id) const {
        auto it = cards.find(id);
        return it == cards.end() ? nullptr : it->second;
    }
    CardType cardType(int id) const {
        const Card* c = card(id);
        return c ? c->type : CardType::Sha;
    }
    int aliveCount() const {
        int n = 0;
        for (const PlayerView& p : s.players) if (p.alive) ++n;
        return n;
    }
    int lordSeat() const {
        for (const PlayerView& p : s.players) if (p.isLord && p.alive) return p.seat;
        return -1;
    }
};

bool hasSkill(const PlayerView& p, std::string_view id) {
    return std::find(p.skillIds.begin(), p.skillIds.end(), id) != p.skillIds.end();
}

// 1 = ally (including self), 0 = neutral, -1 = enemy.
int attitude(const GameSnapshot& s, int self, int other) {
    if (self == other) return kAlly;
    if (other < 0 || other >= static_cast<int>(s.players.size())) return kNeutral;
    if (self < 0 || self >= static_cast<int>(s.players.size())) return kNeutral;
    const Role a = s.players[static_cast<std::size_t>(self)].role;
    const Role b = s.players[static_cast<std::size_t>(other)].role;
    if (a == Role::Lord || a == Role::Loyalist) {
        return (b == Role::Lord || b == Role::Loyalist) ? kAlly : kEnemy;
    }
    if (a == Role::Rebel) {
        if (b == Role::Rebel) return kAlly;
        if (b == Role::Renegade) return kNeutral;
        return kEnemy;
    }
    // Renegade: everybody else is a rival.
    return kEnemy;
}

int keepValue(const Ctx& c, const Card& card) {
    const int hp = c.me ? c.me->hp : 4;
    switch (card.type) {
        case CardType::Tao: return 10;
        case CardType::WuXieKeJi: return 8;
        case CardType::Shan: return hp <= 2 ? 9 : 6;
        case CardType::Sha:
        case CardType::HuoSha:
        case CardType::LeiSha: return 5;
        case CardType::Jiu: return 5;
        case CardType::TieSuo: return 4;
        case CardType::HuoGong: return 5;
        case CardType::BingLiang: return 4;
        case CardType::WuZhongShengYou: return 7;
        case CardType::WuGuFengDeng: return 6;
        case CardType::GuoHeChaiQiao:
        case CardType::ShunShouQianYang: return 6;
        case CardType::JueDou: return 5;
        case CardType::NanManRuQin:
        case CardType::WanJianQiFa: return 5;
        case CardType::TaoYuanJieYi: return 4;
        case CardType::JieDaoShaRen: return 4;
        case CardType::LeBuSiShu: return 5;
        case CardType::ShanDian: return 1;
        default:
            if (isEquipment(card.type)) return 4;
            return 4;
    }
}

int keepValue(const Ctx& c, int cardId) {
    const Card* card = c.card(cardId);
    return card ? keepValue(c, *card) : 3;
}

int pickValue(const Card& card, const PlayerView* me) {
    switch (card.type) {
        case CardType::Tao: return 100;
        case CardType::WuXieKeJi: return 85;
        case CardType::WuZhongShengYou: return 80;
        case CardType::Shan: return me && me->hp <= 2 ? 78 : 62;
        case CardType::Sha:
        case CardType::HuoSha:
        case CardType::LeiSha: return 60;
        case CardType::Jiu: return 44;
        case CardType::TieSuo: return 36;
        case CardType::HuoGong: return 55;
        case CardType::BingLiang: return 46;
        case CardType::WuGuFengDeng: return 62;
        case CardType::GuoHeChaiQiao:
        case CardType::ShunShouQianYang: return 62;
        case CardType::JueDou: return 52;
        case CardType::NanManRuQin:
        case CardType::WanJianQiFa: return 52;
        case CardType::LeBuSiShu: return 50;
        case CardType::JieDaoShaRen: return 42;
        case CardType::TaoYuanJieYi: return 40;
        case CardType::ShanDian: return 8;
        default:
            if (isEquipment(card.type)) return me && me->equips.empty() ? 55 : 42;
            return 40;
    }
}

int countShaPotential(const Ctx&, const PlayerView& p) {
    int n = 0;
    const bool wusheng = hasSkill(p, "wusheng");
    const bool longdan = hasSkill(p, "longdan");
    for (const Card& card : p.hand) {
        if (isShaType(card.type)) ++n;
        else if (wusheng && isRed(card.suit) && card.type != CardType::Tao) ++n;
        else if (longdan && card.type == CardType::Shan) ++n;
    }
    return n;
}

int countShanPotential(const Ctx&, const PlayerView& p) {
    int n = 0;
    const bool qingguo = hasSkill(p, "qingguo");
    const bool longdan = hasSkill(p, "longdan");
    for (const Card& card : p.hand) {
        if (card.type == CardType::Shan) ++n;
        else if (longdan && isShaType(card.type)) ++n;
        else if (qingguo && isBlack(card.suit)) ++n;
    }
    if (n == 0) {
        for (const Card& e : p.equips) {
            if (e.type == CardType::BaGuaZhen) {
                ++n;
                break;
            }
        }
    }
    return n;
}

int dodgeChanceScore(const Ctx& c, const PlayerView& target) {
    int dodge = countShanPotential(c, target);
    if (hasSkill(target, "hujia") && target.isLord) {
        for (const PlayerView& ally : c.s.players) {
            if (ally.seat != target.seat && ally.alive && ally.kingdom == Kingdom::Wei && countShanPotential(c, ally) > 0) {
                dodge += 1;
                break;
            }
        }
    }
    return dodge;
}

int shaTargetScore(const Ctx& c, int targetSeat, int damage = 1) {
    const PlayerView* t = c.player(targetSeat);
    if (!t || !t->alive || targetSeat == c.self) return -1000;
    const int att = attitude(c.s, c.self, targetSeat);
    if (att == kAlly) return -1000;
    int score = (att == kNeutral) ? 15 : 48;
    score += (t->maxHp - t->hp) * 4;
    score -= t->handCount * 2;
    if (t->hp <= damage) score += 70;
    if (t->isLord && c.me && c.me->role == Role::Rebel) score += 25;
    if (dodgeChanceScore(c, *t) > 0) score -= 22;
    else score += 14;
    if (t->handCount == 0) score += 8;
    return score;
}

int duelTargetScore(const Ctx& c, int targetSeat) {
    const PlayerView* t = c.player(targetSeat);
    if (!t || !t->alive || targetSeat == c.self) return -1000;
    const int att = attitude(c.s, c.self, targetSeat);
    if (att == kAlly) return -1000;
    const int mySha = c.me ? countShaPotential(c, *c.me) : 0;
    const int hisSha = countShaPotential(c, *t);
    int score = (att == kNeutral ? 12 : 36) + (mySha - hisSha) * 12 + (t->hp <= 1 ? 50 : 0);
    if (c.me && hasSkill(*c.me, "wushuang")) score += 16;
    if (hasSkill(*t, "wushuang")) score -= 20;
    if (c.me && c.me->handCount <= 1) score -= 15;
    return score;
}

bool canUseAsSingleSha(const PlayerView& p, const Card& card) {
    if (isShaType(card.type)) return true;
    if (hasSkill(p, "wusheng") && isRed(card.suit)) return true;
    if (hasSkill(p, "longdan") && card.type == CardType::Shan) return true;
    return false;
}

bool hasZhangba(const PlayerView& p) {
    for (const Card& e : p.equips) {
        if (e.type == CardType::ZhangBaSheMao) return true;
    }
    return false;
}

std::vector<int> sortedCardsByKeep(const Ctx& c, const std::vector<int>& ids) {
    std::vector<int> out = ids;
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) { return keepValue(c, a) < keepValue(c, b); });
    return out;
}

// ---------------------------------------------------------------------------
// Play phase evaluation
// ---------------------------------------------------------------------------

int equipmentScore(const Ctx& c, CardType type) {
    const PlayerView* me = c.me;
    if (!me) return -100;
    auto current = [&](CardCategory cat) -> const Card* {
        for (const Card& e : me->equips) {
            if (cardCategory(e.type) == cat) return &e;
        }
        return nullptr;
    };
    const CardCategory cat = cardCategory(type);
    const Card* old = current(cat);
    if (cat == CardCategory::Weapon) {
        auto util = [&](CardType t) {
            switch (t) {
                case CardType::ZhugeLianNu: return 9;
                case CardType::QingGangJian: return 8;
                case CardType::QingLongYanYueDao: return 7;
                case CardType::GuanShiFu: return 7;
                case CardType::CiXiongShuangGuJian: return 6;
                case CardType::ZhangBaSheMao: return 6;
                case CardType::FangTianHuaJi: return 6;
                case CardType::QiLinGong: return 6;
                case CardType::HanBingJian: return 6;
                case CardType::GuDingDao: return 7;
                case CardType::ZhuQueFan: return 7;
                default: return 1;
            }
        };
        const int add = (type == CardType::ZhugeLianNu && countShaPotential(c, *me) >= 2) ? 2 : 0;
        const int nv = util(type) + add;
        if (!old) return 58;
        return nv > util(old->type) ? 38 : -8;
    }
    if (cat == CardCategory::Armor) {
        if (!old) return 56;
        if (old->type == type) return -20;
        return 16;
    }
    if (!old) return 48;
    return -5;
}

int skillBonusForPlayer(const Ctx& c, int seat) {
    const PlayerView* p = c.player(seat);
    if (!p) return 0;
    int b = 0;
    if (hasSkill(*p, "jijiang") && p->isLord) b += 2;
    if (hasSkill(*p, "hujia") && p->isLord) b += 2;
    if (hasSkill(*p, "wushuang")) b += 2;
    if (hasSkill(*p, "luoshen") || hasSkill(*p, "guanxing")) b += 1;
    return b;
}

int scoreAoe(const Ctx& c, bool nanman) {
    int total = 0;
    for (const PlayerView& p : c.s.players) {
        if (!p.alive || p.seat == c.self) continue;
        const int att = attitude(c.s, c.self, p.seat);
        const bool canRespond = nanman ? (countShaPotential(c, p) > 0) : (countShanPotential(c, p) > 0);
        if (att == kAlly) {
            total += canRespond ? -4 : -85;
        } else if (att == kEnemy) {
            if (canRespond) total += 6;
            else total += 44 + (p.hp <= 1 ? 55 : 0) + skillBonusForPlayer(c, p.seat) * 3;
        }
    }
    return total;
}

int scorePlayAction(const Ctx& c, const ActionOption& opt) {
    const PlayerView* me = c.me;
    if (!me) return -1000;
    const CardType type = static_cast<CardType>(opt.cardType);
    const int primaryTarget = opt.targetIds.empty() ? -1 : opt.targetIds[0];
    auto view = [&](int seat) { return c.player(seat); };

    switch (type) {
        case CardType::Sha:
        case CardType::HuoSha:
        case CardType::LeiSha: {
            if (opt.targetIds.empty()) return -100;
            int total = 0;
            for (int t : opt.targetIds) total += shaTargetScore(c, t, 1);
            // Cost adjustment for view-as conversions.
            if (!opt.skillId.empty() && !opt.cardIds.empty()) {
                const int kv = keepValue(c, opt.cardIds[0]);
                total -= std::max(0, kv - 5) * 2;
            }
            return total;
        }
        case CardType::Tao:
            return me->hp < me->maxHp ? 92 : -50;
        case CardType::WuZhongShengYou:
            return 190;
        case CardType::WuGuFengDeng:
            return c.aliveCount() >= 2 ? 88 : -20;
        case CardType::TaoYuanJieYi: {
            int total = 0;
            for (const PlayerView& p : c.s.players) {
                if (!p.alive || p.hp >= p.maxHp) continue;
                const int att = attitude(c.s, c.self, p.seat);
                if (p.seat == c.self) total += 45;
                else if (att == kAlly) total += 34;
                else if (att == kEnemy) total -= 32;
            }
            return total > 0 ? total + 15 : total;
        }
        case CardType::NanManRuQin:
            return scoreAoe(c, true);
        case CardType::WanJianQiFa:
            return scoreAoe(c, false);
        case CardType::GuoHeChaiQiao: {
            const PlayerView* t = view(primaryTarget);
            if (!t) return -100;
            const int att = attitude(c.s, c.self, primaryTarget);
            if (att == kAlly) return -100;
            int score = (att == kEnemy ? 56 : 16) + static_cast<int>(t->equips.size()) * 9 +
                        (t->handCount == 0 ? 14 : 0) + (t->hp <= 2 ? 8 : 0);
            if (t->equips.size() + (t->handCount > 0 ? 1 : 0) == 0) score = -20;
            return score;
        }
        case CardType::ShunShouQianYang: {
            const PlayerView* t = view(primaryTarget);
            if (!t) return -100;
            const int att = attitude(c.s, c.self, primaryTarget);
            if (att == kAlly) return -100;
            return (att == kEnemy ? 78 : 22) + static_cast<int>(t->equips.size()) * 10 + (t->handCount == 0 ? 14 : 0);
        }
        case CardType::JueDou:
            return duelTargetScore(c, primaryTarget);
        case CardType::LeBuSiShu: {
            const PlayerView* t = view(primaryTarget);
            if (!t) return -100;
            const int att = attitude(c.s, c.self, primaryTarget);
            if (att == kAlly) return -100;
            return (att == kEnemy ? 58 : 15) + (t->handCount >= 3 ? 14 : 0) + (t->isLord ? 6 : 0);
        }
        case CardType::ShanDian:
            return (me->hp >= 4 && me->handCount >= 4) ? 10 : -30;
        case CardType::JieDaoShaRen: {
            if (opt.targetIds.size() < 2) return -100;
            const int holder = opt.targetIds[0];
            const int victim = opt.targetIds[1];
            const int aHolder = attitude(c.s, c.self, holder);
            const int aVictim = attitude(c.s, c.self, victim);
            if (aVictim == kAlly) return -120;
            if (aHolder == kAlly) return -45;
            if (aHolder == kEnemy && aVictim == kEnemy) return 66 + shaTargetScore(c, victim, 1) / 3;
            return 22;
        }
        case CardType::Shan:
        case CardType::WuXieKeJi:
            return -100;
        default:
            if (isEquipment(type)) return equipmentScore(c, type);
            return -50;
    }
}

struct SkillChoice {
    int score = -1000;
    ActionResponse resp;
};

std::vector<int> handIds(const PlayerView& p) {
    std::vector<int> ids;
    ids.reserve(p.hand.size());
    for (const Card& c : p.hand) ids.push_back(c.id);
    return ids;
}

std::vector<int> pickLowestCards(const Ctx& c, const std::vector<int>& ids, int n) {
    std::vector<int> sorted = sortedCardsByKeep(c, ids);
    if (static_cast<int>(sorted.size()) > n) sorted.resize(static_cast<std::size_t>(n));
    return sorted;
}

SkillChoice bestActiveSkill(const Ctx& c) {
    SkillChoice best;
    const PlayerView* me = c.me;
    if (!me) return best;
    auto consider = [&](int score, const std::string& skillId, std::vector<int> cards, std::vector<int> targets) {
        if (score <= best.score) return;
        best.score = score;
        best.resp.type = ResponseType::UseSkill;
        best.resp.requestId = c.req.requestId;
        best.resp.skillId = skillId;
        best.resp.cardIds = std::move(cards);
        best.resp.targetIds = std::move(targets);
    };

    for (const ActionOption& skill : c.req.skills) {
        const std::string& sid = skill.skillId;
        if (sid == "zhiheng") {
            if (me->hand.empty()) continue;
            int shaKeep = hasSkill(*me, "paoxiao") ? 100 : 1;
            bool hasZhuge = false;
            for (const Card& e : me->equips) if (e.type == CardType::ZhugeLianNu) hasZhuge = true;
            if (hasZhuge) shaKeep = 100;
            int shanKeep = me->hp <= 2 ? 2 : 1;
            std::vector<int> discard;
            // AI 制衡只循环手牌（装备区的牌现在也合法，但不主动拆自己的装备）。
            for (int id : handIds(*me)) {
                if (std::find(skill.cardIds.begin(), skill.cardIds.end(), id) == skill.cardIds.end()) continue;
                const Card* card = c.card(id);
                if (!card) continue;
                const int kv = keepValue(c, *card);
                if (card->type == CardType::Tao || card->type == CardType::WuXieKeJi ||
                    card->type == CardType::WuZhongShengYou) continue;
                if (card->type == CardType::Shan) {
                    if (shanKeep > 0) { --shanKeep; continue; }
                    discard.push_back(id);
                    continue;
                }
                if (card->type == CardType::Sha) {
                    if (shaKeep > 0) { --shaKeep; continue; }
                    discard.push_back(id);
                    continue;
                }
                if (kv <= 5) discard.push_back(id);
            }
            if (!discard.empty()) consider(24 + static_cast<int>(discard.size()) * 5, sid, discard, {});
        } else if (sid == "kurou") {
            if (me->hp >= 3 && me->handCount <= 1) consider(44, sid, {}, {});
        } else if (sid == "qingnang") {
            int bestTarget = -1;
            int bestNeed = 0;
            for (int t : skill.targetIds) {
                const PlayerView* p = c.player(t);
                if (!p || !p->alive || p->hp >= p->maxHp) continue;
                const int att = (t == c.self) ? kAlly : attitude(c.s, c.self, t);
                if (att != kAlly) continue;
                const int need = (p->maxHp - p->hp) * 10 + (p->hp <= 1 ? 30 : 0) + (t == c.self ? 5 : 0);
                if (need > bestNeed) { bestNeed = need; bestTarget = t; }
            }
            if (bestTarget >= 0 && !skill.cardIds.empty()) {
                std::vector<int> cost = pickLowestCards(c, skill.cardIds, 1);
                if (!cost.empty()) consider(58 + bestNeed / 4, sid, cost, {bestTarget});
            }
        } else if (sid == "jieyin") {
            int bestTarget = -1;
            int bestScore = -1000;
            for (int t : skill.targetIds) {
                const PlayerView* p = c.player(t);
                if (!p || !p->alive) continue;
                int score = 0;
                if (attitude(c.s, c.self, t) == kAlly) score += 46 + (p->maxHp - p->hp) * 6;
                else if (p->hp >= p->maxHp) score -= 80;
                else score -= 35;
                if (me->hp < me->maxHp) score += 32;
                if (score > bestScore) { bestScore = score; bestTarget = t; }
            }
            std::vector<int> cost = pickLowestCards(c, handIds(*me), 2);
            if (bestTarget >= 0 && cost.size() == 2) {
                const int costPenalty = keepValue(c, cost[0]) + keepValue(c, cost[1]);
                const int score = bestScore - std::max(0, costPenalty - 8);
                if (score > 0) consider(score, sid, cost, {bestTarget});
            }
        } else if (sid == "lijian") {
            std::vector<int> enemies;
            for (int t : skill.targetIds) {
                if (attitude(c.s, c.self, t) == kEnemy) enemies.push_back(t);
            }
            if (enemies.size() >= 2 && !skill.cardIds.empty()) {
                std::sort(enemies.begin(), enemies.end(), [&](int a, int b) {
                    const PlayerView* pa = c.player(a);
                    const PlayerView* pb = c.player(b);
                    if (!pa || !pb) return a < b;
                    return (pa->handCount * 10 - pa->hp) > (pb->handCount * 10 - pb->hp);
                });
                const int duelUser = enemies[0];
                const int duelTarget = enemies[1];
                std::vector<int> cost = pickLowestCards(c, skill.cardIds, 1);
                if (!cost.empty() && keepValue(c, cost[0]) <= 8) {
                    const PlayerView* dt = c.player(duelTarget);
                    int score = 64 + (dt && dt->hp <= 1 ? 32 : 0);
                    consider(score, sid, cost, {duelUser, duelTarget});
                }
            }
        } else if (sid == "fanjian") {
            if (me->handCount <= 1) continue;
            int bestTarget = -1;
            int bestScore = -1000;
            for (int t : skill.targetIds) {
                if (attitude(c.s, c.self, t) != kEnemy) continue;
                const PlayerView* p = c.player(t);
                if (!p) continue;
                int score = 38 + (p->hp <= 2 ? 22 : 0) + (p->hp <= 1 ? 25 : 0) - (p->handCount >= 3 ? 6 : 0);
                if (score > bestScore) { bestScore = score; bestTarget = t; }
            }
            if (bestTarget >= 0) consider(bestScore, sid, {}, {bestTarget});
        } else if (sid == "rende") {
            int bestTarget = -1;
            int bestScore = -1000;
            for (int t : skill.targetIds) {
                if (attitude(c.s, c.self, t) != kAlly || t == c.self) continue;
                const PlayerView* p = c.player(t);
                if (!p) continue;
                const int score = 40 - p->handCount * 12 + (p->hp <= 2 ? 10 : 0) + (t == c.lordSeat() ? 8 : 0);
                if (score > bestScore) { bestScore = score; bestTarget = t; }
            }
            if (bestTarget < 0 || me->hand.empty()) continue;
            const PlayerView* ally = c.player(bestTarget);
            const bool needHeal = me->hp < me->maxHp && me->handCount >= 2;
            const bool needGive = ally && ally->handCount == 0 && me->handCount >= 1;
            if (!needHeal && !needGive) continue;
            const int giveCount = needHeal ? std::min(2, me->handCount) : 1;
            if (giveCount <= 0) continue;
            std::vector<int> cards = pickLowestCards(c, handIds(*me), giveCount);
            if (static_cast<int>(cards.size()) != giveCount) continue;
            int score = 26 + (needHeal ? 28 : 0) + (needGive ? 20 : 0);
            consider(score, sid, cards, {bestTarget});
        } else if (sid == "zhangba") {
            if (skill.cardIds.size() < 2 || skill.targetIds.empty()) continue;
            int bestTarget = -1;
            int bestTargetScore = -1000;
            for (int t : skill.targetIds) {
                const int ts = shaTargetScore(c, t, 1);
                if (ts > bestTargetScore) { bestTargetScore = ts; bestTarget = t; }
            }
            std::vector<int> cost = pickLowestCards(c, skill.cardIds, 2);
            if (bestTarget < 0 || cost.size() != 2) continue;
            const int costPenalty = std::max(0, keepValue(c, cost[0]) + keepValue(c, cost[1]) - 8) * 2;
            consider(bestTargetScore - costPenalty, sid, cost, {bestTarget});
        } else if (sid == "jijiang") {
            if (skill.targetIds.empty()) continue;
            bool shuAllyHasSha = false;
            for (const PlayerView& p : c.s.players) {
                if (p.seat != c.self && p.alive && p.kingdom == Kingdom::Shu && countShaPotential(c, p) > 0) {
                    shuAllyHasSha = true;
                    break;
                }
            }
            if (!shuAllyHasSha) continue;
            int bestTarget = -1;
            int bestTargetScore = -1000;
            for (int t : skill.targetIds) {
                const int ts = shaTargetScore(c, t, 1);
                if (ts > bestTargetScore) { bestTargetScore = ts; bestTarget = t; }
            }
            if (bestTarget >= 0) consider(bestTargetScore + 2, sid, {}, {bestTarget});
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Response decisions
// ---------------------------------------------------------------------------

ActionResponse makePass(const ActionRequest& req) {
    ActionResponse r;
    r.type = ResponseType::Pass;
    r.requestId = req.requestId;
    return r;
}

ActionResponse makeChoose(const ActionRequest& req, int option) {
    ActionResponse r;
    r.type = ResponseType::Choose;
    r.requestId = req.requestId;
    r.option = option;
    return r;
}

ActionResponse makeUseSkill(const ActionRequest& req, const std::string& skillId) {
    ActionResponse r;
    r.type = ResponseType::UseSkill;
    r.requestId = req.requestId;
    r.skillId = skillId;
    return r;
}

ActionResponse makeCards(const ActionRequest& req, ResponseType type, const std::vector<int>& ids) {
    ActionResponse r;
    r.type = type;
    r.requestId = req.requestId;
    r.cardIds = ids;
    return r;
}

std::vector<int> chooseShaCards(const Ctx& c, const ActionRequest& req) {
    if (req.cards.empty() || !c.me) return {};
    int bestSingle = -1;
    int bestKeep = 1000;
    for (int id : req.cards) {
        const Card* card = c.card(id);
        if (!card) continue;
        if (!canUseAsSingleSha(*c.me, *card)) continue;
        const int kv = keepValue(c, *card);
        if (kv < bestKeep) {
            bestKeep = kv;
            bestSingle = id;
        }
    }
    if (bestSingle >= 0) return {bestSingle};
    if (req.maxCards >= 2 && req.cards.size() >= 2) {
        // 丈八蛇矛的两张牌当杀只接受两张手牌：不能把装备区的红色牌混进去。
        std::vector<int> handCandidates;
        for (int id : req.cards) {
            for (const Card& hc : c.me->hand) {
                if (hc.id == id) {
                    handCandidates.push_back(id);
                    break;
                }
            }
        }
        if (handCandidates.size() >= 2) return pickLowestCards(c, handCandidates, 2);
    }
    return {};
}

std::vector<int> chooseBestSingleCard(const Ctx& c, const std::vector<int>& ids) {
    int best = -1;
    int bestKv = 1000;
    for (int id : ids) {
        const int kv = keepValue(c, id);
        if (kv < bestKv) {
            bestKv = kv;
            best = id;
        }
    }
    return best >= 0 ? std::vector<int>{best} : std::vector<int>{};
}

bool guicaiCardGood(const std::string& reason, int rel, const Card& card) {
    const bool ally = rel == kAlly;
    auto isLightningHit = [](const Card& x) {
        return x.suit == Suit::Spade && x.rank >= 2 && x.rank <= 9;
    };
    if (reason.find("乐不思蜀") != std::string::npos) {
        return ally ? card.suit == Suit::Heart : card.suit != Suit::Heart;
    }
    if (reason.find("闪电") != std::string::npos) {
        return ally ? !isLightningHit(card) : isLightningHit(card);
    }
    if (reason.find("八卦阵") != std::string::npos) {
        return ally ? isRed(card.suit) : isBlack(card.suit);
    }
    if (reason.find("铁骑") != std::string::npos) {
        return ally ? isRed(card.suit) : isBlack(card.suit);
    }
    if (reason.find("刚烈") != std::string::npos) {
        return ally ? card.suit != Suit::Heart : card.suit == Suit::Heart;
    }
    if (reason.find("洛神") != std::string::npos) {
        return ally ? isBlack(card.suit) : isRed(card.suit);
    }
    return ally ? isRed(card.suit) : isBlack(card.suit);
}

int wuxieBasePreference(const Ctx& c) {
    const CardType trick = static_cast<CardType>(c.req.cardType);
    const int target = c.req.target;
    const int user = c.req.source;
    const int attTarget = attitude(c.s, c.self, target);
    bool harmful = false;
    switch (trick) {
        case CardType::GuoHeChaiQiao:
        case CardType::ShunShouQianYang:
        case CardType::JueDou:
        case CardType::NanManRuQin:
        case CardType::WanJianQiFa:
        case CardType::LeBuSiShu:
        case CardType::ShanDian:
            harmful = true;
            break;
        default:
            harmful = false;
            break;
    }
    if (trick == CardType::JieDaoShaRen) {
        if (attTarget == kAlly) return 1;
        const int attUser = attitude(c.s, c.self, user);
        if (attUser == kAlly && attTarget == kEnemy) return -1;
        return 0;
    }
    if (harmful) {
        if (attTarget == kAlly) return 1;
        if (attTarget == kEnemy) return -1;
        return 0;
    }
    // Beneficial trick: cancel if it helps an enemy, keep if it helps us.
    if (attTarget == kEnemy) return 1;
    if (attTarget == kAlly) return -1;
    return 0;
}

ActionResponse decideAskCard(const Ctx& c) {
    const ActionRequest& req = c.req;
    const PlayerView* me = c.me;
    if (!me) return makePass(req);
    auto findMethod = [&](const std::string& id) -> const ActionOption* {
        for (const ActionOption& m : req.methods) if (m.skillId == id) return &m;
        return nullptr;
    };
    const std::string& purpose = req.purpose;
    const bool hasBagua = findMethod("bagua") != nullptr;
    const bool hasHujia = findMethod("hujia") != nullptr;
    const bool hasJijiang = findMethod("jijiang") != nullptr;

    if (purpose == "sha_shan" || purpose == "wanjian_shan" || purpose == "hujia_response") {
        if (purpose == "hujia_response") {
            const bool helpLord = c.lordSeat() >= 0 && attitude(c.s, c.self, c.lordSeat()) == kAlly;
            if (!helpLord) return makePass(req);
        }
        if (!req.cards.empty()) {
            if (purpose != "hujia_response" && hasBagua && me->hp <= 2) return makeUseSkill(req, "bagua");
            if (purpose == "hujia_response" && hasBagua && c.lordSeat() >= 0 && c.player(c.lordSeat())->hp <= 2) {
                return makeUseSkill(req, "bagua");
            }
            return makeCards(req, ResponseType::RespondCard, chooseBestSingleCard(c, req.cards));
        }
        if (hasBagua) return makeUseSkill(req, "bagua");
        if (hasHujia && purpose != "hujia_response") return makeUseSkill(req, "hujia");
        return makePass(req);
    }

    if (purpose == "nanman_sha" || purpose == "duel_sha" || purpose == "jijiang_response" ||
        purpose == "jiedao_sha" || purpose == "qinglong_sha") {
        if (purpose == "jijiang_response") {
            const int lord = c.lordSeat();
            if (lord < 0 || attitude(c.s, c.self, lord) != kAlly) return makePass(req);
        }
        if (purpose == "jiedao_sha") {
            // The holder is asked to use Sha on req.target; refuse if that target is an ally.
            if (attitude(c.s, c.self, req.target) == kAlly) return makePass(req);
        }
        if (!req.cards.empty()) {
            std::vector<int> chosen = chooseShaCards(c, req);
            if (!chosen.empty()) return makeCards(req, ResponseType::RespondCard, chosen);
        }
        if (hasJijiang) return makeUseSkill(req, "jijiang");
        return makePass(req);
    }

    if (purpose == "tao_self" || purpose == "tao_save") {
        if (req.cards.empty()) return makePass(req);
        if (purpose == "tao_save") {
            const int dying = req.target >= 0 ? req.target : req.source;
            if (attitude(c.s, c.self, dying) != kAlly) return makePass(req);
        }
        return makeCards(req, ResponseType::RespondCard, chooseBestSingleCard(c, req.cards));
    }

    if (purpose == "guicai") {
        if (req.cards.empty()) return makePass(req);
        const Card* oldCard = c.card(req.cardId);
        const int rel = (req.target >= 0) ? attitude(c.s, c.self, req.target) : kAlly;
        if (oldCard && guicaiCardGood(req.context, rel, *oldCard)) return makePass(req);
        int best = -1;
        int bestKv = 1000;
        for (int id : req.cards) {
            const Card* card = c.card(id);
            if (!card) continue;
            if (!guicaiCardGood(req.context, rel, *card)) continue;
            const int kv = keepValue(c, *card);
            if (kv < bestKv) {
                bestKv = kv;
                best = id;
            }
        }
        if (best >= 0) return makeCards(req, ResponseType::RespondCard, {best});
        return makePass(req);
    }

    if (purpose == "sha" || purpose == "jijiang_play") {
        if (!req.cards.empty()) {
            std::vector<int> chosen = chooseShaCards(c, req);
            if (!chosen.empty()) return makeCards(req, ResponseType::RespondCard, chosen);
        }
        if (hasJijiang) return makeUseSkill(req, "jijiang");
        return makePass(req);
    }

    // Generic fallbacks.
    if (!req.cards.empty()) return makeCards(req, ResponseType::RespondCard, chooseBestSingleCard(c, req.cards));
    if (hasBagua) return makeUseSkill(req, "bagua");
    if (hasHujia) return makeUseSkill(req, "hujia");
    if (hasJijiang) return makeUseSkill(req, "jijiang");
    return makePass(req);
}

ActionResponse decideChooseOption(const Ctx& c) {
    const ActionRequest& req = c.req;
    const PlayerView* me = c.me;
    if (!me || req.options.empty()) return makeChoose(req, -1);
    const std::string& p = req.purpose;
    auto indexOfOption = [&](const std::string& label) -> int {
        for (std::size_t i = 0; i < req.options.size(); ++i) if (req.options[i] == label) return static_cast<int>(i);
        return -1;
    };
    auto yesNo = [&](bool yes) { return makeChoose(req, yes ? indexOfOption("发动") >= 0 ? indexOfOption("发动") : 0 : indexOfOption("取消") >= 0 ? indexOfOption("取消") : 1); };

    if (p == "tieji" || p == "tuxi" || p == "cixiong" || p == "qilin") return yesNo(true);
    if (p == "guanshi") {
        const bool yes = attitude(c.s, c.self, req.target) != kAlly;
        return yesNo(yes);
    }
    if (p == "hanbing") {
        const PlayerView* t = c.player(req.target);
        const bool yes = t && attitude(c.s, c.self, req.target) == kEnemy && t->hp > 1;
        return yesNo(yes);
    }
    if (p == "qinglong") {
        const PlayerView* t = c.player(req.target);
        int sources = countShaPotential(c, *me);
        if (hasZhangba(*me) && me->handCount >= 2) sources += 1;
        const bool yes = t && attitude(c.s, c.self, req.target) == kEnemy && sources > 0;
        return yesNo(yes);
    }
    if (p == "liuli") {
        bool enemyReachable = false;
        for (const PlayerView& other : c.s.players) {
            if (!other.alive || other.seat == c.self || other.seat == req.source) continue;
            if (attitude(c.s, c.self, other.seat) == kEnemy) enemyReachable = true;
        }
        const bool hasCost = me->handCount > 0 || !me->equips.empty();
        return yesNo(enemyReachable && hasCost);
    }
    if (p == "liuyi") return yesNo(true);
    if (p == "luoyi") {
        const int resources = countShaPotential(c, *me) + ([&]() {
            int n = 0;
            for (const Card& card : me->hand) if (card.type == CardType::JueDou) ++n;
            return n;
        })();
        return yesNo(resources > 0 && me->hp >= 2);
    }
    if (p == "cixiong_choice") {
        const int discardIdx = indexOfOption("弃置一张手牌");
        if (discardIdx >= 0 && me->handCount > 0) return makeChoose(req, discardIdx);
        return makeChoose(req, 0);
    }
    if (p == "ganglie_choice") {
        // First option is either discard-two or take-damage; both are index 0.
        return makeChoose(req, 0);
    }
    if (p == "liuli_target") {
        int best = 0;
        int bestScore = -1000;
        for (std::size_t i = 0; i < req.optionCards.size(); ++i) {
            const int seat = req.optionCards[i];
            const PlayerView* t = c.player(seat);
            if (!t) continue;
            int score = 0;
            if (attitude(c.s, c.self, seat) == kEnemy) score += 60;
            else if (attitude(c.s, c.self, seat) == kAlly) score -= 60;
            score += (t->maxHp - t->hp) * 3 - t->handCount * 2;
            if (score > bestScore) { bestScore = score; best = static_cast<int>(i); }
        }
        return makeChoose(req, best);
    }
    if (p == "yiji_target") {
        int best = 0;
        int bestScore = -1000;
        for (std::size_t i = 0; i < req.optionCards.size(); ++i) {
            const int seat = req.optionCards[i];
            const PlayerView* t = c.player(seat);
            if (!t) continue;
            int score = 0;
            if (attitude(c.s, c.self, seat) == kAlly) score += 50;
            else if (attitude(c.s, c.self, seat) == kEnemy) score -= 100;
            score -= t->handCount * 8;
            if (seat == c.self) score += 6;
            if (t->hp <= 2) score += 12;
            if (score > bestScore) { bestScore = score; best = static_cast<int>(i); }
        }
        return makeChoose(req, best);
    }
    if (p == "fanjian_suit") {
        const PlayerView* zhou = c.player(req.source);
        int counts[4] = {0, 0, 0, 0};
        if (zhou) {
            for (const Card& card : zhou->hand) {
                if (card.suit != Suit::None) counts[static_cast<int>(card.suit)] += 1;
            }
        }
        int best = 0;
        for (int i = 1; i < 4; ++i) if (counts[i] > counts[best]) best = i;
        return makeChoose(req, best);
    }
    if (p == "qilin_horse") {
        int best = 0;
        for (std::size_t i = 0; i < req.optionCards.size(); ++i) {
            const Card* card = c.card(req.optionCards[i]);
            if (card && isDefensiveHorse(card->type)) { best = static_cast<int>(i); break; }
        }
        return makeChoose(req, best);
    }
    if (req.options.size() >= 2 && req.options[0] == "发动") {
        return makeChoose(req, 0);
    }
    return makeChoose(req, 0);
}

ActionResponse decideChooseTarget(const Ctx& c) {
    const ActionRequest& req = c.req;
    std::vector<int> enemies;
    std::vector<int> others;
    for (int t : req.targets) {
        if (t == c.self) continue;
        const int att = attitude(c.s, c.self, t);
        if (att == kEnemy) enemies.push_back(t);
        else others.push_back(t);
    }
    auto byHand = [&](int a, int b) {
        const PlayerView* pa = c.player(a);
        const PlayerView* pb = c.player(b);
        double sa = (pa ? pa->handCount * 10 - pa->hp : 0) + (attitude(c.s, c.self, a) == kEnemy ? 100 : 0);
        double sb = (pb ? pb->handCount * 10 - pb->hp : 0) + (attitude(c.s, c.self, b) == kEnemy ? 100 : 0);
        return sa > sb;
    };
    std::sort(enemies.begin(), enemies.end(), byHand);
    std::vector<int> chosen;
    const int want = req.maxTargets > 0 ? req.maxTargets : 1;
    for (int t : enemies) {
        if (static_cast<int>(chosen.size()) >= want) break;
        chosen.push_back(t);
    }
    if (chosen.empty()) {
        const int need = std::max(1, req.minTargets);
        for (int t : req.targets) {
            if (static_cast<int>(chosen.size()) >= need) break;
            chosen.push_back(t);
        }
    }
    ActionResponse r;
    r.type = ResponseType::Choose;
    r.requestId = req.requestId;
    r.targetIds = chosen;
    return r;
}

ActionResponse decideWuguPick(const Ctx& c) {
    const ActionRequest& req = c.req;
    int best = -1;
    int bestScore = -1;
    for (int id : req.cards) {
        const Card* card = c.card(id);
        if (!card) continue;
        const int score = pickValue(*card, c.me);
        if (score > bestScore) {
            bestScore = score;
            best = id;
        }
    }
    if (best < 0 && !req.cards.empty()) best = req.cards[0];
    return makeCards(req, ResponseType::Choose, best >= 0 ? std::vector<int>{best} : std::vector<int>{});
}

ActionResponse decideDiscard(const Ctx& c) {
    const ActionRequest& req = c.req;
    const int need = std::min(req.minCards > 0 ? req.minCards : req.maxCards, static_cast<int>(req.cards.size()));
    if (need <= 0) return makeCards(req, ResponseType::Discard, {});
    std::vector<int> ids = sortedCardsByKeep(c, req.cards);
    if (static_cast<int>(ids.size()) > need) ids.resize(static_cast<std::size_t>(need));
    return makeCards(req, ResponseType::Discard, ids);
}

ActionResponse decideArrange(const Ctx& c) {
    const ActionRequest& req = c.req;
    std::vector<int> ids = req.cards;
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) {
        const Card* ca = c.card(a);
        const Card* cb = c.card(b);
        const int va = ca ? pickValue(*ca, c.me) : 0;
        const int vb = cb ? pickValue(*cb, c.me) : 0;
        return va > vb;
    });
    std::vector<int> top;
    std::vector<int> bottom;
    for (int id : ids) {
        const Card* card = c.card(id);
        const int v = card ? pickValue(*card, c.me) : 0;
        if (v >= 58 && top.size() < 3) top.push_back(id);
        else bottom.push_back(id);
    }
    if (top.empty() && !ids.empty()) {
        top.push_back(ids.front());
        bottom.erase(bottom.begin());
    }
    ActionResponse r;
    r.type = ResponseType::Arrange;
    r.requestId = req.requestId;
    r.cardIds = top;
    r.bottomIds = bottom;
    return r;
}

ActionResponse decidePlayAction(const Ctx& c) {
    const ActionRequest& req = c.req;
    ActionResponse best;
    int bestScore = 0;
    best.type = ResponseType::EndPlay;
    best.requestId = req.requestId;

    for (const ActionOption& opt : req.actions) {
        const int score = scorePlayAction(c, opt);
        if (score > bestScore) {
            bestScore = score;
            best.type = ResponseType::PlayCard;
            best.skillId = opt.skillId;
            best.cardIds = opt.cardIds;
            best.targetIds = opt.targetIds;
            best.option = -1;
        }
    }
    SkillChoice skill = bestActiveSkill(c);
    if (skill.score > bestScore) {
        bestScore = skill.score;
        best = skill.resp;
        best.requestId = req.requestId;
    }
    // End the play phase once nothing scores above the keep threshold.
    if (bestScore < 16) {
        best = ActionResponse{};
        best.type = ResponseType::EndPlay;
        best.requestId = req.requestId;
    }
    return best;
}

}  // namespace

ActionResponse StandardAI::decide(const GameSnapshot& snapshot, const ActionRequest& request) {
    Ctx c(snapshot, request);
    if (c.self < 0 || c.self >= static_cast<int>(snapshot.players.size()) || !c.me) {
        ActionResponse fallback;
        fallback.requestId = request.requestId;
        fallback.type = request.kind == RequestKind::PlayAction ? ResponseType::EndPlay : ResponseType::Pass;
        return fallback;
    }

    switch (request.kind) {
        case RequestKind::PlayAction:
            return decidePlayAction(c);
        case RequestKind::AskCard:
            return decideAskCard(c);
        case RequestKind::AskWuxie: {
            if (request.cards.empty()) return makePass(request);
            const int base = wuxieBasePreference(c);
            const bool shouldPlay = ((request.depth % 2) == 0) ? (base > 0) : (base < 0);
            if (!shouldPlay) return makePass(request);
            return makeCards(request, ResponseType::RespondCard, {request.cards[0]});
        }
        case RequestKind::ChooseCards:
            if (request.purpose == "wugu_pick") return decideWuguPick(c);
            if (request.minCards > 0 && !request.cards.empty()) {
                std::vector<int> ids = pickLowestCards(c, request.cards, request.minCards);
                return makeCards(request, ResponseType::Choose, ids);
            }
            return makeCards(request, ResponseType::Choose, {});
        case RequestKind::ChooseTarget:
            return decideChooseTarget(c);
        case RequestKind::ChooseOption:
            return decideChooseOption(c);
        case RequestKind::Discard:
            return decideDiscard(c);
        case RequestKind::ArrangeTop:
            return decideArrange(c);
        case RequestKind::ResponsePlay:
            return makePass(request);
    }
    return makePass(request);
}

}  // namespace sgs
