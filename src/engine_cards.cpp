#include "sgs/engine.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace sgs {

namespace {

bool hasId(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::string joinPlayerNames(const Engine& e, const std::vector<int>& seats) {
    std::string out;
    for (std::size_t i = 0; i < seats.size(); ++i) {
        if (i > 0) out += "、";
        if (seats[i] >= 0 && seats[i] < e.playerCount()) out += e.player(seats[i]).general.name;
    }
    return out;
}

}  // namespace

// ===========================================================================
// Legal play enumeration
// ===========================================================================

void Engine::appendPlayActions(std::vector<ActionOption>& out, int seat, const std::vector<int>& physical,
                               CardType type, Suit suit, int rank, const std::string& skillId,
                               std::size_t handAfter, int removedEquipCard) const {
    (void)rank;
    const PlayerState& p = player(seat);
    const std::string prefix = skillId.empty() ? std::string() : ("【" + skillName(skillId) + "】");
    const std::string vname = cardTypeName(type);

    auto makeOption = [&](std::vector<int> targets) {
        const bool blackTrick = (isTrick(type) || isDelayedTrick(type)) && isBlack(suit);
        if (blackTrick) {
            std::vector<int> filtered;
            for (int t : targets) {
                if (!hasSkill(t, "weimu")) filtered.push_back(t);
            }
            if (filtered.size() != targets.size() && targets.size() == 1) return;
            // 多目标牌若包含帷幕角色，按剩余合法目标重新生成（单目标牌直接剔除）。
            targets = std::move(filtered);
            if (type == CardType::ShanDian && hasSkill(seat, "weimu")) return;
        }
        ActionOption opt;
        opt.type = ResponseType::PlayCard;
        opt.skillId = skillId;
        opt.cardIds = physical;
        opt.targetIds = std::move(targets);
        opt.cardType = static_cast<int>(type);
        opt.label = prefix + vname;
        if (!opt.targetIds.empty()) opt.label += " → " + joinPlayerNames(*this, opt.targetIds);
        out.push_back(std::move(opt));
    };

    switch (type) {
        case CardType::Sha:
        case CardType::HuoSha:
        case CardType::LeiSha: {
            const bool tianyiWin = skillUseCount(seat, "tianyi.win") > 0;
            const bool tianyiLose = skillUseCount(seat, "tianyi.lose") > 0;
            const int shaPerTurn = 1 + (tianyiWin ? 1 : 0);
            if (tianyiLose) break;
            if (!shaUnlimited(seat) && shaUsed_[static_cast<std::size_t>(seat)] >= shaPerTurn) break;
            std::vector<int> targets;
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t)) continue;
                if (!tianyiWin && !inAttackRange(seat, t, removedEquipCard)) continue;
                if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
                targets.push_back(t);
            }
            if (targets.empty()) break;
            // 方天画戟 only triggers when the physical 【杀】 is the user's last hand card;
            // a card converted from the equipment zone is never a hand card.
            const int weaponId = weaponCardId(seat);
            const bool fangtian = removedEquipCard < 0 && handAfter == 0 && weaponId >= 0 &&
                                  weaponId != removedEquipCard && card(weaponId).type == CardType::FangTianHuaJi;
            const int maxTargets = std::min<int>(static_cast<int>(targets.size()), 1 + (tianyiWin ? 1 : 0) + (fangtian ? 2 : 0));
            std::vector<int> cur;
            auto gen = [&](auto&& self, std::size_t start) -> void {
                if (!cur.empty()) makeOption(cur);
                if (static_cast<int>(cur.size()) >= maxTargets) return;
                for (std::size_t i = start; i < targets.size(); ++i) {
                    cur.push_back(targets[i]);
                    self(self, i + 1);
                    cur.pop_back();
                }
            };
            gen(gen, 0);
            break;
        }
        case CardType::Tao:
            if (p.hp < p.maxHp) makeOption({});
            break;
        case CardType::Jiu:
            // 酒（使用方法Ⅰ）：出牌阶段每回合限一次，令本回合下一张【杀】伤害基数+1。
            if (skillUseCount(seat, "jiu") == 0) makeOption({});
            break;
        case CardType::HuoGong:
            for (int t = 0; t < playerCount(); ++t) {
                if (!alive(t) || player(t).hand.empty()) continue;
                makeOption({t});
            }
            break;
        case CardType::TieSuo: {
            // 铁索连环：可指定一至两名角色（包括自己），分别横置或重置。
            std::vector<int> all;
            for (int t = 0; t < playerCount(); ++t) {
                if (alive(t)) all.push_back(t);
            }
            for (int t : all) makeOption({t});
            for (std::size_t i = 0; i < all.size(); ++i) {
                for (std::size_t j = i + 1; j < all.size(); ++j) makeOption({all[i], all[j]});
            }
            break;
        }
        case CardType::BingLiang: {
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t)) continue;
                const int maxDist = hasSkill(seat, "duanliang") ? 2 : 1;
                if (distance(seat, t) > maxDist) continue;
                bool already = false;
                for (int jid : player(t).judge) {
                    const CardType jt =
                        (static_cast<std::size_t>(jid) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(jid)] >= 0)
                            ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(jid)])
                            : card(jid).type;
                    if (jt == CardType::BingLiang) already = true;
                }
                if (!already) makeOption({t});
            }
            break;
        }
        case CardType::GuoHeChaiQiao:
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t) || cardCountInZones(t) == 0) continue;
                makeOption({t});
            }
            break;
        case CardType::ShunShouQianYang:
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t) || cardCountInZones(t) == 0) continue;
                if (hasSkill(t, "qianxun")) continue;
                if (!hasSkill(seat, "qicai") && distance(seat, t) > 1) continue;
                makeOption({t});
            }
            break;
        case CardType::JueDou:
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t)) continue;
                if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
                makeOption({t});
            }
            break;
        case CardType::LeBuSiShu: {
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t) || hasSkill(t, "qianxun")) continue;
                bool already = false;
                for (int jid : player(t).judge) {
                    const CardType jt =
                        (static_cast<std::size_t>(jid) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(jid)] >= 0)
                            ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(jid)])
                            : card(jid).type;
                    if (jt == CardType::LeBuSiShu) already = true;
                }
                if (!already) makeOption({t});
            }
            break;
        }
        case CardType::ShanDian: {
            bool already = false;
            for (int jid : p.judge) {
                const CardType jt =
                    (static_cast<std::size_t>(jid) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(jid)] >= 0)
                        ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(jid)])
                        : card(jid).type;
                if (jt == CardType::ShanDian) already = true;
            }
            if (!already) makeOption({});
            break;
        }
        case CardType::JieDaoShaRen: {
            for (int a = 0; a < playerCount(); ++a) {
                if (a == seat || !alive(a)) continue;
                if (weaponCardId(a) < 0) continue;
                for (int b = 0; b < playerCount(); ++b) {
                    if (b == a || !alive(b)) continue;
                    if (hasSkill(b, "kongcheng") && player(b).hand.empty()) continue;
                    if (!inAttackRange(a, b)) continue;
                    makeOption({a, b});
                }
            }
            break;
        }
        case CardType::WuZhongShengYou:
        case CardType::NanManRuQin:
        case CardType::WanJianQiFa:
        case CardType::TaoYuanJieYi:
        case CardType::WuGuFengDeng:
            makeOption({});
            break;
        case CardType::Shan:
        case CardType::WuXieKeJi:
            break;
        default:
            if (isEquipment(type)) makeOption({});
            break;
    }
}

std::vector<ActionOption> Engine::collectPlayActions(int seat) const {
    std::vector<ActionOption> out;
    if (seat < 0 || seat >= playerCount() || !alive(seat)) return out;
    const PlayerState& p = player(seat);
    const std::size_t handSize = p.hand.size();
    for (int id : p.hand) {
        const Card c = card(id);
        const std::size_t handAfter = handSize > 0 ? handSize - 1 : 0;
        const Suit esuit = effectiveSuit(seat, c);
        if (c.type != CardType::Shan && c.type != CardType::WuXieKeJi) {
            appendPlayActions(out, seat, {id}, c.type, esuit, c.rank, "", handAfter);
        }
        for (const std::string& sid : p.skills) {
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            const int viewed = sk.viewAs(*this, seat, c, ViewAsUse::Play, -1);
            if (viewed < 0) continue;
            const CardType vt = static_cast<CardType>(viewed);
            if (vt == c.type) continue;
            appendPlayActions(out, seat, {id}, vt, esuit, c.rank, sid, handAfter);
        }
    }
    // View-as skills may also convert cards sitting in the equipment zone
    // (武圣 red equipment -> 杀, 奇袭 black equipment -> 过河拆桥,
    //  国色 diamond equipment -> 乐不思蜀). Using such a card removes it from
    // the equipment zone before targets are checked, so weapon range / horse
    // distance contributed by that very card no longer applies.
    const std::size_t equipsSnapshot = p.equips.size();
    for (std::size_t ei = 0; ei < equipsSnapshot; ++ei) {
        const int id = p.equips[ei];
        const Card c = card(id);
        for (const std::string& sid : p.skills) {
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            const int viewed = sk.viewAs(*this, seat, c, ViewAsUse::Play, -1);
            if (viewed < 0) continue;
            const CardType vt = static_cast<CardType>(viewed);
            if (vt == c.type) continue;
            appendPlayActions(out, seat, {id}, vt, effectiveSuit(seat, c), c.rank, sid, handSize, id);
        }
    }
    return out;
}

std::vector<ActionOption> Engine::collectActiveSkills(int seat) const {
    std::vector<ActionOption> out;
    if (seat < 0 || seat >= playerCount() || !alive(seat)) return out;
    const PlayerState& p = player(seat);

    auto shaTargets = [&]() {
        std::vector<int> targets;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == seat || !alive(t) || !inAttackRange(seat, t)) continue;
            if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
            targets.push_back(t);
        }
        return targets;
    };

    // Weapon skill: Zhangba Shemao (two hand cards as Sha)
    const int wid = weaponCardId(seat);
    if (wid >= 0 && card(wid).type == CardType::ZhangBaSheMao && p.hand.size() >= 2 &&
        (shaUnlimited(seat) || shaUsed_[static_cast<std::size_t>(seat)] == 0)) {
        const std::vector<int> targets = shaTargets();
        if (!targets.empty()) {
            ActionOption opt;
            opt.type = ResponseType::UseSkill;
            opt.skillId = "zhangba";
            opt.label = "【丈八蛇矛】将两张手牌当【杀】使用";
            opt.cardIds = p.hand;
            opt.targetIds = targets;
            opt.minCards = 2;
            opt.maxCards = 2;
            opt.minTargets = 1;
            opt.maxTargets = 1;
            out.push_back(std::move(opt));
        }
    }

    // Lord skill: Jijiang (Liu Bei asks Shu allies for a Sha)
    if (hasSkill(seat, "jijiang") && isLord(seat) &&
        (shaUnlimited(seat) || shaUsed_[static_cast<std::size_t>(seat)] == 0)) {
        bool hasShuAlly = false;
        for (int t = 0; t < playerCount(); ++t) {
            if (t != seat && alive(t) && player(t).general.kingdom == Kingdom::Shu) hasShuAlly = true;
        }
        const std::vector<int> targets = shaTargets();
        if (hasShuAlly && !targets.empty()) {
            ActionOption opt;
            opt.type = ResponseType::UseSkill;
            opt.skillId = "jijiang";
            opt.label = "【激将】令其他蜀势力角色提供一张【杀】";
            opt.targetIds = targets;
            opt.minTargets = 1;
            opt.maxTargets = 1;
            out.push_back(std::move(opt));
        }
    }

    for (const std::string& sid : p.skills) {
        auto it = skillIndex_.find(sid);
        if (it == skillIndex_.end()) continue;
        ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
        if (!sk.activeAvailable(*this, seat)) continue;
        const SkillDef& def = sk.def();
        ActionOption opt;
        opt.type = ResponseType::UseSkill;
        opt.skillId = sid;
        opt.label = "【" + def.name + "】" + def.description;

        if (sid == "zhiheng") {
            // 制衡：弃置任意张牌（手牌或装备区），然后摸等量的牌。
            opt.cardIds = p.hand;
            for (int id : p.equips) opt.cardIds.push_back(id);
            opt.minCards = 1;
            opt.maxCards = static_cast<int>(opt.cardIds.size());
        } else if (sid == "kurou") {
            // no cost
        } else if (sid == "qiangxi") {
            // 强袭：出牌阶段单步指定攻击范围内一名其他角色（随后仅选择代价）。
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && inAttackRange(seat, t)) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "quhu") {
            // 驱虎：单步指定一名体力值大于自身且有手牌的其他角色拼点。
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && player(t).hp > player(seat).hp && !player(t).hand.empty()) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "tianyi") {
            // 天义：单步指定一名有手牌的其他角色拼点。
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && !player(t).hand.empty()) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "tiaoxin") {
            // 挑衅：单步指定一名攻击范围内含有自身的其他角色。
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && inAttackRange(t, seat)) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "qingnang") {
            opt.cardIds = p.hand;
            opt.minCards = 1;
            opt.maxCards = 1;
            for (int t = 0; t < playerCount(); ++t) {
                if (alive(t) && player(t).hp < player(t).maxHp) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "jieyin") {
            opt.cardIds = p.hand;
            opt.minCards = 2;
            opt.maxCards = 2;
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && player(t).general.gender == Gender::Male && player(t).hp < player(t).maxHp) {
                    opt.targetIds.push_back(t);
                }
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "lijian") {
            opt.cardIds = p.hand;
            for (int id : p.equips) opt.cardIds.push_back(id);
            opt.minCards = 1;
            opt.maxCards = 1;
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && player(t).general.gender == Gender::Male) opt.targetIds.push_back(t);
            }
            opt.minTargets = 2;
            opt.maxTargets = 2;
        } else if (sid == "fanjian") {
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t)) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        } else if (sid == "rende") {
            opt.cardIds = p.hand;
            opt.minCards = 1;
            opt.maxCards = static_cast<int>(p.hand.size());
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t)) opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        }
        out.push_back(std::move(opt));
    }
    // 主公技：其他势力的角色在自己出牌阶段获得的跨角色主动技能（黄天 / 制霸）。
    for (const char* crossId : {"huangtian", "zhiba"}) {
        auto it = skillIndex_.find(crossId);
        if (it == skillIndex_.end()) continue;
        ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
        if (!sk.activeAvailable(*this, seat)) continue;
        ActionOption opt;
        opt.type = ResponseType::UseSkill;
        opt.skillId = crossId;
        opt.label = "【" + sk.def().name + "】" + sk.def().description;
        if (std::string(crossId) == "zhiba") {
            // 制霸：其他吴势力角色可直接指定拥有制霸的主公作为拼点目标。
            for (int t = 0; t < playerCount(); ++t) {
                if (t == seat || !alive(t) || !isLord(t) || !hasSkill(t, "zhiba") || player(t).hand.empty()) continue;
                opt.targetIds.push_back(t);
            }
            opt.minTargets = 1;
            opt.maxTargets = 1;
        }
        out.push_back(std::move(opt));
    }
    return out;
}

