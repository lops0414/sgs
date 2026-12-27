#include "sgs/replay.hpp"

#include "sgs/json.hpp"
#include "sgs/packs/standard_pack.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace sgs {

const char* responseTypeKey(ResponseType type) noexcept {
    switch (type) {
        case ResponseType::None: return "none";
        case ResponseType::PlayCard: return "play_card";
        case ResponseType::UseSkill: return "use_skill";
        case ResponseType::RespondCard: return "respond_card";
        case ResponseType::Pass: return "pass";
        case ResponseType::Choose: return "choose";
        case ResponseType::Discard: return "discard";
        case ResponseType::Arrange: return "arrange";
        case ResponseType::EndPlay: return "end_play";
        case ResponseType::Recast: return "recast";
    }
    return "none";
}

ResponseType responseTypeFromKey(std::string_view key) noexcept {
    if (key == "play_card") return ResponseType::PlayCard;
    if (key == "use_skill") return ResponseType::UseSkill;
    if (key == "respond_card") return ResponseType::RespondCard;
    if (key == "pass") return ResponseType::Pass;
    if (key == "choose") return ResponseType::Choose;
    if (key == "discard") return ResponseType::Discard;
    if (key == "arrange") return ResponseType::Arrange;
    if (key == "end_play") return ResponseType::EndPlay;
    if (key == "recast") return ResponseType::Recast;
    return ResponseType::None;
}

namespace {

json::Value intArray(const std::vector<int>& values) {
    json::Value arr = json::Value::array();
    for (int v : values) arr.push(v);
    return arr;
}

std::vector<int> readIntArray(const json::Value& obj, std::string_view key) {
    std::vector<int> out;
    const json::Value& arr = obj[key];
    if (!arr.isArray()) return out;
    for (const json::Value& v : arr.asArray()) out.push_back(v.asInt32());
    return out;
}

void appendInt(std::uint64_t& hash, long long value) {
    hash ^= static_cast<std::uint64_t>(value) + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
}

void appendString(std::uint64_t& hash, const std::string& value) {
    for (unsigned char c : value) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    appendInt(hash, static_cast<long long>(value.size()));
}

void digestCard(std::uint64_t& hash, const Card& c) {
    appendInt(hash, c.id);
    appendInt(hash, static_cast<int>(c.type));
    appendInt(hash, static_cast<int>(c.suit));
    appendInt(hash, c.rank);
}

}  // namespace

std::string serializeReplay(const ReplayData& replay) {
    json::Value root = json::Value::object();
    root.set("version", replay.version);
    root.set("seed", static_cast<long long>(replay.seed));
    root.set("playerCount", replay.playerCount);
    root.set("humanSeats", replay.humanSeats);
    root.set("humanHero", replay.humanHero);
    root.set("deckMode", deckModeKey(replay.deckMode));
    root.set("expansionMask", static_cast<int>(replay.expansionMask));
    root.set("timerMode", static_cast<int>(replay.timerMode));
    root.set("turnTimeMs", replay.turnTimeMs);

    json::Value seats = json::Value::array();
    for (const ReplaySeat& s : replay.seats) {
        json::Value so = json::Value::object();
        so.set("seat", s.seat);
        so.set("generalId", s.generalId);
        so.set("generalName", s.generalName);
        so.set("role", s.role);
        so.set("maxHp", s.maxHp);
        seats.push(std::move(so));
    }
    root.set("seats", std::move(seats));

    json::Value actions = json::Value::array();
    for (const ActionResponse& a : replay.actions) {
        json::Value ao = json::Value::object();
        ao.set("type", responseTypeKey(a.type));
        ao.set("cardIds", intArray(a.cardIds));
        ao.set("targetIds", intArray(a.targetIds));
        ao.set("bottomIds", intArray(a.bottomIds));
        ao.set("skillId", a.skillId);
        ao.set("option", a.option);
        actions.push(std::move(ao));
    }
    root.set("actions", std::move(actions));
    root.set("finalTick", static_cast<long long>(replay.finalTick));
    root.set("finished", replay.finished);
    root.set("winnerSide", replay.winnerSide);
    root.set("finalDigest", replay.finalDigest);
    return root.dump();
}

