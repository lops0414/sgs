// WASM bridge: exposes the headless rule engine to the browser through embind.
//
// The entire host protocol is JSON strings so the JavaScript side never needs
// to know C++ struct layouts. Every call is synchronous: the engine never
// blocks, it suspends its coroutine at each host decision and the page drives
// the loop by alternating pendingRequest -> response.
//
// Layout of the bridge:
//   * SgsBridge owns the live Engine (and, while a replay is running, a
//     ReplayDriver that re-executes the recorded Event Sourcing log).
//   * snapshotJson / pendingJson / drainEventsJson are pure observation.
//   * submitResponseJson / aiResponseJson / defaultResponseJson drive the
//     game forward. AI decisions only read GameSnapshot + ActionRequest.

#include "sgs/ai.hpp"
#include "sgs/engine.hpp"
#include "sgs/interfaces.hpp"
#include "sgs/json.hpp"
#include "sgs/packs/standard_pack.hpp"
#include "sgs/replay.hpp"
#include "sgs/types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/bind.h>
#endif

namespace {

using sgs::ActionOption;
using sgs::ActionRequest;
using sgs::ActionResponse;
using sgs::Card;
using sgs::CardType;
using sgs::Engine;
using sgs::GameConfig;
using sgs::GameSnapshot;
using sgs::RenderEvent;
using sgs::ReplayData;
using sgs::ReplayDriver;
using sgs::RequestKind;
using sgs::ResponseType;
using sgs::Role;
using sgs::TurnTimerMode;
using sgs::json::Value;

Value intArray(const std::vector<int>& items) {
    Value arr = Value::array();
    for (int v : items) arr.push(v);
    return arr;
}

const char* requestKindName(RequestKind kind) noexcept {
    switch (kind) {
        case RequestKind::PlayAction: return "play_action";
        case RequestKind::AskCard: return "ask_card";
        case RequestKind::AskWuxie: return "ask_wuxie";
        case RequestKind::ChooseCards: return "choose_cards";
        case RequestKind::ChooseTarget: return "choose_target";
        case RequestKind::ChooseOption: return "choose_option";
        case RequestKind::Discard: return "discard";
        case RequestKind::ArrangeTop: return "arrange_top";
        case RequestKind::ResponsePlay: return "response_play";
    }
    return "unknown";
}

Value cardJson(const Card& c) {
    Value o = Value::object();
    o.set("id", c.id);
    o.set("type", static_cast<int>(c.type));
    o.set("name", sgs::cardTypeName(c.type));
    o.set("typeName", sgs::cardTypeName(c.type));
    o.set("category", static_cast<int>(sgs::cardCategory(c.type)));
    o.set("kind", sgs::cardCategoryName(sgs::cardCategory(c.type)));
    o.set("categoryName", sgs::cardCategoryName(sgs::cardCategory(c.type)));
    o.set("suit", static_cast<int>(c.suit));
    o.set("suitName", sgs::suitName(c.suit));
    o.set("suitSymbol", sgs::suitSymbol(c.suit));
    o.set("rank", static_cast<int>(c.rank));
    o.set("rankName", sgs::rankName(c.rank));
    std::string label = std::string(sgs::suitSymbol(c.suit)) + sgs::rankName(c.rank) + "【" +
                        sgs::cardTypeName(c.type) + "】";
    o.set("label", label);
    o.set("desc", sgs::cardDescription(c.type));
    o.set("faceDown", c.faceDown);
    const sgs::DamageNature nature = isShaType(c.type) ? sgs::shaNature(c.type) : sgs::DamageNature::Normal;
    o.set("nature", sgs::damageNatureKey(nature));
    o.set("natureName", sgs::damageNatureName(nature));
    o.set("isSha", isShaType(c.type));
    return o;
}

Value cardsJson(const std::vector<Card>& list) {
    Value arr = Value::array();
    for (const Card& c : list) arr.push(cardJson(c));
    return arr;
}

Value optionJson(const Engine& engine, const ActionOption& opt) {
    Value o = Value::object();
    o.set("type", sgs::responseTypeKey(opt.type));
    o.set("skillId", opt.skillId);
    o.set("skillName", opt.skillId.empty() ? std::string() : engine.skillName(opt.skillId));
    o.set("cardIds", intArray(opt.cardIds));
    o.set("targetIds", intArray(opt.targetIds));
    o.set("label", opt.label);
    o.set("cardType", opt.cardType);
    o.set("cardTypeName", opt.cardType >= 0 ? sgs::cardTypeName(static_cast<CardType>(opt.cardType)) : "");
    o.set("minCards", opt.minCards);
    o.set("maxCards", opt.maxCards);
    o.set("minTargets", opt.minTargets);
    o.set("maxTargets", opt.maxTargets);
    return o;
}

Value optionArrayJson(const Engine& engine, const std::vector<ActionOption>& options) {
    Value arr = Value::array();
    for (const ActionOption& opt : options) arr.push(optionJson(engine, opt));
    return arr;
}

std::string playerName(const GameSnapshot& snap, int seat) {
    if (seat < 0 || seat >= static_cast<int>(snap.players.size())) return {};
    return snap.players[static_cast<std::size_t>(seat)].generalName;
}

Value snapshotJsonValue(const Engine& engine) {
    const GameSnapshot snap = engine.snapshot();
    const bool hideOthers = snap.humanSeat >= 0 && !snap.finished;

    Value root = Value::object();
    root.set("tick", static_cast<long long>(snap.tick));
    root.set("seed", static_cast<long long>(snap.seed));
    root.set("playerCount", snap.playerCount);
    root.set("humanSeat", snap.humanSeat);
    root.set("currentPlayer", snap.currentPlayer);
    root.set("phase", static_cast<int>(snap.phase));
    root.set("phaseName", snap.phaseName);
    root.set("turnNumber", snap.turnNumber);
    root.set("finished", snap.finished);
    root.set("waiting", snap.waiting);
    root.set("winnerSide", snap.winnerSide);
    root.set("winnerText", snap.winnerText);
    root.set("deckCount", snap.deckCount);
    root.set("discardCount", snap.discardCount);
    root.set("pendingRequestId", snap.pendingRequestId);
    root.set("aliveCount", snap.playerCountAlive);

    Value players = Value::array();
    for (const sgs::PlayerView& p : snap.players) {
        Value po = Value::object();
        po.set("seat", p.seat);
        po.set("generalId", p.generalId);
        po.set("generalName", p.generalName);
        po.set("title", p.title);
        po.set("kingdom", static_cast<int>(p.kingdom));
        po.set("kingdomName", p.kingdomName);
        po.set("gender", static_cast<int>(p.gender));
        po.set("genderName", p.gender == sgs::Gender::Female ? "女" : "男");
        po.set("role", static_cast<int>(p.role));
        po.set("roleName", sgs::roleName(p.role));
        po.set("roleGoal", sgs::roleGoal(p.role));
        po.set("roleRevealed", p.roleRevealed);
        po.set("hp", p.hp);
        po.set("maxHp", p.maxHp);
        po.set("handCount", p.handCount);
        po.set("alive", p.alive);
        po.set("chained", p.chained);
        po.set("drunk", p.drunk);
        po.set("turnedOver", p.turnedOver);
        po.set("isCurrent", p.isCurrent);
        Value piles = Value::array();
        for (const sgs::CardPile& pile : p.piles) {
            Value pl = Value::object();
            pl.set("name", pile.name);
            pl.set("faceUp", pile.faceUp);
            pl.set("count", static_cast<int>(pile.cardIds.size() + pile.labels.size()));
            pl.set("cardIds", intArray(pile.cardIds));
            pl.set("labels", Value([&pile] {
                Value arr = Value::array();
                for (const std::string& label : pile.labels) arr.push(Value(label));
                return arr;
            }()));
            piles.push(std::move(pl));
        }
        po.set("piles", std::move(piles));
        po.set("activeHuashenGeneral", p.activeHuashenGeneral);
        po.set("activeHuashenGeneralName", p.activeHuashenGeneralName);
        po.set("activeHuashenSkill", p.activeHuashenSkill);
        po.set("activeHuashenSkillName", p.activeHuashenSkillName);
        po.set("usedLimitedSkills", Value([&p] {
            Value arr = Value::array();
            for (const std::string& s : p.usedLimitedSkills) arr.push(Value(s));
            return arr;
        }()));
        po.set("isLord", p.isLord);
        po.set("attackRange", p.attackRange);
        po.set("skillIds", Value([&p] {
                     Value arr = Value::array();
                     for (const std::string& s : p.skillIds) arr.push(Value(s));
                     return arr;
                 }()));
        po.set("skillNames", Value([&p] {
                     Value arr = Value::array();
                     for (const std::string& s : p.skillNames) arr.push(Value(s));
                     return arr;
                 }()));
        const bool showHand = !hideOthers || p.seat == snap.humanSeat;
        Value hand = Value::array();
        if (showHand) {
            for (const Card& c : p.hand) hand.push(cardJson(c));
        }
        po.set("hand", std::move(hand));
        Value equips = Value::array();
        for (const Card& c : p.equips) equips.push(cardJson(c));
        po.set("equips", std::move(equips));
        Value judge = Value::array();
        for (const Card& c : p.judgeZone) judge.push(cardJson(c));
        po.set("judgeZone", std::move(judge));
        players.push(std::move(po));
    }
    root.set("players", std::move(players));

    Value discard = Value::array();
    for (const Card& c : snap.discardTop) discard.push(cardJson(c));
    root.set("discardTop", std::move(discard));
    Value table = Value::array();
    for (const Card& c : snap.tableCards) table.push(cardJson(c));
    root.set("tableCards", std::move(table));
    Value revealed = Value::array();
    for (const Card& c : snap.revealedCards) revealed.push(cardJson(c));
    root.set("revealedCards", std::move(revealed));
    root.set("activeShowcase", cardsJson(snap.activeShowcase));
    root.set("showcaseCards", cardsJson(snap.activeShowcase));
    if (!snap.activeShowcase.empty()) root.set("huogongShownCard", cardJson(snap.activeShowcase.front()));

    Value log = Value::array();
    const std::size_t logStart = snap.log.size() > 24 ? snap.log.size() - 24 : 0;
    for (std::size_t i = logStart; i < snap.log.size(); ++i) log.push(Value(snap.log[i]));
    root.set("log", std::move(log));
    return root;
}

Value eventJson(const RenderEvent& ev) {
    Value o = Value::object();
    o.set("type", sgs::renderEventTypeName(ev.type));
    o.set("typeId", static_cast<int>(ev.type));
    o.set("player", ev.player);
    o.set("target", ev.target);
    o.set("value", ev.value);
    o.set("value2", ev.value2);
    o.set("cardId", ev.cardId);
    o.set("cardType", ev.cardType);
    o.set("cardTypeName", ev.cardType >= 0 ? sgs::cardTypeName(static_cast<CardType>(ev.cardType)) : "");
    o.set("targetHp", ev.targetHp);
    o.set("targetMaxHp", ev.targetMaxHp);
    o.set("cardIds", intArray(ev.cardIds));
    o.set("targetIds", intArray(ev.targetIds));
    o.set("skillId", ev.skillId);
    o.set("text", ev.text);
    return o;
}

Value requestJsonValue(const Engine& engine, const ActionRequest& req) {
    const GameSnapshot snap = engine.snapshot();
    Value o = Value::object();
    o.set("requestId", req.requestId);
    o.set("kind", requestKindName(req.kind));
    o.set("kindId", static_cast<int>(req.kind));
    o.set("player", req.player);
    o.set("playerName", playerName(snap, req.player));
    o.set("title", req.title);
    o.set("prompt", req.prompt);
    o.set("skillId", req.skillId);
    o.set("skillName", req.skillId.empty() ? std::string() : engine.skillName(req.skillId));
    o.set("purpose", req.purpose);
    o.set("context", req.context);
    o.set("source", req.source);
    o.set("sourceName", playerName(snap, req.source));
    o.set("target", req.target);
    o.set("targetName", playerName(snap, req.target));
    o.set("cardType", req.cardType);
    o.set("cardTypeName", req.cardType >= 0 ? sgs::cardTypeName(static_cast<CardType>(req.cardType)) : "");
    o.set("requiredCard", req.requiredCard);
    o.set("requiredCardName",
          req.requiredCard >= 0 ? sgs::cardTypeName(static_cast<CardType>(req.requiredCard)) : "");
    o.set("depth", req.depth);
    o.set("minCards", req.minCards);
    o.set("maxCards", req.maxCards);
    o.set("minTargets", req.minTargets);
    o.set("maxTargets", req.maxTargets);
    o.set("canCancel", req.canCancel);
    o.set("canEndPlay", req.canEndPlay);

    Value cards = Value::array();
    for (int id : req.cards) {
        if (id >= 0 && id < engine.cardCount()) cards.push(cardJson(engine.card(id)));
    }
    o.set("cards", std::move(cards));
    o.set("targets", intArray(req.targets));
    o.set("optionCards", intArray(req.optionCards));

    Value targetViews = Value::array();
    for (int seat : req.targets) {
        if (seat < 0 || seat >= static_cast<int>(snap.players.size())) continue;
        const sgs::PlayerView& p = snap.players[static_cast<std::size_t>(seat)];
        Value t = Value::object();
        t.set("seat", p.seat);
        t.set("generalName", p.generalName);
        t.set("hp", p.hp);
        t.set("maxHp", p.maxHp);
        t.set("alive", p.alive);
        t.set("handCount", p.handCount);
        t.set("isLord", p.isLord);
        targetViews.push(std::move(t));
    }
    o.set("targetViewList", std::move(targetViews));

    Value options = Value::array();
    for (const std::string& s : req.options) options.push(Value(s));
    o.set("options", std::move(options));
    o.set("actions", optionArrayJson(engine, req.actions));
    o.set("skills", optionArrayJson(engine, req.skills));
    o.set("methods", optionArrayJson(engine, req.methods));
    o.set("recastable", intArray(req.recastable));
    o.set("showcaseCards", cardsJson(req.showcaseCards));
    o.set("activeShowcase", cardsJson(req.showcaseCards));
    if (!req.showcaseCards.empty()) o.set("huogongShownCard", cardJson(req.showcaseCards.front()));
    return o;
}

Value responseJsonValue(const ActionResponse& resp) {
    Value o = Value::object();
    o.set("type", sgs::responseTypeKey(resp.type));
    o.set("requestId", resp.requestId);
    o.set("cardIds", intArray(resp.cardIds));
    o.set("targetIds", intArray(resp.targetIds));
    o.set("bottomIds", intArray(resp.bottomIds));
    o.set("skillId", resp.skillId);
    o.set("option", resp.option);
    return o;
}

bool readIntArray(const Value& root, const char* key, std::vector<int>& out) {
    const Value* v = root.find(key);
    if (v == nullptr) return true;
    if (!v->isArray()) return false;
    out.clear();
    for (const Value& item : v->asArray()) {
        if (!item.isNumber()) return false;
        out.push_back(item.asInt32());
    }
    return true;
}

bool parseResponseJson(const std::string& text, const ActionRequest* pending, ActionResponse& out,
                       std::string& error) {
    Value root;
    if (!sgs::json::parse(text, root, error)) return false;
    if (!root.isObject()) {
        error = "response root must be an object";
        return false;
    }
    out = ActionResponse{};
    if (pending != nullptr) out.requestId = pending->requestId;

    const Value* typeVal = root.find("type");
    if (typeVal == nullptr) {
        error = "response is missing type";
        return false;
    }
    if (typeVal->isString()) {
        out.type = sgs::responseTypeFromKey(typeVal->asString());
        if (out.type == ResponseType::None && typeVal->asString() != "none") {
            error = "unknown response type: " + typeVal->asString();
            return false;
        }
    } else if (typeVal->isNumber()) {
        const int raw = typeVal->asInt32();
        if (raw < 0 || raw > static_cast<int>(ResponseType::Recast)) {
            error = "response type out of range";
            return false;
        }
        out.type = static_cast<ResponseType>(raw);
    } else {
        error = "response type must be a string or number";
        return false;
    }

    const Value* reqId = root.find("requestId");
    if (reqId != nullptr && reqId->isNumber()) out.requestId = reqId->asInt32();
    if (!readIntArray(root, "cardIds", out.cardIds)) {
        error = "牌序数据格式错误：牌堆顶牌编号必须为整数数组";
        return false;
    }
    if (!readIntArray(root, "targetIds", out.targetIds)) {
        error = "目标数据格式错误：目标编号必须为整数数组";
        return false;
    }
    if (!readIntArray(root, "bottomIds", out.bottomIds)) {
        error = "牌序数据格式错误：牌堆底牌编号必须为整数数组";
        return false;
    }
    const Value* skillId = root.find("skillId");
    if (skillId != nullptr && skillId->isString()) out.skillId = skillId->asString();
    const Value* option = root.find("option");
    if (option != nullptr && option->isNumber()) out.option = option->asInt32();
    return true;
}

Value errorJson(const std::string& message) {
    Value o = Value::object();
    o.set("ok", false);
    o.set("error", message);
    return o;
}

Value okJson() {
    Value o = Value::object();
    o.set("ok", true);
    return o;
}

}  // namespace