// ===========================================================================
// Response card helpers
// ===========================================================================

bool Engine::interpretSelection(int seat, const std::vector<int>& cardIds, int requiredType, ViewAsUse use,
                                bool allowZhangba, std::string& skillId) const {
    skillId.clear();
    if (seat < 0 || seat >= playerCount()) return false;
    if (requiredType < 0) {
        return cardIds.size() == 1 && isInHand(seat, cardIds[0]);
    }
    if (cardIds.size() == 1) {
        const int cid = cardIds[0];
        const bool inHand = isInHand(seat, cid);
        const bool inEquip = isInEquip(seat, cid);
        if (!inHand && !inEquip) return false;
        const Card c = card(cid);
        // Equipment cards never share a basic card's type; only view-as skills
        // that officially accept equipment-zone cards may convert them.
        if (inHand && (static_cast<int>(c.type) == requiredType ||
                       (requiredType == static_cast<int>(CardType::Sha) && isShaType(c.type)))) {
            return true;
        }
        for (const std::string& sid : player(seat).skills) {
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            if (inEquip && !viewAsAllowsEquipZone(sid)) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (sk.viewAs(*this, seat, c, use, requiredType) == requiredType) {
                skillId = sid;
                return true;
            }
        }
        return false;
    }
    if (cardIds.size() == 2 && requiredType == static_cast<int>(CardType::Sha) && allowZhangba) {
        const int wid = weaponCardId(seat);
        if (wid < 0 || card(wid).type != CardType::ZhangBaSheMao) return false;
        if (cardIds[0] == cardIds[1]) return false;
        if (!isInHand(seat, cardIds[0]) || !isInHand(seat, cardIds[1])) return false;
        skillId = "zhangba";
        return true;
    }
    return false;
}

bool Engine::isValidResponseCard(int seat, int cardId, int requiredType) const {
    bool allowZhangba = false;
    const std::vector<int> candidates = responseCandidates(seat, requiredType, allowZhangba);
    return hasId(candidates, cardId);
}

std::vector<int> Engine::responseCandidates(int seat, int requiredType, bool& allowZhangba) const {
    allowZhangba = false;
    std::vector<int> out;
    if (seat < 0 || seat >= playerCount()) return out;
    const PlayerState& p = player(seat);
    for (int id : p.hand) {
        const Card c = card(id);
        if (static_cast<int>(c.type) == requiredType ||
            (requiredType == static_cast<int>(CardType::Sha) && isShaType(c.type))) {
            out.push_back(id);
            continue;
        }
        for (const std::string& sid : p.skills) {
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (sk.viewAs(*this, seat, c, ViewAsUse::Response, requiredType) == requiredType) {
                out.push_back(id);
                break;
            }
        }
    }
    // Response view-as skills that accept equipment-zone cards: 武圣 (red
    // card as 杀) and 急救 (red card as 桃 outside the owner's turn).
    for (int id : p.equips) {
        const Card c = card(id);
        for (const std::string& sid : p.skills) {
            if (!viewAsAllowsEquipZone(sid)) continue;
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (sk.viewAs(*this, seat, c, ViewAsUse::Response, requiredType) == requiredType) {
                out.push_back(id);
                break;
            }
        }
    }
    if (requiredType == static_cast<int>(CardType::Sha) && p.hand.size() >= 2) {
        const int wid = weaponCardId(seat);
        if (wid >= 0 && card(wid).type == CardType::ZhangBaSheMao) {
            allowZhangba = true;
            // 丈八蛇矛 consumes two hand cards, but single red equipment cards
            // must stay listed so 武圣 can still turn them into 【杀】.
            for (int id : p.hand) {
                if (!hasId(out, id)) out.push_back(id);
            }
        }
    }
    return out;
}

// ===========================================================================
// Generic ask helpers
// ===========================================================================

Task<int> Engine::chooseOption(int seat, const std::string& title, const std::string& prompt,
                               std::vector<std::string> options, std::vector<int> optionCards,
                               const std::string& skillId, const std::string& purpose, int source, int target,
                               int cardType, bool canCancel) {
    if (finished_ || !alive(seat) || options.empty()) co_return -1;
    ActionRequest req;
    req.kind = RequestKind::ChooseOption;
    req.player = seat;
    req.title = title;
    req.prompt = prompt;
    req.skillId = skillId;
    req.purpose = purpose;
    req.source = source;
    req.target = target;
    req.cardType = cardType;
    req.options = std::move(options);
    req.optionCards = std::move(optionCards);
    req.canCancel = canCancel;
    while (!finished_) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return -1;
        if (resp.type == ResponseType::Pass) {
            if (canCancel) co_return -1;
        } else if (resp.type == ResponseType::Choose && resp.option >= 0 &&
                   resp.option < static_cast<int>(req.options.size())) {
            co_return resp.option;
        }
        emit(makeEvent(RenderEventType::Error, seat, "选项无效，请重新选择"));
    }
    co_return -1;
}

Task<bool> Engine::askYesNo(int seat, const std::string& title, const std::string& prompt,
                            const std::string& skillId, const std::string& purpose, int source, int target,
                            int cardType) {
    const int idx = co_await chooseOption(seat, title, prompt, {"发动", "取消"}, {-1, -1}, skillId, purpose,
                                          source, target, cardType, false);
    co_return idx == 0;
}

Task<std::vector<int>> Engine::askDiscard(int seat, int count, const std::string& title, const std::string& prompt,
                                          const std::string& skillId, const std::string& purpose, bool allowEquip,
                                          bool canCancel, int excludedEquipCard) {
    std::vector<int> result;
    if (finished_ || !alive(seat) || count <= 0) co_return result;
    std::vector<int> candidates = player(seat).hand;
    if (allowEquip) {
        for (int id : player(seat).equips) {
            // 贯石斧 itself may never be discarded to pay its own cost.
            if (id == excludedEquipCard) continue;
            candidates.push_back(id);
        }
    }
    if (static_cast<int>(candidates.size()) < count) co_return result;

    ActionRequest req;
    req.kind = RequestKind::Discard;
    req.player = seat;
    req.title = title;
    req.prompt = prompt;
    req.skillId = skillId;
    req.purpose = purpose;
    req.cards = candidates;
    req.minCards = count;
    req.maxCards = count;
    req.canCancel = canCancel;
    while (!finished_) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return result;
        if (resp.type == ResponseType::Pass && canCancel) co_return result;
        bool ok = resp.type == ResponseType::Discard || resp.type == ResponseType::Choose;
        std::vector<int> chosen;
        if (ok) {
            for (int id : resp.cardIds) {
                if (!hasId(candidates, id) || hasId(chosen, id)) {
                    ok = false;
                    break;
                }
                chosen.push_back(id);
            }
        }
        if (!ok || static_cast<int>(chosen.size()) != count) {
            emit(makeEvent(RenderEventType::Error, seat, "弃牌选择不合法，请重新选择"));
            continue;
        }
        for (int id : chosen) {
            if (isInHand(seat, id)) discardHandCards(seat, {id}, title);
            else if (isInEquip(seat, id)) discardEquipCard(seat, id, title);
        }
        co_return chosen;
    }
    co_return result;
}

Task<int> Engine::chooseCardFromPlayer(int chooser, int victim, const std::string& title, const std::string& purpose,
                                       const std::string& skillId) {
    if (finished_ || !alive(chooser) || !alive(victim) || cardCountInZones(victim) == 0) co_return -1;
    std::vector<std::string> options;
    std::vector<int> optionCards;
    if (!player(victim).hand.empty()) {
        options.push_back("一张手牌（随机）");
        optionCards.push_back(-1);
    }
    for (int id : player(victim).equips) {
        options.push_back("装备区的 " + cardLabel(id));
        optionCards.push_back(id);
    }
    for (int id : player(victim).judge) {
        options.push_back("判定区的 " + cardLabel(id));
        optionCards.push_back(id);
    }
    if (options.empty()) co_return -1;
    const int idx = co_await chooseOption(chooser, title, "选择 " + player(victim).general.name + " 区域内的一张牌",
                                          options, optionCards, skillId, purpose, -1, victim, -1, false);
    if (finished_ || idx < 0 || idx >= static_cast<int>(optionCards.size())) co_return -1;
    if (optionCards[static_cast<std::size_t>(idx)] == -1) {
        co_return randomHandCard(victim);
    }
    co_return optionCards[static_cast<std::size_t>(idx)];
}

// ===========================================================================
// Play action execution
// ===========================================================================

Task<void> Engine::executePlayAction(int seat, const ActionOption& option) {
    if (finished_ || !alive(seat) || option.cardIds.empty()) co_return;
    const int cardId = option.cardIds[0];
    const Card c = card(cardId);
    CardType virtualType = c.type;
    Suit virtualSuit = effectiveSuit(seat, c);
    int virtualRank = c.rank;
    std::string effectiveSkill = option.skillId;

    if (!effectiveSkill.empty()) {
        auto it = skillIndex_.find(effectiveSkill);
        if (it == skillIndex_.end()) co_return;
        ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
        const int viewed = sk.viewAs(*this, seat, c, ViewAsUse::Play, -1);
        if (viewed < 0) co_return;
        virtualType = static_cast<CardType>(viewed);
    } else {
        effectiveSkill.clear();
    }

    // 【朱雀羽扇】：使用普通【杀】时可询问是否改为火【杀】使用。
    if (virtualType == CardType::Sha) {
        const int wid = weaponCardId(seat);
        if (wid >= 0 && card(wid).type == CardType::ZhuQueFan) {
            const bool turnFire = co_await askYesNo(seat, "朱雀羽扇", "是否将普通【杀】当火【杀】使用？", "zhuque",
                                                    "zhuque", seat,
                                                    option.targetIds.empty() ? -1 : option.targetIds[0],
                                                    static_cast<int>(CardType::Sha));
            if (finished_ || !alive(seat)) co_return;
            if (turnFire) {
                virtualType = CardType::HuoSha;
                if (effectiveSkill.empty()) effectiveSkill = "zhuque";
                emitSkill(seat, "朱雀羽扇", player(seat).general.name + " 发动【朱雀羽扇】，将普通【杀】当火【杀】使用");
            }
        }
    }

    // 【酒】（使用方法Ⅰ）：本回合使用的下一张【杀】伤害基数+1，声明使用【杀】时消耗酒标记。
    int jiuBonus = 0;
    if (isShaType(virtualType) && player(seat).drunk) {
        jiuBonus = 1;
        players_[static_cast<std::size_t>(seat)].drunk = false;
    }

    std::vector<int> cards = option.cardIds;
    // The physical cards may mix hand cards and equipment cards (武圣 / 奇袭 /
    // 国色); moveOwnCardsOut handles both zones and their leave-zone effects.
    moveOwnCardsOut(seat, cards, Zone::Table);

    CardUse use;
    use.user = seat;
    use.type = virtualType;
    use.suit = virtualSuit;
    use.rank = virtualRank;
    use.physical = cards;
    use.targets = option.targetIds;
    use.skillId = effectiveSkill;
    use.bonusDamage = jiuBonus;

    if (isShaType(virtualType)) {
        ++shaUsed_[static_cast<std::size_t>(seat)];
    }

    // Expand automatic target sets.
    if (virtualType == CardType::NanManRuQin || virtualType == CardType::WanJianQiFa) {
        use.targets.clear();
        int cur = seat;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == seat) break;
            if ((isTrick(virtualType) || isDelayedTrick(virtualType)) && isBlack(virtualSuit) && hasSkill(cur, "weimu")) continue;
            use.targets.push_back(cur);
        }
    } else if (virtualType == CardType::TaoYuanJieYi || virtualType == CardType::WuGuFengDeng) {
        use.targets.clear();
        use.targets.push_back(seat);
        int cur = seat;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == seat) break;
            if ((isTrick(virtualType) || isDelayedTrick(virtualType)) && isBlack(virtualSuit) && hasSkill(cur, "weimu")) continue;
            use.targets.push_back(cur);
        }
    } else if (virtualType == CardType::WuZhongShengYou || virtualType == CardType::Tao) {
        use.targets = {seat};
    } else if (isEquipment(virtualType)) {
        use.targets.clear();
    }

    std::string text;
    if (effectiveSkill.empty()) {
        text = player(seat).general.name + " 使用了 " + cardLabel(c);
    } else {
        text = player(seat).general.name + " 发动【" + skillName(effectiveSkill) + "】，将 " + cardLabel(c) + " 当【" +
               cardTypeName(virtualType) + "】使用";
    }
    if (!use.targets.empty() && virtualType != CardType::WuZhongShengYou && virtualType != CardType::Tao &&
        !isEquipment(virtualType)) {
        text += "，目标：" + joinPlayerNames(*this, use.targets);
    }

    RenderEvent ev = makeEvent(RenderEventType::UseCard, seat, text);
    ev.cardId = cardId;
    ev.cardType = static_cast<int>(virtualType);
    ev.cardIds = cards;
    ev.target = use.targets.empty() ? -1 : use.targets[0];
    ev.targetIds = use.targets;
    ev.skillId = effectiveSkill;
    emit(ev);

    co_await executeCardUse(use);
}

