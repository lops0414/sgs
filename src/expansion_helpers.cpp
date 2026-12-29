#include "sgs/engine.hpp"

#include "sgs/packs/standard_pack.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace sgs {

namespace {
bool hasInt(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }
int rankOfCard(const Card& c) { return static_cast<int>(c.rank); }
}  // namespace

// ===========================================================================
// Expansion primitives: flip / dynamic skills / limited marks / piles / pindian
// ===========================================================================
bool Engine::isTurnedOver(int seat) const { return seat >= 0 && seat < playerCount() && players_[static_cast<std::size_t>(seat)].turnedOver; }

void Engine::setTurnedOver(int seat, bool value) {
    if (seat < 0 || seat >= playerCount()) return;
    players_[static_cast<std::size_t>(seat)].turnedOver = value;
}

void Engine::flipPlayer(int seat) {
    if (finished_ || !alive(seat)) return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    p.turnedOver = !p.turnedOver;
    emit(makeEvent(RenderEventType::Info, seat, p.general.name + (p.turnedOver ? " 翻面（武将牌背面朝上）" : " 翻回正面")));
}

Suit Engine::effectiveSuit(int owner, const Card& c) const {
    if (owner >= 0 && owner < playerCount() && hasSkill(owner, "hongyan") && c.suit == Suit::Spade) return Suit::Heart;
    return c.suit;
}

void Engine::addPlayerSkill(int seat, const std::string& skillId) {
    if (seat < 0 || seat >= playerCount() || skillId.empty()) return;
    auto& skills = players_[static_cast<std::size_t>(seat)].skills;
    if (std::find(skills.begin(), skills.end(), skillId) == skills.end()) skills.push_back(skillId);
}

void Engine::removePlayerSkill(int seat, const std::string& skillId) {
    if (seat < 0 || seat >= playerCount()) return;
    auto& skills = players_[static_cast<std::size_t>(seat)].skills;
    skills.erase(std::remove(skills.begin(), skills.end(), skillId), skills.end());
}

void Engine::loseAllSkills(int seat) {
    if (seat < 0 || seat >= playerCount()) return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    p.skills.clear();
    p.activeHuashenGeneral.clear();
    p.activeHuashenSkill.clear();
}

bool Engine::isLimitedUsed(int seat, const std::string& id) const {
    if (seat < 0 || seat >= playerCount()) return true;
    return players_[static_cast<std::size_t>(seat)].usedLimited.count(id) > 0;
}

void Engine::markLimitedUsed(int seat, const std::string& id) {
    if (seat < 0 || seat >= playerCount()) return;
    players_[static_cast<std::size_t>(seat)].usedLimited.insert(id);
}

int Engine::pileCount(int seat, const std::string& name) const {
    if (seat < 0 || seat >= playerCount()) return 0;
    for (const CardPile& pile : players_[static_cast<std::size_t>(seat)].piles) {
        if (pile.name == name) return static_cast<int>(pile.cardIds.size());
    }
    return 0;
}

std::vector<int> Engine::pileCards(int seat, const std::string& name) const {
    if (seat >= 0 && seat < playerCount()) {
        for (const CardPile& pile : players_[static_cast<std::size_t>(seat)].piles) {
            if (pile.name == name) return pile.cardIds;
        }
    }
    return {};
}

std::vector<std::string> Engine::pileLabels(int seat, const std::string& name) const {
    if (seat >= 0 && seat < playerCount()) {
        for (const CardPile& pile : players_[static_cast<std::size_t>(seat)].piles) {
            if (pile.name == name) return pile.labels;
        }
    }
    return {};
}

bool Engine::addCardToPile(int seat, const std::string& name, int cardId, bool faceUp) {
    if (seat < 0 || seat >= playerCount() || cardId < 0 || cardId >= static_cast<int>(cards_.size())) return false;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    CardPile* target = nullptr;
    for (CardPile& pile : p.piles) {
        if (pile.name == name) target = &pile;
    }
    if (target == nullptr) {
        p.piles.push_back(CardPile{name, faceUp, {}, {}});
        target = &p.piles.back();
    }
    target->faceUp = faceUp;
    if (hasInt(target->cardIds, cardId)) return true;
    detachCard(cardId);
    zones_[static_cast<std::size_t>(cardId)] = Zone::Pile;
    owners_[static_cast<std::size_t>(cardId)] = seat;
    target->cardIds.push_back(cardId);
    return true;
}

int Engine::addTopDeckToPile(int seat, const std::string& name, bool faceUp) {
    if (seat < 0 || seat >= playerCount() || !ensureDeck()) return -1;
    const int id = popDeckTop();
    if (id < 0) return -1;
    if (!addCardToPile(seat, name, id, faceUp)) return -1;
    return id;
}

void Engine::addPileLabel(int seat, const std::string& name, const std::string& label, bool faceUp) {
    if (seat < 0 || seat >= playerCount()) return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    for (CardPile& pile : p.piles) {
        if (pile.name == name) {
            pile.faceUp = faceUp;
            pile.labels.push_back(label);
            return;
        }
    }
    p.piles.push_back(CardPile{name, faceUp, {}, {label}});
}

bool Engine::removePileCardToHand(int seat, const std::string& name, int cardId) {
    if (seat < 0 || seat >= playerCount()) return false;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    for (auto it = p.piles.begin(); it != p.piles.end(); ++it) {
        if (it->name != name) continue;
        auto pos = std::find(it->cardIds.begin(), it->cardIds.end(), cardId);
        if (pos == it->cardIds.end()) return false;
        it->cardIds.erase(pos);
        attachToZone(cardId, Zone::Hand, seat);
        if (it->cardIds.empty() && it->labels.empty()) p.piles.erase(it);
        return true;
    }
    return false;
}

bool Engine::removePileCardToDiscard(int seat, const std::string& name, int cardId) {
    if (seat < 0 || seat >= playerCount()) return false;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    for (auto it = p.piles.begin(); it != p.piles.end(); ++it) {
        if (it->name != name) continue;
        auto pos = std::find(it->cardIds.begin(), it->cardIds.end(), cardId);
        if (pos == it->cardIds.end()) return false;
        it->cardIds.erase(pos);
        attachToZone(cardId, Zone::Discard, -1);
        if (it->cardIds.empty() && it->labels.empty()) p.piles.erase(it);
        return true;
    }
    return false;
}

bool Engine::discardAllPiles(int seat, const std::string& name) {
    if (seat < 0 || seat >= playerCount()) return false;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    for (auto it = p.piles.begin(); it != p.piles.end(); ++it) {
        if (it->name != name) continue;
        const std::vector<int> ids = it->cardIds;
        p.piles.erase(it);
        for (int id : ids) attachToZone(id, Zone::Discard, -1);
        return true;
    }
    return false;
}

int Engine::handLimitOf(int seat) const {
    if (seat < 0 || seat >= playerCount()) return 0;
    int limit = std::max(0, players_[static_cast<std::size_t>(seat)].hp);
    if (isLord(seat) && hasSkill(seat, "xueyi")) {
        int qunAllies = 0;
        for (int p = 0; p < playerCount(); ++p) {
            if (p != seat && alive(p) && players_[static_cast<std::size_t>(p)].general.kingdom == Kingdom::Qun) ++qunAllies;
        }
        limit += 2 * qunAllies;
    }
    return limit;
}

bool Engine::gainDiscardCard(int taker, int cardId) {
    if (finished_ || !alive(taker) || cardId < 0 || cardId >= static_cast<int>(cards_.size())) return false;
    if (zones_[static_cast<std::size_t>(cardId)] != Zone::Discard) return false;
    detachCard(cardId);
    attachToZone(cardId, Zone::Hand, taker);
    RenderEvent ev = makeEvent(RenderEventType::Gain, taker, player(taker).general.name + " 从弃牌堆获得了 " + cardLabel(cardId));
    ev.cardId = cardId;
    ev.value = 1;
    emit(ev);
    return true;
}

bool Engine::discardZoneCard(int seat, int cardId, const std::string& reason) {
    if (seat < 0 || seat >= playerCount()) return false;
    if (isInHand(seat, cardId)) return discardHandCards(seat, {cardId}, reason);
    if (isInEquip(seat, cardId)) return discardEquipCard(seat, cardId, reason);
    if (hasInt(players_[static_cast<std::size_t>(seat)].judge, cardId)) {
        RenderEvent ev = makeEvent(RenderEventType::Discard, seat,
                                   player(seat).general.name + " 弃置判定区的 " + cardLabel(cardId) +
                                       (reason.empty() ? "" : "（" + reason + "）"));
        ev.cardId = cardId;
        ev.value = 1;
        emit(ev);
        attachToZone(cardId, Zone::Discard, -1);
        return true;
    }
    return false;
}

bool Engine::moveFieldCardTo(int cardId, int destSeat) {
    if (finished_ || cardId < 0 || cardId >= static_cast<int>(cards_.size()) || destSeat < 0 || destSeat >= playerCount() || !alive(destSeat)) return false;
    const Zone z = zones_[static_cast<std::size_t>(cardId)];
    const int src = owners_[static_cast<std::size_t>(cardId)];
    if (src < 0 || src == destSeat) return false;
    if (z == Zone::Equip) {
        const CardCategory cat = cardCategory(card(cardId).type);
        const int oldDest = equipOfCategory(destSeat, cat);
        if (oldDest >= 0) loseEquip(destSeat, oldDest);
        attachToZone(cardId, Zone::Equip, destSeat);
        afterEquipLoss(src, cardId);
        emitInfo(player(src).general.name + " 的 " + cardLabel(cardId) + " 被置入 " + player(destSeat).general.name + " 的装备区");
        return true;
    }
    if (z == Zone::Judge) {
        attachToZone(cardId, Zone::Judge, destSeat);
        emitInfo(player(src).general.name + " 的判定区牌 " + cardLabel(cardId) + " 被置入 " + player(destSeat).general.name + " 的判定区");
        return true;
    }
    return false;
}