class SgsBridge {
public:
    SgsBridge() = default;

    std::string initGame(const std::string& configJson) {
        GameConfig cfg;
        if (!configJson.empty()) {
            Value root;
            std::string error;
            if (!sgs::json::parse(configJson, root, error)) return errorJson("配置解析失败：" + error).dump();
            if (!root.isObject()) return errorJson("配置必须是 JSON 对象").dump();
            if (const Value* v = root.find("seed")) cfg.seed = v->asU32(cfg.seed);
            if (const Value* v = root.find("players")) cfg.playerCount = v->asInt32(cfg.playerCount);
            if (const Value* v = root.find("humanSeats")) cfg.humanSeats = v->asInt32(cfg.humanSeats);
            if (const Value* v = root.find("humanHero")) cfg.humanHero = v->asString();
            if (const Value* v = root.find("expansions")) {
                if (v->isObject()) {
                    unsigned mask = 0;
                    if (const Value* w = v->find("wind"); w && w->asBool(true)) mask |= sgs::ExpansionWind;
                    if (const Value* f = v->find("fire"); f && f->asBool(true)) mask |= sgs::ExpansionFire;
                    if (const Value* fo = v->find("forest"); fo && fo->asBool(true)) mask |= sgs::ExpansionForest;
                    if (const Value* mo = v->find("mountain"); mo && mo->asBool(true)) mask |= sgs::ExpansionMountain;
                    cfg.expansionMask = mask;
                } else if (v->isNumber()) {
                    cfg.expansionMask = static_cast<unsigned>(v->asInt32(15)) & 0xFu;
                }
            }
            if (const Value* v = root.find("deckMode")) {
                if (v->isString()) {
                    cfg.deckMode = sgs::deckModeFromKey(v->asString());
                } else {
                    cfg.deckMode = v->asInt32(1) == 0 ? sgs::DeckMode::Standard : sgs::DeckMode::Military;
                }
            }
            if (const Value* v = root.find("timerMode")) {
                if (v->isString()) {
                    cfg.timerMode = v->asString() == "limited" ? TurnTimerMode::Limited : TurnTimerMode::Unlimited;
                } else {
                    cfg.timerMode = v->asInt32() != 0 ? TurnTimerMode::Limited : TurnTimerMode::Unlimited;
                }
            }
            if (const Value* v = root.find("turnTimeMs")) cfg.turnTimeMs = v->asInt32(cfg.turnTimeMs);
        }
        if (cfg.playerCount < 2 || cfg.playerCount > 8) return errorJson("人数需在 2 到 8 之间").dump();

        replayMode_ = false;
        replay_.reset();
        replayData_ = ReplayData{};
        engine_ = std::make_unique<Engine>(cfg);
        if (!engine_->start()) {
            engine_.reset();
            return errorJson("对局启动失败").dump();
        }
        return okJson().dump();
    }