Task<void> Engine::executeCardUse(CardUse use) {
    if (finished_ || use.user < 0 || use.user >= playerCount() || !alive(use.user)) co_return;
    switch (use.type) {
        case CardType::Sha:
        case CardType::HuoSha:
        case CardType::LeiSha:
            co_await resolveShaUse(use);
            break;
        case CardType::Tao:
            co_await resolveBasicTao(use);
            break;
        case CardType::Jiu:
            // 酒（使用方法Ⅰ，出牌阶段）：标记本回合内下一张【杀】伤害基数+1。
            players_[static_cast<std::size_t>(use.user)].drunk = true;
            markSkillUse(use.user, "jiu", 1);
            emitInfo(player(use.user).general.name + " 使用了【酒】，本回合下一张【杀】的伤害基数+1");
            emitSkill(use.user, "酒", player(use.user).general.name + " 进入酒状态");
            break;
        case CardType::LeBuSiShu:
        case CardType::ShanDian:
        case CardType::BingLiang: {
            const int target = use.type == CardType::ShanDian
                                   ? use.user
                                   : (use.targets.empty() ? use.user : use.targets[0]);
            if (!alive(target) || use.physical.empty()) break;
            const int cardId = use.physical[0];
            attachToZone(cardId, Zone::Judge, target);
            if (static_cast<std::size_t>(cardId) < delayedAs_.size()) {
                delayedAs_[static_cast<std::size_t>(cardId)] = static_cast<int>(use.type);
            }
            emit(makeEvent(RenderEventType::Info, target,
                           "【" + std::string(cardTypeName(use.type)) + "】置于 " + player(target).general.name + " 的判定区"));
            break;
        }
        case CardType::Shan:
        case CardType::WuXieKeJi:
            break;
        default:
            if (isEquipment(use.type)) {
                co_await resolveEquipment(use);
            } else if (isTrick(use.type)) {
                TriggerContext tctx;
                tctx.source = use.user;
                tctx.target = use.user;
                tctx.cardType = static_cast<int>(use.type);
                tctx.cardIds = use.physical;
                co_await triggerEvent(TriggerEvent::UseTrick, tctx, use.user);
                if (finished_ || !alive(use.user)) {
                    // Even if a triggered draw finished the game, do not resolve further.
                    if (finished_) co_return;
                }
                co_await resolveTrick(use);
            }
            break;
    }
    for (int id : use.physical) finishTableCard(id);
    if (use.type == CardType::NanManRuQin) {
        for (int id : use.physical) {
            if (id < 0 || card(id).type != CardType::NanManRuQin) continue;
            for (int p = 0; p < playerCount(); ++p) {
                if (p != use.user && alive(p) && hasSkill(p, "juxiang")) {
                    if (gainDiscardCard(p, id)) {
                        emitSkill(p, "巨象", player(p).general.name + " 获得结算完毕的【南蛮入侵】");
                    }
                }
            }
        }
    }
}

Task<void> Engine::resolveBasicTao(CardUse use) {
    if (finished_ || !alive(use.user)) co_return;
    recover(use.user, 1, use.user);
}

Task<void> Engine::resolveEquipment(CardUse use) {
    if (finished_ || !alive(use.user) || use.physical.empty()) co_return;
    const int cardId = use.physical[0];
    const CardType type = card(cardId).type;
    const CardCategory cat = cardCategory(type);
    const int old = equipOfCategory(use.user, cat);
    if (old >= 0) loseEquip(use.user, old);
    attachToZone(cardId, Zone::Equip, use.user);
    RenderEvent ev = makeEvent(RenderEventType::Equip, use.user,
                               player(use.user).general.name + " 装备了 " + cardLabel(cardId));
    ev.cardId = cardId;
    ev.cardType = static_cast<int>(type);
    emit(ev);
}

// ===========================================================================
// Nullification (Wuxie) — recursive nesting
// ===========================================================================

Task<bool> Engine::askWuxie(const CardUse& use, int target) {
    int start = currentPlayer_;
    if (start < 0) start = 0;
    const bool negated = co_await wuxieWindow(use, target, start, 0);
    if (negated && !finished_) {
        RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                   "【" + std::string(cardTypeName(use.type)) + "】对 " + player(target).general.name +
                                       " 的效果被【无懈可击】抵消");
        ev.cardType = static_cast<int>(use.type);
        ev.target = target;
        ev.value = static_cast<int>(CardType::WuXieKeJi);
        emit(ev);
    }
    co_return negated;
}

Task<bool> Engine::wuxieWindow(const CardUse& use, int target, int startSeat, int depth) {
    if (finished_ || depth > 32) co_return false;
    const int n = playerCount();
    for (int offset = 0; offset < n; ++offset) {
        if (finished_) co_return false;
        const int p = (startSeat + offset) % n;
        if (!alive(p)) continue;
        bool dummyZhangba = false;
        const std::vector<int> wuxieCards = responseCandidates(p, static_cast<int>(CardType::WuXieKeJi), dummyZhangba);
        if (wuxieCards.empty()) continue;

        ActionRequest req;
        req.kind = RequestKind::AskWuxie;
        req.player = p;
        req.title = "无懈可击";
        req.prompt = "是否打出【无懈可击】抵消【" + std::string(cardTypeName(use.type)) + "】对 " +
                     player(target).general.name + " 的效果？";
        req.skillId = "wuxie";
        req.purpose = "wuxie";
        req.source = use.user;
        req.target = target;
        req.cardType = static_cast<int>(use.type);
        req.depth = depth;
        req.cards = wuxieCards;
        req.minCards = 1;
        req.maxCards = 1;
        req.canCancel = true;
        ActionResponse resp = co_await request(req);
        if (finished_) co_return false;
        if (resp.type == ResponseType::Pass) continue;
        std::string usedSkill;
        if ((resp.type != ResponseType::RespondCard && resp.type != ResponseType::PlayCard) ||
            !interpretSelection(p, resp.cardIds, static_cast<int>(CardType::WuXieKeJi), ViewAsUse::Response, false, usedSkill)) {
            emit(makeEvent(RenderEventType::Error, p, "无懈可击响应无效"));
            continue;
        }
        const int wid = resp.cardIds[0];
        const Card& wc = card(wid);
        moveOwnCardsOut(p, {wid}, Zone::Table);
        const std::string wtext = usedSkill.empty()
            ? (player(p).general.name + " 打出【无懈可击】，目标：" + player(target).general.name + "（嵌套层数 " + std::to_string(depth + 1) + "）")
            : (player(p).general.name + " 发动【" + skillName(usedSkill) + "】，将 " + cardLabel(wc) + " 当【无懈可击】打出，目标：" + player(target).general.name);
        RenderEvent ev = makeEvent(RenderEventType::Wuxie, p, wtext);
        ev.cardId = wid;
        ev.cardType = static_cast<int>(CardType::WuXieKeJi);
        ev.target = target;
        ev.value = depth + 1;
        ev.skillId = usedSkill;
        emit(ev);

        // The Wuxie itself is a trick on the stack and can be nullified by a deeper Wuxie.
        const bool thisWuxieNegated = co_await wuxieWindow(use, target, (p + 1) % n, depth + 1);
        finishTableCard(wid);
        co_return !thisWuxieNegated;
    }
    co_return false;
}

// ===========================================================================
// Sha resolution (all weapons / armor / skills)
// ===========================================================================

Task<void> Engine::resolveShaUse(CardUse use) {
    for (int target : use.targets) {
        if (finished_) co_return;
        if (!alive(target) || target == use.user) continue;
        co_await resolveShaTarget(use, target);
    }
}

Task<bool> Engine::requestShan(int seat, const CardUse& contra, const std::string& prompt,
                               const std::string& purpose, bool allowHujia) {
    if (finished_ || !alive(seat)) co_return false;
    bool baguaTried = false;
    bool hujiaTried = false;
    const int attackerWeapon = contra.user >= 0 ? weaponCardId(contra.user) : -1;
    const bool ignoreArmor = attackerWeapon >= 0 && card(attackerWeapon).type == CardType::QingGangJian;

    while (!finished_ && alive(seat)) {
        bool dummyZhangba = false;
        std::vector<int> candidates = responseCandidates(seat, static_cast<int>(CardType::Shan), dummyZhangba);
        bool hasBagua = false;
        if (!baguaTried && !ignoreArmor) {
            const int armor = equipOfCategory(seat, CardCategory::Armor);
            hasBagua = armor >= 0 ? card(armor).type == CardType::BaGuaZhen : hasSkill(seat, "bazhen");
        }
        bool hasHujia = false;
        if (!hujiaTried && allowHujia && hasSkill(seat, "hujia") && isLord(seat)) {
            for (int t = 0; t < playerCount(); ++t) {
                if (t != seat && alive(t) && player(t).general.kingdom == Kingdom::Wei) hasHujia = true;
            }
        }
        if (candidates.empty() && !hasBagua && !hasHujia) co_return false;

        ActionRequest req;
        req.kind = RequestKind::AskCard;
        req.player = seat;
        req.title = "需要【闪】";
        req.prompt = prompt;
        req.purpose = purpose;
        req.source = contra.user;
        req.target = seat;
        req.cardType = static_cast<int>(contra.type);
        req.requiredCard = static_cast<int>(CardType::Shan);
        req.cards = candidates;
        req.minCards = 1;
        req.maxCards = 1;
        req.canCancel = true;
        if (hasBagua) {
            ActionOption m;
            m.type = ResponseType::UseSkill;
            m.skillId = "bagua";
            m.label = "八卦阵：判定，若为红色则视为打出一张【闪】";
            req.methods.push_back(std::move(m));
        }
        if (hasHujia) {
            ActionOption m;
            m.type = ResponseType::UseSkill;
            m.skillId = "hujia";
            m.label = "护驾：令其他魏势力角色依次尝试打出【闪】";
            req.methods.push_back(std::move(m));
        }

        ActionResponse resp = co_await request(req);
        if (finished_) co_return false;
        if (resp.type == ResponseType::Pass) co_return false;

        if (resp.type == ResponseType::UseSkill && resp.skillId == "bagua" && hasBagua) {
            emitSkill(seat, "八卦阵");
            JudgeResult jr = co_await judge(seat, "八卦阵");
            if (finished_) co_return false;
            if (jr.red) {
                RenderEvent ev = makeEvent(RenderEventType::RespondCard, seat,
                                           player(seat).general.name + " 的【八卦阵】判定为红色，视为打出了【闪】");
                ev.target = contra.user;
                ev.cardType = static_cast<int>(CardType::Shan);
                ev.targetIds = {contra.user};
                emit(ev);
                {
                    TriggerContext sc;
                    sc.source = seat;
                    sc.target = contra.user;
                    sc.cardType = static_cast<int>(CardType::Shan);
                    co_await triggerEvent(TriggerEvent::ShanUsed, sc, seat);
                }
                co_return true;
            }
            baguaTried = true;
            continue;
        }
        if (resp.type == ResponseType::UseSkill && resp.skillId == "hujia" && hasHujia) {
            emitSkill(seat, "护驾");
            hujiaTried = true;
            for (int step = 1; step < playerCount(); ++step) {
                const int ally = (seat + step) % playerCount();
                if (!alive(ally) || player(ally).general.kingdom != Kingdom::Wei) continue;
                const bool got = co_await requestShan(ally, contra,
                                                      "护驾：是否为主公 " + player(seat).general.name + " 打出一张【闪】？",
                                                      "hujia_response", false);
                if (finished_) co_return false;
                if (got) co_return true;
            }
            continue;
        }

        std::string usedSkill;
        if ((resp.type == ResponseType::RespondCard || resp.type == ResponseType::PlayCard) &&
            interpretSelection(seat, resp.cardIds, static_cast<int>(CardType::Shan), ViewAsUse::Response, false, usedSkill)) {
            const int cid = resp.cardIds[0];
            const std::string label = cardLabel(cid);
            moveOwnCardsOut(seat, {cid}, Zone::Table);
            std::string text = player(seat).general.name;
            if (usedSkill.empty()) text += " 打出了 " + label;
            else text += " 发动【" + skillName(usedSkill) + "】，将 " + label + " 当【闪】打出";
            RenderEvent ev = makeEvent(RenderEventType::RespondCard, seat, text);
            ev.cardId = cid;
            ev.cardType = static_cast<int>(CardType::Shan);
            ev.target = contra.user;
            ev.targetIds = {contra.user};
            ev.skillId = usedSkill;
            emit(ev);
            finishTableCard(cid);
            {
                TriggerContext sc;
                sc.source = seat;
                sc.target = contra.user;
                sc.cardId = cid;
                sc.cardType = static_cast<int>(CardType::Shan);
                co_await triggerEvent(TriggerEvent::ShanUsed, sc, seat);
            }
            co_return true;
        }
        emit(makeEvent(RenderEventType::Error, seat, "【闪】响应无效，请重新选择"));
    }
    co_return false;
}