bool Engine::placeEquipFromHand(int from, int cardId, int target) {
    if (finished_ || !alive(from) || !alive(target) || target == from || !isInHand(from, cardId)) return false;
    const CardType type = card(cardId).type;
    if (!isEquipment(type)) return false;
    const CardCategory cat = cardCategory(type);
    const int oldDest = equipOfCategory(target, cat);
    if (oldDest >= 0) loseEquip(target, oldDest);
    attachToZone(cardId, Zone::Equip, target);
    RenderEvent ev = makeEvent(RenderEventType::Equip, target,
                               player(target).general.name + " 获得了 " + player(from).general.name + " 置入的 " + cardLabel(cardId));
    ev.cardId = cardId;
    ev.cardType = static_cast<int>(type);
    emit(ev);
    return true;
}

bool Engine::takeAllCards(int taker, int fromSeat) {
    if (finished_ || !alive(taker) || fromSeat < 0 || fromSeat >= playerCount()) return false;
    std::vector<int> all;
    const PlayerState& src = players_[static_cast<std::size_t>(fromSeat)];
    for (int id : src.hand) all.push_back(id);
    for (int id : src.equips) all.push_back(id);
    for (int id : src.judge) all.push_back(id);
    if (all.empty()) return false;
    for (int id : all) attachToZone(id, Zone::Hand, taker);
    RenderEvent ev = makeEvent(RenderEventType::Gain, taker,
                               player(taker).general.name + " 获得了 " + player(fromSeat).general.name + " 的所有牌（" + std::to_string(all.size()) + " 张）");
    ev.cardIds = all;
    ev.value = static_cast<int>(all.size());
    emit(ev);
    return true;
}

bool Engine::swapPlayersHands(int a, int b) {
    if (a < 0 || b < 0 || a >= playerCount() || b >= playerCount() || a == b) return false;
    PlayerState& pa = players_[static_cast<std::size_t>(a)];
    PlayerState& pb = players_[static_cast<std::size_t>(b)];
    std::swap(pa.hand, pb.hand);
    for (int id : pa.hand) owners_[static_cast<std::size_t>(id)] = a;
    for (int id : pb.hand) owners_[static_cast<std::size_t>(id)] = b;
    emitInfo(player(a).general.name + " 与 " + player(b).general.name + " 交换了所有手牌");
    return true;
}

void Engine::changeMaxHp(int seat, int delta) {
    if (seat < 0 || seat >= playerCount() || delta == 0) return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    const int before = p.maxHp;
    p.maxHp = std::max(1, p.maxHp + delta);
    if (p.hp > p.maxHp) p.hp = p.maxHp;
    if (p.maxHp != before) {
        emitInfo(p.general.name + " 的体力上限由 " + std::to_string(before) + " 变为 " + std::to_string(p.maxHp));
    }
}

Task<PindianResult> Engine::performPindian(int initiator, int target, bool autoDiscard) {
    PindianResult result;
    result.initiator = initiator;
    result.target = target;
    if (finished_ || !alive(initiator) || !alive(target) || initiator == target) co_return result;
    if (player(initiator).hand.empty() || player(target).hand.empty()) co_return result;

    auto chooseCard = [&](int who, const std::string& purpose, const std::string& opponentName) -> Task<int> {
        ActionRequest req;
        req.kind = RequestKind::ChooseCards;
        req.player = who;
        req.title = "拼点";
        req.prompt = "请暗选一张手牌与 " + opponentName + " 拼点";
        req.skillId = "pindian";
        req.purpose = purpose;
        req.source = initiator;
        req.target = target;
        req.cards = player(who).hand;
        req.minCards = 1;
        req.maxCards = 1;
        req.canCancel = false;
        while (!finished_ && alive(who)) {
            const ActionResponse resp = co_await request(req);
            if (finished_) co_return -1;
            if ((resp.type == ResponseType::Choose || resp.type == ResponseType::RespondCard || resp.type == ResponseType::PlayCard) &&
                resp.cardIds.size() == 1 && isInHand(who, resp.cardIds[0])) {
                co_return resp.cardIds[0];
            }
            emit(makeEvent(RenderEventType::Error, who, "拼点必须选择一张手牌"));
        }
        co_return -1;
    };

    const int c1 = co_await chooseCard(initiator, "pindian_initiator", player(target).general.name);
    if (finished_ || c1 < 0 || !alive(initiator) || !alive(target)) co_return result;
    const int c2 = co_await chooseCard(target, "pindian_target", player(initiator).general.name);
    if (finished_ || c2 < 0 || !alive(initiator) || !alive(target)) co_return result;
    if (!isInHand(initiator, c1) || !isInHand(target, c2)) co_return result;

    const Card a = card(c1);
    const Card b = card(c2);
    moveHandCardsOut(initiator, {c1}, Zone::Table, -1);
    moveHandCardsOut(target, {c2}, Zone::Table, -1);
    result.ok = true;
    result.initiatorCard = c1;
    result.targetCard = c2;
    result.initiatorRank = rankOfCard(a);
    result.targetRank = rankOfCard(b);
    result.initiatorWon = result.initiatorRank > result.targetRank;
    result.tie = result.initiatorRank == result.targetRank;

    RenderEvent ev = makeEvent(RenderEventType::Pindian, initiator,
                               player(initiator).general.name + " 与 " + player(target).general.name + " 拼点：" +
                                   cardLabel(c1) + "（" + std::to_string(result.initiatorRank) + "）对 " + cardLabel(c2) + "（" +
                                   std::to_string(result.targetRank) + "）" +
                                   (result.tie ? "，平点发起者没赢" : (result.initiatorWon ? "，发起者赢" : "，目标赢")));
    ev.target = target;
    ev.cardId = c1;
    ev.cardIds = {c1, c2};
    ev.cardType = static_cast<int>(a.type);
    ev.value = result.initiatorRank;
    ev.value2 = result.targetRank;
    ev.skillId = "pindian";
    emit(ev);

    TriggerContext ctx;
    ctx.source = initiator;
    ctx.target = target;
    ctx.cardId = c1;
    ctx.cardIds = {c1, c2};
    ctx.suit = a.suit;
    ctx.value = result.initiatorRank;
    ctx.amount = result.targetRank;
    ctx.flag = result.initiatorWon;
    ctx.flag2 = result.tie;
    co_await triggerEvent(TriggerEvent::Pindian, ctx, -1);
    if (finished_) co_return result;
    if (autoDiscard) {
        if (zones_[static_cast<std::size_t>(c1)] == Zone::Table) attachToZone(c1, Zone::Discard, -1);
        if (zones_[static_cast<std::size_t>(c2)] == Zone::Table) attachToZone(c2, Zone::Discard, -1);
    }
    co_return result;
}

Task<void> Engine::useVirtualCard(int user, std::vector<int> physical, CardType virtualType, std::vector<int> targets,
                                  const std::string& skillId, const std::string& displayName) {
    if (finished_ || !alive(user)) co_return;
    if (!physical.empty()) {
        moveOwnCardsOut(user, physical, Zone::Table);
    }
    CardUse use;
    use.user = user;
    use.type = virtualType;
    if (physical.size() == 1 && physical[0] >= 0 && physical[0] < static_cast<int>(cards_.size())) {
        use.suit = effectiveSuit(user, card(physical[0]));
        use.rank = card(physical[0]).rank;
    }
    use.physical = physical;
    use.targets = targets;
    use.skillId = skillId;
    if ((virtualType == CardType::NanManRuQin || virtualType == CardType::WanJianQiFa) && use.targets.empty()) {
        int cur = user;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == user) break;
            if (isBlack(use.suit) && hasSkill(cur, "weimu")) continue;
            use.targets.push_back(cur);
        }
    } else if ((virtualType == CardType::TaoYuanJieYi || virtualType == CardType::WuGuFengDeng) && use.targets.empty()) {
        use.targets.push_back(user);
        int cur = user;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == user) break;
            if (isBlack(use.suit) && hasSkill(cur, "weimu")) continue;
            use.targets.push_back(cur);
        }
    }
    const std::string skillText = displayName.empty() ? skillName(skillId) : displayName;
    std::string text;
    if (skillId.empty()) {
        text = player(user).general.name + " 视为使用 " + cardTypeName(virtualType);
    } else if (physical.empty()) {
        text = player(user).general.name + " 发动【" + skillText + "】，视为使用【" + cardTypeName(virtualType) + "】";
    } else {
        const std::string label = physical.size() == 1 ? cardLabel(physical[0]) : (cardLabel(physical[0]) + " 等 " + std::to_string(physical.size()) + " 张牌");
        text = player(user).general.name + " 发动【" + skillText + "】，将 " + label + " 当【" + cardTypeName(virtualType) + "】使用";
    }
    if (!use.targets.empty() && virtualType != CardType::WuZhongShengYou && virtualType != CardType::Tao) {
        text += "，目标：";
        for (std::size_t ti = 0; ti < use.targets.size(); ++ti) {
            if (ti) text += "、";
            text += player(use.targets[ti]).general.name;
        }
    }
    RenderEvent ev = makeEvent(RenderEventType::UseCard, user, text);
    ev.cardId = physical.empty() ? -1 : physical[0];
    ev.cardIds = physical;
    ev.cardType = static_cast<int>(virtualType);
    ev.target = use.targets.empty() ? -1 : use.targets[0];
    ev.targetIds = use.targets;
    ev.skillId = skillId;
    emit(ev);
    co_await executeCardUse(use);
}

void Engine::queueCardLossForTuntian(int seat, int cardId) {
    if (seat < 0 || seat >= playerCount() || !alive(seat) || currentPlayer_ == seat) return;
    if (!hasSkill(seat, "tuntian")) return;
    for (auto& [s, c] : deferredCardLoss_) {
        if (s == seat && c == cardId) return;
    }
    deferredCardLoss_.push_back({seat, cardId});
}