    // 自动化 / 解谜场景：直接按牌表 id 布置手牌、装备、判定区、横置状态与牌堆顺序。
    // 供浏览器验收脚本在真实 UI 中确定性复现军争场景（正常开局仍走 initGame）。
    std::string initScenarioJson(const std::string& scenarioJson) {
        Value root;
        std::string error;
        if (!sgs::json::parse(scenarioJson, root, error)) return errorJson("场景解析失败：" + error).dump();
        if (!root.isObject()) return errorJson("场景必须是 JSON 对象").dump();
        sgs::ScenarioSetup setup;
        const Value* seats = root.find("seats");
        if (seats == nullptr || !seats->isArray() || seats->asArray().empty()) return errorJson("场景缺少 seats").dump();
        for (const Value& so : seats->asArray()) {
            if (!so.isObject()) return errorJson("seat 必须是对象").dump();
            sgs::ScenarioSeat seat;
            seat.generalId = so["generalId"].asString();
            seat.role = static_cast<sgs::Role>(so["role"].asInt32(2));
            seat.hp = so["hp"].asInt32(-1);
            if (!readIntArray(so, "hand", seat.hand) || !readIntArray(so, "equips", seat.equips) ||
                !readIntArray(so, "judge", seat.judge)) {
                return errorJson("场景牌编号必须为整数数组").dump();
            }
            seat.chained = so["chained"].asBool(false);
            seat.turnedOver = so["turnedOver"].asBool(false);
            setup.seats.push_back(std::move(seat));
        }
        if (!readIntArray(root, "deck", setup.deck)) return errorJson("场景 deck 必须为整数数组").dump();
        setup.firstSeat = root["firstSeat"].asInt32(0);
        replayMode_ = false;
        replay_.reset();
        replayData_ = ReplayData{};
        sgs::GameConfig cfg;
        cfg.deckMode = sgs::DeckMode::Military;
        engine_ = std::make_unique<Engine>(cfg);
        if (!engine_->beginScenario(setup)) {
            const std::string msg = engine_->lastError().empty() ? "场景布置不合法" : engine_->lastError();
            engine_.reset();
            return errorJson(msg).dump();
        }
        return okJson().dump();
    }