Task<ShaProvision> Engine::requestShaProvision(int seat, int shaTarget, const CardUse* contra,
                                               const std::string& prompt, const std::string& purpose,
                                               bool allowCancel, bool allowJijiang, bool allowOwnCards) {
    ShaProvision prov;
    if (finished_ || !alive(seat)) co_return prov;

    bool allowZhangba = false;
    std::vector<int> candidates;
    if (allowOwnCards) candidates = responseCandidates(seat, static_cast<int>(CardType::Sha), allowZhangba);

    bool jijiangAvailable = false;
    if (allowJijiang && hasSkill(seat, "jijiang") && isLord(seat)) {
        for (int t = 0; t < playerCount(); ++t) {
            if (t != seat && alive(t) && player(t).general.kingdom == Kingdom::Shu) jijiangAvailable = true;
        }
    }
    if (candidates.empty() && !jijiangAvailable) co_return prov;

    ActionRequest req;
    req.kind = RequestKind::AskCard;
    req.player = seat;
    req.title = "需要【杀】";
    req.prompt = prompt;
    req.purpose = purpose;
    req.requiredCard = static_cast<int>(CardType::Sha);
    req.source = contra != nullptr ? contra->user : (shaTarget >= 0 ? shaTarget : -1);
    req.target = shaTarget;
    req.cardType = static_cast<int>(CardType::Sha);
    req.cards = candidates;
    req.minCards = 1;
    req.maxCards = (allowZhangba && allowOwnCards) ? 2 : 1;
    req.canCancel = allowCancel;
    if (jijiangAvailable) {
        ActionOption m;
        m.type = ResponseType::UseSkill;
        m.skillId = "jijiang";
        m.label = "激将：令其他蜀势力角色尝试提供一张【杀】";
        req.methods.push_back(std::move(m));
    }

    while (!finished_ && alive(seat)) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return prov;
        if (resp.type == ResponseType::Pass) co_return prov;

        if (resp.type == ResponseType::UseSkill && resp.skillId == "jijiang" && jijiangAvailable) {
            emitSkill(seat, "激将");
            for (int step = 1; step < playerCount(); ++step) {
                const int ally = (seat + step) % playerCount();
                if (!alive(ally) || player(ally).general.kingdom != Kingdom::Shu) continue;
                ShaProvision provided = co_await requestShaProvision(
                    ally, -1, contra,
                    "激将：是否为主公 " + player(seat).general.name + " 打出一张【杀】？",
                    "jijiang_response", true, false, true);
                if (finished_) co_return prov;
                if (provided.ok) {
                    provided.skillId = "jijiang";
                    co_return provided;
                }
            }
            if (allowOwnCards && !candidates.empty()) {
                // The lord may still play a Sha from his own hand after Jijiang failed.
                co_return co_await requestShaProvision(seat, shaTarget, contra, prompt, purpose, allowCancel, false, true);
            }
            co_return prov;
        }

        std::string usedSkill;
        if ((resp.type == ResponseType::RespondCard || resp.type == ResponseType::PlayCard) &&
            interpretSelection(seat, resp.cardIds, static_cast<int>(CardType::Sha), ViewAsUse::Response,
                               allowZhangba && allowOwnCards, usedSkill)) {
            prov.ok = true;
            prov.provider = seat;
            prov.cardIds = resp.cardIds;
            prov.skillId = usedSkill;
            co_return prov;
        }
        emit(makeEvent(RenderEventType::Error, seat, "【杀】响应无效，请重新选择"));
    }
    co_return prov;
}

Task<bool> Engine::askPlaySha(int seat, int shaTarget, const CardUse* contra, const std::string& prompt,
                              const std::string& purpose, bool allowCancel, bool allowJijiang, bool allowOwnCards) {
    ShaProvision prov = co_await requestShaProvision(seat, shaTarget, contra, prompt, purpose, allowCancel,
                                                     allowJijiang, allowOwnCards);
    if (!prov.ok || finished_) co_return false;
    const int provider = prov.provider;
    const std::vector<int> cards = prov.cardIds;
    if (cards.empty() || !alive(provider)) co_return false;

    if (shaTarget >= 0) {
        if (!alive(seat) || !alive(shaTarget)) co_return false;
        moveOwnCardsOut(provider, cards, Zone::Table);
        Suit suit = Suit::None;
        int rank = 0;
        if (cards.size() == 1 && prov.skillId != "zhangba") {
            suit = effectiveSuit(provider, card(cards[0]));
            rank = card(cards[0]).rank;
        }
        CardUse use;
        use.user = seat;
        CardType usedShaType = CardType::Sha;
        if (cards.size() == 1 && isShaType(card(cards[0]).type)) usedShaType = card(cards[0]).type;
        use.type = usedShaType;
        use.suit = suit;
        use.rank = rank;
        use.physical = cards;
        use.targets = {shaTarget};
        use.skillId = prov.skillId;
        if (players_[static_cast<std::size_t>(seat)].drunk) {
            use.bonusDamage = 1;
            players_[static_cast<std::size_t>(seat)].drunk = false;
        }

        std::string text = player(seat).general.name;
        if (prov.skillId == "jijiang" && provider != seat) {
            text += " 发动【激将】，" + player(provider).general.name + " 打出 " + cardLabel(cards[0]) + " 视为 ";
        }
        text += "对 " + player(shaTarget).general.name + " 使用【杀】";
        RenderEvent ev = makeEvent(RenderEventType::UseCard, seat, text);
        ev.cardId = cards[0];
        ev.cardIds = cards;
        ev.cardType = static_cast<int>(usedShaType);
        ev.target = shaTarget;
        ev.targetIds = {shaTarget};
        ev.skillId = prov.skillId;
        emit(ev);
        co_await resolveShaUse(use);
        for (int id : cards) finishTableCard(id);
        co_return true;
    }

    // Pure response ("打出" a Sha): Duel / Nanman.
    moveOwnCardsOut(provider, cards, Zone::Table);
    std::string text = player(seat).general.name;
    if (prov.skillId == "jijiang" && provider != seat) {
        text += " 发动【激将】，" + player(provider).general.name + " 打出 " + cardLabel(cards[0]) + " 视为 ";
    } else if (!prov.skillId.empty()) {
        text += " 发动【" + skillName(prov.skillId) + "】，将 " + cardLabel(cards[0]) + " 当 ";
    } else {
        text += " 打出了 " + cardLabel(cards[0]) + " 作为 ";
    }
    text += "【杀】";
    RenderEvent ev = makeEvent(RenderEventType::RespondCard, seat, text);
    ev.cardId = cards[0];
    ev.cardIds = cards;
    ev.cardType = static_cast<int>(cards.size() == 1 && isShaType(card(cards[0]).type) ? card(cards[0]).type : CardType::Sha);
    ev.target = contra != nullptr ? contra->user : -1;
    ev.skillId = prov.skillId;
    emit(ev);
    for (int id : cards) finishTableCard(id);
    co_return true;
}

Task<bool> Engine::performJijiangUse(int liuBei, int target) {
    if (finished_ || !alive(liuBei) || !alive(target) || !isLord(liuBei) || !hasSkill(liuBei, "jijiang")) co_return false;
    emitSkill(liuBei, "激将");
    for (int step = 1; step < playerCount(); ++step) {
        const int ally = (liuBei + step) % playerCount();
        if (!alive(ally) || player(ally).general.kingdom != Kingdom::Shu) continue;
        ShaProvision prov = co_await requestShaProvision(
            ally, -1, nullptr,
            "激将：是否为主公 " + player(liuBei).general.name + " 对 " + player(target).general.name + " 使用一张【杀】？",
            "jijiang_response", true, false, true);
        if (finished_) co_return false;
        if (!prov.ok) continue;
        if (prov.cardIds.empty() || !alive(ally) || !alive(target)) co_return false;
        const std::vector<int> cards = prov.cardIds;
        moveOwnCardsOut(ally, cards, Zone::Table);
        Suit suit = Suit::None;
        int rank = 0;
        if (cards.size() == 1 && prov.skillId != "zhangba") {
            suit = effectiveSuit(ally, card(cards[0]));
            rank = card(cards[0]).rank;
        }
        CardUse use;
        use.user = liuBei;
        use.type = cards.size() == 1 && isShaType(card(cards[0]).type) ? card(cards[0]).type : CardType::Sha;
        use.suit = suit;
        use.rank = rank;
        use.physical = cards;
        use.targets = {target};
        use.skillId = "jijiang";
        if (players_[static_cast<std::size_t>(liuBei)].drunk) {
            use.bonusDamage = 1;
            players_[static_cast<std::size_t>(liuBei)].drunk = false;
        }
        RenderEvent ev = makeEvent(RenderEventType::UseCard, liuBei,
                                   player(liuBei).general.name + " 发动【激将】，" + player(ally).general.name + " 打出 " +
                                       cardLabel(cards[0]) + "，视为对 " + player(target).general.name + " 使用【杀】");
        ev.cardId = cards[0];
        ev.cardIds = cards;
        ev.cardType = static_cast<int>(use.type);
        ev.target = target;
        ev.targetIds = {target};
        ev.skillId = "jijiang";
        emit(ev);
        co_await resolveShaUse(use);
        for (int id : cards) finishTableCard(id);
        co_return true;
    }
    co_return false;
}

Task<int> Engine::performLiuli(int daqiao, const CardUse& use, int originalTarget) {
    if (finished_ || !alive(daqiao) || !hasSkill(daqiao, "liuli")) co_return -1;
    if (player(daqiao).hand.empty() && player(daqiao).equips.empty()) co_return -1;
    std::vector<int> candidates;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == daqiao || t == use.user || !alive(t)) continue;
        // 流离的目标须是此【杀】的使用者使用【杀】的合法目标：不能流离给空城角色。
        if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
        if (!inAttackRange(daqiao, t)) continue;
        candidates.push_back(t);
    }
    if (candidates.empty()) co_return -1;
    const bool yes = co_await askYesNo(daqiao, "流离",
                                       "是否弃置一张牌，将此【杀】转移给你攻击范围内的一名其他角色？",
                                       "liuli", "liuli", use.user, originalTarget, static_cast<int>(CardType::Sha));
    if (finished_ || !yes) co_return -1;
    std::vector<std::string> options;
    std::vector<int> optionCards;
    for (int t : candidates) {
        options.push_back(player(t).general.name + "（" + kingdomName(player(t).general.kingdom) + "）");
        optionCards.push_back(t);
    }
    const int idx = co_await chooseOption(daqiao, "流离", "选择转移目标（不能是此【杀】的使用者）", options, optionCards,
                                          "liuli", "liuli_target", use.user, originalTarget,
                                          static_cast<int>(CardType::Sha), true);
    if (finished_ || idx < 0 || idx >= static_cast<int>(candidates.size())) co_return -1;
    const int newTarget = candidates[static_cast<std::size_t>(idx)];
    const std::vector<int> cost = co_await askDiscard(daqiao, 1, "流离", "弃置一张牌以转移【杀】", "liuli", "liuli_cost",
                                                      true, false);
    if (finished_ || cost.empty()) co_return -1;
    emitSkill(daqiao, "流离", "大乔弃置 " + cardLabel(cost[0]) + "，将【杀】转移给 " + player(newTarget).general.name);
    co_return newTarget;
}