Task<void> Engine::performTuntian(int owner) {
    if (finished_ || !alive(owner) || !hasSkill(owner, "tuntian")) co_return;
    const bool yes = co_await askYesNo(owner, "屯田", "是否发动【屯田】进行一次判定？若不为红桃，将判定牌置于武将牌上称为“田”",
                                       "tuntian", "tuntian", owner);
    if (finished_ || !yes || !alive(owner)) co_return;
    const JudgeResult jr = co_await judgeInternal(owner, "屯田", false);
    if (finished_ || jr.cardId < 0) co_return;
    if (alive(owner) && jr.card.suit != Suit::Heart && zones_[static_cast<std::size_t>(jr.cardId)] == Zone::Table) {
        addCardToPile(owner, "田", jr.cardId, true);
        emitSkill(owner, "屯田", player(owner).general.name + " 将 " + cardLabel(jr.cardId) + " 置于武将牌上，称为“田”");
    } else if (zones_[static_cast<std::size_t>(jr.cardId)] == Zone::Table) {
        finishTableCard(jr.cardId);
        emitInfo(player(owner).general.name + " 的【屯田】判定为红桃，" + cardLabel(jr.cardId) + " 置入弃牌堆");
    }
}

Task<void> Engine::flushDeferredCardLosses() {
    if (flushingDeferred_) co_return;
    flushingDeferred_ = true;
    while (!finished_ && !deferredCardLoss_.empty()) {
        const auto item = deferredCardLoss_.front();
        deferredCardLoss_.erase(deferredCardLoss_.begin());
        if (!alive(item.first) || !hasSkill(item.first, "tuntian")) continue;
        co_await performTuntian(item.first);
    }
    flushingDeferred_ = false;
}

Task<bool> Engine::checkBuquAfterHpLoss(int seat) {
    if (finished_ || !alive(seat) || !hasSkill(seat, "buqu")) co_return false;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    const int needed = std::max(1, 1 - p.hp);
    while (pileCount(seat, "不屈") < needed) {
        if (!ensureDeck()) break;
        const int id = addTopDeckToPile(seat, "不屈", true);
        if (id < 0) break;
        RenderEvent ev = makeEvent(RenderEventType::Info, seat,
                                   p.general.name + " 的【不屈】亮出牌堆顶 " + cardLabel(id) + " 置于武将牌上");
        ev.cardId = id;
        emit(ev);
    }
    const std::vector<int> ids = pileCards(seat, "不屈");
    if (ids.empty()) co_return false;
    std::vector<int> ranks;
    bool duplicate = false;
    for (int id : ids) {
        const int r = static_cast<int>(card(id).rank);
        if (std::find(ranks.begin(), ranks.end(), r) != ranks.end()) duplicate = true;
        ranks.push_back(r);
    }
    if (duplicate) {
        emitInfo(player(seat).general.name + " 的“不屈”牌出现相同点数，进入濒死状态");
        co_return false;
    }
    emitSkill(seat, "不屈", player(seat).general.name + " 的“不屈”牌点数均不同，不进入濒死状态（当前 " +
                                 std::to_string(ids.size()) + " 张）");
    co_return true;
}



// ===========================================================================
// Zuoci: Huashen / Xinsheng support
// ===========================================================================
namespace {
bool isHuashenExcludedSkill(const std::string& sid) {
    static const char* excluded[] = {"huashen", "xinsheng", "niepan", "zaoxian", "zhiji", "ruoyu",
                                     "hunzi", "luanwu", "jixi", "jijiang", "hujia", "songwei", "xueyi",
                                     "baonue", "huangtian", "zhiba"};
    for (const char* e : excluded) {
        if (sid == e) return true;
    }
    return false;
}
}  // namespace

void Engine::initHuashen(int seat) {
    if (seat < 0 || seat >= playerCount() || !alive(seat) || !hasSkill(seat, "huashen")) return;
    PlayerState& p = players_[static_cast<std::size_t>(seat)];
    if (!p.piles.empty() || !p.activeHuashenGeneral.empty()) return;

    auto eligible = [&](const std::string& gid) {
        std::vector<std::string> out;
        const int gi = findGeneral(gid);
        if (gi < 0) return out;
        for (const std::string& sid : generals_[static_cast<std::size_t>(gi)].skills) {
            if (isHuashenExcludedSkill(sid)) continue;
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (sk.def().category == SkillCategory::Lord) continue;
            out.push_back(sid);
        }
        return out;
    };

    std::vector<std::string> pool;
    for (const GeneralDef& g : generals_) {
        if (g.id == "zuoci" || g.id == p.generalId) continue;
        bool inPlay = false;
        for (const PlayerState& q : players_) {
            if (q.generalId == g.id) inPlay = true;
        }
        if (inPlay) continue;
        if (eligible(g.id).empty()) continue;
        pool.push_back(g.id);
    }
    const int want = std::min<int>(2, static_cast<int>(pool.size()));
    for (int i = 0; i < want; ++i) {
        const int idx = randInt(static_cast<int>(pool.size()));
        addPileLabel(seat, "化身", pool[static_cast<std::size_t>(idx)], false);
        pool.erase(pool.begin() + idx);
    }
    const std::vector<std::string> labels = pileLabels(seat, "化身");
    if (!labels.empty()) {
        const std::string gid = labels.front();
        const std::vector<std::string> skills = eligible(gid);
        if (!skills.empty()) {
            p.activeHuashenGeneral = gid;
            p.activeHuashenSkill = skills.front();
            addPlayerSkill(seat, skills.front());
        }
    }
}

void Engine::initExpansionState() {
    for (int seat = 0; seat < playerCount(); ++seat) {
        if (alive(seat) && hasSkill(seat, "huashen")) initHuashen(seat);
    }
}

Task<bool> Engine::performHuashen(int owner, bool isStart) {
    if (finished_ || !alive(owner) || !hasSkill(owner, "huashen")) co_return false;
    const std::vector<std::string> labels = pileLabels(owner, "化身");
    if (labels.empty()) co_return false;

    auto eligible = [&](const std::string& gid) {
        std::vector<std::string> out;
        const int gi = findGeneral(gid);
        if (gi < 0) return out;
        for (const std::string& sid : generals_[static_cast<std::size_t>(gi)].skills) {
            if (isHuashenExcludedSkill(sid)) continue;
            auto it = skillIndex_.find(sid);
            if (it == skillIndex_.end()) continue;
            ISkill& sk = *skills_[static_cast<std::size_t>(it->second)];
            if (sk.def().category == SkillCategory::Lord) continue;
            out.push_back(sid);
        }
        return out;
    };

    const bool yes = co_await askYesNo(owner, "化身",
                                       isStart ? "回合开始：是否更换化身牌并声明其一项技能？"
                                               : "回合结束：是否更换化身牌并声明其一项技能？",
                                       "huashen", isStart ? "huashen_start" : "huashen_end", owner);
    if (finished_ || !yes || !alive(owner)) co_return false;
    std::vector<std::string> options;
    std::vector<std::pair<std::string, std::string>> picks;
    for (const std::string& gid : labels) {
        const int gi = findGeneral(gid);
        if (gi < 0) continue;
        const std::string& gname = generals_[static_cast<std::size_t>(gi)].name;
        for (const std::string& sid : eligible(gid)) {
            options.push_back(gname + "·" + skillName(sid));
            picks.push_back({gid, sid});
        }
    }
    if (options.empty()) co_return false;
    const int idx = co_await chooseOption(owner, "化身", "请选择化身武将并声明其一项技能（非主公/非限定/非觉醒）",
                                           options, std::vector<int>(options.size(), -1), "huashen", "huashen_pick",
                                           owner, -1, -1, false);
    if (finished_ || idx < 0 || idx >= static_cast<int>(picks.size()) || !alive(owner)) co_return false;
    PlayerState& p = players_[static_cast<std::size_t>(owner)];
    const std::string gid = picks[static_cast<std::size_t>(idx)].first;
    const std::string sid = picks[static_cast<std::size_t>(idx)].second;
    if (!p.activeHuashenSkill.empty() && p.activeHuashenSkill != sid) removePlayerSkill(owner, p.activeHuashenSkill);
    p.activeHuashenGeneral = gid;
    p.activeHuashenSkill = sid;
    addPlayerSkill(owner, sid);
    const int gi = findGeneral(gid);
    emitSkill(owner, "化身", p.general.name + (isStart ? " 回合开始更换化身：" : " 回合结束更换化身：") +
                                   (gi >= 0 ? generals_[static_cast<std::size_t>(gi)].name : gid) + "·【" + skillName(sid) + "】");
    co_return true;
}

// ===========================================================================
// Wu: Sun Jian / Sun Ce Yinghun, Sun Ce Zhiba helper, Lu Su / Zhang Zhao & Zhang Hong
// ===========================================================================
Task<void> Engine::performYinghun(int owner) {
    if (finished_ || !alive(owner)) co_return;
    const int lost = player(owner).maxHp - player(owner).hp;
    if (lost <= 0) co_return;
    std::vector<std::string> options;
    std::vector<int> optionSeats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        options.push_back(player(t).general.name);
        optionSeats.push_back(t);
    }
    if (options.empty()) co_return;
    const int tidx = co_await chooseOption(owner, "英魂", "选择英魂的目标角色", options, optionSeats, "yinghun", "yinghun_target",
                                           owner, -1, -1, false);
    if (finished_ || tidx < 0 || tidx >= static_cast<int>(optionSeats.size()) || !alive(owner)) co_return;
    const int target = optionSeats[static_cast<std::size_t>(tidx)];
    if (!alive(target)) co_return;
    const std::vector<std::string> modes = {"令其摸" + std::to_string(lost) + "张牌，然后弃置1张牌",
                                            "令其摸1张牌，然后弃置" + std::to_string(lost) + "张牌"};
    const int mode = co_await chooseOption(owner, "英魂", "请选择一项（X=" + std::to_string(lost) + " 为你已损失的体力值）",
                                           modes, {-1, -1}, "yinghun", "yinghun_mode", owner, target, -1, false);
    if (finished_ || mode < 0 || !alive(owner) || !alive(target)) co_return;
    int needDiscard = 0;
    if (mode == 0) {
        drawCards(target, lost);
        needDiscard = 1;
    } else {
        drawCards(target, 1);
        needDiscard = lost;
    }
    const int available = static_cast<int>(player(target).hand.size() + player(target).equips.size());
    const int count = std::min(needDiscard, available);
    emitSkill(owner, "英魂", player(target).general.name + (mode == 0 ? " 摸" + std::to_string(lost) + "张牌并弃置1张牌"
                                                                       : " 摸1张牌并弃置" + std::to_string(lost) + "张牌"));
    if (count > 0 && !finished_ && alive(target)) {
        co_await askDiscard(target, count, "英魂", "英魂：请弃置 " + std::to_string(count) + " 张牌", "yinghun",
                            "yinghun_discard", true, false);
    }
}

