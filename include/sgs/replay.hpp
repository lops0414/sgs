#pragma once

#include "sgs/engine.hpp"
#include "sgs/interfaces.hpp"
#include "sgs/types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sgs {

// Event Sourcing replay: the whole game is reproduced by the initial seed plus
// the ordered list of host ActionResponse objects. Hero seating and role
// assignment are stored as well so the replay can be verified before it starts.
struct ReplaySeat {
    int seat = 0;
    std::string generalId;
    std::string generalName;
    int role = 0;
    int maxHp = 0;
};

struct ReplayData {
    int version = 1;
    std::uint32_t seed = 0;
    int playerCount = 5;
    int humanSeats = 1;
    std::string humanHero;
    DeckMode deckMode = DeckMode::Standard;  // 旧录像缺省为旧标准 108 牌
    unsigned expansionMask = 0xFu;            // 扩展武将包位掩码（风/火/林/山）
    TurnTimerMode timerMode = TurnTimerMode::Unlimited;
    int turnTimeMs = 30000;
    std::vector<ReplaySeat> seats;
    std::vector<ActionResponse> actions;
    std::uint64_t finalTick = 0;
    bool finished = false;
    int winnerSide = -1;
    std::string finalDigest;
};

const char* responseTypeKey(ResponseType type) noexcept;
ResponseType responseTypeFromKey(std::string_view key) noexcept;

std::string serializeReplay(const ReplayData& replay);
bool parseReplay(const std::string& json, ReplayData& out, std::string& error);

// Check that an engine's setup (seed + config) matches the recorded seating.
bool verifyReplaySetup(const ReplayData& replay, const Engine& engine, std::string& error);

// Fill ReplayData seats/final info from a finished (or paused) engine.
void captureReplayMeta(ReplayData& replay, const Engine& engine);

// Lightweight deterministic digest of the observable game state.
std::string snapshotDigest(const GameSnapshot& snapshot);

// Replay session helper: drives a fresh engine using recorded responses.
class ReplayDriver {
public:
    bool begin(const ReplayData& replay, std::string& error);
    bool step();                 // submit next recorded response if the engine waits
    bool stepToEnd();            // run all recorded responses
    Engine& engine() { return *engine_; }
    const Engine& engine() const { return *engine_; }
    int cursor() const { return cursor_; }
    int total() const { return static_cast<int>(replay_.actions.size()); }
    bool finished() const { return engine_ && engine_->finished(); }
    bool needsMoreActions() const { return engine_ && engine_->waiting() && cursor_ >= total(); }

private:
    ReplayData replay_;
    std::unique_ptr<Engine> engine_;
    int cursor_ = 0;
};

}  // namespace sgs