Task<void> Engine::resolveShaTarget(const CardUse& use, int target) {
    if (finished_ || !alive(target) || use.user < 0 || use.user >= playerCount()) co_return;

    // Liuli: transfer when becoming the target, before other target effects.
    if (hasSkill(target, "liuli")) {
        const int moved = co_await performLiuli(target, use, target);
        if (finished_) co_return;
        if (moved >= 0 && moved != target && alive(moved)) {
            co_await resolveShaTarget(use, moved);
            co_return;
        }
        if (!alive(target) || !alive(use.user)) co_return;
    }

    const int userWeapon = weaponCardId(use.user);
    const CardType weaponType = userWeapon >= 0 ? card(userWeapon).type : CardType::Count;
    const bool ignoreArmor = userWeapon >= 0 && weaponType == CardType::QingGangJian;
    const DamageNature shaDamageNature = shaNature(use.type);
    const int shaBaseDamage = 1 + use.bonusDamage;

    // Cixiong Shuanggu Jian
    if (alive(use.user) && weaponType == CardType::CiXiongShuangGuJian &&
        player(use.user).general.gender != player(target).general.gender) {
        const bool yes = co_await askYesNo(use.user, "雌雄双股剑",
                                           "是否对 " + player(target).general.name + " 发动【雌雄双股剑】？",
                                           "cixiong", "cixiong", use.user, target, static_cast<int>(CardType::Sha));
        if (finished_) co_return;
        if (yes && alive(use.user) && alive(target)) {
            emitSkill(use.user, "雌雄双股剑", player(use.user).general.name + " 对 " + player(target).general.name +
                                                  " 发动了【雌雄双股剑】");
            if (!player(target).hand.empty()) {
                const int choice = co_await chooseOption(target, "雌雄双股剑",
                                                         "请选择：弃置一张手牌，或令 " + player(use.user).general.name + " 摸一张牌",
                                                         {"弃置一张手牌", "令其摸一张牌"}, {-1, -1}, "cixiong",
                                                         "cixiong_choice", use.user, target, static_cast<int>(CardType::Sha),
                                                         false);
                if (finished_) co_return;
                if (choice == 0) {
                    co_await askDiscard(target, 1, "雌雄双股剑", "弃置一张手牌", "cixiong", "discard_one", false, false);
                } else if (alive(use.user)) {
                    drawCards(use.user, 1);
                }
            } else if (alive(use.user)) {
                drawCards(use.user, 1);
            }
        }
    }
    if (finished_ || !alive(target) || !alive(use.user)) co_return;

    // Tieji (Ma Chao) trigger
    bool cannotShan = false;
    {
        TriggerContext ctx;
        ctx.source = use.user;
        ctx.target = target;
        ctx.cardType = static_cast<int>(CardType::Sha);
        ctx.value = static_cast<int>(use.type);
        ctx.suit = use.suit;
        ctx.cardIds = use.physical;
        co_await triggerEvent(TriggerEvent::TargetSpecified, ctx, use.user);
        if (finished_ || !alive(target)) co_return;
        if (ctx.flag) cannotShan = true;
    }
    if (finished_ || !alive(target) || !alive(use.user)) co_return;
    {
        TriggerContext bctx;
        bctx.source = use.user;
        bctx.target = target;
        bctx.cardType = static_cast<int>(CardType::Sha);
        bctx.value = static_cast<int>(use.type);
        bctx.suit = use.suit;
        bctx.cardIds = use.physical;
        co_await triggerEvent(TriggerEvent::BecomeTarget, bctx, target);
        if (finished_ || !alive(target) || !alive(use.user)) co_return;
    }
    // 刘禅【享乐】：成为其他角色使用【杀】的目标时，使用者须弃置一张基本牌，否则此【杀】无效。
    if (hasSkill(target, "xiangle") && use.user != target) {
        std::vector<int> basics;
        for (int id : player(use.user).hand) {
            if (isBasic(card(id).type)) basics.push_back(id);
        }
        bool discarded = false;
        if (!basics.empty()) {
            while (!finished_ && alive(use.user) && alive(target)) {
                ActionRequest req;
                req.kind = RequestKind::ChooseCards;
                req.player = use.user;
                req.title = "享乐";
                req.prompt = "刘禅【享乐】：请弃置一张基本牌，否则此【杀】对刘禅无效";
                req.skillId = "xiangle";
                req.purpose = "xiangle_discard";
                req.source = target;
                req.target = use.user;
                req.cardType = static_cast<int>(CardType::Sha);
                req.cards = basics;
                req.minCards = 1;
                req.maxCards = 1;
                req.canCancel = true;
                const ActionResponse xresp = co_await request(req);
                if (finished_) co_return;
                if (xresp.type == ResponseType::Pass) break;
                if ((xresp.type == ResponseType::Choose || xresp.type == ResponseType::RespondCard || xresp.type == ResponseType::Discard) &&
                    xresp.cardIds.size() == 1 && isInHand(use.user, xresp.cardIds[0]) && isBasic(card(xresp.cardIds[0]).type)) {
                    emitSkill(target, "享乐", player(use.user).general.name + " 弃置 " + cardLabel(xresp.cardIds[0]) + " 响应【享乐】");
                    discardHandCards(use.user, {xresp.cardIds[0]}, "享乐");
                    discarded = true;
                    break;
                }
                emit(makeEvent(RenderEventType::Error, use.user, "享乐：请弃置一张基本牌或点击取消"));
            }
        }
        if (finished_ || !alive(use.user) || !alive(target)) co_return;
        if (!discarded) {
            RenderEvent nev = makeEvent(RenderEventType::Nullify, target,
                                        player(target).general.name + " 的【享乐】生效，此【杀】无效");
            nev.target = use.user;
            nev.cardType = static_cast<int>(CardType::Sha);
            emit(nev);
            co_return;
        }
    }

    // Renwang Dun: black Sha has no effect.
    if (!ignoreArmor) {
        const int armor = equipOfCategory(target, CardCategory::Armor);
        if (armor >= 0 && card(armor).type == CardType::RenWangDun && isBlack(use.suit)) {
            RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                       player(target).general.name + " 的【仁王盾】生效，黑色【杀】无效");
            ev.cardId = armor;
            ev.target = use.user;
            ev.cardType = static_cast<int>(CardType::RenWangDun);
            emit(ev);
            co_return;
        }
        // 【藤甲①】：锁定技，普通【杀】对其无效（被【青釭剑】无视时不生效）。
        if (armor >= 0 && card(armor).type == CardType::TengJia && use.type == CardType::Sha) {
            RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                       player(target).general.name + " 的【藤甲】生效，普通【杀】无效");
            ev.cardId = armor;
            ev.target = use.user;
            ev.cardType = static_cast<int>(CardType::TengJia);
            emit(ev);
            co_return;
        }
    }

    bool dodged = false;
    if (!cannotShan && alive(target)) {
        bool doubleShan = hasSkill(use.user, "wushuang");
        if (hasSkill(use.user, "roulin") && player(target).general.gender == Gender::Female) doubleShan = true;
        if (hasSkill(target, "roulin") && player(use.user).general.gender == Gender::Female) doubleShan = true;
        const int need = doubleShan ? 2 : 1;
        bool all = true;
        for (int i = 0; i < need; ++i) {
            const std::string prompt = (need == 1)
                                           ? "请打出一张【闪】响应【杀】"
                                           : (i == 0 ? "吕布【无双】：需要连续打出两张【闪】，请打出第一张"
                                                     : "吕布【无双】：请再打出一张【闪】");
            const bool got = co_await requestShan(target, use, prompt, "sha_shan", true);
            if (finished_) co_return;
            if (!got || !alive(target)) {
                all = false;
                break;
            }
        }
        dodged = all;
    }

    if (dodged) {
        if (!alive(use.user) || !alive(target)) co_return;
        {
            TriggerContext dctx;
            dctx.source = use.user;
            dctx.target = target;
            dctx.cardType = static_cast<int>(CardType::Sha);
            dctx.value = static_cast<int>(use.type);
            dctx.suit = use.suit;
            dctx.cardIds = use.physical;
            co_await triggerEvent(TriggerEvent::ShaDodged, dctx, use.user);
            if (finished_ || !alive(use.user) || !alive(target)) co_return;
        }
        const int wid = weaponCardId(use.user);
        const CardType wtype = wid >= 0 ? card(wid).type : CardType::Count;
        if (wtype == CardType::GuanShiFu) {
            // 贯石斧本身是发动此效果的武器，不能作为“弃置两张牌”的代价之一。
            const int available = static_cast<int>(player(use.user).hand.size() + player(use.user).equips.size()) -
                                  (isInEquip(use.user, wid) ? 1 : 0);
            if (available >= 2) {
                const bool yes = co_await askYesNo(use.user, "贯石斧",
                                                   "是否弃置两张牌，令此【杀】依然造成伤害？", "guanshi", "guanshi",
                                                   use.user, target, static_cast<int>(CardType::Sha));
                if (finished_) co_return;
                if (yes && alive(use.user) && alive(target)) {
                    const std::vector<int> cost = co_await askDiscard(use.user, 2, "贯石斧",
                                                                      "弃置两张牌（手牌或装备）", "guanshi",
                                                                      "guanshi_cost", true, true, wid);
                    if (finished_) co_return;
                    if (cost.size() == 2 && alive(target)) {
                        emitSkill(use.user, "贯石斧", player(use.user).general.name + " 弃置两张牌，令【杀】依然造成伤害");
                        DamageInfo info;
                        info.source = use.user;
                        info.cardType = static_cast<int>(use.type);
                        info.suit = use.suit;
                        info.rank = use.rank;
                        info.physical = use.physical;
                        info.nature = shaDamageNature;
                        info.ignoreArmor = ignoreArmor;
                        co_await dealDamage(target, shaBaseDamage, info);
                        co_return;
                    }
                }
            }
        } else if (wtype == CardType::QingLongYanYueDao) {
            const bool yes = co_await askYesNo(use.user, "青龙偃月刀",
                                               "是否对相同的目标 " + player(target).general.name + " 再使用一张【杀】？",
                                               "qinglong", "qinglong", use.user, target, static_cast<int>(CardType::Sha));
            if (finished_) co_return;
            if (yes && alive(use.user) && alive(target)) {
                co_await askPlaySha(use.user, target, &use,
                                    "青龙偃月刀：请对 " + player(target).general.name + " 再使用一张【杀】",
                                    "qinglong_sha", true, true, true);
            }
        }
        co_return;
    }

    if (finished_ || !alive(target) || !alive(use.user)) co_return;

    // Hanbing Jian: prevent damage and discard two cards instead.
    {
        const int wid = weaponCardId(use.user);
        if (wid >= 0 && card(wid).type == CardType::HanBingJian && cardCountInZones(target) > 0) {
            const bool yes = co_await askYesNo(use.user, "寒冰剑",
                                               "是否防止此伤害，改为弃置 " + player(target).general.name + " 的两张牌？",
                                               "hanbing", "hanbing", use.user, target, static_cast<int>(CardType::Sha));
            if (finished_) co_return;
            if (yes && alive(target)) {
                emitSkill(use.user, "寒冰剑", player(use.user).general.name + " 发动【寒冰剑】，防止伤害并弃置 " +
                                                player(target).general.name + " 的牌");
                int discarded = 0;
                std::vector<int> equipsCopy = player(target).equips;
                for (int id : equipsCopy) {
                    if (discarded >= 2) break;
                    if (isInEquip(target, id)) {
                        discardEquipCard(target, id, "寒冰剑");
                        ++discarded;
                    }
                }
                while (discarded < 2 && alive(target) && !player(target).hand.empty()) {
                    const int cid = randomHandCard(target);
                    RenderEvent ev = makeEvent(RenderEventType::Discard, target,
                                               player(target).general.name + " 被【寒冰剑】弃置了一张手牌");
                    ev.cardId = cid;
                    ev.value = 1;
                    emit(ev);
                    moveHandCardsOut(target, {cid}, Zone::Discard, -1);
                    ++discarded;
                }
                co_return;
            }
        }
    }

    if (finished_ || !alive(target) || !alive(use.user)) co_return;

    // 造成伤害时（伤害结算中，扣减体力之前）：【麒麟弓】可弃置目标装备区里的一张坐骑牌。
    // 此时机早于扣减体力、濒死结算与受到伤害后技能（奸雄/反馈/刚烈/遗计），
    // 因此即使此【杀】结算的伤害令目标死亡，只要造成伤害时其装备区仍有坐骑，仍可发动。
    {
        const int wid = weaponCardId(use.user);
        if (wid >= 0 && card(wid).type == CardType::QiLinGong && alive(target)) {
            std::vector<int> horses;
            for (int id : player(target).equips) {
                if (isOffensiveHorse(card(id).type) || isDefensiveHorse(card(id).type)) horses.push_back(id);
            }
            if (!horses.empty()) {
                const bool yes = co_await askYesNo(use.user, "麒麟弓",
                                                   "是否弃置 " + player(target).general.name + " 装备区里的一张坐骑牌？",
                                                   "qilin", "qilin", use.user, target, static_cast<int>(CardType::Sha));
                if (finished_) co_return;
                if (yes && alive(target)) {
                    int chosen = horses[0];
                    if (horses.size() > 1) {
                        std::vector<std::string> options;
                        std::vector<int> optionCards;
                        for (int id : horses) {
                            options.push_back(cardLabel(id));
                            optionCards.push_back(id);
                        }
                        const int idx = co_await chooseOption(use.user, "麒麟弓", "选择弃置的坐骑牌", options, optionCards,
                                                              "qilin", "qilin_horse", use.user, target,
                                                              static_cast<int>(CardType::Sha), false);
                        if (finished_) co_return;
                        if (idx >= 0 && idx < static_cast<int>(horses.size())) chosen = horses[static_cast<std::size_t>(idx)];
                    }
                    if (alive(target) && isInEquip(target, chosen)) {
                        emitSkill(use.user, "麒麟弓", player(use.user).general.name + " 弃置了 " + player(target).general.name +
                                                        " 的 " + cardLabel(chosen));
                        discardEquipCard(target, chosen, "麒麟弓");
                    }
                }
            }
        }
    }
    if (finished_ || !alive(target) || !alive(use.user)) co_return;

    DamageInfo info;
    info.source = use.user;
    info.cardType = static_cast<int>(use.type);
    info.suit = use.suit;
    info.rank = use.rank;
    info.physical = use.physical;
    info.nature = shaDamageNature;
    info.ignoreArmor = ignoreArmor;
    co_await dealDamage(target, shaBaseDamage, info);
}