Task<bool> Engine::performZaiqi(int owner) {
    if (finished_ || !alive(owner) || player(owner).hp >= player(owner).maxHp) co_return false;
    const int lost = player(owner).maxHp - player(owner).hp;
    const bool yes = co_await askYesNo(owner, "再起", "是否放弃摸牌，改为亮出牌堆顶 " + std::to_string(lost) + " 张牌（红桃回复体力，其余获得）？",
                                       "zaiqi", "zaiqi", owner);
    if (finished_ || !yes || !alive(owner)) co_return false;
    std::vector<int> shown;
    for (int i = 0; i < lost; ++i) {
        if (!ensureDeck()) break;
        const int id = popDeckTop();
        if (id < 0) break;
        attachToZone(id, Zone::Revealed, -1);
        shown.push_back(id);
    }
    if (shown.empty()) co_return true;
    RenderEvent ev = makeEvent(RenderEventType::Info, owner, player(owner).general.name + " 发动【再起】，亮出 " + std::to_string(shown.size()) + " 张牌");
    ev.cardIds = shown;
    ev.value = static_cast<int>(shown.size());
    emit(ev);
    int hearts = 0;
    for (int id : shown) {
        if (effectiveSuit(owner, card(id)) == Suit::Heart) {
            ++hearts;
            attachToZone(id, Zone::Discard, -1);
        } else {
            attachToZone(id, Zone::Hand, owner);
            RenderEvent gev = makeEvent(RenderEventType::Gain, owner, player(owner).general.name + " 通过【再起】获得 " + cardLabel(id));
            gev.cardId = id;
            gev.value = 1;
            emit(gev);
        }
    }
    if (hearts > 0 && alive(owner)) recover(owner, hearts, owner);
    emitSkill(owner, "再起", "再起结算完毕：回复 " + std::to_string(hearts) + " 点体力，" + std::to_string(shown.size() - hearts) + " 张牌收入手牌");
    co_return true;
}

Task<bool> Engine::performZhijian(int owner) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<int> equipIds;
    std::vector<std::string> options;
    for (int id : player(owner).hand) {
        if (!isEquipment(card(id).type)) continue;
        equipIds.push_back(id);
        options.push_back(cardLabel(id));
    }
    if (equipIds.empty()) co_return false;
    const int cidx = co_await chooseOption(owner, "直谏", "选择一张手牌中的装备牌置入其他角色装备区", options, equipIds,
                                           "zhijian", "zhijian_card", owner, -1, -1, true);
    if (finished_ || cidx < 0 || cidx >= static_cast<int>(equipIds.size()) || !alive(owner)) co_return true;
    const int cardId = equipIds[static_cast<std::size_t>(cidx)];
    std::vector<std::string> topts;
    std::vector<int> tseats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        topts.push_back(player(t).general.name);
        tseats.push_back(t);
    }
    if (tseats.empty()) co_return true;
    const int tidx = co_await chooseOption(owner, "直谏", "选择置入装备牌的目标角色", topts, tseats, "zhijian",
                                           "zhijian_target", owner, -1, -1, true);
    if (finished_ || tidx < 0 || tidx >= static_cast<int>(tseats.size()) || !alive(owner)) co_return true;
    const int target = tseats[static_cast<std::size_t>(tidx)];
    if (!isInHand(owner, cardId) || !alive(target)) co_return true;
    if (placeEquipFromHand(owner, cardId, target)) {
        drawCards(owner, 1);
        emitSkill(owner, "直谏", player(owner).general.name + " 将 " + cardLabel(cardId) + " 置入 " + player(target).general.name + " 的装备区并摸一张牌");
    }
    co_return true;
}

Task<bool> Engine::performDimeng(int owner) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<int> others;
    for (int t = 0; t < playerCount(); ++t) {
        if (t != owner && alive(t)) others.push_back(t);
    }
    if (others.size() < 2) co_return false;
    auto pickOne = [&](int exclude, const std::string& purpose) -> Task<int> {
        std::vector<std::string> opts;
        std::vector<int> seats;
        for (int t : others) {
            if (t == exclude) continue;
            opts.push_back(player(t).general.name);
            seats.push_back(t);
        }
        if (opts.empty()) co_return -1;
        const int idx = co_await chooseOption(owner, "缔盟", "选择一名角色", opts, seats, "dimeng", purpose,
                                               owner, -1, -1, true);
        if (finished_ || idx < 0 || idx >= static_cast<int>(seats.size())) co_return -1;
        co_return seats[static_cast<std::size_t>(idx)];
    };
    const int a = co_await pickOne(-1, "dimeng_first");
    if (finished_ || a < 0 || !alive(owner)) co_return true;
    const int b = co_await pickOne(a, "dimeng_second");
    if (finished_ || b < 0 || b == a || !alive(owner)) co_return true;
    const int diff = std::abs(static_cast<int>(player(a).hand.size()) - static_cast<int>(player(b).hand.size()));
    if (diff > 0) {
        const int total = static_cast<int>(player(owner).hand.size() + player(owner).equips.size());
        if (total < diff) {
            emitInfo(player(owner).general.name + " 手牌与装备总数不足 " + std::to_string(diff) + " 张，无法发动【缔盟】");
            co_return true;
        }
        const std::vector<int> cost = co_await askDiscard(owner, diff, "缔盟", "弃置 " + std::to_string(diff) + " 张牌（手牌或装备）令两名角色交换手牌",
                                                          "dimeng", "dimeng_cost", true, true);
        if (finished_ || !alive(owner) || static_cast<int>(cost.size()) != diff) co_return true;
    }
    if (!finished_ && alive(a) && alive(b)) {
        swapPlayersHands(a, b);
        markSkillUse(owner, "dimeng.used");
        emitSkill(owner, "缔盟", player(owner).general.name + " 弃置 " + std::to_string(diff) + " 张牌，令 " +
                                 player(a).general.name + " 与 " + player(b).general.name + " 交换所有手牌");
    }
    co_return true;
}

// ===========================================================================
// Wei / Qun / Shu active composites
// ===========================================================================
Task<bool> Engine::performQiangxi(int owner, const ActionResponse& resp) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<std::string> topts;
    std::vector<int> tseats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        if (!inAttackRange(owner, t)) continue;
        topts.push_back(player(t).general.name);
        tseats.push_back(t);
    }
    if (tseats.empty()) co_return false;
    int target = -1;
    if (!resp.targetIds.empty()) {
        // 单步提交：UseSkill 已携带目标，直接校验并消费，不再二次询问目标。
        if (resp.targetIds.size() != 1 || std::find(tseats.begin(), tseats.end(), resp.targetIds[0]) == tseats.end()) co_return false;
        target = resp.targetIds[0];
    } else {
        const int tidx = co_await chooseOption(owner, "强袭", "选择你攻击范围内的一名角色", topts, tseats, "qiangxi", "qiangxi_target",
                                               owner, -1, -1, true);
        if (finished_ || tidx < 0 || tidx >= static_cast<int>(tseats.size()) || !alive(owner)) co_return true;
        target = tseats[static_cast<std::size_t>(tidx)];
    }
    std::vector<std::string> costs = {"失去1点体力"};
    std::vector<int> costCards = {-1};
    for (int id : player(owner).hand) {
        if (card(id).type == CardType::ZhangBaSheMao || card(id).type == CardType::ZhugeLianNu ||
            card(id).type == CardType::CiXiongShuangGuJian || card(id).type == CardType::QingGangJian ||
            card(id).type == CardType::QingLongYanYueDao || card(id).type == CardType::GuanShiFu ||
            card(id).type == CardType::FangTianHuaJi || card(id).type == CardType::QiLinGong ||
            card(id).type == CardType::HanBingJian || card(id).type == CardType::GuDingDao ||
            card(id).type == CardType::ZhuQueFan) {
            costs.push_back("弃置手牌中的武器牌 " + cardLabel(id));
            costCards.push_back(id);
        }
    }
    for (int id : player(owner).equips) {
        if (cardCategory(card(id).type) == CardCategory::Weapon) {
            costs.push_back("弃置装备区武器牌 " + cardLabel(id));
            costCards.push_back(id);
        }
    }
    const int cidx = co_await chooseOption(owner, "强袭", "选择强袭的代价：失去1点体力，或弃置一张武器牌", costs, costCards,
                                           "qiangxi", "qiangxi_cost", owner, target, -1, true);
    if (finished_ || cidx < 0 || cidx >= static_cast<int>(costCards.size()) || !alive(owner)) co_return true;
    const int cid = costCards[static_cast<std::size_t>(cidx)];
    if (cid < 0) {
        co_await loseHp(owner, 1);
    } else {
        discardZoneCard(owner, cid, "强袭");
    }
    if (finished_ || !alive(owner) || !alive(target)) co_return true;
    markSkillUse(owner, "qiangxi.used");
    emitSkill(owner, "强袭", player(owner).general.name + " 对 " + player(target).general.name + " 造成1点伤害");
    DamageInfo info;
    info.source = owner;
    info.cardType = -1;
    co_await dealDamage(target, 1, info);
    co_return true;
}