bool parseReplay(const std::string& jsonText, ReplayData& out, std::string& error) {
    json::Value root;
    if (!json::parse(jsonText, root, error)) return false;
    if (!root.isObject()) {
        error = "replay JSON root must be an object";
        return false;
    }
    const json::Value* seedVal = root.find("seed");
    const json::Value* countVal = root.find("playerCount");
    const json::Value* actionsVal = root.find("actions");
    if (!seedVal || !seedVal->isNumber() || !countVal || !countVal->isNumber() || !actionsVal || !actionsVal->isArray()) {
        error = "replay JSON is missing seed / playerCount / actions";
        return false;
    }
    ReplayData data;
    data.version = root["version"].asInt32(1);
    data.seed = seedVal->asU32();
    data.playerCount = countVal->asInt32(5);
    if (data.playerCount < 2 || data.playerCount > 8) {
        error = "replay playerCount out of range";
        return false;
    }
    data.humanSeats = root["humanSeats"].asInt32(1) > 0 ? 1 : 0;
    data.humanHero = root["humanHero"].asString();
    data.deckMode = root["deckMode"].isString() ? deckModeFromKey(root["deckMode"].asString()) : DeckMode::Standard;
    data.expansionMask = static_cast<unsigned>(root["expansionMask"].asInt32(15));
    const int tm = root["timerMode"].asInt32(0);
    data.timerMode = tm == 1 ? TurnTimerMode::Limited : TurnTimerMode::Unlimited;
    data.turnTimeMs = root["turnTimeMs"].asInt32(30000);
    if (data.turnTimeMs <= 0) data.turnTimeMs = 30000;

    const json::Value& seatsVal = root["seats"];
    if (seatsVal.isArray()) {
        for (const json::Value& so : seatsVal.asArray()) {
            if (!so.isObject()) continue;
            ReplaySeat s;
            s.seat = so["seat"].asInt32(static_cast<int>(data.seats.size()));
            s.generalId = so["generalId"].asString();
            s.generalName = so["generalName"].asString();
            s.role = so["role"].asInt32(0);
            s.maxHp = so["maxHp"].asInt32(0);
            data.seats.push_back(std::move(s));
        }
    }
    for (const json::Value& ao : actionsVal->asArray()) {
        if (!ao.isObject()) continue;
        ActionResponse a;
        a.type = responseTypeFromKey(ao["type"].asString());
        a.cardIds = readIntArray(ao, "cardIds");
        a.targetIds = readIntArray(ao, "targetIds");
        a.bottomIds = readIntArray(ao, "bottomIds");
        a.skillId = ao["skillId"].asString();
        a.option = ao["option"].asInt32(-1);
        data.actions.push_back(std::move(a));
    }
    data.finalTick = static_cast<std::uint64_t>(root["finalTick"].asInt(0));
    data.finished = root["finished"].asBool(false);
    data.winnerSide = root["winnerSide"].asInt32(-1);
    data.finalDigest = root["finalDigest"].asString();
    out = std::move(data);
    return true;
}

void captureReplayMeta(ReplayData& replay, const Engine& engine) {
    replay.version = 1;
    const GameConfig& cfg = engine.config();
    replay.seed = cfg.seed;
    replay.playerCount = cfg.playerCount;
    replay.humanSeats = cfg.humanSeats;
    replay.humanHero = cfg.humanHero;
    replay.deckMode = cfg.deckMode;
    replay.expansionMask = cfg.expansionMask;
    replay.timerMode = cfg.timerMode;
    replay.turnTimeMs = cfg.turnTimeMs;
    replay.seats.clear();
    for (int seat = 0; seat < engine.playerCount(); ++seat) {
        const PlayerState& p = engine.player(seat);
        ReplaySeat rs;
        rs.seat = seat;
        rs.generalId = p.generalId;
        rs.generalName = p.general.name;
        rs.role = static_cast<int>(p.role);
        rs.maxHp = p.maxHp;
        replay.seats.push_back(std::move(rs));
    }
    const GameSnapshot snap = engine.snapshot();
    replay.finalTick = snap.tick;
    replay.finished = snap.finished;
    replay.winnerSide = snap.winnerSide;
    replay.finalDigest = snapshotDigest(snap);
}

bool verifyReplaySetup(const ReplayData& replay, const Engine& engine, std::string& error) {
    if (replay.playerCount != engine.playerCount()) {
        error = "replay playerCount does not match engine";
        return false;
    }
    if (replay.deckMode != engine.config().deckMode) {
        error = "replay deckMode does not match engine";
        return false;
    }
    if (replay.expansionMask != engine.config().expansionMask) {
        error = "replay expansionMask does not match engine";
        return false;
    }
    if (!replay.seats.empty()) {
        if (static_cast<int>(replay.seats.size()) != engine.playerCount()) {
            error = "replay seat count does not match engine";
            return false;
        }
        for (int seat = 0; seat < engine.playerCount(); ++seat) {
            const ReplaySeat* recorded = nullptr;
            for (const ReplaySeat& rs : replay.seats) {
                if (rs.seat == seat) recorded = &rs;
            }
            if (!recorded) {
                error = "replay is missing seat " + std::to_string(seat);
                return false;
            }
            const PlayerState& p = engine.player(seat);
            if (recorded->generalId != p.generalId) {
                error = "replay seating mismatch at seat " + std::to_string(seat);
                return false;
            }
            if (recorded->role != static_cast<int>(p.role)) {
                error = "replay role mismatch at seat " + std::to_string(seat);
                return false;
            }
        }
    }
    return true;
}