// ===========================================================================
// Tricks
// ===========================================================================

Task<void> Engine::resolveDuel(int duelUser, int duelTarget, CardUse use, bool allowWuxie) {
    if (finished_ || !alive(duelUser) || !alive(duelTarget)) co_return;
    if (allowWuxie) {
        const bool negated = co_await askWuxie(use, duelTarget);
        if (finished_ || negated) co_return;
        if (!alive(duelUser) || !alive(duelTarget)) co_return;
    }
    int responder = duelTarget;
    int other = duelUser;
    const bool luBuInvolved = hasSkill(duelUser, "wushuang") || hasSkill(duelTarget, "wushuang");
    int guard = 0;
    while (!finished_ && alive(duelUser) && alive(duelTarget) && guard < 64) {
        ++guard;
        const int need = (luBuInvolved && !hasSkill(responder, "wushuang")) ? 2 : 1;
        bool success = true;
        for (int i = 0; i < need; ++i) {
            const std::string prompt = (need == 1)
                                           ? "决斗：请打出一张【杀】"
                                           : (i == 0 ? "吕布【无双】：决斗中需连续打出两张【杀】，请打出第一张"
                                                     : "吕布【无双】：请再打出一张【杀】");
            const bool got = co_await askPlaySha(responder, -1, &use, prompt, "duel_sha", true, true, true);
            if (finished_) co_return;
            if (!got) {
                success = false;
                break;
            }
        }
        if (!success) {
            DamageInfo info;
            info.source = other;
            info.cardType = static_cast<int>(CardType::JueDou);
            info.suit = use.suit;
            info.rank = use.rank;
            info.physical = use.physical;
            const int victim = responder;
            co_await dealDamage(victim, 1, info);
            co_return;
        }
        const int tmp = responder;
        responder = other;
        other = tmp;
    }
}

void Engine::buildWuguCardOptions(const std::vector<int>& cards, std::vector<std::string>& options) const {
    for (int id : cards) options.push_back(cardLabel(id));
}

Task<void> Engine::resolveTrick(CardUse use) {
    if (finished_ || !alive(use.user)) co_return;
    const int user = use.user;
    switch (use.type) {
        case CardType::GuoHeChaiQiao: {
            if (use.targets.empty()) co_return;
            const int target = use.targets[0];
            if (!alive(target) || cardCountInZones(target) == 0) co_return;
            if (co_await askWuxie(use, target)) co_return;
            if (finished_ || !alive(target) || cardCountInZones(target) == 0) co_return;
            const int picked = co_await chooseCardFromPlayer(user, target, "过河拆桥", "guohe", "guohe");
            if (picked < 0) co_return;
            if (isInHand(target, picked)) {
                RenderEvent ev = makeEvent(RenderEventType::Discard, target,
                                           player(target).general.name + " 的一张手牌被 " + player(user).general.name + " 弃置");
                ev.cardId = picked;
                ev.value = 1;
                emit(ev);
                moveHandCardsOut(target, {picked}, Zone::Discard, -1);
            } else if (isInEquip(target, picked)) {
                discardEquipCard(target, picked, "过河拆桥");
            } else if (hasId(player(target).judge, picked)) {
                RenderEvent ev = makeEvent(RenderEventType::Discard, target,
                                           player(target).general.name + " 判定区的 " + cardLabel(picked) + " 被弃置");
                ev.cardId = picked;
                ev.value = 1;
                emit(ev);
                addToDiscardFromZone(picked);
            }
            co_return;
        }
        case CardType::ShunShouQianYang: {
            if (use.targets.empty()) co_return;
            const int target = use.targets[0];
            if (!alive(target) || cardCountInZones(target) == 0 || !alive(user)) co_return;
            if (co_await askWuxie(use, target)) co_return;
            if (finished_ || !alive(target) || !alive(user) || cardCountInZones(target) == 0) co_return;
            const int picked = co_await chooseCardFromPlayer(user, target, "顺手牵羊", "shunshou", "shunshou");
            if (picked < 0) co_return;
            gainCard(user, target, picked);
            co_return;
        }
        case CardType::WuZhongShengYou: {
            if (co_await askWuxie(use, user)) co_return;
            if (finished_ || !alive(user)) co_return;
            drawCards(user, 2);
            co_return;
        }
        case CardType::JueDou: {
            if (use.targets.empty()) co_return;
            const int target = use.targets[0];
            if (!alive(target)) co_return;
            {
                TriggerContext tctx;
                tctx.source = user;
                tctx.target = target;
                tctx.cardType = static_cast<int>(CardType::JueDou);
                tctx.suit = use.suit;
                tctx.cardIds = use.physical;
                co_await triggerEvent(TriggerEvent::TargetSpecified, tctx, user);
                if (finished_ || !alive(user) || !alive(target)) co_return;
                co_await triggerEvent(TriggerEvent::BecomeTarget, tctx, target);
                if (finished_ || !alive(user) || !alive(target)) co_return;
            }
            co_await resolveDuel(user, target, use, true);
            co_return;
        }
        case CardType::NanManRuQin: {
            for (int target : use.targets) {
                if (finished_) co_return;
                if (!alive(target)) continue;
                if (hasSkill(target, "huoshou") || hasSkill(target, "juxiang")) {
                    RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                               player(target).general.name + " 的【" + (hasSkill(target, "huoshou") ? "祸首" : "巨象") +
                                                   "】生效，【南蛮入侵】无效");
                    ev.target = user;
                    ev.cardType = static_cast<int>(CardType::NanManRuQin);
                    emit(ev);
                    continue;
                }
                const int armor = equipOfCategory(target, CardCategory::Armor);
                if (armor >= 0 && card(armor).type == CardType::TengJia) {
                    RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                               player(target).general.name + " 的【藤甲】生效，【南蛮入侵】无效");
                    ev.cardId = armor;
                    ev.target = user;
                    ev.cardType = static_cast<int>(CardType::TengJia);
                    emit(ev);
                    continue;
                }
                if (co_await askWuxie(use, target)) continue;
                if (finished_ || !alive(target)) continue;
                const bool got = co_await askPlaySha(target, -1, &use,
                                                     "南蛮入侵：请打出一张【杀】，否则受到1点伤害",
                                                     "nanman_sha", true, true, true);
                if (finished_) co_return;
                if (!got && alive(target)) {
                    DamageInfo info;
                    info.source = user;
                    for (int hs = 0; hs < playerCount(); ++hs) {
                        if (alive(hs) && hasSkill(hs, "huoshou")) {
                            info.source = hs;
                            break;
                        }
                    }
                    info.cardType = static_cast<int>(CardType::NanManRuQin);
                    info.suit = use.suit;
                    info.rank = use.rank;
                    info.physical = use.physical;
                    co_await dealDamage(target, 1, info);
                }
            }
            co_return;
        }
        case CardType::WanJianQiFa: {
            for (int target : use.targets) {
                if (finished_) co_return;
                if (!alive(target)) continue;
                const int armor = equipOfCategory(target, CardCategory::Armor);
                if (armor >= 0 && card(armor).type == CardType::TengJia) {
                    RenderEvent ev = makeEvent(RenderEventType::Nullify, target,
                                               player(target).general.name + " 的【藤甲】生效，【万箭齐发】无效");
                    ev.cardId = armor;
                    ev.target = user;
                    ev.cardType = static_cast<int>(CardType::TengJia);
                    emit(ev);
                    continue;
                }
                if (co_await askWuxie(use, target)) continue;
                if (finished_ || !alive(target)) continue;
                const bool got = co_await requestShan(target, use,
                                                      "万箭齐发：请打出一张【闪】，否则受到1点伤害",
                                                      "wanjian_shan", true);
                if (finished_) co_return;
                if (!got && alive(target)) {
                    DamageInfo info;
                    info.source = user;
                    info.cardType = static_cast<int>(CardType::WanJianQiFa);
                    info.suit = use.suit;
                    info.rank = use.rank;
                    info.physical = use.physical;
                    co_await dealDamage(target, 1, info);
                }
            }
            co_return;
        }
        case CardType::TaoYuanJieYi: {
            for (int target : use.targets) {
                if (finished_) co_return;
                if (!alive(target)) continue;
                if (player(target).hp >= player(target).maxHp) continue;
                if (co_await askWuxie(use, target)) continue;
                if (finished_ || !alive(target)) continue;
                recover(target, 1, user);
            }
            co_return;
        }
        case CardType::WuGuFengDeng: {
            const int count = aliveCount();
            std::vector<int> pool;
            for (int i = 0; i < count; ++i) {
                if (!ensureDeck()) break;
                const int id = popDeckTop();
                if (id < 0) break;
                attachToZone(id, Zone::Revealed, -1);
                pool.push_back(id);
            }
            if (!pool.empty()) {
                RenderEvent ev = makeEvent(RenderEventType::Info, -1, "五谷丰登亮出了 " + std::to_string(pool.size()) + " 张牌");
                ev.cardIds = pool;
                emit(ev);
            }
            for (int target : use.targets) {
                if (finished_) break;
                if (!alive(target)) continue;
                if (co_await askWuxie(use, target)) continue;
                if (finished_ || !alive(target) || pool.empty()) continue;
                ActionRequest req;
                req.kind = RequestKind::ChooseCards;
                req.player = target;
                req.title = "五谷丰登";
                req.prompt = "请选择一张牌获得";
                req.skillId = "wugu";
                req.purpose = "wugu_pick";
                req.cards = pool;
                req.minCards = 1;
                req.maxCards = 1;
                req.canCancel = false;
                ActionResponse resp = co_await request(req);
                if (finished_) break;
                int chosen = -1;
                if ((resp.type == ResponseType::Choose || resp.type == ResponseType::RespondCard) && resp.cardIds.size() == 1 &&
                    hasId(pool, resp.cardIds[0])) {
                    chosen = resp.cardIds[0];
                }
                if (chosen < 0) {
                    emit(makeEvent(RenderEventType::Error, target, "五谷丰登选择无效，自动获得第一张牌"));
                    chosen = pool.front();
                }
                pool.erase(std::find(pool.begin(), pool.end(), chosen));
                attachToZone(chosen, Zone::Hand, target);
                RenderEvent ev = makeEvent(RenderEventType::Gain, target,
                                           player(target).general.name + " 从五谷丰登获得了 " + cardLabel(chosen));
                ev.cardId = chosen;
                ev.value = 1;
                emit(ev);
            }
            for (int id : pool) {
                if (finished_) break;
                attachToZone(id, Zone::Discard, -1);
            }
            co_return;
        }
        case CardType::JieDaoShaRen: {
            if (use.targets.size() < 2) co_return;
            const int holder = use.targets[0];
            const int victim = use.targets[1];
            if (!alive(holder) || !alive(victim)) co_return;
            if (co_await askWuxie(use, holder)) co_return;
            if (finished_ || !alive(holder) || !alive(victim)) co_return;
            const int wid = weaponCardId(holder);
            if (wid < 0) co_return;
            const bool usedSha = co_await askPlaySha(holder, victim, &use,
                                                     "借刀杀人：对 " + player(victim).general.name +
                                                         " 使用一张【杀】，否则交出武器",
                                                     "jiedao_sha", true, true, true);
            if (finished_) co_return;
            if (!usedSha && alive(holder) && alive(user) && isInEquip(holder, wid)) {
                emitInfo(player(holder).general.name + " 未使用【杀】，将 " + cardLabel(wid) + " 交给 " +
                         player(user).general.name);
                gainCard(user, holder, wid);
            }
            co_return;
        }
        case CardType::TieSuo: {
            // 【铁索连环】：从当前回合角色开始按逆时针依次对每个目标结算；每个目标独立询问无懈。
            const int start = currentPlayer_ >= 0 ? currentPlayer_ : user;
            for (int step = 0; step < playerCount() && !finished_; ++step) {
                const int target = (start + step) % playerCount();
                if (!hasId(use.targets, target)) continue;
                if (!alive(target)) continue;
                if (co_await askWuxie(use, target)) continue;
                if (finished_ || !alive(target)) continue;
                const bool nowChained = !players_[static_cast<std::size_t>(target)].chained;
                players_[static_cast<std::size_t>(target)].chained = nowChained;
                RenderEvent ev = makeEvent(RenderEventType::Info, target,
                                           player(target).general.name + (nowChained ? " 横置（进入连环状态）" : " 重置（解除连环状态）"));
                ev.cardId = use.physical.empty() ? -1 : use.physical[0];
                ev.cardType = static_cast<int>(CardType::TieSuo);
                ev.target = target;
                ev.value = nowChained ? 1 : 0;
                emit(ev);
            }
            co_return;
        }
        case CardType::HuoGong: {
            if (use.targets.empty()) co_return;
            const int target = use.targets[0];
            if (!alive(target) || !alive(user) || player(target).hand.empty()) co_return;
            if (co_await askWuxie(use, target)) co_return;
            if (finished_ || !alive(target) || !alive(user) || player(target).hand.empty()) co_return;
            // （1）目标角色展示一张手牌（由目标选择）。
            int shown = -1;
            while (!finished_ && alive(target) && shown < 0) {
                ActionRequest showReq;
                showReq.kind = RequestKind::ChooseCards;
                showReq.player = target;
                showReq.title = "火攻";
                showReq.prompt = "火攻：请展示一张手牌";
                showReq.skillId = "huogong";
                showReq.purpose = "huogong_show";
                showReq.source = user;
                showReq.target = target;
                showReq.cardType = static_cast<int>(CardType::HuoGong);
                showReq.cards = player(target).hand;
                showReq.minCards = 1;
                showReq.maxCards = 1;
                showReq.canCancel = false;
                const ActionResponse showResp = co_await request(showReq);
                if (finished_) co_return;
                if ((showResp.type == ResponseType::Choose || showResp.type == ResponseType::RespondCard) &&
                    showResp.cardIds.size() == 1 && isInHand(target, showResp.cardIds[0])) {
                    shown = showResp.cardIds[0];
                    break;
                }
                emit(makeEvent(RenderEventType::Error, target, "火攻展示无效，请重新选择一张手牌"));
            }
            if (finished_ || shown < 0 || !alive(user) || !alive(target)) co_return;
            const Suit shownSuit = effectiveSuit(target, card(shown));
            {
                RenderEvent rev = makeEvent(RenderEventType::Info, target,
                                            player(target).general.name + " 展示了 " + cardLabel(shown) + "（火攻）");
                rev.cardId = shown;
                rev.cardType = static_cast<int>(card(shown).type);
                emit(rev);
            }
            // （2）使用者可以弃置一张与其花色相同的手牌，若如此做则造成1点火焰伤害。
            std::vector<int> matching;
            for (int id : player(user).hand) {
                if (effectiveSuit(user, card(id)) == shownSuit) matching.push_back(id);
            }
            if (matching.empty()) co_return;
            while (!finished_ && alive(user) && alive(target)) {
                ActionRequest dreq;
                dreq.kind = RequestKind::ChooseCards;
                dreq.player = user;
                dreq.title = "火攻";
                dreq.prompt = "是否弃置一张与展示牌花色相同的手牌，对 " + player(target).general.name + " 造成1点火焰伤害？";
                dreq.skillId = "huogong";
                dreq.purpose = "huogong_discard";
                dreq.source = user;
                dreq.target = target;
                dreq.cardType = static_cast<int>(CardType::HuoGong);
                dreq.cards = matching;
                dreq.minCards = 1;
                dreq.maxCards = 1;
                dreq.canCancel = true;
                // 【火攻】展示牌实体随弃牌决策请求持续透传（直到弃牌/取消结算完成）。
                dreq.showcaseCards.push_back(card(shown));
                const ActionResponse dresp = co_await request(dreq);
                if (finished_) co_return;
                if (dresp.type == ResponseType::Pass) co_return;
                if ((dresp.type == ResponseType::Choose || dresp.type == ResponseType::RespondCard ||
                     dresp.type == ResponseType::Discard) &&
                    dresp.cardIds.size() == 1 && isInHand(user, dresp.cardIds[0]) &&
                    effectiveSuit(user, card(dresp.cardIds[0])) == shownSuit) {
                    const int discardId = dresp.cardIds[0];
                    emitSkill(user, "火攻", player(user).general.name + " 弃置 " + cardLabel(discardId) + "，对 " +
                                             player(target).general.name + " 造成1点火焰伤害");
                    discardHandCards(user, {discardId}, "火攻");
                    if (finished_ || !alive(user) || !alive(target)) co_return;
                    DamageInfo info;
                    info.source = user;
                    info.cardType = static_cast<int>(CardType::HuoGong);
                    info.suit = use.suit;
                    info.rank = use.rank;
                    info.physical = use.physical;
                    info.nature = DamageNature::Fire;
                    co_await dealDamage(target, 1, info);
                    co_return;
                }
                emit(makeEvent(RenderEventType::Error, user, "火攻只能弃置一张花色相同的手牌，或点击取消放弃"));
            }
            co_return;
        }
        default:
            co_return;
    }
}