Task<bool> Engine::performQuhu(int owner, const ActionResponse& resp) {
    if (finished_ || !alive(owner) || player(owner).hand.empty()) co_return false;
    std::vector<std::string> opts;
    std::vector<int> seats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        if (player(t).hp > player(owner).hp && !player(t).hand.empty()) {
            opts.push_back(player(t).general.name + "（体力 " + std::to_string(player(t).hp) + "）");
            seats.push_back(t);
        }
    }
    if (seats.empty()) co_return false;
    int target = -1;
    if (!resp.targetIds.empty()) {
        if (resp.targetIds.size() != 1 || std::find(seats.begin(), seats.end(), resp.targetIds[0]) == seats.end()) co_return false;
        target = resp.targetIds[0];
    } else {
        const int idx = co_await chooseOption(owner, "驱虎", "选择一名体力值大于你的角色进行拼点", opts, seats, "quhu", "quhu_target",
                                              owner, -1, -1, true);
        if (finished_ || idx < 0 || idx >= static_cast<int>(seats.size()) || !alive(owner)) co_return true;
        target = seats[static_cast<std::size_t>(idx)];
    }
    const PindianResult pr = co_await performPindian(owner, target);
    if (finished_ || !pr.ok) co_return true;
    markSkillUse(owner, "quhu.used");
    if (pr.initiatorWon) {
        std::vector<std::string> vopts;
        std::vector<int> vseats;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == target || !alive(t)) continue;
            if (!inAttackRange(target, t)) continue;
            vopts.push_back(player(t).general.name);
            vseats.push_back(t);
        }
        if (!vseats.empty() && alive(target)) {
            const int vidx = co_await chooseOption(owner, "驱虎", "令 " + player(target).general.name + " 对其攻击范围内你选择的一名角色造成1点伤害",
                                                   vopts, vseats, "quhu", "quhu_victim", owner, target, -1, false);
            if (finished_) co_return true;
            if (vidx >= 0 && vidx < static_cast<int>(vseats.size()) && alive(target) && alive(vseats[static_cast<std::size_t>(vidx)])) {
                const int victim = vseats[static_cast<std::size_t>(vidx)];
                emitSkill(owner, "驱虎", player(target).general.name + " 对 " + player(victim).general.name + " 造成1点伤害");
                DamageInfo info;
                info.source = target;
                info.cardType = -1;
                co_await dealDamage(victim, 1, info);
            }
        }
    } else if (alive(target) && alive(owner)) {
        emitSkill(owner, "驱虎", player(owner).general.name + " 拼点没赢，" + player(target).general.name + " 对其造成1点伤害");
        DamageInfo info;
        info.source = target;
        info.cardType = -1;
        co_await dealDamage(owner, 1, info);
    }
    co_return true;
}

Task<bool> Engine::performTianyi(int owner, const ActionResponse& resp) {
    if (finished_ || !alive(owner) || player(owner).hand.empty()) co_return false;
    std::vector<std::string> opts;
    std::vector<int> seats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t) || player(t).hand.empty()) continue;
        opts.push_back(player(t).general.name);
        seats.push_back(t);
    }
    if (seats.empty()) co_return false;
    int target = -1;
    if (!resp.targetIds.empty()) {
        if (resp.targetIds.size() != 1 || std::find(seats.begin(), seats.end(), resp.targetIds[0]) == seats.end()) co_return false;
        target = resp.targetIds[0];
    } else {
        const int idx = co_await chooseOption(owner, "天义", "选择一名有手牌的其他角色拼点", opts, seats, "tianyi", "tianyi_target",
                                              owner, -1, -1, true);
        if (finished_ || idx < 0 || idx >= static_cast<int>(seats.size()) || !alive(owner)) co_return true;
        target = seats[static_cast<std::size_t>(idx)];
    }
    const PindianResult pr = co_await performPindian(owner, target);
    if (finished_ || !pr.ok) co_return true;
    markSkillUse(owner, "tianyi.used");
    if (pr.initiatorWon) {
        markSkillUse(owner, "tianyi.win", 1);
        emitSkill(owner, "天义", player(owner).general.name + " 拼点赢：本回合出【杀】无距离限制、可额外使用一张且可多指定一个目标");
    } else {
        markSkillUse(owner, "tianyi.lose", 1);
        emitSkill(owner, "天义", player(owner).general.name + " 拼点没赢：本回合不能使用【杀】");
    }
    co_return true;
}

Task<bool> Engine::performLuanji(int owner) {
    if (finished_ || !alive(owner) || player(owner).hand.size() < 2) co_return false;
    ActionRequest req;
    req.kind = RequestKind::ChooseCards;
    req.player = owner;
    req.title = "乱击";
    req.prompt = "请选择两张花色相同的手牌当【万箭齐发】使用";
    req.skillId = "luanji";
    req.purpose = "luanji_cards";
    req.cards = player(owner).hand;
    req.minCards = 2;
    req.maxCards = 2;
    req.canCancel = true;
    while (!finished_ && alive(owner)) {
        const ActionResponse resp = co_await request(req);
        if (finished_) co_return true;
        if (resp.type == ResponseType::Pass) co_return true;
        if (resp.cardIds.size() != 2 || resp.cardIds[0] == resp.cardIds[1] || !isInHand(owner, resp.cardIds[0]) ||
            !isInHand(owner, resp.cardIds[1])) {
            emit(makeEvent(RenderEventType::Error, owner, "乱击需要选择两张不同的手牌"));
            continue;
        }
        const Card& a = card(resp.cardIds[0]);
        const Card& b = card(resp.cardIds[1]);
        if (effectiveSuit(owner, a) != effectiveSuit(owner, b)) {
            emit(makeEvent(RenderEventType::Error, owner, "乱击需要两张花色相同的手牌"));
            continue;
        }
        co_await useVirtualCard(owner, {resp.cardIds[0], resp.cardIds[1]}, CardType::WanJianQiFa, {}, "luanji");
        co_return true;
    }
    co_return true;
}

Task<bool> Engine::performTiaoxin(int owner, const ActionResponse& resp) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<std::string> opts;
    std::vector<int> seats;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        if (!inAttackRange(t, owner)) continue;
        opts.push_back(player(t).general.name);
        seats.push_back(t);
    }
    if (seats.empty()) co_return false;
    int target = -1;
    if (!resp.targetIds.empty()) {
        if (resp.targetIds.size() != 1 || std::find(seats.begin(), seats.end(), resp.targetIds[0]) == seats.end()) co_return false;
        target = resp.targetIds[0];
    } else {
        const int idx = co_await chooseOption(owner, "挑衅", "选择一名攻击范围内含有你的角色，令其选择是否对你使用【杀】", opts, seats,
                                              "tiaoxin", "tiaoxin_target", owner, -1, -1, true);
        if (finished_ || idx < 0 || idx >= static_cast<int>(seats.size()) || !alive(owner)) co_return true;
        target = seats[static_cast<std::size_t>(idx)];
    }
    markSkillUse(owner, "tiaoxin.used");
    const bool used = co_await askPlaySha(target, owner, nullptr,
                                          "挑衅：是否对 " + player(owner).general.name + " 使用一张【杀】？否则其弃置你一张牌",
                                          "tiaoxin_sha", true, true, true);
    if (finished_ || !alive(owner)) co_return true;
    if (!used && alive(target) && cardCountInZones(target) > 0) {
        const int picked = co_await chooseCardFromPlayer(owner, target, "挑衅", "tiaoxin", "tiaoxin");
        if (!finished_ && picked >= 0 && alive(target)) discardZoneCard(target, picked, "挑衅");
    }
    co_return true;
}

Task<bool> Engine::performLuanwu(int owner) {
    if (finished_ || !alive(owner) || isLimitedUsed(owner, "luanwu")) co_return false;
    markLimitedUsed(owner, "luanwu");
    emitSkill(owner, "乱武", player(owner).general.name + " 发动限定技【乱武】");
    const int n = playerCount();
    for (int step = 1; step < n && !finished_; ++step) {
        const int p = (owner + step) % n;
        if (p == owner || !alive(p)) continue;
        int minD = 1000000;
        std::vector<int> nearest;
        for (int q = 0; q < n; ++q) {
            if (q == p || !alive(q)) continue;
            const int d = distance(p, q);
            if (d < minD) {
                minD = d;
                nearest.clear();
                nearest.push_back(q);
            } else if (d == minD) {
                nearest.push_back(q);
            }
        }
        if (nearest.empty()) continue;
        const int choice = co_await chooseOption(p, "乱武", "请选择：对距离最近的角色使用一张【杀】，否则失去1点体力",
                                                  {"对距离最近的角色使用【杀】", "失去1点体力"}, {-1, -1}, "luanwu",
                                                  "luanwu_choice", owner, p, -1, false);
        if (finished_ || !alive(p)) continue;
        bool usedSha = false;
        if (choice == 0 && !nearest.empty()) {
            int target = nearest.front();
            if (nearest.size() > 1) {
                std::vector<std::string> topts;
                for (int q : nearest) topts.push_back(player(q).general.name);
                const int ti = co_await chooseOption(p, "乱武", "选择距离最近的一名角色作为【杀】的目标", topts, nearest,
                                                      "luanwu", "luanwu_target", owner, p, -1, false);
                if (finished_ || ti < 0 || ti >= static_cast<int>(nearest.size())) continue;
                target = nearest[static_cast<std::size_t>(ti)];
            }
            if (alive(target)) {
                usedSha = co_await askPlaySha(p, target, nullptr,
                                              "乱武：请对 " + player(target).general.name + " 使用一张【杀】，否则失去1点体力",
                                              "luanwu_sha", true, true, true);
            }
        }
        if (finished_) break;
        if (!usedSha && alive(p)) {
            emitInfo(player(p).general.name + " 未对最近角色使用【杀】，因【乱武】失去1点体力");
            co_await loseHp(p, 1);
        }
    }
    co_return true;
}