std::string snapshotDigest(const GameSnapshot& s) {
    std::uint64_t hash = 1469598103934665603ULL;
    appendInt(hash, static_cast<long long>(s.tick));
    appendInt(hash, static_cast<long long>(s.seed));
    appendInt(hash, s.currentPlayer);
    appendInt(hash, static_cast<int>(s.phase));
    appendInt(hash, s.turnNumber);
    appendInt(hash, s.finished ? 1 : 0);
    appendInt(hash, s.winnerSide);
    appendString(hash, s.winnerText);
    appendInt(hash, s.deckCount);
    appendInt(hash, s.discardCount);
    appendString(hash, s.phaseName);
    appendInt(hash, static_cast<long long>(s.players.size()));
    for (const PlayerView& p : s.players) {
        appendInt(hash, p.seat);
        appendString(hash, p.generalId);
        appendInt(hash, static_cast<int>(p.role));
        appendInt(hash, p.hp);
        appendInt(hash, p.maxHp);
        appendInt(hash, p.alive ? 1 : 0);
        appendInt(hash, p.chained ? 1 : 0);
        appendInt(hash, p.drunk ? 1 : 0);
        appendInt(hash, p.turnedOver ? 1 : 0);
        appendInt(hash, static_cast<long long>(p.piles.size()));
        for (const CardPile& pile : p.piles) {
            appendString(hash, pile.name);
            appendInt(hash, pile.faceUp ? 1 : 0);
            appendInt(hash, static_cast<long long>(pile.cardIds.size()));
            for (const std::string& label : pile.labels) appendString(hash, label);
        }
        appendInt(hash, p.handCount);
        for (const Card& c : p.hand) digestCard(hash, c);
        for (const Card& c : p.equips) digestCard(hash, c);
        for (const Card& c : p.judgeZone) digestCard(hash, c);
    }
    for (const Card& c : s.discardTop) digestCard(hash, c);
    for (const Card& c : s.tableCards) digestCard(hash, c);
    for (const Card& c : s.revealedCards) digestCard(hash, c);
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(16);
    for (int shift = 60; shift >= 0; shift -= 4) out.push_back(hex[(hash >> shift) & 0xFULL]);
    return out;
}

bool ReplayDriver::begin(const ReplayData& replay, std::string& error) {
    replay_ = replay;
    cursor_ = 0;
    GameConfig cfg;
    cfg.seed = replay.seed;
    cfg.playerCount = replay.playerCount;
    cfg.humanSeats = replay.humanSeats;
    cfg.humanHero = replay.humanHero;
    cfg.deckMode = replay.deckMode;
    cfg.expansionMask = replay.expansionMask;
    cfg.timerMode = replay.timerMode;
    cfg.turnTimeMs = replay.turnTimeMs;
    for (const ReplaySeat& s : replay.seats) {
        cfg.forcedHeroes.push_back(s.generalId);
        cfg.forcedRoles.push_back(static_cast<Role>(s.role));
    }
    StandardPack pack;
    auto engine = std::make_unique<Engine>(cfg, &pack);
    engine->start();
    std::string verifyError;
    if (!verifyReplaySetup(replay, *engine, verifyError)) {
        error = verifyError;
        engine_.reset();
        return false;
    }
    engine_ = std::move(engine);
    return true;
}

bool ReplayDriver::step() {
    if (!engine_ || engine_->finished() || !engine_->waiting()) return false;
    if (cursor_ >= static_cast<int>(replay_.actions.size())) return false;
    const ActionResponse resp = replay_.actions[static_cast<std::size_t>(cursor_++)];
    engine_->submitResponse(resp);
    return true;
}

bool ReplayDriver::stepToEnd() {
    if (!engine_) return false;
    int guard = 0;
    while (!engine_->finished() && engine_->waiting() && cursor_ < static_cast<int>(replay_.actions.size()) && guard < 500000) {
        ++guard;
        if (!step()) break;
    }
    return engine_->finished();
}

}  // namespace sgs
