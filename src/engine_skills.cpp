#include "sgs/engine.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace sgs {

namespace {

bool containsId(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

}  // namespace

// ===========================================================================
// Judgement pipeline: draw -> Guicai replacements -> Tiandu -> discard
// ===========================================================================

Task<void> Engine::performGuicai(int simaYi, int& judgeCardId, int judgedOwner, const std::string& reason) {
    if (finished_ || !alive(simaYi) || judgeCardId < 0 || judgeCardId >= static_cast<int>(cards_.size())) co_return;
    if (zones_[static_cast<std::size_t>(judgeCardId)] != Zone::Table) co_return;
    if (player(simaYi).hand.empty()) co_return;

    const std::string oldLabel = cardLabel(judgeCardId);
    ActionRequest req;
    req.kind = RequestKind::AskCard;
    req.player = simaYi;
    req.title = "鬼才";
    req.prompt = "是否打出一张手牌，替换" + reason + "判定牌 " + oldLabel + "？";
    req.skillId = "guicai";
    req.purpose = "guicai";
    req.context = reason;
    req.source = simaYi;
    req.target = judgedOwner;
    req.cardId = judgeCardId;
    req.requiredCard = -2;  // any hand card
    req.cards = player(simaYi).hand;
    req.minCards = 1;
    req.maxCards = 1;
    req.canCancel = true;

    while (!finished_ && alive(simaYi)) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return;
        if (resp.type == ResponseType::Pass) co_return;
        if ((resp.type == ResponseType::RespondCard || resp.type == ResponseType::PlayCard ||
             resp.type == ResponseType::Choose) &&
            resp.cardIds.size() == 1 && isInHand(simaYi, resp.cardIds[0])) {
            const int newId = resp.cardIds[0];
            const std::string newLabel = cardLabel(newId);
            moveHandCardsOut(simaYi, {newId}, Zone::Table, -1);
            addToDiscardFromZone(judgeCardId);
            RenderEvent ev = makeEvent(RenderEventType::Guicai, simaYi,
                                       player(simaYi).general.name + " 发动【鬼才】，以 " + newLabel + " 替换判定牌 " + oldLabel);
            ev.cardId = newId;
            ev.cardType = static_cast<int>(card(newId).type);
            ev.target = simaYi;
            emit(ev);
            judgeCardId = newId;
            co_return;
        }
        emit(makeEvent(RenderEventType::Error, simaYi, "鬼才必须选择一张手牌或取消"));
    }
}

Task<JudgeResult> Engine::judgeInternal(int owner, const std::string& reason, bool autoDiscard) {
    JudgeResult result;
    if (finished_ || !alive(owner)) co_return result;
    if (!ensureDeck()) co_return result;
    const int cardId = popDeckTop();
    if (cardId < 0) co_return result;
    attachToZone(cardId, Zone::Table, -1);
    const Card judged = card(cardId);

    RenderEvent jev = makeEvent(RenderEventType::Judge, owner,
                                player(owner).general.name + " 的" + reason + "判定：亮出 " + cardLabel(cardId));
    jev.cardId = cardId;
    jev.cardType = static_cast<int>(judged.type);
    jev.value = judged.rank;
    emit(jev);

    TriggerContext ctx;
    ctx.source = owner;
    ctx.target = owner;
    ctx.cardId = cardId;
    ctx.cardType = static_cast<int>(judged.type);
    ctx.suit = judged.suit;
    ctx.value = judged.rank;
    ctx.reason = reason;
    co_await triggerEvent(TriggerEvent::JudgeAboutTo, ctx, -1);
    if (finished_) co_return result;

    int finalId = ctx.cardId;
    if (finalId < 0 || finalId >= static_cast<int>(cards_.size()) ||
        zones_[static_cast<std::size_t>(finalId)] != Zone::Table) {
        finalId = cardId;
    }
    result.cardId = finalId;
    result.card = card(finalId);
    result.red = isRed(result.card.suit);

    TriggerContext done;
    done.source = owner;
    done.target = owner;
    done.cardId = finalId;
    done.cardType = static_cast<int>(result.card.type);
    done.suit = result.card.suit;
    done.value = result.card.rank;
    co_await triggerEvent(TriggerEvent::JudgeDone, done, owner);
    if (finished_) co_return result;

    // 曹丕【颂威】：其他魏势力角色的黑色判定牌生效后，其可以令主公曹丕摸一张牌。
    if (isBlack(result.card.suit)) {
        for (int p = 0; p < playerCount(); ++p) {
            if (p == owner || !alive(p)) continue;
            if (!isLord(p) || !hasSkill(p, "songwei") || player(p).general.kingdom != Kingdom::Wei) continue;
            if (player(owner).general.kingdom != Kingdom::Wei) continue;
            drawCards(p, 1);
            emitSkill(p, "颂威", player(owner).general.name + " 的黑色判定牌生效，" + player(p).general.name + " 摸一张牌");
        }
    }

    if (autoDiscard) finishTableCard(finalId);
    co_return result;
}