// ===========================================================================
// Yu Ji: Guhuo (classic 2009 / 旧风 rules)
// ===========================================================================
Task<bool> Engine::performGuhuo(int owner) {
    if (finished_ || !alive(owner) || player(owner).hand.empty()) co_return false;
    std::vector<CardType> declarations = {
        CardType::Sha, CardType::HuoSha, CardType::LeiSha, CardType::Jiu, CardType::GuoHeChaiQiao,
        CardType::ShunShouQianYang, CardType::WuZhongShengYou, CardType::JueDou, CardType::NanManRuQin,
        CardType::WanJianQiFa, CardType::TaoYuanJieYi, CardType::WuGuFengDeng, CardType::JieDaoShaRen,
        CardType::TieSuo, CardType::HuoGong};
    if (player(owner).hp < player(owner).maxHp) declarations.push_back(CardType::Tao);
    std::vector<std::string> declNames;
    for (CardType ct : declarations) declNames.push_back(std::string("声明为【") + cardTypeName(ct) + "】");
    const int didx = co_await chooseOption(owner, "蛊惑", "请声明一张基本牌或非延时锦囊牌的名称（将一张手牌背面朝上扣置，其他角色可以质疑）",
                                           declNames, std::vector<int>(declNames.size(), -1), "guhuo", "guhuo_declare",
                                           owner, -1, -1, true);
    if (finished_ || didx < 0 || didx >= static_cast<int>(declarations.size()) || !alive(owner)) co_return true;
    const CardType declared = declarations[static_cast<std::size_t>(didx)];
    const std::string declaredName = cardTypeName(declared);

    // 预先选择此牌声明的合法目标（扣置前必须先选目标）。
    std::vector<int> targets;
    auto askOne = [&](int chooser, const std::vector<int>& candidates, const std::string& prompt, int source, int target,
                      bool canCancel) -> Task<int> {
        if (candidates.empty()) co_return -1;
        std::vector<std::string> opts;
        for (int t : candidates) opts.push_back(player(t).general.name);
        const int idx = co_await chooseOption(chooser, "蛊惑", prompt, opts, candidates, "guhuo", "guhuo_target", source,
                                              target, -1, canCancel);
        if (finished_ || idx < 0 || idx >= static_cast<int>(candidates.size())) co_return -1;
        co_return candidates[static_cast<std::size_t>(idx)];
    };
    if (declared == CardType::Sha || declared == CardType::HuoSha || declared == CardType::LeiSha) {
        std::vector<int> cands;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == owner || !alive(t)) continue;
            if (!inAttackRange(owner, t)) continue;
            if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
            cands.push_back(t);
        }
        const int t = co_await askOne(owner, cands, "选择【" + declaredName + "】的目标", owner, -1, true);
        if (finished_) co_return true;
        if (t < 0) co_return true;
        targets.push_back(t);
    } else if (declared == CardType::GuoHeChaiQiao) {
        std::vector<int> cands;
        for (int t = 0; t < playerCount(); ++t) {
            if (t != owner && alive(t) && cardCountInZones(t) > 0) cands.push_back(t);
        }
        const int t = co_await askOne(owner, cands, "选择【过河拆桥】的目标", owner, -1, true);
        if (finished_) co_return true;
        if (t < 0) co_return true;
        targets.push_back(t);
    } else if (declared == CardType::ShunShouQianYang) {
        std::vector<int> cands;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == owner || !alive(t) || cardCountInZones(t) == 0 || hasSkill(t, "qianxun")) continue;
            if (distance(owner, t) > 1) continue;
            cands.push_back(t);
        }
        const int t = co_await askOne(owner, cands, "选择【顺手牵羊】的目标", owner, -1, true);
        if (finished_) co_return true;
        if (t < 0) co_return true;
        targets.push_back(t);
    } else if (declared == CardType::JueDou) {
        std::vector<int> cands;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == owner || !alive(t)) continue;
            if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
            cands.push_back(t);
        }
        const int t = co_await askOne(owner, cands, "选择【决斗】的目标", owner, -1, true);
        if (finished_) co_return true;
        if (t < 0) co_return true;
        targets.push_back(t);
    } else if (declared == CardType::HuoGong) {
        std::vector<int> cands;
        for (int t = 0; t < playerCount(); ++t) {
            if (alive(t) && !player(t).hand.empty()) cands.push_back(t);
        }
        const int t = co_await askOne(owner, cands, "选择【火攻】的目标（须有手牌）", owner, -1, true);
        if (finished_) co_return true;
        if (t < 0) co_return true;
        targets.push_back(t);
    } else if (declared == CardType::JieDaoShaRen) {
        std::vector<int> holders;
        for (int t = 0; t < playerCount(); ++t) {
            if (t != owner && alive(t) && weaponCardId(t) >= 0) holders.push_back(t);
        }
        const int holder = co_await askOne(owner, holders, "选择【借刀杀人】中装备武器的角色", owner, -1, true);
        if (finished_) co_return true;
        if (holder < 0) co_return true;
        std::vector<int> victims;
        for (int t = 0; t < playerCount(); ++t) {
            if (t == holder || !alive(t)) continue;
            if (!inAttackRange(holder, t)) continue;
            if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
            victims.push_back(t);
        }
        const int victim = co_await askOne(owner, victims, "选择【借刀杀人】指令杀的目标", owner, holder, true);
        if (finished_) co_return true;
        if (victim < 0) co_return true;
        targets = {holder, victim};
    } else if (declared == CardType::TieSuo) {
        std::vector<int> all;
        for (int t = 0; t < playerCount(); ++t) {
            if (alive(t)) all.push_back(t);
        }
        const int t1 = co_await askOne(owner, all, "选择【铁索连环】的第一名目标", owner, -1, true);
        if (finished_) co_return true;
        if (t1 < 0) co_return true;
        targets.push_back(t1);
        std::vector<int> rest;
        for (int t : all) if (t != t1) rest.push_back(t);
        if (!rest.empty()) {
            const bool second = co_await askYesNo(owner, "蛊惑", "是否再指定第二名角色？", "guhuo", "guhuo_second", owner, t1);
            if (finished_) co_return true;
            if (second) {
                const int t2 = co_await askOne(owner, rest, "选择【铁索连环】的第二名目标", owner, t1, true);
                if (finished_) co_return true;
                if (t2 >= 0) targets.push_back(t2);
            }
        }
    } else if (declared == CardType::NanManRuQin || declared == CardType::WanJianQiFa) {
        int cur = owner;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == owner) break;
            targets.push_back(cur);
        }
    } else if (declared == CardType::TaoYuanJieYi || declared == CardType::WuGuFengDeng) {
        targets.push_back(owner);
        int cur = owner;
        for (int step = 0; step < playerCount(); ++step) {
            cur = nextAlive(cur);
            if (cur < 0 || cur == owner) break;
            targets.push_back(cur);
        }
    } else {
        targets.push_back(owner);
    }

    // 选择要扣置的手牌。
    ActionRequest preq;
    preq.kind = RequestKind::ChooseCards;
    preq.player = owner;
    preq.title = "蛊惑";
    preq.prompt = "请选择一张手牌背面朝上扣置（声明为【" + declaredName + "】）";
    preq.skillId = "guhuo";
    preq.purpose = "guhuo_card";
    preq.cards = player(owner).hand;
    preq.minCards = 1;
    preq.maxCards = 1;
    preq.canCancel = true;
    int physical = -1;
    while (!finished_ && alive(owner)) {
        const ActionResponse pr = co_await request(preq);
        if (finished_) co_return true;
        if (pr.type == ResponseType::Pass) co_return true;
        if ((pr.type == ResponseType::Choose || pr.type == ResponseType::RespondCard || pr.type == ResponseType::PlayCard) &&
            pr.cardIds.size() == 1 && isInHand(owner, pr.cardIds[0])) {
            physical = pr.cardIds[0];
            break;
        }
        emit(makeEvent(RenderEventType::Error, owner, "蛊惑：请选择一张手牌"));
    }
    if (finished_ || physical < 0 || !alive(owner)) co_return true;
    const Card physCard = card(physical);
    moveHandCardsOut(owner, {physical}, Zone::Table, -1);
    emitSkill(owner, "蛊惑", player(owner).general.name + " 将一张手牌背面朝上扣置，声明为【" + declaredName + "】");

    // 其他角色依次决定是否质疑（直到当前回合角色行动顺序的所有其他存活角色）。
    std::vector<int> doubters;
    for (int step = 1; step < playerCount() && !finished_; ++step) {
        const int p = (owner + step) % playerCount();
        if (p == owner || !alive(p)) continue;
        const int ans = co_await chooseOption(p, "蛊惑", "于吉声明使用【" + declaredName + "】并扣置了一张手牌，是否质疑？",
                                               {"质疑", "不质疑"}, {-1, -1}, "guhuo", "guhuo_question", owner, owner,
                                               static_cast<int>(declared), false);
        if (finished_) co_return true;
        if (ans == 0) doubters.push_back(p);
    }
    if (finished_) co_return true;

    const bool isTrue = physCard.type == declared;
    const bool heartTrue = isTrue && effectiveSuit(owner, physCard) == Suit::Heart;
    revealCard(owner, physical, player(owner).general.name + " 亮出蛊惑牌 " + cardLabel(physical) + "（声明【" + declaredName + "】，" +
                                  (isTrue ? "为真" : "为假") + "）" + (doubters.empty() ? "，无人质疑" : "，被质疑"));
    if (!doubters.empty()) {
        if (isTrue) {
            for (int d : doubters) {
                if (finished_ || !alive(d)) continue;
                emitInfo(player(d).general.name + " 质疑为真，失去1点体力");
                co_await loseHp(d, 1);
            }
        } else {
            for (int d : doubters) {
                if (finished_ || !alive(d)) continue;
                emitInfo(player(d).general.name + " 质疑为假，摸一张牌");
                drawCards(d, 1);
            }
        }
    }
    if (finished_) co_return true;
    const bool proceed = doubters.empty() || heartTrue;
    if (!proceed) {
        emitInfo(std::string("蛊惑被质疑且") + (isTrue ? "真牌不是红桃" : "为假牌") + "，【" + declaredName + "】作废并置入弃牌堆");
        if (zones_[static_cast<std::size_t>(physical)] == Zone::Table) finishTableCard(physical);
        co_return true;
    }
    if (isTrue && heartTrue && !doubters.empty()) emitInfo("被质疑的牌为红桃且为真，【" + declaredName + "】仍然进行结算");
    else if (doubters.empty() && !isTrue) emitInfo("无人质疑，蛊惑牌按声明的【" + declaredName + "】进行结算");
    CardUse use;
    use.user = owner;
    use.type = declared;
    use.suit = effectiveSuit(owner, physCard);
    use.rank = physCard.rank;
    use.physical = {physical};
    use.targets = targets;
    use.skillId = "guhuo";
    if (isShaType(declared) && player(owner).drunk) {
        use.bonusDamage = 1;
        players_[static_cast<std::size_t>(owner)].drunk = false;
    }
    if (isShaType(declared)) ++shaUsed_[static_cast<std::size_t>(owner)];
    co_await executeCardUse(use);
    co_return true;
}