// ===========================================================================
// Damage / dying / death
// ===========================================================================

Task<int> Engine::dealDamage(int target, int amount, const DamageInfo& info) {
    if (finished_ || !alive(target) || amount <= 0) co_return 0;
    int dmg = amount;
    const bool isChainDamage = info.isChainDamage;
    const auto isShaCardType = [](int ct) {
        return ct >= 0 && ct < static_cast<int>(CardType::Count) && isShaType(static_cast<CardType>(ct));
    };
    // ---- 造成伤害时：来源侧的增伤/修改（酒已在【杀】声明使用时并入基数） ----
    if (info.source >= 0 && info.source < playerCount() && player(info.source).luoyi &&
        (isShaCardType(info.cardType) || info.cardType == static_cast<int>(CardType::JueDou))) {
        dmg += 1;
    }
    if (!isChainDamage && info.source >= 0 && info.source < playerCount() && alive(info.source) &&
        isShaCardType(info.cardType)) {
        // 【古锭刀】：锁定技，使用【杀】对目标角色造成伤害时，若其没有手牌，此伤害+1。
        // 连环传导伤害当前结算目标并非此【杀】的使用目标，不触发古锭刀。
        const int srcWeapon = weaponCardId(info.source);
        if (srcWeapon >= 0 && card(srcWeapon).type == CardType::GuDingDao && player(target).hand.empty()) {
            dmg += 1;
            emitSkill(info.source, "古锭刀", player(info.source).general.name + " 的【古锭刀】生效，伤害值+1");
        }
    }
    // ---- 受到伤害时：目标防具的伤害修改（【青釭剑】等无视防具时不生效） ----
    const int armor = equipOfCategory(target, CardCategory::Armor);
    if (!info.ignoreArmor && armor >= 0) {
        const CardType armorType = card(armor).type;
        if (armorType == CardType::TengJia && info.nature == DamageNature::Fire) {
            dmg += 1;
            emitInfo(player(target).general.name + " 的【藤甲】受到火焰伤害，伤害值+1");
        } else if (armorType == CardType::BaiYinShiZi && dmg > 1) {
            dmg = 1;
            emitInfo(player(target).general.name + " 的【白银狮子】将伤害值改为1点");
        }
    }
    if (dmg <= 0) co_return 0;

    // 小乔【天香】：受到伤害时，可弃置一张红桃手牌并选择一名其他角色，将此伤害转移给该角色。
    if (!info.noTianxiang && hasSkill(target, "tianxiang") && dmg > 0) {
        std::vector<int> heartCards;
        for (int id : player(target).hand) {
            if (effectiveSuit(target, card(id)) == Suit::Heart) heartCards.push_back(id);
        }
        std::vector<std::string> options;
        std::vector<int> optionSeats;
        for (int p = 0; p < playerCount(); ++p) {
            if (p == target || !alive(p)) continue;
            options.push_back(player(p).general.name);
            optionSeats.push_back(p);
        }
        if (!heartCards.empty() && !optionSeats.empty()) {
            const int tidx = co_await chooseOption(target, "天香", "是否弃置一张红桃手牌，将此伤害转移给一名其他角色？请选择转移目标",
                                                  options, optionSeats, "tianxiang", "tianxiang_target", info.source, target,
                                                  info.cardType, true);
            if (finished_) co_return 0;
            if (tidx >= 0 && tidx < static_cast<int>(optionSeats.size()) && alive(optionSeats[static_cast<std::size_t>(tidx)])) {
                const int recipient = optionSeats[static_cast<std::size_t>(tidx)];
                ActionRequest req;
                req.kind = RequestKind::ChooseCards;
                req.player = target;
                req.title = "天香";
                req.prompt = "请弃置一张红桃手牌，将伤害转移给 " + player(recipient).general.name;
                req.skillId = "tianxiang";
                req.purpose = "tianxiang_card";
                req.source = info.source;
                req.target = recipient;
                req.cards = heartCards;
                req.minCards = 1;
                req.maxCards = 1;
                req.canCancel = true;
                const ActionResponse resp = co_await request(req);
                if (finished_) co_return 0;
                if (resp.type != ResponseType::Pass && resp.cardIds.size() == 1 && isInHand(target, resp.cardIds[0]) &&
                    effectiveSuit(target, card(resp.cardIds[0])) == Suit::Heart) {
                    const int cost = resp.cardIds[0];
                    emitSkill(target, "天香", player(target).general.name + " 弃置 " + cardLabel(cost) + "，将伤害转移给 " + player(recipient).general.name);
                    discardHandCards(target, {cost}, "天香");
                    DamageInfo transfer = info;
                    transfer.noTianxiang = true;
                    co_await dealDamage(recipient, dmg, transfer);
                    if (!finished_ && alive(recipient)) {
                        const int lost = std::max(0, player(recipient).maxHp - player(recipient).hp);
                        if (lost > 0) drawCards(recipient, lost);
                    }
                    co_return 0;
                }
            }
        }
    }

    PlayerState& victim = players_[static_cast<std::size_t>(target)];
    // 受到非连环的属性伤害：此伤害结算中该角色重置（解除连环状态）；结算结束后触发连环传导。
    const bool wasChained = victim.chained;
    if (!isChainDamage && info.nature != DamageNature::Normal && wasChained) {
        victim.chained = false;
    }
    victim.hp -= dmg;

    const std::string srcName = (info.source >= 0 && info.source < playerCount()) ? player(info.source).general.name : "";
    const std::string natureText = std::string(damageNatureName(info.nature)) + "伤害";
    RenderEvent ev = makeEvent(RenderEventType::Damage, info.source >= 0 ? info.source : target,
                               srcName.empty() ? (victim.general.name + " 受到了 " + std::to_string(dmg) + " 点" + natureText)
                                               : (srcName + " 对 " + victim.general.name + " 造成了 " + std::to_string(dmg) +
                                                  " 点" + natureText));
    ev.target = target;
    ev.value = dmg;
    ev.value2 = static_cast<int>(info.nature);
    ev.cardId = info.physical.empty() ? -1 : info.physical[0];
    ev.cardIds = info.physical;
    ev.cardType = info.cardType;
    ev.targetHp = victim.hp;
    ev.targetMaxHp = victim.maxHp;
    ev.targetIds = {target};
    emit(ev);

    bool buquSurvives = false;
    if (victim.hp <= 0 && hasSkill(target, "buqu")) {
        buquSurvives = co_await checkBuquAfterHpLoss(target);
        if (finished_) co_return dmg;
    }
    if (alive(target) && player(target).hp <= 0 && !buquSurvives) {
        co_await settleDying(target, info.source);
    }
    if (finished_) co_return dmg;
    if (alive(target)) {
        TriggerContext ctx;
        ctx.source = info.source;
        ctx.target = target;
        ctx.cardType = info.cardType;
        ctx.suit = info.suit;
        ctx.amount = dmg;
        ctx.cardIds = info.physical;
        co_await triggerEvent(TriggerEvent::DamageDone, ctx, target);
        if (finished_) co_return dmg;
    }
    {
        TriggerContext actx;
        actx.source = info.source;
        actx.target = target;
        actx.cardType = info.cardType;
        actx.suit = info.suit;
        actx.amount = dmg;
        actx.cardIds = info.physical;
        actx.value = static_cast<int>(info.nature);
        co_await triggerEvent(TriggerEvent::AfterDamage, actx, -1);
        if (finished_) co_return dmg;
    }

    // ---- 连环传导：仅由非连环的属性伤害触发；以本次伤害最终伤害值为基数，
    // 从当前回合角色开始按逆时针依次令所有仍横置的其他角色重置并受到同来源/同渠道/同属性/同伤害值伤害。
    // 各传导目标自身的【藤甲】+1 / 【白银狮子】锁1 仅影响其本人当次伤害，不改变向后传递的基数。
    if (!isChainDamage && wasChained && dmg > 0 &&
        (info.nature == DamageNature::Fire || info.nature == DamageNature::Thunder)) {
        const int baseValue = dmg;
        const int start = currentPlayer_ >= 0 ? currentPlayer_ : target;
        const int n = playerCount();
        for (int step = 0; step < n && !finished_; ++step) {
            const int p = (start + step) % n;
            if (p == target || !alive(p)) continue;
            if (!players_[static_cast<std::size_t>(p)].chained) continue;
            players_[static_cast<std::size_t>(p)].chained = false;
            RenderEvent cev = makeEvent(RenderEventType::Info, p,
                                        player(p).general.name + " 受到连环传导，重置并受到 " + std::to_string(baseValue) + " 点" +
                                            damageNatureName(info.nature) + "伤害");
            emit(cev);
            DamageInfo chainInfo = info;
            chainInfo.isChainDamage = true;
            chainInfo.ignoreArmor = false;
            co_await dealDamage(p, baseValue, chainInfo);
        }
    }
    co_return dmg;
}