    std::string snapshotJson() const {
        const Engine* e = activeEngine();
        if (e == nullptr) return "null";
        return snapshotJsonValue(*e).dump();
    }

    std::string pendingJson() const {
        const Engine* e = activeEngine();
        if (e == nullptr) return "null";
        const ActionRequest* pending = e->pendingRequest();
        if (pending == nullptr) return "null";
        return requestJsonValue(*e, *pending).dump();
    }

    std::string drainEventsJson() {
        Engine* e = activeEngine();
        if (e == nullptr) return "[]";
        Value arr = Value::array();
        for (const RenderEvent& ev : e->drainEvents()) arr.push(eventJson(ev));
        return arr.dump();
    }

    std::string submitResponseJson(const std::string& responseJson) {
        Engine* e = activeEngine();
        if (e == nullptr) return errorJson("尚未开始对局").dump();
        if (replayMode_) return errorJson("回放模式下不能提交响应").dump();
        const ActionRequest* pending = e->pendingRequest();
        if (pending == nullptr) return errorJson("当前没有等待响应的请求").dump();
        ActionResponse resp;
        std::string error;
        if (!parseResponseJson(responseJson, pending, resp, error)) return errorJson(error).dump();
        if (!e->submitResponse(resp)) {
            return errorJson(e->lastError().empty() ? "提交失败" : e->lastError()).dump();
        }
        return okJson().dump();
    }