Task<JudgeResult> Engine::judge(int owner, const std::string& reason) {
    return judgeInternal(owner, reason, true);
}

// ===========================================================================
// Zhuge Liang: Guanxing
// ===========================================================================

Task<void> Engine::performGuanxing(int owner) {
    if (finished_ || !alive(owner)) co_return;
    const int look = std::min(aliveCount(), 5);
    if (look <= 0) co_return;
    std::vector<int> looked;
    for (int i = 0; i < look; ++i) {
        if (!ensureDeck()) break;
        const int id = popDeckTop();
        if (id < 0) break;
        attachToZone(id, Zone::Revealed, -1);
        looked.push_back(id);
    }
    if (looked.empty()) co_return;
    emitSkill(owner, "观星", player(owner).general.name + " 发动【观星】，观看牌堆顶 " + std::to_string(looked.size()) + " 张牌");
    {
        RenderEvent ev = makeEvent(RenderEventType::Info, owner, "观星：牌堆顶的牌已展示");
        ev.cardIds = looked;
        ev.value = static_cast<int>(looked.size());
        emit(ev);
    }

    ActionRequest req;
    req.kind = RequestKind::ArrangeTop;
    req.player = owner;
    req.title = "观星";
    req.prompt = "观星：将卡牌分配至牌堆顶（从左到右依次摸取）或牌堆底";
    req.skillId = "guanxing";
    req.purpose = "guanxing";
    req.cards = looked;
    req.minCards = 0;
    req.maxCards = static_cast<int>(looked.size());
    req.canCancel = false;

    while (!finished_ && alive(owner)) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return;
        bool ok = resp.type == ResponseType::Arrange || resp.type == ResponseType::Choose ||
                  resp.type == ResponseType::Pass;
        std::vector<int> top = resp.cardIds;
        std::vector<int> bottom = resp.bottomIds;
        std::vector<int> seen;
        if (ok) {
            for (int id : top) {
                if (!containsId(looked, id) || containsId(seen, id)) {
                    ok = false;
                    break;
                }
                seen.push_back(id);
            }
            for (int id : bottom) {
                if (!containsId(looked, id) || containsId(seen, id)) {
                    ok = false;
                    break;
                }
                seen.push_back(id);
            }
            if (seen.size() != looked.size()) ok = false;
        }
        if (!ok) {
            emit(makeEvent(RenderEventType::Error, owner, "观星牌序无效：必须把全部牌分配到牌堆顶或牌堆底"));
            continue;
        }

        // top[0] is drawn first => it must be the top (back of deck_).
        for (auto it = top.rbegin(); it != top.rend(); ++it) {
            detachCard(*it);
            zones_[static_cast<std::size_t>(*it)] = Zone::Deck;
            owners_[static_cast<std::size_t>(*it)] = -1;
            deck_.push_back(*it);
        }
        // bottom[0] is drawn before bottom[1] when the deck reaches its bottom.
        if (!bottom.empty()) {
            std::vector<int> rebuilt;
            rebuilt.reserve(bottom.size() + deck_.size());
            for (auto it = bottom.rbegin(); it != bottom.rend(); ++it) {
                detachCard(*it);
                zones_[static_cast<std::size_t>(*it)] = Zone::Deck;
                owners_[static_cast<std::size_t>(*it)] = -1;
                rebuilt.push_back(*it);
            }
            rebuilt.insert(rebuilt.end(), deck_.begin(), deck_.end());
            deck_.swap(rebuilt);
        }
        emitSkill(owner, "观星", player(owner).general.name + " 观星完毕：" + std::to_string(top.size()) + " 张置顶，" +
                                    std::to_string(bottom.size()) + " 张置底");
        co_return;
    }
}

// ===========================================================================
// Zhen Ji: Luoshen
// ===========================================================================