Task<void> Engine::loseHp(int seat, int amount) {
    if (finished_ || !alive(seat) || amount <= 0) co_return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    p.hp -= amount;
    RenderEvent ev = makeEvent(RenderEventType::LoseHp, seat,
                               p.general.name + " 失去了 " + std::to_string(amount) + " 点体力");
    ev.target = seat;
    ev.value = amount;
    ev.targetHp = p.hp;
    ev.targetMaxHp = p.maxHp;
    emit(ev);
    if (p.hp <= 0) {
        bool buquSurvives = false;
        if (hasSkill(seat, "buqu")) {
            buquSurvives = co_await checkBuquAfterHpLoss(seat);
            if (finished_) co_return;
        }
        if (alive(seat) && player(seat).hp <= 0 && !buquSurvives) co_await settleDying(seat, -1);
    }
}

Task<void> Engine::settleDying(int dying, int killer) {
    if (finished_ || !alive(dying)) co_return;
    // 庞统【涅槃】：限定技，濒死时可以弃置区域内所有牌、复原武将牌、摸三张牌并回复体力至3点。
    if (hasSkill(dying, "niepan") && !isLimitedUsed(dying, "niepan")) {
        const bool yes = co_await askYesNo(dying, "涅槃", "是否发动限定技【涅槃】？弃置区域内所有牌，复原武将牌，摸三张牌并回复体力至3点",
                                           "niepan", "niepan", dying);
        if (finished_) co_return;
        if (yes && alive(dying)) {
            markLimitedUsed(dying, "niepan");
            PlayerState& dp = players_[static_cast<std::size_t>(dying)];
            const std::vector<int> handCopy = dp.hand;
            for (int id : handCopy) attachToZone(id, Zone::Discard, -1);
            const std::vector<int> equipCopy = dp.equips;
            for (int id : equipCopy) attachToZone(id, Zone::Discard, -1);
            const std::vector<int> judgeCopy = dp.judge;
            for (int id : judgeCopy) attachToZone(id, Zone::Discard, -1);
            dp.turnedOver = false;
            dp.chained = false;
            dp.drunk = false;
            dp.skills = dp.general.skills;
            drawCards(dying, 3);
            dp.hp = std::min(dp.maxHp, 3);
            if (dp.hp < 1) dp.hp = 1;
            emitSkill(dying, "涅槃", dp.general.name + " 发动【涅槃】，复原武将牌，摸三张牌并回复体力至 " + std::to_string(dp.hp) + " 点");
            RenderEvent saved = makeEvent(RenderEventType::Saved, dying, dp.general.name + " 从涅槃中重生");
            saved.value = dp.hp;
            saved.targetHp = dp.hp;
            saved.targetMaxHp = dp.maxHp;
            emit(saved);
            co_return;
        }
    }
    {
        RenderEvent ev = makeEvent(RenderEventType::Dying, dying, player(dying).general.name + " 处于濒死状态，等待【桃】救援");
        ev.target = dying;
        ev.value = player(dying).hp;
        ev.targetHp = player(dying).hp;
        ev.targetMaxHp = player(dying).maxHp;
        emit(ev);
    }
    const int n = playerCount();
    // 处于濒死状态时：从当前回合角色开始，按逆时针（座次递增）依次询问【桃】。
    const int rescueStart = (currentPlayer_ >= 0 && currentPlayer_ < n) ? currentPlayer_ : dying;
    for (int step = 0; step < n && !finished_; ++step) {
        if (!alive(dying) || player(dying).hp > 0) break;
        const int p = (rescueStart + step) % n;
        if (!alive(p)) continue;
        // 贾诩【完杀】：其回合内除濒死角色本人外，其他角色不能使用【桃】。
        if (p != dying && currentPlayer_ >= 0 && currentPlayer_ < n && hasSkill(currentPlayer_, "wansha")) continue;
        while (!finished_ && alive(dying) && player(dying).hp <= 0) {
            bool dummyZhangba = false;
            std::vector<int> candidates = responseCandidates(p, static_cast<int>(CardType::Tao), dummyZhangba);
            // 【酒】（使用方法Ⅱ）：仅处于濒死状态的角色本人可以使用酒回复1点体力（不可救他人）；含酒池转化的黑桃手牌。
            if (p == dying) {
                for (int id : player(p).hand) {
                    if (hasId(candidates, id)) continue;
                    bool asJiu = card(id).type == CardType::Jiu;
                    if (!asJiu) {
                        for (const std::string& sid : player(p).skills) {
                            auto sit = skillIndex_.find(sid);
                            if (sit == skillIndex_.end()) continue;
                            ISkill& sk = *skills_[static_cast<std::size_t>(sit->second)];
                            if (sk.viewAs(*this, p, card(id), ViewAsUse::Response, static_cast<int>(CardType::Jiu)) == static_cast<int>(CardType::Jiu)) {
                                asJiu = true;
                                break;
                            }
                        }
                    }
                    if (asJiu) candidates.push_back(id);
                }
            }
            if (candidates.empty()) break;
            ActionRequest req;
            req.kind = RequestKind::AskCard;
            req.player = p;
            req.title = "濒死求桃";
            req.prompt = (p == dying) ? "你处于濒死状态，是否使用【桃】或【酒】自救？"
                                      : ("是否对濒死的 " + player(dying).general.name + " 使用【桃】？");
            req.skillId = (p == dying) ? "tao_self" : "tao_save";
            req.purpose = (p == dying) ? "tao_self" : "tao_save";
            req.source = dying;
            req.target = dying;
            req.cardType = static_cast<int>(CardType::Tao);
            req.requiredCard = static_cast<int>(CardType::Tao);
            req.cards = candidates;
            req.minCards = 1;
            req.maxCards = 1;
            req.canCancel = true;

            ActionResponse resp = co_await request(req);
            if (finished_) co_return;
            if (resp.type == ResponseType::Pass) break;
            if (resp.type != ResponseType::RespondCard && resp.type != ResponseType::PlayCard) {
                emit(makeEvent(RenderEventType::Error, p, "【桃】/【酒】响应无效，请重新选择"));
                continue;
            }
            if (resp.cardIds.size() != 1) {
                emit(makeEvent(RenderEventType::Error, p, "【桃】/【酒】响应无效，请重新选择"));
                continue;
            }
            const int cid = resp.cardIds[0];
            bool usingJiu = false;
            std::string jiuSkill;
            if (p == dying && isInHand(p, cid)) {
                if (card(cid).type == CardType::Jiu) {
                    usingJiu = true;
                } else {
                    for (const std::string& sid : player(p).skills) {
                        auto sit = skillIndex_.find(sid);
                        if (sit == skillIndex_.end()) continue;
                        ISkill& sk = *skills_[static_cast<std::size_t>(sit->second)];
                        if (sk.viewAs(*this, p, card(cid), ViewAsUse::Response, static_cast<int>(CardType::Jiu)) == static_cast<int>(CardType::Jiu)) {
                            usingJiu = true;
                            jiuSkill = sid;
                            break;
                        }
                    }
                }
            }
            std::string usedSkill = jiuSkill;
            if (!usingJiu &&
                !interpretSelection(p, resp.cardIds, static_cast<int>(CardType::Tao), ViewAsUse::Response, false, usedSkill)) {
                emit(makeEvent(RenderEventType::Error, p, "【桃】响应无效，请重新选择"));
                continue;
            }
            const std::string label = cardLabel(cid);
            moveOwnCardsOut(p, {cid}, Zone::Table);
            std::string text = player(p).general.name;
            if (usingJiu) {
                if (usedSkill.empty()) text += " 使用【酒】自救";
                else text += " 发动【" + skillName(usedSkill) + "】，将 " + label + " 当【酒】使用自救";
            } else {
                if (usedSkill.empty()) text += " 使用了 " + label;
                else text += " 发动【" + skillName(usedSkill) + "】，将 " + label + " 当【桃】使用";
                text += " 救助 " + player(dying).general.name;
            }
            RenderEvent ev = makeEvent(RenderEventType::RespondCard, p, text);
            ev.cardId = cid;
            ev.cardType = static_cast<int>(usingJiu ? CardType::Jiu : CardType::Tao);
            ev.target = dying;
            ev.targetIds = {dying};
            ev.skillId = usedSkill;
            emit(ev);

            int heal = 1;
            if (!usingJiu && p != dying && isLord(dying) && hasSkill(dying, "jiuyuan") && player(p).general.kingdom == Kingdom::Wu) {
                heal = 2;
                emitSkill(dying, "救援", player(dying).general.name + " 的【救援】生效，回复量+1");
            }
            recover(dying, heal, p);
            finishTableCard(cid);
            if (alive(dying) && player(dying).hp > 0) {
                RenderEvent saved = makeEvent(RenderEventType::Saved, dying,
                                              player(dying).general.name + " 脱离濒死，回复至 " + std::to_string(player(dying).hp) + " 点体力");
                saved.target = p;
                saved.value = player(dying).hp;
                saved.targetHp = player(dying).hp;
                saved.targetMaxHp = player(dying).maxHp;
                emit(saved);
                co_return;
            }
        }
    }
    if (!finished_ && alive(dying) && player(dying).hp <= 0) {
        co_await killPlayer(dying, killer);
    }
}

Task<void> Engine::killPlayer(int victim, int killer) {
    if (!alive(victim)) co_return;
    PlayerState& v = players_[static_cast<std::size_t>(victim)];
    v.alive = false;
    v.luoyi = false;
    v.drunk = false;
    v.chained = false;
    v.turnedOver = false;
    RenderEvent death = makeEvent(RenderEventType::Death, victim, v.general.name + " 阵亡");
    death.target = killer;
    death.cardType = static_cast<int>(v.role);
    emit(death);

    // 曹丕【行殇】等阵亡时技能：在弃置遗牌前触发，可先行获得其所有牌。
    {
        TriggerContext dctx;
        dctx.target = victim;
        dctx.source = killer;
        dctx.cardType = static_cast<int>(v.role);
        co_await triggerEvent(TriggerEvent::Death, dctx, -1);
    }
    // 蔡文姬【断肠】：杀死蔡文姬的角色失去所有武将技能。
    if (hasSkill(victim, "duanchang") && killer >= 0 && killer < playerCount() && killer != victim && alive(killer)) {
        loseAllSkills(killer);
        emitSkill(victim, "断肠", player(killer).general.name + " 杀死 " + v.general.name + "，失去所有武将技能");
    }

    // Discard every card in all zones; dead characters do not trigger skills.
    std::vector<int> handCopy = v.hand;
    for (int id : handCopy) {
        if (isInHand(victim, id)) attachToZone(id, Zone::Discard, -1);
    }
    std::vector<int> equipCopy = v.equips;
    for (int id : equipCopy) {
        if (isInEquip(victim, id)) attachToZone(id, Zone::Discard, -1);
    }
    std::vector<int> judgeCopy = v.judge;
    for (int id : judgeCopy) {
        if (hasId(v.judge, id)) attachToZone(id, Zone::Discard, -1);
    }
    v.hand.clear();
    v.equips.clear();
    v.judge.clear();
    for (CardPile& pile : v.piles) {
        const std::vector<int> pileCopy = pile.cardIds;
        for (int id : pileCopy) attachToZone(id, Zone::Discard, -1);
    }
    v.piles.clear();
    v.activeHuashenGeneral.clear();
    v.activeHuashenSkill.clear();

    checkVictory();
    if (finished_ || killer < 0 || killer >= playerCount() || killer == victim || !alive(killer)) co_return;

    if (v.role == Role::Rebel) {
        emitInfo(player(killer).general.name + " 击杀反贼，摸三张牌");
        drawCards(killer, 3);
    } else if (v.role == Role::Loyalist && player(killer).role == Role::Lord) {
        emitInfo(player(killer).general.name + " 误杀忠臣，弃置所有手牌和装备区的牌");
        // 凌天翼规则集：主公杀死忠臣的惩罚为弃置所有手牌和装备区的牌；
        // 判定区里的延时锦囊（乐不思蜀 / 闪电 / 兵粮寸断）不属于惩罚范围，严禁弃置。
        const std::vector<int> handCards = player(killer).hand;
        if (!handCards.empty()) discardHandCards(killer, handCards, "误杀忠臣");
        const std::vector<int> equipCards = player(killer).equips;
        for (int id : equipCards) {
            if (isInEquip(killer, id)) discardEquipCard(killer, id, "误杀忠臣");
        }
    }
}

}  // namespace sgs