    std::string aiResponseJson() const {
        const Engine* e = activeEngine();
        if (e == nullptr) return "null";
        const ActionRequest* pending = e->pendingRequest();
        if (pending == nullptr) return "null";
        sgs::StandardAI ai;
        const ActionResponse resp = ai.decide(e->snapshot(), *pending);
        return responseJsonValue(resp).dump();
    }

    std::string defaultResponseJson() const {
        const Engine* e = activeEngine();
        if (e == nullptr) return "null";
        const ActionRequest* pending = e->pendingRequest();
        if (pending == nullptr) return "null";
        return responseJsonValue(e->makeDefaultResponse(*pending)).dump();
    }

    std::string exportReplayJson() const {
        if (replayMode_ && replay_) return sgs::serializeReplay(replayData_);
        if (engine_ == nullptr) return "null";
        ReplayData data;
        sgs::captureReplayMeta(data, *engine_);
        data.actions = engine_->actionLog();
        return sgs::serializeReplay(data);
    }

    std::string replayBeginJson(const std::string& replayJson) {
        ReplayData data;
        std::string error;
        if (!sgs::parseReplay(replayJson, data, error)) return errorJson("录像解析失败：" + error).dump();
        auto driver = std::make_unique<ReplayDriver>();
        if (!driver->begin(data, error)) return errorJson("录像校验失败：" + error).dump();
        replayData_ = std::move(data);
        replay_ = std::move(driver);
        replayMode_ = true;
        Value result = okJson();
        result.set("total", replay_->total());
        result.set("snapshot", snapshotJsonValue(replay_->engine()));
        return result.dump();
    }