// ===========================================================================
// Zhang He: Qiaobian draw/play effects
// ===========================================================================
Task<bool> Engine::performQiaobianDraw(int owner) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<int> candidates;
    for (int t = 0; t < playerCount(); ++t) {
        if (t != owner && alive(t) && !player(t).hand.empty()) candidates.push_back(t);
    }
    if (candidates.empty()) co_return false;
    ActionRequest req;
    req.kind = RequestKind::ChooseTarget;
    req.player = owner;
    req.title = "巧变";
    req.prompt = "选择至多两名有手牌的其他角色，各获得其一张手牌";
    req.skillId = "qiaobian";
    req.purpose = "qiaobian_draw";
    req.targets = candidates;
    req.minTargets = 1;
    req.maxTargets = std::min(2, static_cast<int>(candidates.size()));
    req.canCancel = false;
    while (!finished_ && alive(owner)) {
        const ActionResponse resp = co_await request(req);
        if (finished_) co_return false;
        bool ok = (resp.type == ResponseType::Choose || resp.type == ResponseType::RespondCard) && !resp.targetIds.empty() &&
                  static_cast<int>(resp.targetIds.size()) <= req.maxTargets;
        std::vector<int> chosen;
        if (ok) {
            for (int t : resp.targetIds) {
                if (!hasInt(candidates, t) || hasInt(chosen, t)) {
                    ok = false;
                    break;
                }
                chosen.push_back(t);
            }
        }
        if (!ok) {
            emit(makeEvent(RenderEventType::Error, owner, "巧变：请选择一至两名有手牌的其他角色"));
            continue;
        }
        for (int t : chosen) {
            if (finished_ || !alive(owner)) break;
            if (!alive(t) || player(t).hand.empty()) continue;
            const int cid = randomHandCard(t);
            if (cid >= 0) gainCard(owner, t, cid);
        }
        co_return true;
    }
    co_return false;
}

Task<bool> Engine::performQiaobianPlay(int owner) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<std::string> opts;
    std::vector<int> cards;
    for (int p = 0; p < playerCount(); ++p) {
        if (!alive(p)) continue;
        for (int id : player(p).judge) {
            opts.push_back(player(p).general.name + " 判定区的 " + cardLabel(id));
            cards.push_back(id);
        }
        for (int id : player(p).equips) {
            opts.push_back(player(p).general.name + " 装备区的 " + cardLabel(id));
            cards.push_back(id);
        }
    }
    if (cards.empty()) co_return false;
    const int cidx = co_await chooseOption(owner, "巧变", "选择场上一张装备牌或判定牌进行移动", opts, cards, "qiaobian",
                                           "qiaobian_card", owner, -1, -1, true);
    if (finished_ || cidx < 0 || cidx >= static_cast<int>(cards.size()) || !alive(owner)) co_return true;
    const int cardId = cards[static_cast<std::size_t>(cidx)];
    const Zone zone = zones_[static_cast<std::size_t>(cardId)];
    const int source = owners_[static_cast<std::size_t>(cardId)];
    if (source < 0) co_return true;
    std::vector<std::string> dopts;
    std::vector<int> dseats;
    for (int p = 0; p < playerCount(); ++p) {
        if (p == source || !alive(p)) continue;
        if (zone == Zone::Judge) {
            CardType jt = (static_cast<std::size_t>(cardId) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(cardId)] >= 0)
                              ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(cardId)])
                              : card(cardId).type;
            if ((isTrick(jt) || isDelayedTrick(jt)) && isBlack(card(cardId).suit) && hasSkill(p, "weimu")) continue;
            bool already = false;
            for (int jid : player(p).judge) {
                const CardType jtt = (static_cast<std::size_t>(jid) < delayedAs_.size() && delayedAs_[static_cast<std::size_t>(jid)] >= 0)
                                         ? static_cast<CardType>(delayedAs_[static_cast<std::size_t>(jid)])
                                         : card(jid).type;
                if (jtt == jt) already = true;
            }
            if (already) continue;
        }
        dopts.push_back(player(p).general.name);
        dseats.push_back(p);
    }
    if (dseats.empty()) co_return true;
    const int didx = co_await chooseOption(owner, "巧变", "选择置入牌的目标角色", dopts, dseats, "qiaobian", "qiaobian_target",
                                           owner, -1, -1, true);
    if (finished_ || didx < 0 || didx >= static_cast<int>(dseats.size()) || !alive(owner)) co_return true;
    const int dest = dseats[static_cast<std::size_t>(didx)];
    if (moveFieldCardTo(cardId, dest)) {
        emitSkill(owner, "巧变", player(owner).general.name + " 将 " + cardLabel(cardId) + " 置入 " + player(dest).general.name + " 的对应区域");
    }
    co_return true;
}


// ===========================================================================
// Extra expansion helpers referenced by trigger/active skills
// ===========================================================================
void Engine::markPhaseSkipped(int seat, Phase phase) {
    if (seat < 0 || seat >= playerCount()) return;
    if (static_cast<int>(phase) < 0 || static_cast<int>(phase) > static_cast<int>(Phase::Finish)) return;
    skipMask_[static_cast<std::size_t>(seat)] |= static_cast<std::uint8_t>(1u << static_cast<unsigned>(phase));
}

void Engine::skipPlayByFangquan(int seat) {
    if (seat < 0 || seat >= playerCount()) return;
    players_[static_cast<std::size_t>(seat)].fangquanSkipped = true;
    markPhaseSkipped(seat, Phase::Play);
    emitSkill(seat, "放权", player(seat).general.name + " 发动【放权】，跳过出牌阶段");
}

Task<void> Engine::performShensu(int owner, bool first) {
    if (finished_ || !alive(owner) || !hasSkill(owner, "shensu")) co_return;
    std::vector<int> targets;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t)) continue;
        if (hasSkill(t, "kongcheng") && player(t).hand.empty()) continue;
        targets.push_back(t);
    }
    if (targets.empty()) co_return;
    if (first) {
        if (skillUseCount(owner, "shensu1") > 0) co_return;
        const bool yes = co_await askYesNo(owner, "神速", "是否跳过判定阶段和摸牌阶段，视为使用一张无距离限制的【杀】？", "shensu",
                                           "shensu1", owner);
        if (finished_ || !yes || !alive(owner) || !hasSkill(owner, "shensu")) co_return;
        std::vector<std::string> opts;
        for (int t : targets) opts.push_back(player(t).general.name);
        const int idx = co_await chooseOption(owner, "神速", "选择视为使用【杀】的目标（无距离限制）", opts, targets, "shensu",
                                              "shensu_target", owner, -1, -1, true);
        if (finished_ || idx < 0 || idx >= static_cast<int>(targets.size()) || !alive(owner)) co_return;
        const int target = targets[static_cast<std::size_t>(idx)];
        markSkillUse(owner, "shensu1");
        markPhaseSkipped(owner, Phase::Judge);
        markPhaseSkipped(owner, Phase::Draw);
        emitSkill(owner, "神速", player(owner).general.name + " 跳过判定阶段和摸牌阶段");
        co_await useVirtualCard(owner, {}, CardType::Sha, {target}, "shensu");
        co_return;
    }
    if (skillUseCount(owner, "shensu2") > 0) co_return;
    std::vector<int> equipCards;
    for (int id : player(owner).hand) {
        if (isEquipment(card(id).type)) equipCards.push_back(id);
    }
    for (int id : player(owner).equips) equipCards.push_back(id);
    if (equipCards.empty()) co_return;
    const bool yes = co_await askYesNo(owner, "神速", "是否跳过出牌阶段并弃置一张装备牌，视为使用一张无距离限制的【杀】？", "shensu",
                                       "shensu2", owner);
    if (finished_ || !yes || !alive(owner) || !hasSkill(owner, "shensu")) co_return;
    std::vector<std::string> eopts;
    for (int id : equipCards) eopts.push_back(cardLabel(id));
    const int eidx = co_await chooseOption(owner, "神速", "选择弃置一张装备牌（手牌或装备区）", eopts, equipCards, "shensu",
                                           "shensu_equip", owner, -1, -1, true);
    if (finished_ || eidx < 0 || eidx >= static_cast<int>(equipCards.size()) || !alive(owner)) co_return;
    std::vector<std::string> topts;
    for (int t : targets) topts.push_back(player(t).general.name);
    const int tidx = co_await chooseOption(owner, "神速", "选择视为使用【杀】的目标（无距离限制）", topts, targets, "shensu",
                                           "shensu_target", owner, -1, -1, true);
    if (finished_ || tidx < 0 || tidx >= static_cast<int>(targets.size()) || !alive(owner)) co_return;
    const int equipId = equipCards[static_cast<std::size_t>(eidx)];
    const int target = targets[static_cast<std::size_t>(tidx)];
    if (!isInHand(owner, equipId) && !isInEquip(owner, equipId)) co_return;
    discardZoneCard(owner, equipId, "神速");
    markSkillUse(owner, "shensu2");
    markPhaseSkipped(owner, Phase::Play);
    emitSkill(owner, "神速", player(owner).general.name + " 跳过出牌阶段并弃置 " + cardLabel(equipId));
    co_await useVirtualCard(owner, {}, CardType::Sha, {target}, "shensu");
}