Task<void> Engine::performLuoshen(int owner) {
    if (finished_ || !alive(owner)) co_return;
    emitSkill(owner, "洛神");
    int guard = 0;
    while (!finished_ && alive(owner) && guard < 24) {
        ++guard;
        JudgeResult jr = co_await judgeInternal(owner, "洛神", false);
        if (finished_ || !alive(owner) || jr.cardId < 0) {
            if (jr.cardId >= 0) finishTableCard(jr.cardId);
            co_return;
        }
        if (isBlack(jr.card.suit)) {
            if (!gainTableCard(owner, jr.cardId)) finishTableCard(jr.cardId);
            emitSkill(owner, "洛神", player(owner).general.name + " 获得黑色判定牌 " + cardLabel(jr.card));
        } else {
            finishTableCard(jr.cardId);
            emitInfo(player(owner).general.name + " 的【洛神】判定为红色，流程结束");
            co_return;
        }
    }
}

// ===========================================================================
// Zhang Liao: Tuxi
// ===========================================================================

Task<bool> Engine::performTuxi(int owner) {
    if (finished_ || !alive(owner)) co_return false;
    std::vector<int> candidates;
    for (int p = 0; p < playerCount(); ++p) {
        if (p != owner && alive(p) && !player(p).hand.empty()) candidates.push_back(p);
    }
    if (candidates.empty()) co_return false;
    const bool yes = co_await askYesNo(owner, "突袭", "是否放弃摸牌，改为获得至多两名其他角色各一张手牌？", "tuxi",
                                       "tuxi", owner, -1, -1);
    if (finished_ || !yes || !alive(owner)) co_return false;

    ActionRequest req;
    req.kind = RequestKind::ChooseTarget;
    req.player = owner;
    req.title = "突袭";
    req.prompt = "选择一名或两名有手牌的其他角色（至多两名）";
    req.skillId = "tuxi";
    req.purpose = "tuxi_targets";
    req.targets = candidates;
    req.minTargets = 1;
    req.maxTargets = std::min(2, static_cast<int>(candidates.size()));
    req.canCancel = false;

    while (!finished_ && alive(owner)) {
        ActionResponse resp = co_await request(req);
        if (finished_) co_return false;
        bool ok = resp.type == ResponseType::Choose && !resp.targetIds.empty() &&
                  static_cast<int>(resp.targetIds.size()) <= req.maxTargets;
        std::vector<int> chosen;
        if (ok) {
            for (int t : resp.targetIds) {
                if (!containsId(candidates, t) || containsId(chosen, t)) {
                    ok = false;
                    break;
                }
                chosen.push_back(t);
            }
        }
        if (!ok) {
            emit(makeEvent(RenderEventType::Error, owner, "突袭目标无效，请选择一至两名有手牌的其他角色"));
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

// ===========================================================================
// Sima Yi: Fankui
// ===========================================================================

Task<void> Engine::performFankui(int owner, int damageSource) {
    if (finished_ || !alive(owner) || damageSource < 0 || damageSource >= playerCount()) co_return;
    if (!alive(damageSource) || cardCountInZones(damageSource) == 0) co_return;
    emitSkill(owner, "反馈", player(owner).general.name + " 对 " + player(damageSource).general.name + " 发动【反馈】");
    const int picked = co_await chooseCardFromPlayer(owner, damageSource, "反馈", "fankui", "fankui");
    if (finished_ || picked < 0) co_return;
    if (alive(owner) && alive(damageSource)) gainCard(owner, damageSource, picked);
}

// ===========================================================================
// Xiahou Dun: Ganglie
// ===========================================================================

Task<void> Engine::performGanglie(int owner, int damageSource) {
    if (finished_ || !alive(owner) || damageSource < 0 || damageSource >= playerCount()) co_return;
    if (!alive(damageSource)) co_return;
    emitSkill(owner, "刚烈");
    JudgeResult jr = co_await judge(owner, "刚烈");
    if (finished_ || !alive(owner) || !alive(damageSource) || jr.cardId < 0) co_return;
    if (jr.card.suit == Suit::Heart) {
        emitInfo(player(owner).general.name + " 的【刚烈】判定为红桃，未生效");
        co_return;
    }

    const bool canDiscard = player(damageSource).hand.size() >= 2;
    std::vector<std::string> options;
    if (canDiscard) options = {"弃置两张手牌", "受到1点伤害"};
    else options = {"受到1点伤害"};
    const int choice = co_await chooseOption(damageSource, "刚烈",
                                             "请选择：弃置两张手牌，或受到 " + player(owner).general.name + " 造成的1点伤害",
                                             options, std::vector<int>(options.size(), -1), "ganglie", "ganglie_choice",
                                             owner, damageSource, -1, false);
    if (finished_ || !alive(damageSource)) co_return;
    bool takeDamage = true;
    if (canDiscard && choice == 0) {
        const std::vector<int> discarded = co_await askDiscard(damageSource, 2, "刚烈", "弃置两张手牌", "ganglie",
                                                               "ganglie_discard", false, false);
        if (finished_) co_return;
        if (discarded.size() == 2) takeDamage = false;
    }
    if (takeDamage && alive(damageSource)) {
        emitSkill(owner, "刚烈", player(damageSource).general.name + " 受到【刚烈】造成的1点伤害");
        DamageInfo info;
        info.source = owner;
        info.cardType = -1;
        co_await dealDamage(damageSource, 1, info);
    }
}

// ===========================================================================
// Guo Jia: Yiji
// ===========================================================================

Task<void> Engine::performYiji(int owner, int points) {
    if (finished_ || !alive(owner) || points <= 0) co_return;
    emitSkill(owner, "遗计", player(owner).general.name + " 发动【遗计】");
    for (int round = 0; round < points && !finished_ && alive(owner); ++round) {
        std::vector<int> cards;
        for (int i = 0; i < 2; ++i) {
            if (!ensureDeck()) break;
            const int id = popDeckTop();
            if (id < 0) break;
            attachToZone(id, Zone::Revealed, -1);
            cards.push_back(id);
        }
        if (cards.empty()) break;
        {
            RenderEvent ev = makeEvent(RenderEventType::Info, owner, "遗计：观看牌堆顶 " + std::to_string(cards.size()) + " 张牌");
            ev.cardIds = cards;
            ev.value = static_cast<int>(cards.size());
            emit(ev);
        }
        for (int id : cards) {
            if (finished_) co_return;
            std::vector<int> aliveSeats;
            std::vector<std::string> options;
            std::vector<int> optionCards;
            for (int p = 0; p < playerCount(); ++p) {
                if (!alive(p)) continue;
                aliveSeats.push_back(p);
                options.push_back(player(p).general.name + "（" + kingdomName(player(p).general.kingdom) + "）");
                optionCards.push_back(p);
            }
            int recipient = alive(owner) ? owner : (aliveSeats.empty() ? -1 : aliveSeats.front());
            if (aliveSeats.size() > 1) {
                const int idx = co_await chooseOption(owner, "遗计",
                                                      "选择获得 " + cardLabel(id) + " 的角色", options, optionCards, "yiji",
                                                      "yiji_target", owner, -1, -1, false);
                if (finished_) co_return;
                if (idx >= 0 && idx < static_cast<int>(aliveSeats.size())) recipient = aliveSeats[static_cast<std::size_t>(idx)];
            }
            if (recipient < 0 || !alive(recipient)) {
                finishTableCard(id);
                continue;
            }
            attachToZone(id, Zone::Hand, recipient);
            RenderEvent ev = makeEvent(RenderEventType::Gain, recipient,
                                       player(recipient).general.name + " 通过【遗计】获得了 " + cardLabel(id));
            ev.cardId = id;
            ev.value = 1;
            emit(ev);
        }
    }
}

// ===========================================================================
// Zhou Yu: Fanjian
// ===========================================================================

Task<void> Engine::performFanjian(int zhouYu, int target) {
    if (finished_ || !alive(zhouYu) || !alive(target) || player(zhouYu).hand.empty()) co_return;
    const int choice = co_await chooseOption(target, "反间", "请选择一种花色：若与获得的手牌花色不同，你受到1点伤害",
                                             {"黑桃", "红桃", "梅花", "方块"}, {-1, -1, -1, -1}, "fanjian",
                                             "fanjian_suit", zhouYu, target, -1, false);
    if (finished_ || !alive(target) || !alive(zhouYu) || player(zhouYu).hand.empty()) co_return;
    if (choice < 0 || choice > 3) co_return;
    const Suit guessed = static_cast<Suit>(choice);
    const int cid = randomHandCard(zhouYu);
    if (cid < 0) co_return;
    const Card c = card(cid);
    moveHandCardsOut(zhouYu, {cid}, Zone::Hand, target);
    {
        RenderEvent ev = makeEvent(RenderEventType::Gain, target,
                                   player(target).general.name + " 从【反间】获得了 " + cardLabel(cid) + "（" +
                                       suitName(c.suit) + "）");
        ev.cardId = cid;
        ev.cardType = static_cast<int>(c.type);
        ev.value = 1;
        emit(ev);
    }
    if (c.suit != guessed) {
        emitInfo(player(target).general.name + " 猜测 " + suitName(guessed) + "，与 " + suitName(c.suit) +
                 " 不同，受到1点伤害");
        DamageInfo info;
        info.source = zhouYu;
        info.cardType = -1;
        co_await dealDamage(target, 1, info);
    } else {
        emitInfo(player(target).general.name + " 猜中花色 " + suitName(guessed) + "，【反间】未造成伤害");
    }
}

}  // namespace sgs