    std::string replayStepJson(int steps) {
        if (!replayMode_ || !replay_) return errorJson("当前不在回放模式").dump();
        for (int i = 0; i < steps; ++i) {
            Engine& e = replay_->engine();
            if (e.finished() || !e.waiting() || replay_->cursor() >= replay_->total()) break;
            if (!replay_->step()) break;
        }
        Value result = replayStatusValue();
        result.set("snapshot", snapshotJsonValue(replay_->engine()));
        return result.dump();
    }

    std::string replayStatusJson() const {
        if (!replayMode_ || !replay_) return errorJson("当前不在回放模式").dump();
        return replayStatusValue().dump();
    }

    void leaveReplay() {
        replayMode_ = false;
        replay_.reset();
    }

    std::string metaJson() const {
        Engine probe(GameConfig{});
        Value root = Value::object();
        Value generals = Value::array();
        for (const sgs::GeneralDef& g : probe.generalDefs()) {
            Value go = Value::object();
            go.set("id", g.id);
            go.set("name", g.name);
            go.set("title", g.title);
            go.set("kingdom", static_cast<int>(g.kingdom));
            go.set("kingdomName", sgs::kingdomName(g.kingdom));
            go.set("gender", static_cast<int>(g.gender));
            go.set("genderName", g.gender == sgs::Gender::Female ? "女" : "男");
            go.set("maxHp", g.maxHp);
            go.set("pack", g.pack);
            Value skills = Value::array();
            for (const std::string& sid : g.skills) {
                Value so = Value::object();
                so.set("id", sid);
                so.set("name", probe.skillName(sid));
                so.set("description", probe.skillDescription(sid));
                skills.push(std::move(so));
            }
            go.set("skills", std::move(skills));
            generals.push(std::move(go));
        }
        root.set("generals", std::move(generals));
        Value playerCounts = Value::array();
        for (int n = 2; n <= 8; ++n) playerCounts.push(n);
        root.set("playerCounts", std::move(playerCounts));
        Value cards = Value::array();
        for (const Card& c : sgs::buildGameDeck(sgs::DeckMode::Military)) cards.push(cardJson(c));
        root.set("cards", std::move(cards));
        return root.dump();
    }