Task<void> Engine::performGuidao(int owner, int& judgeCardId, int judgedOwner, const std::string& reason) {
    if (finished_ || !alive(owner) || judgeCardId < 0 || judgeCardId >= static_cast<int>(cards_.size())) co_return;
    if (zones_[static_cast<std::size_t>(judgeCardId)] != Zone::Table) co_return;
    std::vector<int> blacks;
    for (int id : player(owner).hand) {
        if (isBlack(effectiveSuit(owner, card(id)))) blacks.push_back(id);
    }
    for (int id : player(owner).equips) {
        if (isBlack(effectiveSuit(owner, card(id)))) blacks.push_back(id);
    }
    if (blacks.empty()) co_return;
    const bool yes = co_await askYesNo(owner, "鬼道", "是否打出一张黑色牌替换" + reason + "判定牌 " + cardLabel(judgeCardId) + " 并获得原判定牌？",
                                       "guidao", "guidao", owner, judgedOwner, judgeCardId);
    if (finished_ || !yes || !alive(owner)) co_return;
    if (zones_[static_cast<std::size_t>(judgeCardId)] != Zone::Table) co_return;
    std::vector<std::string> opts;
    for (int id : blacks) opts.push_back(cardLabel(id));
    const int idx = co_await chooseOption(owner, "鬼道", "选择一张黑色牌（手牌或装备区）替换判定牌", opts, blacks, "guidao",
                                           "guidao_card", owner, judgedOwner, judgeCardId, true);
    if (finished_ || idx < 0 || idx >= static_cast<int>(blacks.size()) || !alive(owner)) co_return;
    const int newId = blacks[static_cast<std::size_t>(idx)];
    if ((!isInHand(owner, newId) && !isInEquip(owner, newId)) || zones_[static_cast<std::size_t>(judgeCardId)] != Zone::Table) co_return;
    const int oldId = judgeCardId;
    const std::string newLabel = cardLabel(newId);
    const std::string oldLabel = cardLabel(oldId);
    moveOwnCardsOut(owner, {newId}, Zone::Table);
    attachToZone(oldId, Zone::Hand, owner);
    RenderEvent ev = makeEvent(RenderEventType::Guicai, owner,
                               player(owner).general.name + " 发动【鬼道】，以 " + newLabel + " 替换判定牌 " + oldLabel + " 并获得原判定牌");
    ev.cardId = newId;
    ev.cardType = static_cast<int>(card(newId).type);
    ev.target = judgedOwner;
    emit(ev);
    judgeCardId = newId;
}

Task<bool> Engine::performHuangtian(int owner) {
    if (finished_ || !alive(owner) || hasSkill(owner, "huangtian") || player(owner).general.kingdom != Kingdom::Qun) co_return false;
    if (skillUseCount(owner, "huangtian.used") > 0) co_return false;
    int lord = -1;
    for (int p = 0; p < playerCount(); ++p) {
        if (p != owner && alive(p) && isLord(p) && hasSkill(p, "huangtian")) {
            lord = p;
            break;
        }
    }
    if (lord < 0) co_return false;
    std::vector<int> cands;
    for (int id : player(owner).hand) {
        const CardType ct = card(id).type;
        if (ct == CardType::Shan || ct == CardType::ShanDian) cands.push_back(id);
    }
    if (cands.empty()) co_return false;
    ActionRequest req;
    req.kind = RequestKind::ChooseCards;
    req.player = owner;
    req.title = "黄天";
    req.prompt = "是否将一张【闪】或【闪电】交给主公 " + player(lord).general.name + "？";
    req.skillId = "huangtian";
    req.purpose = "huangtian_card";
    req.source = lord;
    req.target = lord;
    req.cards = cands;
    req.minCards = 1;
    req.maxCards = 1;
    req.canCancel = true;
    const ActionResponse resp = co_await request(req);
    if (finished_ || !alive(owner) || !alive(lord) || resp.type == ResponseType::Pass) co_return true;
    if (resp.cardIds.size() != 1 || !isInHand(owner, resp.cardIds[0]) || !hasInt(cands, resp.cardIds[0])) co_return false;
    const int cid = resp.cardIds[0];
    const std::string label = cardLabel(cid);
    transferHandCards(owner, lord, {cid});
    markSkillUse(owner, "huangtian.used");
    emitSkill(owner, "黄天", player(owner).general.name + " 将 " + label + " 交给主公 " + player(lord).general.name);
    co_return true;
}

Task<bool> Engine::performZhiba(int owner, const ActionResponse& resp) {
    if (finished_ || !alive(owner) || hasSkill(owner, "zhiba") || player(owner).general.kingdom != Kingdom::Wu) co_return false;
    if (skillUseCount(owner, "zhiba.used") > 0 || player(owner).hand.empty()) co_return false;
    int lord = -1;
    for (int p = 0; p < playerCount(); ++p) {
        if (p != owner && alive(p) && isLord(p) && hasSkill(p, "zhiba")) {
            lord = p;
            break;
        }
    }
    if (lord < 0 || player(lord).hand.empty()) co_return false;
    if (!resp.targetIds.empty() && (resp.targetIds.size() != 1 || resp.targetIds[0] != lord)) co_return false;
    if (isLimitedUsed(lord, "hunzi")) {
        const bool accept = co_await askYesNo(lord, "制霸", "是否接受 " + player(owner).general.name + " 的【制霸】拼点？（已觉醒可拒绝）",
                                              "zhiba", "zhiba_accept", owner, owner);
        if (finished_ || !accept || !alive(owner) || !alive(lord)) co_return true;
    }
    markSkillUse(owner, "zhiba.used");
    const PindianResult pr = co_await performPindian(owner, lord, false);
    if (finished_ || !pr.ok) co_return true;
    bool lordGets = false;
    if (!pr.initiatorWon && alive(lord)) {
        const bool gain = co_await askYesNo(lord, "制霸", player(owner).general.name + " 没赢，是否获得两张拼点的牌？", "zhiba",
                                            "zhiba_gain", owner, lord);
        if (finished_) co_return true;
        lordGets = gain;
    }
    if (lordGets && alive(lord)) {
        if (zones_[static_cast<std::size_t>(pr.initiatorCard)] == Zone::Table) gainTableCard(lord, pr.initiatorCard);
        if (zones_[static_cast<std::size_t>(pr.targetCard)] == Zone::Table) gainTableCard(lord, pr.targetCard);
        emitSkill(lord, "制霸", player(lord).general.name + " 获得两张拼点的牌");
    } else {
        if (pr.initiatorCard >= 0 && zones_[static_cast<std::size_t>(pr.initiatorCard)] == Zone::Table) attachToZone(pr.initiatorCard, Zone::Discard, -1);
        if (pr.targetCard >= 0 && zones_[static_cast<std::size_t>(pr.targetCard)] == Zone::Table) attachToZone(pr.targetCard, Zone::Discard, -1);
    }
    co_return true;
}

Task<void> Engine::performJixi(int owner) {
    if (finished_ || !alive(owner) || !hasSkill(owner, "jixi")) co_return;
    const std::vector<int> tian = pileCards(owner, "田");
    if (tian.empty()) co_return;
    std::vector<int> targets;
    for (int t = 0; t < playerCount(); ++t) {
        if (t == owner || !alive(t) || cardCountInZones(t) == 0 || hasSkill(t, "qianxun")) continue;
        if (distance(owner, t) > 1) continue;
        targets.push_back(t);
    }
    if (targets.empty()) co_return;
    std::vector<std::string> topts;
    for (int t : targets) topts.push_back(player(t).general.name);
    const int tidx = co_await chooseOption(owner, "急袭", "将一张“田”当【顺手牵羊】使用：选择目标角色", topts, targets, "jixi",
                                           "jixi_target", owner, -1, -1, true);
    if (finished_ || tidx < 0 || tidx >= static_cast<int>(targets.size()) || !alive(owner)) co_return;
    const int target = targets[static_cast<std::size_t>(tidx)];
    int chosen = tian.front();
    if (tian.size() > 1) {
        std::vector<std::string> copts;
        for (int id : tian) copts.push_back(cardLabel(id));
        const int cidx = co_await chooseOption(owner, "急袭", "选择作为【顺手牵羊】的“田”", copts, tian, "jixi", "jixi_card",
                                               owner, target, -1, true);
        if (finished_ || cidx < 0 || cidx >= static_cast<int>(tian.size())) co_return;
        chosen = tian[static_cast<std::size_t>(cidx)];
    }
    if (!hasInt(pileCards(owner, "田"), chosen) || !alive(target)) co_return;
    const Card c = card(chosen);
    const std::string label = cardLabel(chosen);
    attachToZone(chosen, Zone::Table, -1);
    emitSkill(owner, "急袭", player(owner).general.name + " 将“田” " + label + " 当【顺手牵羊】对 " + player(target).general.name + " 使用");
    CardUse use;
    use.user = owner;
    use.type = CardType::ShunShouQianYang;
    use.suit = effectiveSuit(owner, c);
    use.rank = c.rank;
    use.physical = {chosen};
    use.targets = {target};
    use.skillId = "jixi";
    RenderEvent ev = makeEvent(RenderEventType::UseCard, owner,
                               player(owner).general.name + " 发动【急袭】，将“田” " + label + " 当【顺手牵羊】使用，目标：" + player(target).general.name);
    ev.cardId = chosen;
    ev.cardIds = {chosen};
    ev.cardType = static_cast<int>(CardType::ShunShouQianYang);
    ev.target = target;
    ev.targetIds = {target};
    ev.skillId = "jixi";
    emit(ev);
    co_await executeCardUse(use);
}

}  // namespace sgs