    bool inReplay() const { return replayMode_; }

private:
    Engine* activeEngine() { return replayMode_ && replay_ ? &replay_->engine() : engine_.get(); }
    const Engine* activeEngine() const { return replayMode_ && replay_ ? &replay_->engine() : engine_.get(); }

    Value replayStatusValue() const {
        Value o = okJson();
        const int total = replay_ ? replay_->total() : 0;
        const int cursor = replay_ ? replay_->cursor() : 0;
        o.set("total", total);
        o.set("cursor", cursor);
        o.set("finished", replay_ && replay_->engine().finished());
        o.set("waiting", replay_ && replay_->engine().waiting());
        o.set("inReplay", replayMode_);
        return o;
    }

    std::unique_ptr<Engine> engine_;
    std::unique_ptr<ReplayDriver> replay_;
    ReplayData replayData_;
    bool replayMode_ = false;
};

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_BINDINGS(sgs_bridge) {
    emscripten::class_<SgsBridge>("SgsBridge")
        .constructor<>()
        .function("initGame", &SgsBridge::initGame)
        .function("initScenarioJson", &SgsBridge::initScenarioJson)
        .function("snapshotJson", &SgsBridge::snapshotJson)
        .function("pendingJson", &SgsBridge::pendingJson)
        .function("drainEventsJson", &SgsBridge::drainEventsJson)
        .function("submitResponseJson", &SgsBridge::submitResponseJson)
        .function("aiResponseJson", &SgsBridge::aiResponseJson)
        .function("defaultResponseJson", &SgsBridge::defaultResponseJson)
        .function("exportReplayJson", &SgsBridge::exportReplayJson)
        .function("replayBeginJson", &SgsBridge::replayBeginJson)
        .function("replayStepJson", &SgsBridge::replayStepJson)
        .function("replayStatusJson", &SgsBridge::replayStatusJson)
        .function("leaveReplay", &SgsBridge::leaveReplay)
        .function("metaJson", &SgsBridge::metaJson)
        .function("inReplay", &SgsBridge::inReplay);
}
#endif
