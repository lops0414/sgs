#include "sgs/ai.hpp"
#include "sgs/engine.hpp"
#include "sgs/packs/standard_pack.hpp"
#include "sgs/replay.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace sgs;

namespace {

// ===========================================================================
// Console presentation helpers
// ===========================================================================

const char* eventTag(RenderEventType t) {
    switch (t) {
        case RenderEventType::GameStart: return "开局";
        case RenderEventType::TurnStart: return "回合";
        case RenderEventType::TurnEnd: return "回合结束";
        case RenderEventType::PhaseChange: return "阶段";
        case RenderEventType::Draw: return "摸牌";
        case RenderEventType::Gain: return "获得";
        case RenderEventType::Discard: return "弃牌";
        case RenderEventType::UseCard: return "使用";
        case RenderEventType::RespondCard: return "打出";
        case RenderEventType::Wuxie: return "无懈";
        case RenderEventType::Nullify: return "抵消";
        case RenderEventType::Damage: return "伤害";
        case RenderEventType::Heal: return "回复";
        case RenderEventType::LoseHp: return "失去体力";
        case RenderEventType::Dying: return "濒死";
        case RenderEventType::Saved: return "脱险";
        case RenderEventType::Death: return "阵亡";
        case RenderEventType::Judge: return "判定";
        case RenderEventType::Guicai: return "鬼才";
        case RenderEventType::Equip: return "装备";
        case RenderEventType::Skill: return "技能";
        case RenderEventType::Shuffle: return "洗牌";
        case RenderEventType::GameOver: return "终局";
        case RenderEventType::Error: return "错误";
        case RenderEventType::Info: return "信息";
    }
    return "信息";
}

void printEvent(const RenderEvent& ev) {
    std::cout << "  [" << eventTag(ev.type) << "] " << ev.text << "\n";
}

std::string trimText(std::string text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) text.pop_back();
    std::size_t start = 0;
    while (start < text.size() && text[start] == ' ') ++start;
    return text.substr(start);
}

std::vector<int> parseNumbers(const std::string& line) {
    std::vector<int> out;
    std::string normalized = line;
    for (char& ch : normalized) {
        if (ch == ',' || ch == '\t' || ch == '\r' || ch == ';') ch = ' ';
    }
    std::istringstream iss(normalized);
    int value = 0;
    while (iss >> value) out.push_back(value);
    return out;
}

bool readStdinLine(std::string& line) {
    if (!std::getline(std::cin, line)) return false;
    line = trimText(line);
    return true;
}

std::string roleText(const PlayerView& pv) {
    if (!pv.alive) return "阵亡";
    if (pv.isLord) return "主公";
    if (pv.roleRevealed) return roleName(pv.role);
    return "身份未知";
}

void printSnapshotSummary(const GameSnapshot& snap) {
    std::cout << "---- 第 " << snap.turnNumber << " 回合 · " << snap.phaseName << " · 牌堆 " << snap.deckCount
              << " · 弃牌 " << snap.discardCount << " ----\n";
    for (const PlayerView& pv : snap.players) {
        std::cout << "  " << (pv.isCurrent ? ">" : " ") << " 座位" << pv.seat << " " << pv.generalName << "（"
                  << pv.kingdomName << "）" << roleText(pv) << " 体力 " << pv.hp << "/" << pv.maxHp << " 手牌 "
                  << pv.handCount << " 范围 " << pv.attackRange;
        if (!pv.equips.empty()) {
            std::cout << " 装备:";
            for (const Card& c : pv.equips) std::cout << " " << suitSymbol(c.suit) << rankName(c.rank) << cardTypeName(c.type);
        }
        if (!pv.judgeZone.empty()) {
            std::cout << " 判定:";
            for (const Card& c : pv.judgeZone) std::cout << " " << suitSymbol(c.suit) << rankName(c.rank) << cardTypeName(c.type);
        }
        std::cout << "\n";
    }
}

void printNumberedCards(const Engine& engine, const std::vector<int>& cards) {
    for (std::size_t i = 0; i < cards.size(); ++i) {
        std::cout << "  " << (i + 1) << ": " << engine.cardLabel(cards[static_cast<std::size_t>(i)]) << "\n";
    }
}

bool chooseCardsLoop(const Engine& engine, const std::vector<int>& candidates, int minCount, int maxCount,
                     const std::string& what, std::vector<int>& chosenOut) {
    (void)engine;
    for (;;) {
        std::cout << what << "（输入 " << minCount;
        if (maxCount > minCount) std::cout << "-" << maxCount;
        std::cout << " 张牌的序号，空格分隔，0 取消）: ";
        std::string line;
        if (!readStdinLine(line)) return false;
        if (line == "0" || line.empty()) return false;
        const std::vector<int> nums = parseNumbers(line);
        std::vector<int> out;
        bool ok = !nums.empty() && static_cast<int>(nums.size()) <= maxCount;
        if (ok) {
            for (int num : nums) {
                if (num < 1 || num > static_cast<int>(candidates.size())) {
                    ok = false;
                    break;
                }
                const int id = candidates[static_cast<std::size_t>(num - 1)];
                if (std::find(out.begin(), out.end(), id) != out.end()) {
                    ok = false;
                    break;
                }
                out.push_back(id);
            }
        }
        if (!ok || static_cast<int>(out.size()) < minCount) {
            std::cout << "输入无效，请重试。\n";
            continue;
        }
        chosenOut = out;
        return true;
    }
}

bool chooseTargetsLoop(const GameSnapshot& snap, const std::vector<int>& candidates, int minCount, int maxCount,
                       std::vector<int>& chosenOut) {
    for (;;) {
        std::cout << "选择目标（输入序号，空格分隔，0 取消）: ";
        std::string line;
        if (!readStdinLine(line)) return false;
        if (line == "0" || line.empty()) return false;
        const std::vector<int> nums = parseNumbers(line);
        std::vector<int> out;
        bool ok = !nums.empty() && static_cast<int>(nums.size()) <= maxCount;
        if (ok) {
            for (int num : nums) {
                if (num < 1 || num > static_cast<int>(candidates.size())) {
                    ok = false;
                    break;
                }
                const int seat = candidates[static_cast<std::size_t>(num - 1)];
                if (std::find(out.begin(), out.end(), seat) != out.end()) {
                    ok = false;
                    break;
                }
                out.push_back(seat);
            }
        }
        if (!ok || static_cast<int>(out.size()) < minCount) {
            std::cout << "输入无效，请重试。\n";
            continue;
        }
        bool seatsValid = true;
        for (int seat : out) {
            if (seat < 0 || seat >= static_cast<int>(snap.players.size())) seatsValid = false;
        }
        if (!seatsValid) {
            std::cout << "目标不存在，请重试。\n";
            continue;
        }
        chosenOut = out;
        return true;
    }
}

bool buildOptionResponse(const Engine& engine, const GameSnapshot& snap, const ActionOption& opt,
                         ActionResponse& resp) {
    if (opt.type == ResponseType::PlayCard) {
        resp.type = ResponseType::PlayCard;
        resp.skillId = opt.skillId;
        resp.cardIds = opt.cardIds;
        resp.targetIds = opt.targetIds;
        return true;
    }
    resp.type = ResponseType::UseSkill;
    resp.skillId = opt.skillId;
    resp.cardIds.clear();
    resp.targetIds.clear();
    if (opt.minCards > 0) {
        std::cout << "选择要使用的牌：\n";
        printNumberedCards(engine, opt.cardIds);
        std::vector<int> chosen;
        if (!chooseCardsLoop(engine, opt.cardIds, opt.minCards, opt.maxCards, "选择牌", chosen)) return false;
        resp.cardIds = chosen;
    }
    if (opt.minTargets > 0) {
        std::cout << "选择目标：\n";
        for (std::size_t i = 0; i < opt.targetIds.size(); ++i) {
            const int seat = opt.targetIds[static_cast<std::size_t>(i)];
            if (seat < 0 || seat >= static_cast<int>(snap.players.size())) continue;
            const PlayerView& pv = snap.players[static_cast<std::size_t>(seat)];
            std::cout << "  " << (i + 1) << ": 座位" << pv.seat << " " << pv.generalName << " 体力 " << pv.hp << "/"
                      << pv.maxHp << "\n";
        }
        std::vector<int> chosen;
        if (!chooseTargetsLoop(snap, opt.targetIds, opt.minTargets, opt.maxTargets, chosen)) return false;
        resp.targetIds = chosen;
    }
    return true;
}

bool humanPlayAction(Engine& engine, const ActionRequest& req, ActionResponse& resp) {
    const GameSnapshot snap = engine.snapshot();
    std::vector<int> hand;
    for (const Card& c : snap.players[static_cast<std::size_t>(req.player)].hand) hand.push_back(c.id);
    std::cout << "\n=== 出牌阶段 ===\n你的手牌：\n";
    printNumberedCards(engine, hand);
    for (std::size_t i = 0; i < req.actions.size(); ++i) {
        std::cout << "  a" << (i + 1) << ": " << req.actions[static_cast<std::size_t>(i)].label << "\n";
    }
    for (std::size_t i = 0; i < req.skills.size(); ++i) {
        std::cout << "  s" << (i + 1) << ": " << req.skills[static_cast<std::size_t>(i)].label << "\n";
    }
    std::cout << "  0: 结束出牌阶段\n";
    for (;;) {
        std::cout << "> ";
        std::string line;
        if (!readStdinLine(line)) return false;
        if (line == "0") {
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (line.size() >= 2 && (line[0] == 'a' || line[0] == 'A')) {
            const int idx = std::atoi(line.c_str() + 1);
            if (idx >= 1 && idx <= static_cast<int>(req.actions.size())) {
                if (buildOptionResponse(engine, snap, req.actions[static_cast<std::size_t>(idx - 1)], resp)) return true;
                std::cout << "已取消。\n";
                continue;
            }
        }
        if (line.size() >= 2 && (line[0] == 's' || line[0] == 'S')) {
            const int idx = std::atoi(line.c_str() + 1);
            if (idx >= 1 && idx <= static_cast<int>(req.skills.size())) {
                if (buildOptionResponse(engine, snap, req.skills[static_cast<std::size_t>(idx - 1)], resp)) return true;
                std::cout << "已取消。\n";
                continue;
            }
        }
        std::cout << "无效输入。请输入 0、a<序号> 或 s<序号>。\n";
    }
}

bool humanAskCard(Engine& engine, const ActionRequest& req, ActionResponse& resp) {
    std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
    if (!req.cards.empty()) {
        std::cout << "可用牌：\n";
        printNumberedCards(engine, req.cards);
    }
    for (std::size_t i = 0; i < req.methods.size(); ++i) {
        std::cout << "  m" << (i + 1) << ": " << req.methods[static_cast<std::size_t>(i)].label << "\n";
    }
    if (req.canCancel) std::cout << "  p: 放弃\n";
    for (;;) {
        std::cout << "> ";
        std::string line;
        if (!readStdinLine(line)) return false;
        if (line == "p" || line == "P" || line == "0") {
            if (req.canCancel) {
                resp.type = ResponseType::Pass;
                return true;
            }
            std::cout << "当前不能放弃。\n";
            continue;
        }
        if (line.size() >= 2 && (line[0] == 'm' || line[0] == 'M')) {
            const int idx = std::atoi(line.c_str() + 1);
            if (idx >= 1 && idx <= static_cast<int>(req.methods.size())) {
                resp.type = ResponseType::UseSkill;
                resp.skillId = req.methods[static_cast<std::size_t>(idx - 1)].skillId;
                return true;
            }
            std::cout << "无效方法。\n";
            continue;
        }
        const std::vector<int> nums = parseNumbers(line);
        const int maxPick = req.maxCards > 0 ? req.maxCards : 1;
        if (!nums.empty() && static_cast<int>(nums.size()) <= maxPick) {
            std::vector<int> chosen;
            bool ok = true;
            for (int num : nums) {
                if (num < 1 || num > static_cast<int>(req.cards.size())) {
                    ok = false;
                    break;
                }
                const int id = req.cards[static_cast<std::size_t>(num - 1)];
                if (std::find(chosen.begin(), chosen.end(), id) != chosen.end()) {
                    ok = false;
                    break;
                }
                chosen.push_back(id);
            }
            if (ok && static_cast<int>(chosen.size()) >= std::max(1, req.minCards)) {
                resp.type = ResponseType::RespondCard;
                resp.cardIds = chosen;
                return true;
            }
        }
        std::cout << "输入无效，请重试。\n";
    }
}

bool humanRespond(Engine& engine, const ActionRequest& req, ActionResponse& resp) {
    const GameSnapshot snap = engine.snapshot();
    switch (req.kind) {
        case RequestKind::PlayAction:
            return humanPlayAction(engine, req, resp);
        case RequestKind::AskCard:
        case RequestKind::AskWuxie:
        case RequestKind::ResponsePlay:
            return humanAskCard(engine, req, resp);
        case RequestKind::ChooseOption: {
            std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
            for (std::size_t i = 0; i < req.options.size(); ++i) {
                std::cout << "  " << (i + 1) << ": " << req.options[static_cast<std::size_t>(i)] << "\n";
            }
            if (req.canCancel) std::cout << "  0: 取消\n";
            for (;;) {
                std::cout << "> ";
                std::string line;
                if (!readStdinLine(line)) return false;
                const std::vector<int> nums = parseNumbers(line);
                if (nums.size() == 1) {
                    const int choice = nums[0];
                    if (choice == 0 && req.canCancel) {
                        resp.type = ResponseType::Pass;
                        return true;
                    }
                    if (choice >= 1 && choice <= static_cast<int>(req.options.size())) {
                        resp.type = ResponseType::Choose;
                        resp.option = choice - 1;
                        return true;
                    }
                }
                std::cout << "无效输入。\n";
            }
        }
        case RequestKind::ChooseCards: {
            std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
            printNumberedCards(engine, req.cards);
            for (;;) {
                std::vector<int> chosen;
                if (!chooseCardsLoop(engine, req.cards, req.minCards, req.maxCards, "选择牌", chosen)) {
                    std::cout << "必须完成选择。\n";
                    continue;
                }
                resp.type = ResponseType::Choose;
                resp.cardIds = chosen;
                return true;
            }
        }
        case RequestKind::Discard: {
            std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
            printNumberedCards(engine, req.cards);
            for (;;) {
                std::vector<int> chosen;
                if (!chooseCardsLoop(engine, req.cards, req.minCards, req.maxCards, "弃置牌", chosen)) {
                    std::cout << "必须弃牌。\n";
                    continue;
                }
                resp.type = ResponseType::Discard;
                resp.cardIds = chosen;
                return true;
            }
        }
        case RequestKind::ChooseTarget: {
            std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
            for (std::size_t i = 0; i < req.targets.size(); ++i) {
                const int seat = req.targets[static_cast<std::size_t>(i)];
                if (seat < 0 || seat >= static_cast<int>(snap.players.size())) continue;
                const PlayerView& pv = snap.players[static_cast<std::size_t>(seat)];
                std::cout << "  " << (i + 1) << ": 座位" << pv.seat << " " << pv.generalName << " 体力 " << pv.hp << "/"
                          << pv.maxHp << " 手牌 " << pv.handCount << "\n";
            }
            for (;;) {
                std::vector<int> chosen;
                if (!chooseTargetsLoop(snap, req.targets, req.minTargets, req.maxTargets, chosen)) {
                    std::cout << "必须选择目标。\n";
                    continue;
                }
                resp.type = ResponseType::Choose;
                resp.targetIds = chosen;
                return true;
            }
        }
        case RequestKind::ArrangeTop: {
            std::cout << "\n[" << req.title << "] " << req.prompt << "\n";
            printNumberedCards(engine, req.cards);
            std::cout << "按置顶顺序输入序号（先摸到的在前，空格分隔；直接回车表示全部置底）: ";
            std::string line;
            if (!readStdinLine(line)) return false;
            std::vector<int> topIds;
            bool ok = true;
            if (!line.empty()) {
                const std::vector<int> nums = parseNumbers(line);
                for (int num : nums) {
                    if (num < 1 || num > static_cast<int>(req.cards.size())) {
                        ok = false;
                        break;
                    }
                    const int id = req.cards[static_cast<std::size_t>(num - 1)];
                    if (std::find(topIds.begin(), topIds.end(), id) != topIds.end()) {
                        ok = false;
                        break;
                    }
                    topIds.push_back(id);
                }
            }
            if (!ok) {
                std::cout << "输入无效，本次全部置底。\n";
                topIds.clear();
            }
            std::vector<int> bottomIds;
            for (int id : req.cards) {
                if (std::find(topIds.begin(), topIds.end(), id) == topIds.end()) bottomIds.push_back(id);
            }
            resp.type = ResponseType::Arrange;
            resp.cardIds = topIds;
            resp.bottomIds = bottomIds;
            return true;
        }
    }
    resp.type = ResponseType::Pass;
    return true;
}

int runInteractive(const GameConfig& config) {
    Engine engine(config);
    StandardAI ai;
    engine.start();
    const int human = engine.humanSeat();
    std::cout << "《三国杀》标准版控制台版 —— 你控制座位0（" << (human >= 0 ? "人类玩家" : "全 AI 观战") << "）。\n";
    std::cout << "计时模式：" << (config.timerMode == TurnTimerMode::Limited
                                     ? ("限时 " + std::to_string(config.turnTimeMs) + " 毫秒（宿主侧）")
                                     : std::string("无限时"))
              << "\n";
    for (;;) {
        for (const RenderEvent& ev : engine.drainEvents()) printEvent(ev);
        if (engine.finished()) break;
        if (!engine.waiting()) break;
        const ActionRequest req = *engine.pendingRequest();
        ActionResponse resp;
        resp.requestId = req.requestId;
        if (human >= 0 && req.player == human) {
            printSnapshotSummary(engine.snapshot());
            if (!humanRespond(engine, req, resp)) {
                std::cout << "\n输入结束，退出对局。\n";
                return 0;
            }
        } else {
            const GameSnapshot snap = engine.snapshot();
            resp = ai.decide(snap, req);
            resp.requestId = req.requestId;
        }
        engine.submitResponse(resp);
    }
    for (const RenderEvent& ev : engine.drainEvents()) printEvent(ev);
    const GameSnapshot finalSnap = engine.snapshot();
    std::cout << "\n===== 对局结束：" << finalSnap.winnerText << " =====\n";
    printSnapshotSummary(finalSnap);
    return 0;
}

// ===========================================================================
// Self-test suite
// ===========================================================================

namespace selftest {

int gChecks = 0;
int gFailed = 0;
std::vector<std::string> gFailures;

void checkImpl(bool ok, const std::string& label, const std::string& detail) {
    ++gChecks;
    if (ok) {
        std::cout << "  [PASS] " << label << "\n";
        return;
    }
    ++gFailed;
    std::string line = label + (detail.empty() ? std::string() : (" -- " + detail));
    gFailures.push_back(line);
    std::cout << "  [FAIL] " << line << "\n";
}

void check(bool ok, const std::string& label) {
    checkImpl(ok, label, "");
}

void checkInt(const std::string& label, int actual, int expected) {
    checkImpl(actual == expected, label, "期望 " + std::to_string(expected) + "，实际 " + std::to_string(actual));
}

void checkStr(const std::string& label, const std::string& actual, const std::string& expected) {
    checkImpl(actual == expected, label, "期望 \"" + expected + "\"，实际 \"" + actual + "\"");
}

void section(const char* name) {
    std::cout << "\n== " << name << " ==\n";
}

bool containsId(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::vector<int> sortedIds(std::vector<int> ids) {
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool sameIdSet(const std::vector<int>& a, const std::vector<int>& b) {
    return sortedIds(a) == sortedIds(b);
}

// Pool hands out distinct card ids from buildGameDeck(mode); each test owns
// its own pool so no card can accidentally appear twice in one scenario.
// 默认标准 108 牌（原有回归兼容）；军争测试传入 DeckMode::Military 使用完整 160 牌。
struct Pool {
    std::vector<Card> cards;
    std::vector<bool> used;

    explicit Pool(DeckMode mode = DeckMode::Standard) : cards(buildGameDeck(mode)), used(cards.size(), false) {}

    int takeIf(const std::function<bool(const Card&)>& pred) {
        for (std::size_t i = 0; i < cards.size(); ++i) {
            if (!used[i] && pred(cards[i])) {
                used[i] = true;
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    int take(CardType t) {
        return takeIf([t](const Card& c) { return c.type == t; });
    }
    int take(CardType t, Suit s) {
        return takeIf([t, s](const Card& c) { return c.type == t && c.suit == s; });
    }
    int take(CardType t, Suit s, int rank) {
        return takeIf([t, s, rank](const Card& c) { return c.type == t && c.suit == s && c.rank == rank; });
    }
    std::vector<int> takeMany(CardType t, int count) {
        std::vector<int> out;
        for (int i = 0; i < count; ++i) {
            const int id = take(t);
            if (id >= 0) out.push_back(id);
        }
        return out;
    }
};

ScenarioSeat makeSeat(const std::string& generalId, Role role, int hp, std::vector<int> hand,
                      std::vector<int> equips = {}, std::vector<int> judge = {}) {
    ScenarioSeat s;
    s.generalId = generalId;
    s.role = role;
    s.hp = hp;
    s.hand = std::move(hand);
    s.equips = std::move(equips);
    s.judge = std::move(judge);
    return s;
}

struct DriveResult {
    bool ok = true;
    bool stopped = false;
    int steps = 0;
};

template <typename Handler>
DriveResult drive(Engine& engine, Handler handler, int maxSteps = 4000) {
    DriveResult result;
    while (!engine.finished() && engine.waiting()) {
        if (result.steps >= maxSteps) {
            result.ok = false;
            break;
        }
        const ActionRequest req = *engine.pendingRequest();
        ActionResponse resp;
        resp.requestId = req.requestId;
        if (!handler(req, resp)) {
            result.stopped = true;
            break;
        }
        if (!engine.submitResponse(resp)) {
            result.ok = false;
            break;
        }
        ++result.steps;
    }
    return result;
}

std::vector<int> snapshotHandIds(const GameSnapshot& snap, int seat) {
    std::vector<int> out;
    for (const Card& c : snap.players[static_cast<std::size_t>(seat)].hand) out.push_back(c.id);
    return out;
}

std::vector<int> snapshotEquipIds(const GameSnapshot& snap, int seat) {
    std::vector<int> out;
    for (const Card& c : snap.players[static_cast<std::size_t>(seat)].equips) out.push_back(c.id);
    return out;
}

std::vector<int> snapshotJudgeIds(const GameSnapshot& snap, int seat) {
    std::vector<int> out;
    for (const Card& c : snap.players[static_cast<std::size_t>(seat)].judgeZone) out.push_back(c.id);
    return out;
}

std::vector<int> snapshotDiscardIds(const GameSnapshot& snap) {
    std::vector<int> out;
    for (const Card& c : snap.discardTop) out.push_back(c.id);
    return out;
}

int countEvent(const std::vector<RenderEvent>& events, RenderEventType type) {
    int n = 0;
    for (const RenderEvent& ev : events) {
        if (ev.type == type) ++n;
    }
    return n;
}

int indexOfEvent(const std::vector<RenderEvent>& events, RenderEventType type, int player) {
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (events[i].type == type && (player < 0 || events[i].player == player)) return static_cast<int>(i);
    }
    return -1;
}

bool hasTextContaining(const std::vector<RenderEvent>& events, const std::string& needle) {
    for (const RenderEvent& ev : events) {
        if (ev.text.find(needle) != std::string::npos) return true;
    }
    return false;
}

const ActionOption* findPlayAction(const ActionRequest& req, CardType type, const std::string& skillId,
                                   int cardId = -1) {
    for (const ActionOption& opt : req.actions) {
        if (opt.type != ResponseType::PlayCard) continue;
        if (skillId.empty()) {
            if (!opt.skillId.empty()) continue;
        } else if (opt.skillId != skillId) {
            continue;
        }
        if (skillId.empty() && opt.cardType != static_cast<int>(type)) continue;
        if (cardId >= 0 && (opt.cardIds.size() != 1 || opt.cardIds[0] != cardId)) continue;
        return &opt;
    }
    return nullptr;
}

const ActionOption* findPlayActionTargets(const ActionRequest& req, CardType type, const std::string& skillId,
                                          int cardId, const std::vector<int>& targets) {
    for (const ActionOption& opt : req.actions) {
        if (opt.type != ResponseType::PlayCard) continue;
        if (opt.skillId != skillId) continue;
        if (opt.cardType != static_cast<int>(type)) continue;
        if (opt.cardIds != std::vector<int>{cardId}) continue;
        if (opt.targetIds != targets) continue;
        return &opt;
    }
    return nullptr;
}

void applyOption(const ActionOption& opt, ActionResponse& resp) {
    resp.type = opt.type;
    resp.skillId = opt.skillId;
    resp.cardIds = opt.cardIds;
    resp.targetIds = opt.targetIds;
}

// ---------------------------------------------------------------------------
// 1. 108-card deck
// ---------------------------------------------------------------------------

void testDeck() {
    section("1. 标准版 108 张牌校验（精确花色点数）");
    const std::vector<Card> deck = buildStandardDeck();
    checkInt("总张数 = 108", static_cast<int>(deck.size()), 108);

    bool idsOk = true;
    for (std::size_t i = 0; i < deck.size(); ++i) {
        if (deck[i].id != static_cast<int>(i)) idsOk = false;
        if (deck[i].rank < 1 || deck[i].rank > 13) idsOk = false;
    }
    check(idsOk, "牌 id 连续且点数在 A-K 范围内");

    int suitCount[4] = {0, 0, 0, 0};
    int typeCount[static_cast<int>(CardType::Count)] = {0};
    for (const Card& c : deck) {
        if (static_cast<int>(c.suit) >= 0 && static_cast<int>(c.suit) < 4) ++suitCount[static_cast<int>(c.suit)];
        ++typeCount[static_cast<int>(c.type)];
    }
    checkInt("黑桃张数 = 27", suitCount[0], 27);
    checkInt("红桃张数 = 27", suitCount[1], 27);
    checkInt("梅花张数 = 27", suitCount[2], 27);
    checkInt("方块张数 = 27", suitCount[3], 27);

    auto countCategory = [&deck](CardCategory cat) {
        int n = 0;
        for (const Card& c : deck) {
            if (cardCategory(c.type) == cat) ++n;
        }
        return n;
    };
    checkInt("基本牌 = 53", countCategory(CardCategory::Basic), 53);
    checkInt("锦囊牌 = 31", countCategory(CardCategory::Trick), 31);
    checkInt("延时锦囊 = 5", countCategory(CardCategory::DelayedTrick), 5);
    checkInt("武器 = 10", countCategory(CardCategory::Weapon), 10);
    checkInt("防具 = 3", countCategory(CardCategory::Armor), 3);
    checkInt("进攻坐骑 = 3", countCategory(CardCategory::OffensiveHorse), 3);
    checkInt("防御坐骑 = 3", countCategory(CardCategory::DefensiveHorse), 3);

    checkInt("杀 = 30", typeCount[static_cast<int>(CardType::Sha)], 30);
    checkInt("闪 = 15", typeCount[static_cast<int>(CardType::Shan)], 15);
    checkInt("桃 = 8", typeCount[static_cast<int>(CardType::Tao)], 8);
    checkInt("过河拆桥 = 6", typeCount[static_cast<int>(CardType::GuoHeChaiQiao)], 6);
    checkInt("顺手牵羊 = 5", typeCount[static_cast<int>(CardType::ShunShouQianYang)], 5);
    checkInt("无中生有 = 4", typeCount[static_cast<int>(CardType::WuZhongShengYou)], 4);
    checkInt("决斗 = 3", typeCount[static_cast<int>(CardType::JueDou)], 3);
    checkInt("南蛮入侵 = 3", typeCount[static_cast<int>(CardType::NanManRuQin)], 3);
    checkInt("万箭齐发 = 1", typeCount[static_cast<int>(CardType::WanJianQiFa)], 1);
    checkInt("桃园结义 = 1", typeCount[static_cast<int>(CardType::TaoYuanJieYi)], 1);
    checkInt("五谷丰登 = 2", typeCount[static_cast<int>(CardType::WuGuFengDeng)], 2);
    checkInt("借刀杀人 = 2", typeCount[static_cast<int>(CardType::JieDaoShaRen)], 2);
    checkInt("无懈可击 = 4", typeCount[static_cast<int>(CardType::WuXieKeJi)], 4);
    checkInt("乐不思蜀 = 3", typeCount[static_cast<int>(CardType::LeBuSiShu)], 3);
    checkInt("闪电 = 2", typeCount[static_cast<int>(CardType::ShanDian)], 2);
    checkInt("诸葛连弩 = 2", typeCount[static_cast<int>(CardType::ZhugeLianNu)], 2);
    checkInt("八卦阵 = 2", typeCount[static_cast<int>(CardType::BaGuaZhen)], 2);

    // Full multiset comparison against an independently written canonical table.
    std::vector<std::string> expected;
    expected.reserve(108);
    auto exp = [&expected](Suit s, int rank, CardType t) {
        expected.push_back(std::to_string(static_cast<int>(s)) + ":" + std::to_string(rank) + ":" +
                           std::to_string(static_cast<int>(t)));
    };
    using CT = CardType;
    // Spades
    exp(Suit::Spade, 1, CT::JueDou); exp(Suit::Spade, 1, CT::ShanDian);
    exp(Suit::Spade, 2, CT::CiXiongShuangGuJian); exp(Suit::Spade, 2, CT::BaGuaZhen); exp(Suit::Spade, 2, CT::HanBingJian);
    exp(Suit::Spade, 3, CT::GuoHeChaiQiao); exp(Suit::Spade, 3, CT::ShunShouQianYang);
    exp(Suit::Spade, 4, CT::GuoHeChaiQiao); exp(Suit::Spade, 4, CT::ShunShouQianYang);
    exp(Suit::Spade, 5, CT::QingLongYanYueDao); exp(Suit::Spade, 5, CT::JueYing);
    exp(Suit::Spade, 6, CT::LeBuSiShu); exp(Suit::Spade, 6, CT::QingGangJian);
    exp(Suit::Spade, 7, CT::Sha); exp(Suit::Spade, 7, CT::NanManRuQin);
    exp(Suit::Spade, 8, CT::Sha); exp(Suit::Spade, 8, CT::Sha);
    exp(Suit::Spade, 9, CT::Sha); exp(Suit::Spade, 9, CT::Sha);
    exp(Suit::Spade, 10, CT::Sha); exp(Suit::Spade, 10, CT::Sha);
    exp(Suit::Spade, 11, CT::ShunShouQianYang); exp(Suit::Spade, 11, CT::WuXieKeJi);
    exp(Suit::Spade, 12, CT::GuoHeChaiQiao); exp(Suit::Spade, 12, CT::ZhangBaSheMao);
    exp(Suit::Spade, 13, CT::NanManRuQin); exp(Suit::Spade, 13, CT::DaYuan);
    // Hearts
    exp(Suit::Heart, 1, CT::TaoYuanJieYi); exp(Suit::Heart, 1, CT::WanJianQiFa);
    exp(Suit::Heart, 2, CT::Shan); exp(Suit::Heart, 2, CT::Shan);
    exp(Suit::Heart, 3, CT::Tao); exp(Suit::Heart, 3, CT::WuGuFengDeng);
    exp(Suit::Heart, 4, CT::Tao); exp(Suit::Heart, 4, CT::WuGuFengDeng);
    exp(Suit::Heart, 5, CT::QiLinGong); exp(Suit::Heart, 5, CT::ChiTu);
    exp(Suit::Heart, 6, CT::Tao); exp(Suit::Heart, 6, CT::LeBuSiShu);
    exp(Suit::Heart, 7, CT::Tao); exp(Suit::Heart, 7, CT::WuZhongShengYou);
    exp(Suit::Heart, 8, CT::Tao); exp(Suit::Heart, 8, CT::WuZhongShengYou);
    exp(Suit::Heart, 9, CT::Tao); exp(Suit::Heart, 9, CT::WuZhongShengYou);
    exp(Suit::Heart, 10, CT::Sha); exp(Suit::Heart, 10, CT::Sha);
    exp(Suit::Heart, 11, CT::Sha); exp(Suit::Heart, 11, CT::WuZhongShengYou);
    exp(Suit::Heart, 12, CT::Tao); exp(Suit::Heart, 12, CT::GuoHeChaiQiao); exp(Suit::Heart, 12, CT::ShanDian);
    exp(Suit::Heart, 13, CT::Shan); exp(Suit::Heart, 13, CT::ZhuaHuangFeiDian);
    // Clubs
    exp(Suit::Club, 1, CT::JueDou); exp(Suit::Club, 1, CT::ZhugeLianNu);
    exp(Suit::Club, 2, CT::Sha); exp(Suit::Club, 2, CT::BaGuaZhen); exp(Suit::Club, 2, CT::RenWangDun);
    exp(Suit::Club, 3, CT::Sha); exp(Suit::Club, 3, CT::GuoHeChaiQiao);
    exp(Suit::Club, 4, CT::Sha); exp(Suit::Club, 4, CT::GuoHeChaiQiao);
    exp(Suit::Club, 5, CT::Sha); exp(Suit::Club, 5, CT::DiLu);
    exp(Suit::Club, 6, CT::Sha); exp(Suit::Club, 6, CT::LeBuSiShu);
    exp(Suit::Club, 7, CT::Sha); exp(Suit::Club, 7, CT::NanManRuQin);
    exp(Suit::Club, 8, CT::Sha); exp(Suit::Club, 8, CT::Sha);
    exp(Suit::Club, 9, CT::Sha); exp(Suit::Club, 9, CT::Sha);
    exp(Suit::Club, 10, CT::Sha); exp(Suit::Club, 10, CT::Sha);
    exp(Suit::Club, 11, CT::Sha); exp(Suit::Club, 11, CT::Sha);
    exp(Suit::Club, 12, CT::JieDaoShaRen); exp(Suit::Club, 12, CT::WuXieKeJi);
    exp(Suit::Club, 13, CT::JieDaoShaRen); exp(Suit::Club, 13, CT::WuXieKeJi);
    // Diamonds
    exp(Suit::Diamond, 1, CT::ZhugeLianNu); exp(Suit::Diamond, 1, CT::JueDou);
    exp(Suit::Diamond, 2, CT::Shan); exp(Suit::Diamond, 2, CT::Shan);
    exp(Suit::Diamond, 3, CT::Shan); exp(Suit::Diamond, 3, CT::ShunShouQianYang);
    exp(Suit::Diamond, 4, CT::Shan); exp(Suit::Diamond, 4, CT::ShunShouQianYang);
    exp(Suit::Diamond, 5, CT::Shan); exp(Suit::Diamond, 5, CT::GuanShiFu);
    exp(Suit::Diamond, 6, CT::Sha); exp(Suit::Diamond, 6, CT::Shan);
    exp(Suit::Diamond, 7, CT::Sha); exp(Suit::Diamond, 7, CT::Shan);
    exp(Suit::Diamond, 8, CT::Sha); exp(Suit::Diamond, 8, CT::Shan);
    exp(Suit::Diamond, 9, CT::Sha); exp(Suit::Diamond, 9, CT::Shan);
    exp(Suit::Diamond, 10, CT::Sha); exp(Suit::Diamond, 10, CT::Shan);
    exp(Suit::Diamond, 11, CT::Shan); exp(Suit::Diamond, 11, CT::Shan);
    exp(Suit::Diamond, 12, CT::Tao); exp(Suit::Diamond, 12, CT::FangTianHuaJi); exp(Suit::Diamond, 12, CT::WuXieKeJi);
    exp(Suit::Diamond, 13, CT::Sha); exp(Suit::Diamond, 13, CT::ZiXing);

    std::vector<std::string> actual;
    actual.reserve(deck.size());
    for (const Card& c : deck) {
        actual.push_back(std::to_string(static_cast<int>(c.suit)) + ":" + std::to_string(static_cast<int>(c.rank)) + ":" +
                         std::to_string(static_cast<int>(c.type)));
    }
    std::sort(expected.begin(), expected.end());
    std::sort(actual.begin(), actual.end());
    check(expected == actual, "108 张牌逐张（花色/点数/牌名）与标准牌表完全一致");

    // EX cards present with exact suit & rank.
    auto hasExact = [&deck](CardType t, Suit s, int rank) {
        for (const Card& c : deck) {
            if (c.type == t && c.suit == s && c.rank == rank) return true;
        }
        return false;
    };
    check(hasExact(CardType::HanBingJian, Suit::Spade, 2), "EX 寒冰剑 黑桃2 存在");
    check(hasExact(CardType::ShanDian, Suit::Heart, 12), "EX 闪电 红桃Q 存在");
    check(hasExact(CardType::RenWangDun, Suit::Club, 2), "EX 仁王盾 梅花2 存在");
    check(hasExact(CardType::WuXieKeJi, Suit::Diamond, 12), "EX 无懈可击 方块Q 存在");
}

// ---------------------------------------------------------------------------
// 2. 25 generals
// ---------------------------------------------------------------------------

void testGenerals() {
    section("2. 25 名武将校验（势力/体力/技能齐全）");
    struct ExpGeneral {
        const char* id;
        const char* name;
        Kingdom kingdom;
        Gender gender;
        int maxHp;
        std::vector<const char*> skills;
    };
    const std::vector<ExpGeneral> expected = {
        {"caocao", "曹操", Kingdom::Wei, Gender::Male, 4, {"jianxiong", "hujia"}},
        {"simayi", "司马懿", Kingdom::Wei, Gender::Male, 3, {"fankui", "guicai"}},
        {"xiahoudun", "夏侯惇", Kingdom::Wei, Gender::Male, 4, {"ganglie"}},
        {"zhangliao", "张辽", Kingdom::Wei, Gender::Male, 4, {"tuxi"}},
        {"xuchu", "许褚", Kingdom::Wei, Gender::Male, 4, {"luoyi"}},
        {"guojia", "郭嘉", Kingdom::Wei, Gender::Male, 3, {"tiandu", "yiji"}},
        {"zhenji", "甄姬", Kingdom::Wei, Gender::Female, 3, {"qingguo", "luoshen"}},
        {"liubei", "刘备", Kingdom::Shu, Gender::Male, 4, {"rende", "jijiang"}},
        {"guanyu", "关羽", Kingdom::Shu, Gender::Male, 4, {"wusheng"}},
        {"zhangfei", "张飞", Kingdom::Shu, Gender::Male, 4, {"paoxiao"}},
        {"zhugeliang", "诸葛亮", Kingdom::Shu, Gender::Male, 3, {"guanxing", "kongcheng"}},
        {"zhaoyun", "赵云", Kingdom::Shu, Gender::Male, 4, {"longdan"}},
        {"machao", "马超", Kingdom::Shu, Gender::Male, 4, {"mashu", "tieji"}},
        {"huangyueying", "黄月英", Kingdom::Shu, Gender::Female, 3, {"jizhi", "qicai"}},
        {"sunquan", "孙权", Kingdom::Wu, Gender::Male, 4, {"zhiheng", "jiuyuan"}},
        {"ganning", "甘宁", Kingdom::Wu, Gender::Male, 4, {"qixi"}},
        {"lvmeng", "吕蒙", Kingdom::Wu, Gender::Male, 4, {"keji"}},
        {"huanggai", "黄盖", Kingdom::Wu, Gender::Male, 4, {"kurou"}},
        {"zhouyu", "周瑜", Kingdom::Wu, Gender::Male, 3, {"yingzi", "fanjian"}},
        {"daqiao", "大乔", Kingdom::Wu, Gender::Female, 3, {"guose", "liuli"}},
        {"luxun", "陆逊", Kingdom::Wu, Gender::Male, 3, {"qianxun", "lianying"}},
        {"sunshangxiang", "孙尚香", Kingdom::Wu, Gender::Female, 3, {"jieyin", "xiaoji"}},
        {"huatuo", "华佗", Kingdom::Qun, Gender::Male, 3, {"jijiu", "qingnang"}},
        {"lvbu", "吕布", Kingdom::Qun, Gender::Male, 4, {"wushuang"}},
        {"diaochan", "貂蝉", Kingdom::Qun, Gender::Female, 3, {"lijian", "biyue"}},
    };
    checkInt("武将表条目 = 25", static_cast<int>(expected.size()), 25);

    int kingdomCount[4] = {0, 0, 0, 0};
    for (const ExpGeneral& eg : expected) {
        ++kingdomCount[static_cast<int>(eg.kingdom)];
        GameConfig cfg;
        cfg.seed = 7;
        Engine engine(cfg);
        ScenarioSetup setup;
        ScenarioSeat seat;
        seat.generalId = eg.id;
        seat.role = Role::Rebel;
        setup.seats.push_back(seat);
        setup.firstSeat = 0;
        const bool began = engine.beginScenario(setup);
        check(began, std::string("场景可加载武将 ") + eg.id);
        if (!began) continue;
        const GameSnapshot snap = engine.snapshot();
        if (snap.players.empty()) {
            check(false, std::string("快照包含武将 ") + eg.id);
            continue;
        }
        const PlayerView& v = snap.players[0];
        const bool fieldsOk = v.generalId == eg.id && v.generalName == eg.name && v.kingdom == eg.kingdom &&
                              v.gender == eg.gender && v.maxHp == eg.maxHp && v.hp == eg.maxHp && !v.title.empty();
        checkImpl(fieldsOk, std::string("武将属性 ") + eg.id + "（" + eg.name + "）",
                  "势力/性别/体力/称号不符: " + v.generalName + "/" + v.kingdomName + "/" + std::to_string(v.maxHp));
        std::vector<std::string> wantSkills(eg.skills.begin(), eg.skills.end());
        checkImpl(v.skillIds == wantSkills, std::string("武将技能列表 ") + eg.id,
                  "期望 " + std::to_string(wantSkills.size()) + " 个技能");
        bool namesOk = v.skillNames.size() == v.skillIds.size();
        for (std::size_t i = 0; i < v.skillIds.size(); ++i) {
            const std::string sn = engine.skillName(v.skillIds[i]);
            if (sn.empty() || sn == v.skillIds[i]) namesOk = false;
        }
        check(namesOk, std::string("技能均已注册且有名 ") + eg.id);
    }
    checkInt("魏势力武将 = 7", kingdomCount[0], 7);
    checkInt("蜀势力武将 = 7", kingdomCount[1], 7);
    checkInt("吴势力武将 = 8", kingdomCount[2], 8);
    checkInt("群势力武将 = 3", kingdomCount[3], 3);

    Engine probe(GameConfig{});
    checkInt("引擎默认注册武将数 = 57（标准25 + 风火林山32）", static_cast<int>(probe.generalIds().size()), 57);
    checkInt("引擎默认注册武将名数 = 57", static_cast<int>(probe.generalNames().size()), 57);
    check(probe.findSeatByGeneral("caocao") == -1, "未开局时按武将查找座位返回 -1");

    const char* lordIds[3] = {"caocao", "liubei", "sunquan"};
    const char* lordSkills[3] = {"hujia", "jijiang", "jiuyuan"};
    for (int i = 0; i < 3; ++i) {
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat(lordIds[i], Role::Lord, -1, {}));
        Engine engine(GameConfig{});
        const bool began = engine.beginScenario(setup);
        check(began && engine.findSeatByGeneral(lordIds[i]) == 0, std::string("主公武将可查找 ") + lordIds[i]);
        check(engine.hasSkill(0, lordSkills[i]), std::string("主公技已装备 ") + lordSkills[i]);
    }
}

// ---------------------------------------------------------------------------
// 3. Nested resolution + dying rescue
// ---------------------------------------------------------------------------

void testNestedDying() {
    section("3. 嵌套结算 + 濒死求桃（南蛮入侵 → 濒死 → 桃救援 → 继续结算）");
    Pool pool;
    const int nanman = pool.take(CardType::NanManRuQin);
    const int tao1 = pool.take(CardType::Tao);
    const int tao2 = pool.take(CardType::Tao);
    const int shan1 = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);

    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("caocao", Role::Lord, 2, {nanman, tao1}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 1, {shan1}));
    setup.seats.push_back(makeSeat("guanyu", Role::Loyalist, 1, {tao2}));
    setup.deck = deck;
    setup.firstSeat = 0;

    Engine engine(GameConfig{});
    const bool began = engine.beginScenario(setup);
    check(began, "场景可加载");
    if (!began) return;

    int nanmanPlayed = 0;
    int savesRequested = 0;
    int saveSeat1By = -1;
    int saveSeat2By = -1;
    int savedCardFor1 = -1;
    int savedCardFor2 = -1;

    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction) {
            if (req.player == 0) {
                if (nanmanPlayed == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "");
                    check(opt != nullptr, "出牌阶段列出南蛮入侵");
                    if (opt == nullptr) return false;
                    check(opt->targetIds.empty(), "南蛮入侵为群体目标（由引擎自动展开）");
                    applyOption(*opt, resp);
                    ++nanmanPlayed;
                    return true;
                }
                resp.type = ResponseType::EndPlay;
                return true;
            }
            return false;  // stop at seat 1 play phase
        }
        if (req.kind == RequestKind::AskCard && (req.purpose == "tao_save" || req.purpose == "tao_self")) {
            ++savesRequested;
            check(!req.cards.empty(), "求桃请求含有可用的【桃】");
            if (req.cards.empty()) return false;
            // 濒死求桃从当前回合角色 seat0（曹操）开始按逆时针依次询问：
            // 张飞濒死时先轮到曹操，曹操选择不出桃；随后轮到关羽用桃救张飞。
            // 关羽濒死时再次从当前回合角色曹操开始，曹操出桃救关羽。
            if (req.target == 1 && req.player == 0) {
                resp.type = ResponseType::Pass;
                return true;
            }
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {req.cards[0]};
            if (req.target == 1 && req.player == 2) {
                saveSeat1By = req.player;
                savedCardFor1 = req.cards[0];
            } else if (req.target == 2 && req.player == 0) {
                saveSeat2By = req.player;
                savedCardFor2 = req.cards[0];
            }
            return true;
        }
        check(false, "未预期的请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" + req.purpose);
        return false;
    });

    check(dr.ok && dr.stopped, "流程按预期停在其他角色出牌阶段");
    checkInt("南蛮入侵已使用一次", nanmanPlayed, 1);
    checkInt("求桃询问次数 = 3（先问当前回合角色 seat0 是否救张飞，其放弃；再问 seat2 关羽）", savesRequested, 3);
    checkInt("张飞濒死时 seat0 放弃后由 seat2（关羽）救", saveSeat1By, 2);
    checkInt("关羽濒死时由当前回合角色 seat0（曹操）优先救", saveSeat2By, 0);
    check(savedCardFor1 == tao2, "seat2 关羽打出的是自己的桃");
    check(savedCardFor2 == tao1, "seat0 曹操打出的是自己的桃");

    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("濒死事件 = 2", countEvent(events, RenderEventType::Dying), 2);
    checkInt("脱险事件 = 2", countEvent(events, RenderEventType::Saved), 2);
    checkInt("伤害事件 = 2", countEvent(events, RenderEventType::Damage), 2);
    const int dying1 = indexOfEvent(events, RenderEventType::Dying, 1);
    const int saved1 = indexOfEvent(events, RenderEventType::Saved, 1);
    int damage2 = -1;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (events[i].type == RenderEventType::Damage && events[i].target == 2) {
            damage2 = static_cast<int>(i);
            break;
        }
    }
    const int dying2 = indexOfEvent(events, RenderEventType::Dying, 2);
    const int saved2 = indexOfEvent(events, RenderEventType::Saved, 2);
    check(dying1 >= 0 && saved1 > dying1, "张飞：濒死 → 被桃救回（嵌套在伤害结算内）");
    check(damage2 > saved1, "张飞脱险后，南蛮入侵继续结算下一个目标");
    check(dying2 > damage2 && saved2 > dying2, "关羽：濒死 → 被桃救回");

    checkInt("曹操体力保持 2", snap.players[0].hp, 2);
    checkInt("张飞体力回到 1", snap.players[1].hp, 1);
    checkInt("关羽体力回到 1", snap.players[2].hp, 1);
    check(snap.players[0].alive && snap.players[1].alive && snap.players[2].alive, "三人均存活");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "曹操手牌 = 摸到的两张（南蛮与桃已用掉）");
    check(sameIdSet(snapshotHandIds(snap, 1), {shan1, deck[2], deck[3]}), "张飞手牌 = 原闪 + 摸牌两张");
    check(snapshotHandIds(snap, 2).empty(), "关羽手牌已空");
    checkInt("弃牌堆张数 = 3", snap.discardCount, 3);
    check(sameIdSet(snapshotDiscardIds(snap), {nanman, tao1, tao2}), "弃牌堆 = 南蛮 + 两张桃");
    checkInt("当前回合角色 = 1", snap.currentPlayer, 1);
    checkInt("回合数 = 2", snap.turnNumber, 2);
    check(snap.phase == Phase::Play, "停在张飞出牌阶段");
}

// ---------------------------------------------------------------------------
// 4. Wuxie counter-chain
// ---------------------------------------------------------------------------

void testWuxie(bool threeLevel) {
    section(threeLevel ? "4a. 无懈可击套无懈可击（三层：最终无中生有被抵消）"
                       : "4b. 无懈可击套无懈可击（两层：最终无中生有生效）");
    Pool pool;
    const int wuzhong = pool.take(CardType::WuZhongShengYou);
    const int wA = pool.take(CardType::WuXieKeJi);
    const int wB = pool.take(CardType::WuXieKeJi);
    const int wC = pool.take(CardType::WuXieKeJi);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);

    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {wuzhong, wA}));
    if (threeLevel) {
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {wB, wC}));
    } else {
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {wB}));
    }
    setup.deck = deck;
    setup.firstSeat = 0;

    Engine engine(GameConfig{});
    const bool began = engine.beginScenario(setup);
    check(began, "场景可加载");
    if (!began) return;

    int wuzhongPlayed = 0;
    int wuxiePlays = 0;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction) {
            if (req.player == 0) {
                if (wuzhongPlayed == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::WuZhongShengYou, "");
                    check(opt != nullptr, "出牌阶段列出无中生有");
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++wuzhongPlayed;
                    return true;
                }
                resp.type = ResponseType::EndPlay;
                return true;
            }
            return false;  // stop at seat 1 play phase
        }
        if (req.kind == RequestKind::AskWuxie) {
            if (req.player == 0 && req.depth == 1) {
                check(containsId(req.cards, wA), "座位0 的无懈 A 可用");
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {wA};
                ++wuxiePlays;
                return true;
            }
            if (req.player == 1) {
                check(!req.cards.empty(), "座位1 有无懈可击可打出");
                if (req.cards.empty()) return false;
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {req.cards[0]};
                ++wuxiePlays;
                return true;
            }
            resp.type = ResponseType::Pass;
            return true;
        }
        check(false, "无懈测试未预期请求");
        return false;
    });

    check(dr.ok && dr.stopped, "流程正常停止");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("无懈可击实际打出次数", wuxiePlays, threeLevel ? 3 : 2);
    checkInt("Wuxie 事件数", countEvent(events, RenderEventType::Wuxie), threeLevel ? 3 : 2);
    checkInt("Nullify 抵消事件数", countEvent(events, RenderEventType::Nullify), threeLevel ? 1 : 0);

    bool depthOk = true;
    int expectedDepth = 1;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::Wuxie) {
            if (ev.value != expectedDepth) depthOk = false;
            ++expectedDepth;
        }
    }
    check(depthOk, threeLevel ? "无懈嵌套层数依次为 1,2,3" : "无懈嵌套层数依次为 1,2");

    if (threeLevel) {
        check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "三层套娃后无中生有被抵消：座位0 未摸牌");
        check(sameIdSet(snapshotHandIds(snap, 1), {deck[2], deck[3]}), "座位1 的两张无懈用尽（手牌仅剩摸牌）");
        checkInt("弃牌堆 = 无中生有 + 三张无懈", snap.discardCount, 4);
        check(sameIdSet(snapshotDiscardIds(snap), {wuzhong, wA, wB, wC}), "四张牌均进入弃牌堆");
    } else {
        check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1], deck[2], deck[3]}),
              "两层套娃后无中生有生效：座位0 摸两张");
        check(sameIdSet(snapshotHandIds(snap, 1), {deck[4], deck[5]}), "座位1 打出无懈后手牌仅剩摸牌");
        checkInt("弃牌堆 = 无中生有 + 两张无懈", snap.discardCount, 3);
        check(sameIdSet(snapshotDiscardIds(snap), {wuzhong, wA, wB}), "三张牌进入弃牌堆");
    }
}

// ---------------------------------------------------------------------------
// 5. Guicai + Tiandu
// ---------------------------------------------------------------------------

void testGuicaiTiandu(bool simaYiPlays) {
    section(simaYiPlays ? "5a. 鬼才改判 + 天妒（司马懿改判为红桃，郭嘉获得判定牌，乐不思蜀失效）"
                        : "5b. 鬼才不发动（乐不思蜀判定为黑色，跳过出牌阶段）");
    Pool pool;
    const int leb = pool.take(CardType::LeBuSiShu, Suit::Spade);
    const int blackJudge = pool.take(CardType::GuoHeChaiQiao, Suit::Spade, 3);
    const int heartCard = pool.take(CardType::Tao, Suit::Heart, 3);
    const int g1 = pool.take(CardType::Shan);
    const int g2 = pool.take(CardType::Shan);
    const int s1 = pool.take(CardType::Shan);
    const int s2 = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);

    check(leb >= 0 && blackJudge >= 0 && heartCard >= 0, "关键牌可用");
    check(isRed(pool.cards[static_cast<std::size_t>(heartCard)].suit), "鬼才替换牌为红桃");
    check(!isRed(pool.cards[static_cast<std::size_t>(blackJudge)].suit), "初始判定牌为黑色");

    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guojia", Role::Lord, 3, {g1, g2}, {}, {leb}));
    setup.seats.push_back(makeSeat("simayi", Role::Rebel, 3, {heartCard, s1, s2}));
    setup.deck.clear();
    setup.deck.push_back(blackJudge);
    for (int id : deck) setup.deck.push_back(id);
    setup.firstSeat = 0;

    Engine engine(GameConfig{});
    const bool began = engine.beginScenario(setup);
    check(began, "场景可加载");
    if (!began) return;

    int guicaiRequests = 0;
    bool guicaiFieldsOk = false;
    bool playedHeart = false;
    bool stoppedAtPlay = false;
    bool stoppedAtDiscard = false;

    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::AskCard && req.purpose == "guicai") {
            ++guicaiRequests;
            guicaiFieldsOk = req.player == 1 && req.title == "鬼才" && req.context == "乐不思蜀" &&
                             req.cardId == blackJudge && containsId(req.cards, heartCard) && req.canCancel;
            resp.type = ResponseType::Pass;
            if (simaYiPlays) {
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {heartCard};
                playedHeart = true;
            }
            return true;
        }
        if (req.kind == RequestKind::PlayAction) {
            if (simaYiPlays) stoppedAtPlay = true;
            else check(false, "乐不思蜀判定为黑色时不应进入出牌阶段");
            return false;
        }
        if (req.kind == RequestKind::Discard) {
            if (!simaYiPlays) stoppedAtDiscard = true;
            return false;
        }
        check(false, "鬼才测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });

    check(dr.ok, "流程执行无错误");
    checkInt("鬼才询问次数 = 1", guicaiRequests, 1);
    check(guicaiFieldsOk, "鬼才请求携带判定牌/判定原因/候选手牌");

    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("判定牌亮出事件 = 1", countEvent(events, RenderEventType::Judge), 1);
    check(snap.players[0].judgeZone.empty(), "郭嘉判定区已清空（乐不思蜀进入弃牌堆）");

    if (simaYiPlays) {
        check(playedHeart, "司马懿打出一张手牌改判");
        checkInt("鬼才事件 = 1", countEvent(events, RenderEventType::Guicai), 1);
        check(stoppedAtPlay, "乐不思蜀判定改为红桃，正常进入出牌阶段");
        check(!hasTextContaining(events, "跳过出牌阶段"), "未触发跳过出牌阶段");
        check(sameIdSet(snapshotHandIds(snap, 0), {g1, g2, heartCard, deck[0], deck[1]}),
              "天妒：郭嘉获得改判后的红桃判定牌");
        check(sameIdSet(snapshotHandIds(snap, 1), {s1, s2}), "司马懿失去用于鬼才的手牌");
        check(sameIdSet(snapshotDiscardIds(snap), {blackJudge, leb}), "弃牌堆 = 被替换的判定牌 + 乐不思蜀");
        checkInt("当前阶段为出牌阶段", static_cast<int>(snap.phase), static_cast<int>(Phase::Play));
    } else {
        check(!playedHeart, "司马懿放弃鬼才");
        checkInt("鬼才事件 = 0", countEvent(events, RenderEventType::Guicai), 0);
        check(stoppedAtDiscard, "乐不思蜀判定为黑色，跳过出牌阶段直接进入弃牌阶段");
        check(hasTextContaining(events, "跳过出牌阶段"), "日志包含跳过出牌阶段");
        check(sameIdSet(snapshotHandIds(snap, 0), {g1, g2, blackJudge, deck[0], deck[1]}),
              "天妒：郭嘉获得黑色判定牌");
        check(sameIdSet(snapshotHandIds(snap, 1), {heartCard, s1, s2}), "司马懿手牌未变");
        check(sameIdSet(snapshotDiscardIds(snap), {leb}), "判定牌被天妒获得，弃牌堆仅乐不思蜀");
    }
}

// ---------------------------------------------------------------------------
// 6. View-as skills and equipment
// ---------------------------------------------------------------------------

void testWusheng() {
    section("6a. 转化技：武圣（红色牌当杀使用）");
    Pool pool;
    const int redCard = pool.take(CardType::WuGuFengDeng, Suit::Heart);
    const int filler = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {redCard, filler}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool optionOk = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "wusheng", redCard);
                if (opt == nullptr) {
                    check(false, "武圣选项存在");
                    return false;
                }
                optionOk = opt->cardType == static_cast<int>(CardType::Sha) && opt->targetIds.size() == 1 &&
                           opt->targetIds[0] == 1;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "武圣测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(played && optionOk, "武圣选项：红色锦囊当【杀】指定 seat1");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞受到 1 点伤害", snap.players[1].hp, 3);
    bool useCardOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::UseCard && ev.skillId == "wusheng" && ev.cardId == redCard &&
            ev.cardType == static_cast<int>(CardType::Sha)) {
            useCardOk = true;
        }
    }
    check(useCardOk, "UseCard 事件标注 wusheng 技能与实体牌");
    check(!containsId(snapshotHandIds(snap, 0), redCard), "红色牌已离开手牌");
    check(containsId(snapshotDiscardIds(snap), redCard), "红色牌进入弃牌堆");
}

void testLongdanResponse() {
    section("6b. 转化技：龙胆（闪当杀 / 杀当闪响应）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int sha2 = pool.take(CardType::Sha);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("zhaoyun", Role::Rebel, 4, {sha2}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool responseSeen = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) {
                    check(false, "出牌阶段列出杀");
                    return false;
                }
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.requiredCard == static_cast<int>(CardType::Shan)) {
            check(containsId(req.cards, sha2), "龙胆：手牌【杀】出现在【闪】候选列表中");
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {sha2};
            responseSeen = true;
            return true;
        }
        check(false, "龙胆测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(responseSeen, "赵云以龙胆打出杀当闪");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("赵云未受伤", snap.players[1].hp, 4);
    bool longdanOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::RespondCard && ev.player == 1 && ev.skillId == "longdan" && ev.cardId == sha2) {
            longdanOk = true;
        }
    }
    check(longdanOk, "RespondCard 事件标注 longdan");
    checkInt("无伤害事件", countEvent(events, RenderEventType::Damage), 0);
    check(sameIdSet(snapshotDiscardIds(snap), {sha, sha2}), "两张杀均进入弃牌堆");
}

void testRenwangQinggang() {
    section("6c. 防具：仁王盾（黑色杀无效）与青釭剑（无视防具）");
    {
        Pool pool;
        const int blackSha = pool.takeIf([](const Card& c) { return c.type == CardType::Sha && isBlack(c.suit); });
        const int renwang = pool.take(CardType::RenWangDun);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {blackSha}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {renwang}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, "场景可加载");
            return;
        }
        int phase = 0;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Sha, "", blackSha);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++phase;
                    return true;
                }
                resp.type = ResponseType::EndPlay;
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            check(false, "仁王盾测试未预期请求");
            return false;
        });
        check(dr.ok && dr.stopped, "仁王盾场景正常停止");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        checkInt("仁王盾：张飞未受伤", snap.players[1].hp, 4);
        checkInt("仁王盾：Nullify 事件 = 1", countEvent(events, RenderEventType::Nullify), 1);
        checkInt("仁王盾：无伤害事件", countEvent(events, RenderEventType::Damage), 0);
        check(hasTextContaining(events, "仁王盾"), "日志包含仁王盾生效");
    }
    {
        Pool pool;
        const int blackSha = pool.takeIf([](const Card& c) { return c.type == CardType::Sha && isBlack(c.suit); });
        const int renwang = pool.take(CardType::RenWangDun);
        const int qinggang = pool.take(CardType::QingGangJian);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {blackSha}, {qinggang}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {renwang}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, "场景可加载");
            return;
        }
        int phase = 0;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Sha, "", blackSha);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++phase;
                    return true;
                }
                resp.type = ResponseType::EndPlay;
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            check(false, "青釭剑测试未预期请求");
            return false;
        });
        check(dr.ok && dr.stopped, "青釭剑场景正常停止");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        checkInt("青釭剑无视仁王盾：张飞受到 1 点伤害", snap.players[1].hp, 3);
        checkInt("青釭剑：无 Nullify 事件", countEvent(events, RenderEventType::Nullify), 0);
        checkInt("青釭剑：伤害事件 = 1", countEvent(events, RenderEventType::Damage), 1);
    }
}

void testBagua(bool redJudge) {
    section(redJudge ? "6d. 防具：八卦阵判定红色视为闪" : "6e. 防具：八卦阵判定黑色则未闪避");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int bagua = pool.take(CardType::BaGuaZhen);
    const int red = pool.take(CardType::Tao, Suit::Heart);
    const int black = pool.take(CardType::GuoHeChaiQiao, Suit::Spade);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 5);
    const int judgeCard = redJudge ? red : black;

    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {bagua}));
    setup.deck.clear();
    setup.deck.push_back(deck[0]);
    setup.deck.push_back(deck[1]);
    setup.deck.push_back(judgeCard);
    for (std::size_t i = 2; i < deck.size(); ++i) setup.deck.push_back(deck[i]);

    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool baguaMethodSeen = false;
    bool baguaUsed = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1) {
            for (const ActionOption& m : req.methods) {
                if (m.skillId == "bagua") {
                    baguaMethodSeen = true;
                    resp.type = ResponseType::UseSkill;
                    resp.skillId = "bagua";
                    baguaUsed = true;
                    return true;
                }
            }
            resp.type = ResponseType::Pass;
            return true;
        }
        check(false, "八卦阵测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(baguaMethodSeen && baguaUsed, "询问闪时提供八卦阵方法");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt(redJudge ? "八卦阵判定红色：张飞未受伤" : "八卦阵判定黑色：张飞受到 1 点伤害", snap.players[1].hp,
             redJudge ? 4 : 3);
    checkInt("八卦阵判定事件 = 1", countEvent(events, RenderEventType::Judge), 1);
    bool judgeCardOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::Judge && ev.cardId == judgeCard) judgeCardOk = true;
    }
    check(judgeCardOk, "八卦阵判定牌为牌堆顶预置牌");
    check(containsId(snapshotDiscardIds(snap), judgeCard), "判定牌进入弃牌堆");
    check(containsId(snapshotEquipIds(snap, 1), bagua), "八卦阵仍在装备区");
}

void testZhuge() {
    section("6f. 武器：诸葛连弩（出牌阶段可连续使用多张杀）");
    Pool pool;
    const int zhuge = pool.take(CardType::ZhugeLianNu);
    const int sha1 = pool.take(CardType::Sha);
    const int sha2 = pool.take(CardType::Sha);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha1, sha2}, {zhuge}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int shaPlays = 0;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            for (const ActionOption& opt : req.actions) {
                if (opt.type == ResponseType::PlayCard && opt.skillId.empty() &&
                    opt.cardType == static_cast<int>(CardType::Sha)) {
                    applyOption(opt, resp);
                    ++shaPlays;
                    return true;
                }
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "诸葛连弩测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    checkInt("连续使用杀次数 = 2", shaPlays, 2);
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞受到 2 点伤害", snap.players[1].hp, 2);
    checkInt("UseCard 事件 = 2", countEvent(events, RenderEventType::UseCard), 2);
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "两张杀手牌均已打出，手牌仅剩摸牌");
}

void testQinglong() {
    section("6g. 武器：青龙偃月刀（杀被闪后追杀同一目标）");
    Pool pool;
    const int qinglong = pool.take(CardType::QingLongYanYueDao);
    const int sha1 = pool.take(CardType::Sha);
    const int sha2 = pool.take(CardType::Sha);
    const int shan = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha1, sha2}, {qinglong}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {shan}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool followUpAsked = false;
    bool killedByFollowUp = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha1);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {shan};
            return true;
        }
        if (req.kind == RequestKind::ChooseOption && req.skillId == "qinglong") {
            check(!req.options.empty() && req.options[0] == "发动", "青龙偃月刀询问是否发动");
            resp.type = ResponseType::Choose;
            resp.option = 0;
            return true;
        }
        if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "qinglong_sha") {
            followUpAsked = true;
            check(containsId(req.cards, sha2), "追杀候选含第二张杀");
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {sha2};
            killedByFollowUp = true;
            return true;
        }
        check(false, "青龙偃月刀测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(followUpAsked && killedByFollowUp, "青龙偃月刀追杀请求发出并打出第二张杀");
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞被追杀受到 1 点伤害", snap.players[1].hp, 3);
    check(sameIdSet(snapshotDiscardIds(snap), {sha1, shan, sha2}), "两张杀与闪均进入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "关羽手牌仅剩摸到的两张");
}

void testGuanshi() {
    section("6h. 武器：贯石斧（弃两张牌令被闪的杀依然造成伤害）");
    Pool pool;
    const int guanshi = pool.take(CardType::GuanShiFu);
    const int sha = pool.take(CardType::Sha);
    const int c1 = pool.take(CardType::Shan);
    const int c2 = pool.take(CardType::Shan);
    const int shan = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha, c1, c2}, {guanshi}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {shan}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool costPaid = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {shan};
            return true;
        }
        if (req.kind == RequestKind::ChooseOption && req.skillId == "guanshi") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            return true;
        }
        if (req.kind == RequestKind::Discard && req.purpose == "guanshi_cost") {
            check(req.player == 0 && req.minCards == 2, "贯石斧要求弃两张牌");
            resp.type = ResponseType::Discard;
            resp.cardIds = {c1, c2};
            costPaid = true;
            return true;
        }
        check(false, "贯石斧测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(costPaid, "支付弃两张牌代价");
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞仍受到 1 点伤害", snap.players[1].hp, 3);
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "关羽手牌仅剩摸牌");
    check(containsId(snapshotEquipIds(snap, 0), guanshi), "贯石斧仍在装备区");
    check(sameIdSet(snapshotDiscardIds(snap), {sha, shan, c1, c2}), "杀/闪/两张代价牌均进入弃牌堆");
}

void testZhangba() {
    section("6i. 武器：丈八蛇矛（两张手牌当杀使用）");
    Pool pool;
    const int zhangba = pool.take(CardType::ZhangBaSheMao);
    const int f1 = pool.take(CardType::Shan);
    const int f2 = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {f1, f2}, {zhangba}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool zhangbaListed = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                for (const ActionOption& sk : req.skills) {
                    if (sk.skillId == "zhangba") zhangbaListed = true;
                }
                if (!zhangbaListed) {
                    check(false, "出牌阶段列出丈八蛇矛");
                    return false;
                }
                resp.type = ResponseType::UseSkill;
                resp.skillId = "zhangba";
                resp.cardIds = {f1, f2};
                resp.targetIds = {1};
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "丈八蛇矛测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(zhangbaListed, "丈八技能按钮已列出");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞受到 1 点伤害", snap.players[1].hp, 3);
    bool zhangbaUseOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::UseCard && ev.skillId == "zhangba" && ev.target == 1) zhangbaUseOk = true;
    }
    check(zhangbaUseOk, "UseCard 事件标注 zhangba");
    check(sameIdSet(snapshotDiscardIds(snap), {f1, f2}), "两张实体牌进入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "关羽手牌仅剩摸牌");
}

void testHanbing() {
    section("6j. 武器：寒冰剑（防止伤害，改为弃置目标两张牌）");
    Pool pool;
    const int hanbing = pool.take(CardType::HanBingJian);
    const int sha = pool.take(CardType::Sha);
    const int h1 = pool.take(CardType::Shan);
    const int h2 = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}, {hanbing}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {h1, h2}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool hanbingUsed = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
            resp.type = ResponseType::Pass;
            return true;
        }
        if (req.kind == RequestKind::ChooseOption && req.skillId == "hanbing") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            hanbingUsed = true;
            return true;
        }
        check(false, "寒冰剑测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(hanbingUsed, "寒冰剑询问并选择发动");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞体力未变（伤害被防止）", snap.players[1].hp, 4);
    checkInt("无伤害事件", countEvent(events, RenderEventType::Damage), 0);
    check(sameIdSet(snapshotHandIds(snap, 1), {deck[2], deck[3]}),
          "张飞两张手牌被弃置，停在其出牌阶段时仅剩摸牌");
    check(sameIdSet(snapshotDiscardIds(snap), {sha, h1, h2}), "杀与两张手牌进入弃牌堆");
}

void testQilin() {
    section("6k. 武器：麒麟弓（造成伤害时弃置目标坐骑）");
    Pool pool;
    const int qilin = pool.take(CardType::QiLinGong);
    const int sha = pool.take(CardType::Sha);
    const int horse = pool.take(CardType::ChiTu);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}, {qilin}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {horse}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool qilinUsed = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseOption && req.skillId == "qilin") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            qilinUsed = true;
            return true;
        }
        check(false, "麒麟弓测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(qilinUsed, "麒麟弓询问并发动");
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞受到 1 点伤害", snap.players[1].hp, 3);
    check(snapshotEquipIds(snap, 1).empty(), "张飞的坐骑被弃置");
    check(containsId(snapshotDiscardIds(snap), horse), "坐骑进入弃牌堆");
}

void testWugu() {
    section("6k2. 锦囊：五谷丰登（亮出等量牌，逐人选择获得）");
    Pool pool;
    const int wugu = pool.take(CardType::WuGuFengDeng);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {wugu}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool pick0Ok = false;
    bool pick1Ok = false;
    int pick0Card = -1;
    int pick1Card = -1;
    int pickRequests = 0;
    bool noCancel = true;
    bool poolExact = true;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::WuGuFengDeng, "", wugu);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseCards && req.purpose == "wugu_pick") {
            ++pickRequests;
            const int expectCards = req.player == 0 ? 2 : 1;
            if (req.title != "五谷丰登" || static_cast<int>(req.cards.size()) != expectCards || req.minCards != 1 || req.maxCards != 1) {
                poolExact = false;
            }
            if (req.canCancel) noCancel = false;
            resp.type = ResponseType::Choose;
            if (req.player == 0) {
                // 故意选牌堆亮出的第二张，验证引擎按 cardIds 精确取牌而不是默认第一张
                pick0Card = req.cards.size() > 1 ? req.cards[1] : -1;
                resp.cardIds = {pick0Card};
                pick0Ok = pick0Card >= 0;
            } else if (req.player == 1) {
                pick1Card = req.cards.size() > 0 ? req.cards[0] : -1;
                resp.cardIds = {pick1Card};
                pick1Ok = pick1Card >= 0;
            } else {
                return false;
            }
            return true;
        }
        check(false, "五谷丰登测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(pickRequests == 2 && pick0Ok && pick1Ok, "五谷丰登逐人发出 choose_cards 请求并可按 cardIds 选牌");
    check(poolExact && noCancel, "五谷丰登请求按序携带剩余亮出牌候选（2→1）且不可取消");
    check(pick0Card >= 0 && pick1Card >= 0 && pick0Card != pick1Card, "两名角色拿到不同的亮出牌");
    const GameSnapshot snap = engine.snapshot();
    check(containsId(snapshotHandIds(snap, 0), pick0Card), "seat0 获得其选择的第二张亮出牌");
    check(containsId(snapshotHandIds(snap, 1), pick1Card), "seat1 获得剩余的亮出牌");
    checkInt("亮出区已清空", static_cast<int>(snap.revealedCards.size()), 0);
    const std::vector<RenderEvent> events = engine.drainEvents();
    bool showOk = false;
    bool gain0 = false;
    bool gain1 = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::Info && ev.text.find("五谷丰登亮出了 2 张牌") != std::string::npos &&
            ev.cardIds.size() == 2) {
            showOk = true;
        }
        if (ev.type == RenderEventType::Gain && ev.player == 0 && ev.cardId == pick0Card) gain0 = true;
        if (ev.type == RenderEventType::Gain && ev.player == 1 && ev.cardId == pick1Card) gain1 = true;
    }
    check(showOk, "五谷丰登亮出牌事件携带 2 张候选牌");
    check(gain0 && gain1, "双方均获得所选亮出牌");
}

void testGuose() {
    section("6l. 转化技：国色（方块牌当乐不思蜀）");
    Pool pool;
    const int diamond = pool.takeIf([](const Card& c) { return c.suit == Suit::Diamond && c.type == CardType::Shan; });
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("daqiao", Role::Lord, 3, {diamond}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool placed = false;
    bool endedPlay = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::LeBuSiShu, "guose", diamond);
                if (opt == nullptr) {
                    check(false, "国色选项存在");
                    return false;
                }
                check(opt->cardType == static_cast<int>(CardType::LeBuSiShu) && opt->targetIds.size() == 1 &&
                          opt->targetIds[0] == 1,
                      "国色：方块闪当乐不思蜀指定 seat1");
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            if (!endedPlay) {
                // Same play phase, right after the trick resolved: it must
                // already sit in Zhang Fei's judge zone as a virtual Le Bu Si Shu.
                const GameSnapshot after = engine.snapshot();
                placed = sameIdSet(snapshotJudgeIds(after, 1), {diamond}) &&
                         !containsId(snapshotHandIds(after, 0), diamond);
                endedPlay = true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "国色测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(played, "国色已使用");
    check(placed, "乐不思蜀（实体牌为方块闪）置入张飞判定区");
    const GameSnapshot snap = engine.snapshot();
    check(snapshotJudgeIds(snap, 0).empty(), "大乔判定区为空");
    check(snapshotJudgeIds(snap, 1).empty() && containsId(snapshotDiscardIds(snap), diamond),
          "张飞判定阶段以虚拟乐不思蜀结算后进入弃牌堆");
}

void testQixi() {
    section("6m. 转化技：奇袭（黑色牌当过河拆桥）");
    Pool pool;
    const int blackCard = pool.takeIf([](const Card& c) { return isBlack(c.suit) && c.type == CardType::Sha; });
    const int victimA = pool.take(CardType::Shan);
    const int victimB = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("ganning", Role::Lord, 4, {blackCard}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {victimA, victimB}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool pickAsked = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::GuoHeChaiQiao, "qixi", blackCard);
                if (opt == nullptr) {
                    check(false, "奇袭选项存在");
                    return false;
                }
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseOption && req.skillId == "guohe") {
            pickAsked = true;
            resp.type = ResponseType::Choose;
            resp.option = 0;  // 随机手牌
            return true;
        }
        check(false, "奇袭测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(played && pickAsked, "奇袭过河拆桥完成选牌");
    const GameSnapshot snap = engine.snapshot();
    const std::vector<int> hand1 = snapshotHandIds(snap, 1);
    checkInt("张飞手牌数 = 1 张原手牌 + 2 张摸牌", static_cast<int>(hand1.size()), 3);
    checkInt("张飞 2 张原手牌只剩 1 张", (containsId(hand1, victimA) ? 1 : 0) + (containsId(hand1, victimB) ? 1 : 0), 1);
    check(containsId(hand1, deck[2]) && containsId(hand1, deck[3]), "张飞摸到牌堆顶两张");
    check(containsId(snapshotDiscardIds(snap), blackCard), "奇袭实体黑牌进入弃牌堆");
    checkInt("张飞体力未变", snap.players[1].hp, 4);
}

void testQingguo() {
    section("6n. 转化技：倾国（黑色手牌当闪）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int blackCard = pool.takeIf([](const Card& c) { return isBlack(c.suit) && c.type == CardType::GuoHeChaiQiao; });
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("zhenji", Role::Rebel, 3, {blackCard}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1) {
            check(containsId(req.cards, blackCard), "倾国：黑色手牌出现在闪候选列表");
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {blackCard};
            return true;
        }
        check(false, "倾国测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("甄姬未受伤", snap.players[1].hp, 3);
    bool ok = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::RespondCard && ev.player == 1 && ev.skillId == "qingguo") ok = true;
    }
    check(ok, "RespondCard 事件标注 qingguo");
    check(containsId(snapshotDiscardIds(snap), blackCard), "黑色牌进入弃牌堆");
}

void testJijiu() {
    section("6o. 转化技：急救（回合外红色牌当桃）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int redCard = pool.take(CardType::WuGuFengDeng, Suit::Heart);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("huatuo", Role::Rebel, 1, {redCard}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool jijiuAsked = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "tao_self") {
            jijiuAsked = containsId(req.cards, redCard);
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {redCard};
            return true;
        }
        check(false, "急救测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(jijiuAsked, "濒死求桃列表中包含红色锦囊（急救转化）");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    check(snap.players[1].alive && snap.players[1].hp == 1, "华佗自救成功回到 1 点体力");
    checkInt("Saved 事件 = 1", countEvent(events, RenderEventType::Saved), 1);
    bool ok = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::RespondCard && ev.player == 1 && ev.skillId == "jijiu") ok = true;
    }
    check(ok, "RespondCard 事件标注 jijiu");
}

void testZhizheng() {
    section("6p. 主动技：制衡（弃任意张手牌摸等量牌，限一次）");
    Pool pool;
    const int a = pool.take(CardType::Shan);
    const int b = pool.take(CardType::Shan);
    const int c = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {a, b, c}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool used = false;
    bool secondListed = false;
    bool discardedOne = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!used) {
                bool listed = false;
                for (const ActionOption& sk : req.skills) {
                    if (sk.skillId == "zhiheng" && sk.minCards == 1) listed = true;
                }
                if (!listed) {
                    check(false, "制衡技能按钮已列出");
                    return false;
                }
                resp.type = ResponseType::UseSkill;
                resp.skillId = "zhiheng";
                resp.cardIds = {a, b};
                used = true;
                return true;
            }
            for (const ActionOption& sk : req.skills) {
                if (sk.skillId == "zhiheng") secondListed = true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::Discard && req.player == 0 && used && !discardedOne) {
            // 制衡后 5 张手牌 > 体力 4，弃牌阶段需弃 1 张（弃置摸到的第一张）
            checkInt("弃牌阶段需弃 1 张", req.minCards, 1);
            resp.type = ResponseType::Discard;
            resp.cardIds = {req.cards[0]};
            discardedOne = true;
            return true;
        }
        check(false, "制衡测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(used, "制衡发动一次");
    check(!secondListed, "制衡本回合再次询问时不再可用");
    const GameSnapshot snap = engine.snapshot();
    // start {a,b,c} + draw phase [d0,d1] => 5; zhiheng discards a,b => 3; draws [d2,d3] => 5;
    // discard phase discards first hand card (c) => 4.
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1], deck[2], deck[3]}),
          "制衡：弃 2 摸 2，再于弃牌阶段弃 1");
    check(containsId(snapshotDiscardIds(snap), a) && containsId(snapshotDiscardIds(snap), b) &&
              containsId(snapshotDiscardIds(snap), c),
          "制衡弃置的牌与弃牌阶段牌进入弃牌堆");
}

void testWushengEquip() {
    section("6a2. 转化技：武圣（红色装备当杀使用，攻击范围不再计入该武器）");
    Pool pool;
    const int redWeapon = pool.takeIf([](const Card& c) { return isEquipment(c.type) && isRed(c.suit); });
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {}, {redWeapon}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.seats.push_back(makeSeat("liubei", Role::Rebel, 4, {}));
    setup.seats.push_back(makeSeat("sunquan", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool optionSeen = false;
    bool targetsOk = false;
    bool played = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "wusheng", redWeapon);
                if (opt == nullptr) {
                    check(false, "武圣：装备区红色武器已列入当杀使用的选项");
                    return false;
                }
                optionSeen = true;
                std::vector<int> allTargets;
                for (const ActionOption& a : req.actions) {
                    if (a.skillId != "wusheng" || a.cardType != static_cast<int>(CardType::Sha) ||
                        a.cardIds.size() != 1 || a.cardIds[0] != redWeapon) {
                        continue;
                    }
                    for (int t : a.targetIds) {
                        if (!containsId(allTargets, t)) allTargets.push_back(t);
                    }
                }
                targetsOk = sameIdSet(allTargets, {1, 3}) && !containsId(allTargets, 2);
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "武圣装备测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(optionSeen && targetsOk, "武圣用红色装备当杀：目标按失去该武器后的攻击范围计算（仅距离 1 的两名角色）");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    check(played, "武圣装备当杀已打出");
    checkInt("张飞受到 1 点伤害", snap.players[1].hp, 3);
    check(snapshotEquipIds(snap, 0).empty(), "红色武器已离开装备区");
    check(containsId(snapshotDiscardIds(snap), redWeapon), "红色武器进入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1]}), "关羽手牌仅剩摸到的牌");
    bool useOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::UseCard && ev.skillId == "wusheng" && ev.cardId == redWeapon &&
            ev.cardType == static_cast<int>(CardType::Sha)) {
            useOk = true;
        }
    }
    check(useOk, "UseCard 事件标注 wusheng 技能与装备区实体牌");
}

void testWushengEquipResponse() {
    section("6a3. 转化技：武圣（红色装备当杀打出响应南蛮入侵）");
    Pool pool;
    const int nanman = pool.take(CardType::NanManRuQin);
    const int redEquip = pool.takeIf([](const Card& c) { return isEquipment(c.type) && isRed(c.suit); });
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {nanman}));
    setup.seats.push_back(makeSeat("guanyu", Role::Rebel, 4, {}, {redEquip}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool playedNanman = false;
    bool askedOk = false;
    bool responded = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!playedNanman) {
                const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                playedNanman = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "nanman_sha") {
            askedOk = containsId(req.cards, redEquip);
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {redEquip};
            responded = true;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "武圣装备响应测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(askedOk, "南蛮入侵的【杀】候选列表包含关羽装备区的红色牌");
    check(responded, "关羽以装备区红色牌当【杀】打出");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("关羽未受伤", snap.players[1].hp, 4);
    check(snapshotEquipIds(snap, 1).empty(), "红色装备已离开关羽装备区");
    check(containsId(snapshotDiscardIds(snap), redEquip), "红色装备作为杀的实体牌进入弃牌堆");
    bool respondOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::RespondCard && ev.player == 1 && ev.skillId == "wusheng" &&
            ev.cardId == redEquip && ev.cardType == static_cast<int>(CardType::Sha)) {
            respondOk = true;
        }
    }
    check(respondOk, "RespondCard 事件标注 wusheng 技能与装备区实体牌");
}

void testQixiEquip() {
    section("6m2. 转化技：奇袭（黑色装备当过河拆桥使用）");
    Pool pool;
    const int blackEquip = pool.takeIf([](const Card& c) { return isEquipment(c.type) && isBlack(c.suit); });
    const int victimA = pool.take(CardType::Shan);
    const int victimB = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("ganning", Role::Lord, 4, {}, {blackEquip}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {victimA, victimB}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool pickAsked = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::GuoHeChaiQiao, "qixi", blackEquip);
                if (opt == nullptr) {
                    check(false, "奇袭：装备区黑色装备已列入当过河拆桥使用的选项");
                    return false;
                }
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseOption && req.skillId == "guohe") {
            pickAsked = true;
            resp.type = ResponseType::Choose;
            resp.option = 0;
            return true;
        }
        check(false, "奇袭装备测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(played && pickAsked, "奇袭以装备区黑色牌发动过河拆桥并完成选牌");
    const GameSnapshot snap = engine.snapshot();
    const std::vector<int> hand1 = snapshotHandIds(snap, 1);
    checkInt("张飞手牌数 = 1 张原手牌 + 2 张摸牌", static_cast<int>(hand1.size()), 3);
    checkInt("张飞 2 张原手牌只剩 1 张", (containsId(hand1, victimA) ? 1 : 0) + (containsId(hand1, victimB) ? 1 : 0), 1);
    check(snapshotEquipIds(snap, 0).empty(), "黑色装备已离开甘宁装备区");
    check(containsId(snapshotDiscardIds(snap), blackEquip), "奇袭实体装备牌进入弃牌堆");
    checkInt("张飞体力未变", snap.players[1].hp, 4);
}

void testGuoseEquip() {
    section("6l2. 转化技：国色（方块装备当乐不思蜀使用）");
    Pool pool;
    const int diamondEquip = pool.takeIf([](const Card& c) { return isEquipment(c.type) && c.suit == Suit::Diamond; });
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("daqiao", Role::Lord, 3, {}, {diamondEquip}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool placed = false;
    bool endedPlay = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::LeBuSiShu, "guose", diamondEquip);
                if (opt == nullptr) {
                    check(false, "国色：装备区方块装备已列入当乐不思蜀使用的选项");
                    return false;
                }
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            if (!endedPlay) {
                const GameSnapshot after = engine.snapshot();
                placed = sameIdSet(snapshotJudgeIds(after, 1), {diamondEquip}) &&
                         !containsId(snapshotEquipIds(after, 0), diamondEquip);
                endedPlay = true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "国色装备测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(played, "国色以装备区方块装备使用");
    check(placed, "乐不思蜀（实体牌为方块装备）置入张飞判定区且离开大乔装备区");
    const GameSnapshot snap = engine.snapshot();
    check(snapshotEquipIds(snap, 0).empty(), "大乔装备区已空");
    check(snapshotJudgeIds(snap, 1).empty() && containsId(snapshotDiscardIds(snap), diamondEquip),
          "张飞判定阶段以虚拟乐不思蜀结算后，方块装备进入弃牌堆");
    const std::vector<RenderEvent> events = engine.drainEvents();
    bool useOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::UseCard && ev.skillId == "guose" && ev.cardId == diamondEquip &&
            ev.cardType == static_cast<int>(CardType::LeBuSiShu)) {
            useOk = true;
        }
    }
    check(useOk, "UseCard 事件标注 guose 技能与装备区实体牌");
}

void testGuanshiEquipCost() {
    section("6h2. 武器：贯石斧（代价可弃装备区其他牌，但不可弃置贯石斧本身）");
    Pool pool;
    const int guanshi = pool.take(CardType::GuanShiFu);
    const int armor = pool.take(CardType::BaGuaZhen);
    const int sha = pool.take(CardType::Sha);
    const int c1 = pool.take(CardType::Shan);
    const int c2 = pool.take(CardType::Shan);
    const int shan = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha, c1, c2}, {guanshi, armor}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {shan}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool costPaid = false;
    bool candidatesOk = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {shan};
            return true;
        }
        if (req.kind == RequestKind::ChooseOption && req.skillId == "guanshi") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            return true;
        }
        if (req.kind == RequestKind::Discard && req.purpose == "guanshi_cost") {
            candidatesOk = req.player == 0 && req.minCards == 2 && !containsId(req.cards, guanshi) &&
                           containsId(req.cards, armor) && containsId(req.cards, c1) && containsId(req.cards, c2);
            resp.type = ResponseType::Discard;
            resp.cardIds = {c1, armor};
            costPaid = true;
            return true;
        }
        check(false, "贯石斧装备代价测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(costPaid, "支付弃两张牌代价（手牌 + 装备区防具）");
    check(candidatesOk, "贯石斧候选包含手牌与装备区其他牌，且不含贯石斧本身");
    const GameSnapshot snap = engine.snapshot();
    checkInt("张飞仍受到 1 点伤害", snap.players[1].hp, 3);
    check(sameIdSet(snapshotEquipIds(snap, 0), {guanshi}), "贯石斧仍在装备区，防具被弃置");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(!containsId(disc, guanshi), "贯石斧未被弃置");
    check(containsId(disc, armor) && containsId(disc, c1), "弃置的手牌与防具进入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {c2, deck[0], deck[1]}), "关羽手牌 = 未弃手牌 + 摸到的两张");
}

void testLiuliEquip() {
    section("6s. 触发技：流离（弃置装备区牌转移杀）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int armor = pool.take(CardType::BaGuaZhen);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("daqiao", Role::Rebel, 3, {}, {armor}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool targetAsked = false;
    bool costAsked = false;
    bool armorListed = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.skillId == "liuli" &&
            req.purpose == "liuli") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            return true;
        }
        if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.skillId == "liuli" &&
            req.purpose == "liuli_target") {
            int pick = -1;
            for (std::size_t i = 0; i < req.optionCards.size(); ++i) {
                if (req.optionCards[i] == 2) pick = static_cast<int>(i);
            }
            if (pick < 0) return false;
            targetAsked = true;
            resp.type = ResponseType::Choose;
            resp.option = pick;
            return true;
        }
        if (req.kind == RequestKind::Discard && req.player == 1 && req.purpose == "liuli_cost") {
            costAsked = true;
            armorListed = req.minCards == 1 && containsId(req.cards, armor);
            resp.type = ResponseType::Discard;
            resp.cardIds = {armor};
            return true;
        }
        check(false, "流离装备测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(targetAsked && costAsked, "流离：先选择转移目标，再支付弃牌代价");
    check(armorListed, "流离弃牌候选列表包含大乔装备区的防具");
    const GameSnapshot snap = engine.snapshot();
    checkInt("大乔未受伤", snap.players[1].hp, 3);
    checkInt("被转移目标的张飞受到 1 点伤害", snap.players[2].hp, 3);
    check(snapshotEquipIds(snap, 1).empty(), "大乔弃置的防具已离开装备区");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(containsId(disc, armor) && containsId(disc, sha), "防具与杀均进入弃牌堆");
}

void testZhizhengEquip() {
    section("6p2. 主动技：制衡（弃置手牌 + 装备区牌并摸等量，装备区清空）");
    Pool pool;
    const int handKeep = pool.take(CardType::Shan);
    const int handCost = pool.take(CardType::Shan);
    const int weapon = pool.take(CardType::ZhugeLianNu);
    const int armor = pool.take(CardType::BaGuaZhen);
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {handKeep, handCost}, {weapon, armor}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool listedOk = false;
    bool used = false;
    bool discardCandidatesHandOnly = false;
    bool discarded = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!used) {
                const ActionOption* zh = nullptr;
                for (const ActionOption& sk : req.skills) {
                    if (sk.skillId == "zhiheng") zh = &sk;
                }
                if (zh == nullptr) {
                    check(false, "制衡技能按钮已列出");
                    return false;
                }
                listedOk = zh->minCards == 1 && zh->maxCards == 6 && containsId(zh->cardIds, handKeep) &&
                           containsId(zh->cardIds, handCost) && containsId(zh->cardIds, weapon) &&
                           containsId(zh->cardIds, armor);
                resp.type = ResponseType::UseSkill;
                resp.skillId = "zhiheng";
                resp.cardIds = {handCost, weapon, armor};
                used = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::Discard && req.player == 0 && used && !discarded && req.title == "弃牌阶段") {
            // 弃牌阶段仍只允许手牌：候选里只有手牌，不包含任何装备牌。
            discardCandidatesHandOnly = !req.cards.empty() && !containsId(req.cards, weapon) &&
                                       !containsId(req.cards, armor) && static_cast<int>(req.cards.size()) == 6;
            discarded = true;
            resp.type = ResponseType::Discard;
            resp.cardIds = {req.cards[0], req.cards[1]};
            return true;
        }
        check(false, "制衡装备测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) +
                         " title=" + req.title + " purpose=" + req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(listedOk, "制衡候选牌列表同时包含手牌与装备区牌（当前 4 手牌 + 2 装备，可选 1~6 张）");
    check(used, "制衡发动一次（手牌 + 装备区混选）");
    check(discarded && discardCandidatesHandOnly, "弃牌阶段候选仅限手牌（不包含装备牌）");
    const GameSnapshot snap = engine.snapshot();
    check(snapshotEquipIds(snap, 0).empty(), "制衡弃置的武器与防具已离开装备区（装备区清空）");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[1], deck[2], deck[3], deck[4]}),
          "制衡弃 3 张（1 手牌 + 2 装备）摸 3 张，再于弃牌阶段弃 2 张手牌");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(containsId(disc, handCost) && containsId(disc, weapon) && containsId(disc, armor),
          "制衡弃置的手牌与装备牌均进入弃牌堆");
    check(containsId(disc, handKeep) && containsId(disc, deck[0]), "弃牌阶段弃置的两张手牌进入弃牌堆");
}

void testJianxiong() {
    section("6q. 触发技：奸雄（受到伤害后获得造成伤害的牌）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int f1 = pool.take(CardType::GuoHeChaiQiao);
    const int f2 = pool.take(CardType::WuZhongShengYou);
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("caocao", Role::Rebel, 4, {f1, f2}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "奸雄测试未预期请求: kind=" + std::to_string(static_cast<int>(req.kind)) + " purpose=" +
                         req.purpose);
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    const GameSnapshot snap = engine.snapshot();
    checkInt("曹操受到 1 点伤害", snap.players[1].hp, 3);
    check(sameIdSet(snapshotHandIds(snap, 1), {f1, f2, sha, deck[2], deck[3]}),
          "奸雄：曹操获得造成伤害的杀（另摸两张）");
    check(!containsId(snapshotDiscardIds(snap), sha), "造成伤害的杀不在弃牌堆");
}

void testRende() {
    section("6r. 主动技：仁德（给牌首次达两张回复体力）");
    Pool pool;
    const int a = pool.take(CardType::Shan);
    const int b = pool.take(CardType::Shan);
    const int c = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Tao, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("liubei", Role::Lord, 3, {a, b, c}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool used = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!used) {
                resp.type = ResponseType::UseSkill;
                resp.skillId = "rende";
                resp.cardIds = {a, b};
                resp.targetIds = {1};
                used = true;
                return true;
            }
            resp.type = ResponseType::EndPlay;
            return true;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        check(false, "仁德测试未预期请求");
        return false;
    });
    check(dr.ok && dr.stopped, "流程正常停止");
    check(used, "仁德给出两张牌");
    const GameSnapshot snap = engine.snapshot();
    checkInt("刘备体力由 3 回复至 4", snap.players[0].hp, 4);
    check(sameIdSet(snapshotHandIds(snap, 0), {c, deck[0], deck[1]}), "刘备手牌 = 剩余一张 + 摸牌");
    check(sameIdSet(snapshotHandIds(snap, 1), {a, b, deck[2], deck[3]}), "张飞获得两张牌并在自己回合摸两张");
}

void testGuanxing() {
    section("6p. 观星：全置顶 / 全置底 / 混合分配与非法牌序校验");
    Pool pool;
    const int deckA = pool.take(CardType::Sha);
    const int deckB = pool.take(CardType::Shan);
    const int extra = pool.take(CardType::Tao);
    const int mixA = pool.take(CardType::Sha);
    const int mixB = pool.take(CardType::Shan);

    auto runCase = [&](const std::string& label, const std::vector<int>& deck, const std::vector<int>& looked,
                       const std::vector<int>& top, const std::vector<int>& bottom,
                       const std::vector<int>& expectHand) {
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("zhugeliang", Role::Lord, 3, {}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, label + "：场景可加载");
            return;
        }
        bool sawArrange = false;
        bool reqOk = false;
        bool stopped = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::ArrangeTop) {
                if (!sawArrange) {
                    sawArrange = true;
                    reqOk = req.player == 0 && req.skillId == "guanxing" && req.title == "观星" &&
                            req.cards == looked && req.minCards == 0 &&
                            req.maxCards == static_cast<int>(looked.size()) && !req.canCancel;
                }
                resp.type = ResponseType::Arrange;
                resp.cardIds = top;
                resp.bottomIds = bottom;
                return true;
            }
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                stopped = true;
                return false;
            }
            resp.type = ResponseType::Pass;
            return true;
        });
        const std::vector<int> hand = engine.player(0).hand;
        bool handOk = hand.size() == expectHand.size();
        if (handOk) {
            for (std::size_t i = 0; i < hand.size(); ++i) {
                if (hand[i] != expectHand[i]) handOk = false;
            }
        }
        checkImpl(dr.ok && stopped && sawArrange && reqOk && handOk, label + "：引擎接受完整划分并按牌序摸牌",
                  "saw=" + std::to_string(sawArrange) + " reqOk=" + std::to_string(reqOk) +
                      " stopped=" + std::to_string(stopped) + " handOk=" + std::to_string(handOk));
    };

    // 全放牌堆顶：牌堆 [deckA, deckB, extra] 观星 2 张，全部置顶后连续摸到 deckA、deckB
    runCase("观星·全放牌堆顶", {deckA, deckB, extra}, {deckA, deckB}, {deckA, deckB}, {}, {deckA, deckB});
    // 全放牌堆底：[deckA, deckB] 按序置底，牌堆先摸到 extra，随后摸到牌堆底第一张 deckA
    runCase("观星·全放牌堆底", {deckA, deckB, extra}, {deckA, deckB}, {}, {deckA, deckB}, {extra, deckA});
    // 混合分配：牌堆仅 2 张，deckB 置顶、deckA 置底，摸牌顺序为 deckB → deckA
    runCase("观星·混合分配", {mixA, mixB}, {mixA, mixB}, {mixB}, {mixA}, {mixB, mixA});

    // 边界校验：漏牌、重复牌必须被引擎拒绝（观星牌序无效），随后完整合法牌序可继续对局
    {
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("zhugeliang", Role::Lord, 3, {}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
        setup.deck = {deckA, deckB, extra};
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, "观星·非法牌序：场景可加载");
            return;
        }
        int arrangeCalls = 0;
        int rejected = 0;
        bool stopped = false;
        auto collectErrors = [&]() {
            for (const RenderEvent& ev : engine.drainEvents()) {
                if (ev.type == RenderEventType::Error && ev.text.find("观星牌序无效") != std::string::npos) ++rejected;
            }
        };
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            collectErrors();
            if (req.kind == RequestKind::ArrangeTop) {
                ++arrangeCalls;
                resp.type = ResponseType::Arrange;
                if (arrangeCalls == 1) {
                    // 漏牌：只提交一张，且未给出牌堆底列表
                    resp.cardIds = {deckA};
                    resp.bottomIds = {};
                } else if (arrangeCalls == 2) {
                    // 重复：同一张牌同时出现在牌堆顶与牌堆底
                    resp.cardIds = {deckA};
                    resp.bottomIds = {deckA, deckB};
                } else {
                    resp.cardIds = {deckA, deckB};
                    resp.bottomIds = {};
                }
                return true;
            }
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                stopped = true;
                return false;
            }
            resp.type = ResponseType::Pass;
            return true;
        });
        collectErrors();
        const std::vector<int> hand = engine.player(0).hand;
        const bool handOk = hand == std::vector<int>({deckA, deckB});
        checkImpl(dr.ok && stopped && arrangeCalls == 3 && rejected == 2 && handOk,
                  "观星·漏牌与重复牌被拒绝并重新请求，随后合法牌序正常生效",
                  "calls=" + std::to_string(arrangeCalls) + " rejected=" + std::to_string(rejected) +
                      " stopped=" + std::to_string(stopped) + " handOk=" + std::to_string(handOk));
    }
}

void testLockedSkillSmoke() {
    section("6s. 锁定技冒烟（距离/空城目标筛选）");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int filler = pool.take(CardType::Shan);
    const int shun = pool.take(CardType::ShunShouQianYang);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("zhugeliang", Role::Lord, 3, {sha}));
    setup.seats.push_back(makeSeat("luxun", Role::Rebel, 3, {}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Loyalist, 4, {filler}));
    setup.seats.push_back(makeSeat("machao", Role::Renegade, 4, {shun}));
    setup.deck.clear();
    setup.firstSeat = 0;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    const ActionRequest* pending = engine.pendingRequest();
    check(pending != nullptr && pending->kind == RequestKind::PlayAction && pending->player == 0,
          "诸葛亮回合停在出牌阶段（无牌可看时观星不阻塞）");
    bool shaTargetLuxun = false;
    if (pending != nullptr && pending->kind == RequestKind::PlayAction) {
        for (const ActionOption& opt : pending->actions) {
            if (opt.skillId.empty() && opt.cardType == static_cast<int>(CardType::Sha) && opt.targetIds.size() == 1 &&
                opt.targetIds[0] == 1) {
                shaTargetLuxun = true;
            }
        }
    }
    check(shaTargetLuxun, "出牌阶段可对 seat1 使用杀（无空城/距离限制）");
    checkInt("马术：马超到 seat1 的距离", engine.distance(3, 1), 1);
    checkInt("四人局 seat0 到 seat2 的距离", engine.distance(0, 2), 2);
}

// ---------------------------------------------------------------------------
// 7. AI full games
// ---------------------------------------------------------------------------

void testHanbingNoTriggers() {
    section("6j2. 寒冰剑：防止伤害后不触发遗计/刚烈等受到伤害后技能");
    auto runCase = [](const std::string& generalId, int hp, const std::string& triggerName) {
        Pool pool;
        const int hanbing = pool.take(CardType::HanBingJian);
        const int sha = pool.take(CardType::Sha);
        const int h1 = pool.take(CardType::GuoHeChaiQiao);
        const int h2 = pool.take(CardType::GuoHeChaiQiao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}, {hanbing}));
        setup.seats.push_back(makeSeat(generalId, Role::Rebel, hp, {h1, h2}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, triggerName + "：寒冰剑场景可加载");
            return;
        }
        int phase = 0;
        bool used = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++phase;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.skillId == "hanbing") {
                resp.type = ResponseType::Choose;
                resp.option = 0;
                used = true;
                return true;
            }
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && used && !unexpected,
              triggerName + "：寒冰剑发动完成，期间未插入任何受到伤害后技能请求");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        checkInt(triggerName + "：目标体力未变（伤害被防止）", snap.players[1].hp, hp);
        checkInt(triggerName + "：无 Damage 事件", countEvent(events, RenderEventType::Damage), 0);
        check(!hasTextContaining(events, triggerName), triggerName + "：未触发【" + triggerName + "】");
        check(snapshotHandIds(snap, 1).empty(), triggerName + "：目标两张手牌均被寒冰剑弃置，未因技能获得牌");
        const std::vector<int> disc = snapshotDiscardIds(snap);
        check(containsId(disc, h1) && containsId(disc, h2) && containsId(disc, sha),
              triggerName + "：杀与弃置的两张手牌进入弃牌堆");
    };
    runCase("guojia", 3, "遗计");
    runCase("xiahoudun", 4, "刚烈");
}

void testQilinBeforeDamage() {
    section("6k3. 麒麟弓：造成伤害时（扣减体力/濒死之前）弃置坐骑，目标死亡仍生效");
    Pool pool;
    const int qilin = pool.take(CardType::QiLinGong);
    const int sha = pool.take(CardType::Sha);
    const int horse = pool.take(CardType::ChiTu);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}, {qilin}));
    setup.seats.push_back(makeSeat("guojia", Role::Rebel, 1, {}, {horse}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool qilinUsed = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::ChooseOption && req.skillId == "qilin") {
            resp.type = ResponseType::Choose;
            resp.option = 0;
            qilinUsed = true;
            return true;
        }
        unexpected = true;
        return false;
    });
    check(dr.ok && qilinUsed && !unexpected, "麒麟弓在造成伤害时询问并发动");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    check(!snap.players[1].alive, "郭嘉体力降至 0 且无人救援，阵亡");
    check(snapshotEquipIds(snap, 1).empty(), "即使目标阵亡，其坐骑仍已在造成伤害时被麒麟弓弃置");
    check(containsId(snapshotDiscardIds(snap), horse), "坐骑进入弃牌堆");
    int qilinSkillIdx = -1;
    int damageIdx = -1;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (events[i].type == RenderEventType::Skill && events[i].text.find("弃置了") != std::string::npos &&
            events[i].text.find("赤兔") != std::string::npos) {
            if (qilinSkillIdx < 0) qilinSkillIdx = static_cast<int>(i);
        }
        if (events[i].type == RenderEventType::Damage && events[i].target == 1 && damageIdx < 0) {
            damageIdx = static_cast<int>(i);
        }
    }
    check(qilinSkillIdx >= 0 && damageIdx > qilinSkillIdx, "事件顺序：麒麟弓弃坐骑（造成伤害时）先于 Damage（扣减体力）");
}

void testDyingRescueOrder() {
    section("4x. 濒死求桃：从当前回合角色开始按逆时针（座次递增）依次询问");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int tao0 = pool.take(CardType::Tao);
    const int tao2 = pool.take(CardType::Tao);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha, tao0}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.seats.push_back(makeSeat("liubei", Role::Loyalist, 1, {tao2}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    std::vector<int> taoAskOrder;
    bool usedTao = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* chosen = nullptr;
                for (const ActionOption& opt : req.actions) {
                    if (opt.skillId.empty() && opt.cardType == static_cast<int>(CardType::Sha) &&
                        opt.cardIds == std::vector<int>{sha} && opt.targetIds == std::vector<int>{2}) {
                        chosen = &opt;
                        break;
                    }
                }
                if (chosen == nullptr) return false;
                applyOption(*chosen, resp);
                ++phase;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && (req.purpose == "tao_save" || req.purpose == "tao_self")) {
            taoAskOrder.push_back(req.player);
            if (req.player == 0) {
                resp.type = ResponseType::Pass;
                return true;
            }
            if (req.player == 2 && containsId(req.cards, tao2)) {
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {tao2};
                usedTao = true;
                return true;
            }
            unexpected = true;
            return false;
        }
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && !unexpected && usedTao, "刘备濒死获救，求桃流程完成");
    check(taoAskOrder == std::vector<int>({0, 2}), "求桃询问顺序：当前回合角色 seat0 → seat1（无桃）→ seat2 濒死者本人");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("Saved 事件 = 1", countEvent(events, RenderEventType::Saved), 1);
    check(snap.players[2].alive, "刘备存活");
    checkInt("刘备体力回复至 1", snap.players[2].hp, 1);
    check(snapshotHandIds(snap, 2).empty(), "刘备使用了自己的【桃】");
    check(containsId(snapshotHandIds(snap, 0), tao0), "seat0 放弃出桃，仍保留【桃】");
}


void testLordRewards() {
    section("4y. 死亡奖惩：主公杀忠臣弃置所有手牌与装备牌（判定区延时锦囊保留），击杀反贼摸三张牌");
    auto runCase = [](bool victimIsRebel) {
        const std::string label = victimIsRebel ? "击杀反贼" : "主公杀忠臣";
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int filler = pool.take(CardType::Shan);
        const int armor = pool.take(CardType::BaGuaZhen);
        const int lightning = pool.take(CardType::ShanDian);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha, filler, lightning}, {armor}));
        setup.seats.push_back(makeSeat("zhangfei", victimIsRebel ? Role::Rebel : Role::Loyalist, 1, {}));
        setup.seats.push_back(makeSeat("lvmeng", Role::Rebel, 4, {}));
        setup.seats.push_back(makeSeat("ganning", Role::Renegade, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) {
            check(false, label + "：场景可加载");
            return;
        }
        int phase = 0;
        bool unexpected = false;
        bool lightningPlaced = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    // 先对自身使用【闪电】置入判定区，用于验证主公杀忠臣时判定区延时锦囊严禁被弃置。
                    const ActionOption* opt = findPlayAction(req, CardType::ShanDian, "", lightning);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++phase;
                    return true;
                }
                if (phase == 1) {
                    lightningPlaced = sameIdSet(snapshotJudgeIds(engine.snapshot(), 0), {lightning});
                    const ActionOption* opt = findPlayAction(req, CardType::Sha, "", sha);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    ++phase;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected, label + "：结算完成并回到出牌阶段");
        check(lightningPlaced, label + "：出牌阶段已将【闪电】置入主公判定区");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        check(!snap.players[1].alive, label + "：seat1 已阵亡");
        check(!snap.finished, label + "：仍有反贼存活，对局未结束（奖励可正常执行）");
        check(sameIdSet(snapshotJudgeIds(snap, 0), {lightning}), label + "：主公判定区的延时锦囊【闪电】完整保留");
        if (victimIsRebel) {
            check(hasTextContaining(events, "摸三张牌"), label + "：触发击杀反贼摸三张牌");
            check(sameIdSet(snapshotHandIds(snap, 0), {filler, deck[0], deck[1], deck[2], deck[3], deck[4]}),
                  label + "：主公手牌 = 原手牌 + 摸牌阶段 2 张 + 奖励 3 张");
            check(sameIdSet(snapshotEquipIds(snap, 0), {armor}), label + "：主公装备不受影响");
            const std::vector<int> disc = snapshotDiscardIds(snap);
            check(containsId(disc, sha), label + "：使用的杀进入弃牌堆");
            check(!containsId(disc, lightning), label + "：击杀反贼不涉及判定区，闪电仍保留而非进入弃牌堆");
        } else {
            check(hasTextContaining(events, "误杀忠臣"), label + "：触发主公误杀忠臣惩罚");
            check(snapshotHandIds(snap, 0).empty(), label + "：主公弃置所有手牌");
            check(snapshotEquipIds(snap, 0).empty(), label + "：主公弃置所有装备牌");
            check(sameIdSet(snapshotJudgeIds(snap, 0), {lightning}), label + "：惩罚不弃置判定区，【闪电】完整保留");
            const std::vector<int> disc = snapshotDiscardIds(snap);
            check(containsId(disc, filler) && containsId(disc, deck[0]) && containsId(disc, deck[1]) &&
                      containsId(disc, armor) && containsId(disc, sha),
                  label + "：被弃置的手牌、装备与杀均进入弃牌堆");
            check(!containsId(disc, lightning), label + "：惩罚未将判定区【闪电】弃置（不在弃牌堆）");
        }
    };
    runCase(true);
    runCase(false);
}

void testXiaojiEquipReplace() {
    section("5x. 枭姬：替换装备（失去装备区里的原防具）后立即摸两张牌");
    Pool pool;
    const int oldArmor = pool.take(CardType::BaGuaZhen);
    const int newArmor = pool.take(CardType::RenWangDun);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunshangxiang", Role::Lord, 3, {newArmor}, {oldArmor}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int phase = 0;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayAction(req, CardType::RenWangDun, "", newArmor);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                ++phase;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && !unexpected, "替换装备流程正常停止");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    check(sameIdSet(snapshotEquipIds(snap, 0), {newArmor}), "新防具已装备");
    check(containsId(snapshotDiscardIds(snap), oldArmor), "原防具进入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {deck[0], deck[1], deck[2], deck[3]}),
          "孙尚香：摸牌阶段 2 张 + 枭姬摸 2 张，新装备已离开手牌");
    check(hasTextContaining(events, "枭姬"), "事件日志包含枭姬发动");
    checkInt("Draw 事件 = 2（摸牌阶段 + 枭姬）", countEvent(events, RenderEventType::Draw), 2);
}

void testLianyingImmediate() {
    section("5y. 连营：最后一张手牌置入处理区瞬间即失去手牌并触发摸牌（早于响应结算完毕）");
    Pool pool;
    const int nanman = pool.take(CardType::NanManRuQin);
    const int sha = pool.take(CardType::Sha);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {nanman}));
    setup.seats.push_back(makeSeat("luxun", Role::Rebel, 3, {sha}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool responded = false;
    bool candidateOk = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "nanman_sha") {
            candidateOk = containsId(req.cards, sha);
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {sha};
            responded = true;
            return true;
        }
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && responded && candidateOk && !unexpected, "陆逊以南蛮入侵响应打出手牌完成");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    int lianyingIdx = -1;
    int drawIdx = -1;
    int respondIdx = -1;
    for (std::size_t i = 0; i < events.size(); ++i) {
        const RenderEvent& ev = events[i];
        if (ev.type == RenderEventType::Skill && ev.player == 1 && ev.text.find("连营") != std::string::npos &&
            lianyingIdx < 0) {
            lianyingIdx = static_cast<int>(i);
        }
        if (ev.type == RenderEventType::Draw && ev.player == 1 && drawIdx < 0) drawIdx = static_cast<int>(i);
        if (ev.type == RenderEventType::RespondCard && ev.player == 1 && ev.cardId == sha && respondIdx < 0) {
            respondIdx = static_cast<int>(i);
        }
    }
    check(lianyingIdx >= 0 && drawIdx >= 0 && respondIdx >= 0 && lianyingIdx < respondIdx && drawIdx < respondIdx,
          "事件顺序：连营与摸牌均早于打出的 RespondCard 结算完毕事件");
    check(sameIdSet(snapshotHandIds(snap, 1), {deck[2]}), "响应完成后（其回合开始前）陆逊手牌恰为连营摸到的牌堆顶牌");
    checkInt("陆逊体力未变（成功打出杀抵消南蛮入侵）", snap.players[1].hp, 3);
    check(containsId(snapshotDiscardIds(snap), sha), "打出的杀在打出结算完毕后进入弃牌堆");
}

void testAoeIndependentWuxie() {
    section("3x. 群体锦囊无懈：每个目标独立询问无懈，其余目标按座次继续结算");
    Pool pool;
    const int nanman = pool.take(CardType::NanManRuQin);
    const int wuxie = pool.take(CardType::WuXieKeJi);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {nanman}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {wuxie}));
    setup.seats.push_back(makeSeat("lvmeng", Role::Rebel, 4, {}));
    setup.seats.push_back(makeSeat("ganning", Role::Renegade, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool wuxieUsed = false;
    int wuxieAsked = 0;
    int wuxieTarget = -1;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskWuxie && req.player == 1) {
            ++wuxieAsked;
            wuxieTarget = req.target;
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {wuxie};
            wuxieUsed = true;
            return true;
        }
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && wuxieUsed && !unexpected, "南蛮入侵结算完成");
    checkInt("无懈可击仅对 seat1 询问一次", wuxieAsked, 1);
    checkInt("无懈可击抵消的目标是首个目标 seat1", wuxieTarget, 1);
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("seat1 被无懈保护，体力未变", snap.players[1].hp, 4);
    checkInt("seat2 未被无懈，受到 1 点伤害", snap.players[2].hp, 3);
    checkInt("seat3 独立结算，受到 1 点伤害", snap.players[3].hp, 3);
    checkInt("Wuxie 事件 = 1", countEvent(events, RenderEventType::Wuxie), 1);
    checkInt("Nullify 事件 = 1", countEvent(events, RenderEventType::Nullify), 1);
    std::vector<int> damageTargets;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::Damage) damageTargets.push_back(ev.target);
    }
    check(damageTargets == std::vector<int>({2, 3}), "伤害事件按座次顺序仅命中未被无懈的 seat2、seat3");
    check(snapshotHandIds(snap, 1).empty(), "张飞使用无懈可击后手牌为空");
    check(containsId(snapshotDiscardIds(snap), wuxie), "无懈可击进入弃牌堆");
}


void testJudgementOrderAndGuicaiTiandu() {
    section("2x. 判定阶段：后置入判定区的延时锦囊先判；鬼才改判先于判定生效；天妒获得生效后判定牌");
    Pool pool;
    const int leb = pool.take(CardType::LeBuSiShu, Suit::Spade);
    const int lightning = pool.take(CardType::ShanDian, Suit::Spade);
    const int blackJudge = pool.take(CardType::GuoHeChaiQiao, Suit::Spade, 3);
    const int heartCard = pool.take(CardType::Tao, Suit::Heart, 3);
    const int secondJudge = pool.take(CardType::Sha, Suit::Club, 2);
    const int g1 = pool.take(CardType::Shan);
    const int g2 = pool.take(CardType::Shan);
    const int s1 = pool.take(CardType::Shan);
    const int s2 = pool.take(CardType::Shan);
    const std::vector<int> rest = pool.takeMany(CardType::Shan, 4);
    if (leb < 0 || lightning < 0 || blackJudge < 0 || heartCard < 0 || secondJudge < 0 || rest.size() < 4) {
        check(false, "关键判定牌可用");
        return;
    }
    ScenarioSetup setup;
    // 判定区按置入顺序存储：先置入闪电，后置入乐不思蜀，因此应后者先判。
    setup.seats.push_back(makeSeat("guojia", Role::Lord, 3, {g1, g2}, {}, {lightning, leb}));
    setup.seats.push_back(makeSeat("simayi", Role::Rebel, 3, {heartCard, s1, s2}));
    setup.deck.clear();
    setup.deck.push_back(blackJudge);
    setup.deck.push_back(secondJudge);
    for (int id : rest) setup.deck.push_back(id);
    setup.firstSeat = 0;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    int guicaiAsks = 0;
    bool guicaiFieldsOk = false;
    bool secondGuicaiPassed = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::AskCard && req.purpose == "guicai") {
            ++guicaiAsks;
            if (req.player == 1 && req.context == "乐不思蜀" && req.cardId == blackJudge &&
                containsId(req.cards, heartCard)) {
                guicaiFieldsOk = true;
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {heartCard};
                return true;
            }
            if (req.player == 1 && req.context == "闪电") secondGuicaiPassed = true;
            resp.type = ResponseType::Pass;
            return true;
        }
        if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && !unexpected, "判定流程正常执行至出牌阶段");
    checkInt("鬼才在两次判定前均被询问（乐不思蜀改判、闪电放弃）", guicaiAsks, 2);
    check(guicaiFieldsOk, "鬼才：判定牌生效前可打出心桃手牌替换黑色判定牌");
    check(secondGuicaiPassed, "第二次闪电判定的鬼才时机同样在亮牌后改判前，司马懿选择不发动");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    std::vector<int> judgeEventIdx;
    std::vector<int> judgeCardIds;
    std::vector<std::string> judgeTexts;
    int guicaiEventIdx = -1;
    int tianduGainCount = 0;
    for (std::size_t i = 0; i < events.size(); ++i) {
        const RenderEvent& ev = events[i];
        if (ev.type == RenderEventType::Judge) {
            judgeEventIdx.push_back(static_cast<int>(i));
            judgeCardIds.push_back(ev.cardId);
            judgeTexts.push_back(ev.text);
        }
        if (ev.type == RenderEventType::Guicai && ev.player == 1 && ev.cardId == heartCard && guicaiEventIdx < 0) {
            guicaiEventIdx = static_cast<int>(i);
        }
        if (ev.type == RenderEventType::Gain && ev.player == 0 &&
            (ev.cardId == heartCard || ev.cardId == secondJudge)) {
            ++tianduGainCount;
        }
    }
    checkInt("两次判定：乐不思蜀先判、闪电后判", static_cast<int>(judgeEventIdx.size()), 2);
    check(judgeCardIds == std::vector<int>({blackJudge, secondJudge}), "第一次亮出黑桃判定牌，第二次亮出梅花判定牌");
    check(judgeTexts.size() == 2 && judgeTexts[0].find("乐不思蜀") != std::string::npos &&
              judgeTexts[1].find("闪电") != std::string::npos,
          "判定顺序：后置入的乐不思蜀先于先置入的闪电");
    check(guicaiEventIdx >= 0 && judgeEventIdx.size() == 2 && judgeEventIdx[0] < guicaiEventIdx &&
              guicaiEventIdx < judgeEventIdx[1],
          "事件顺序：乐不思蜀亮牌 → 鬼才改判 → 闪电亮牌");
    checkInt("天妒两次判定均获得生效后的判定牌", tianduGainCount, 2);
    check(sameIdSet(snapshotHandIds(snap, 0), {g1, g2, heartCard, secondJudge, rest[0], rest[1]}),
          "郭嘉手牌 = 初始手牌 + 两张天妒所得判定牌 + 摸牌阶段两张");
    check(sameIdSet(snapshotHandIds(snap, 1), {s1, s2}), "司马懿已打出手牌心桃用于鬼才");
    check(sameIdSet(snapshotJudgeIds(snap, 1), {lightning}), "闪电未命中，移动到下家司马懿的判定区");
    check(snapshotJudgeIds(snap, 0).empty(), "郭嘉判定区已清空");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(containsId(disc, blackJudge) && containsId(disc, leb), "被替换的黑色判定牌与被抵消的乐不思蜀进入弃牌堆");
    check(!containsId(disc, heartCard) && !containsId(disc, secondJudge), "被天妒获得的判定牌不进入弃牌堆");
}

void testWuxieBeforeJudgement() {
    section("2y. 延时锦囊无懈时机：判定阶段先询问无懈；被抵消后不进行判定、不亮判定牌");
    Pool pool;
    const int leb = pool.take(CardType::LeBuSiShu, Suit::Spade);
    const int wuxie = pool.take(CardType::WuXieKeJi);
    const int g1 = pool.take(CardType::Shan);
    const int g2 = pool.take(CardType::Shan);
    const int s1 = pool.take(CardType::Shan);
    const int s2 = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 4);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guojia", Role::Lord, 3, {g1, g2}, {}, {leb}));
    setup.seats.push_back(makeSeat("simayi", Role::Rebel, 3, {wuxie, s1, s2}));
    setup.deck = deck;
    setup.firstSeat = 0;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool wuxiePlayed = false;
    int wuxieRequests = 0;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::AskWuxie && req.player == 1 && req.target == 0) {
            ++wuxieRequests;
            resp.type = ResponseType::RespondCard;
            resp.cardIds = {wuxie};
            wuxiePlayed = true;
            return true;
        }
        if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && wuxiePlayed && wuxieRequests == 1 && !unexpected,
          "判定阶段在亮出判定牌前询问无懈可击，司马懿打出无懈可击");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("被无懈抵消后不亮出任何判定牌（Judge 事件 = 0）", countEvent(events, RenderEventType::Judge), 0);
    checkInt("无懈可击事件 = 1", countEvent(events, RenderEventType::Wuxie), 1);
    checkInt("Nullify 抵消事件 = 1", countEvent(events, RenderEventType::Nullify), 1);
    check(!hasTextContaining(events, "天妒"), "没有判定生效，天妒不触发");
    check(snapshotJudgeIds(snap, 0).empty(), "郭嘉判定区的乐不思蜀被抵消并移入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {g1, g2, deck[0], deck[1]}),
          "乐不思蜀未生效（不跳过出牌阶段），郭嘉摸牌阶段正常摸牌");
    check(sameIdSet(snapshotHandIds(snap, 1), {s1, s2}), "司马懿打出的无懈可击离开手牌");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(containsId(disc, leb) && containsId(disc, wuxie), "乐不思蜀与无懈可击进入弃牌堆");
}

void testJianxiongConversion() {
    section("4z. 奸雄：获得造成伤害的转化牌之实体牌（武圣红色牌当杀）");
    Pool pool;
    const int redCard = pool.take(CardType::WuGuFengDeng, Suit::Heart);
    const int filler = pool.take(CardType::Shan);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {redCard, filler}));
    setup.seats.push_back(makeSeat("caocao", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayAction(req, CardType::Sha, "wusheng", redCard);
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && !unexpected, "武圣转化杀结算完成");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("曹操受到 1 点伤害", snap.players[1].hp, 3);
    check(sameIdSet(snapshotHandIds(snap, 1), {redCard}), "奸雄获得造成伤害的实体牌（五谷丰登）并进入曹操手牌");
    check(!containsId(snapshotHandIds(snap, 0), redCard), "关羽已失去作为实体牌的红色牌");
    check(!containsId(snapshotDiscardIds(snap), redCard), "被奸雄获得的实体牌不进入弃牌堆");
    bool useOk = false;
    bool gainOk = false;
    for (const RenderEvent& ev : events) {
        if (ev.type == RenderEventType::UseCard && ev.skillId == "wusheng" && ev.cardId == redCard &&
            ev.cardType == static_cast<int>(CardType::Sha)) {
            useOk = true;
        }
        if (ev.type == RenderEventType::Gain && ev.player == 1 && ev.cardId == redCard) gainOk = true;
    }
    check(useOk && gainOk, "UseCard 标注武圣实体牌，Gain 事件显示曹操获得该实体牌");
}

void testLiuliKongcheng() {
    section("3y. 流离目标合法性：不可将杀转移给空城角色");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const int armor = pool.take(CardType::ZhugeLianNu);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("guanyu", Role::Lord, 4, {sha}));
    setup.seats.push_back(makeSeat("daqiao", Role::Rebel, 3, {}, {armor}));
    setup.seats.push_back(makeSeat("zhugeliang", Role::Rebel, 3, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) {
        check(false, "场景可加载");
        return;
    }
    bool played = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* chosen = nullptr;
                for (const ActionOption& opt : req.actions) {
                    if (opt.skillId.empty() && opt.cardType == static_cast<int>(CardType::Sha) &&
                        opt.cardIds == std::vector<int>{sha} && opt.targetIds == std::vector<int>{1}) {
                        chosen = &opt;
                        break;
                    }
                }
                if (chosen == nullptr) return false;
                applyOption(*chosen, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && !unexpected, "空城角色被排除后流离无可选目标，不询问发动也不请求选牌");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("大乔未发动流离，受到 1 点伤害", snap.players[1].hp, 2);
    check(snapshotEquipIds(snap, 1) == std::vector<int>({armor}), "大乔的装备未作为流离代价被弃置");
    check(!hasTextContaining(events, "流离"), "事件日志不包含流离发动");
}


void testMilitaryDeck() {
    section("8a. 军争篇 EX 52 牌牌库（160 牌 / 标准 108 切换与精确花色点数）");
    const std::vector<Card> standard = buildStandardDeck();
    const std::vector<Card> full = buildGameDeck(DeckMode::Military);
    const std::vector<Card> stdOnly = buildGameDeck(DeckMode::Standard);
    const std::vector<Card> extra = buildMilitaryExpansion();
    checkInt("军争完整牌库总张数 = 160", static_cast<int>(full.size()), 160);
    checkInt("标准模式牌库总张数 = 108", static_cast<int>(stdOnly.size()), 108);
    checkInt("EX 军争扩展张数 = 52", static_cast<int>(extra.size()), 52);
    bool prefixOk = stdOnly.size() == standard.size();
    for (std::size_t i = 0; i < standard.size() && i < stdOnly.size(); ++i) {
        if (stdOnly[i].id != standard[i].id || stdOnly[i].type != standard[i].type || stdOnly[i].suit != standard[i].suit ||
            stdOnly[i].rank != standard[i].rank) prefixOk = false;
    }
    check(prefixOk, "标准 108 牌模式与 buildStandardDeck 完全一致（回归兼容）");
    bool fullPrefix = full.size() == 160;
    for (std::size_t i = 0; i < stdOnly.size() && i < full.size(); ++i) {
        if (full[i].type != stdOnly[i].type || full[i].suit != stdOnly[i].suit || full[i].rank != stdOnly[i].rank) fullPrefix = false;
    }
    for (std::size_t i = 0; i < full.size(); ++i) if (full[i].id != static_cast<int>(i)) fullPrefix = false;
    check(fullPrefix, "军争 160 牌 = 标准 108 牌（id 0..107 不变）+ EX 52 牌（id 108..159 连续）");
    auto codesOf = [&extra](CardType t) {
        std::vector<int> v;
        for (const Card& c : extra) {
            if (c.type == t) v.push_back(static_cast<int>(c.suit) * 16 + static_cast<int>(c.rank));
        }
        return v;
    };
    auto countType = [&extra](CardType t) {
        int n = 0;
        for (const Card& c : extra) if (c.type == t) ++n;
        return n;
    };
    // 编码：S=r, H=16+r, C=32+r, D=48+r
    checkInt("EX 火杀 = 5", countType(CardType::HuoSha), 5);
    check(sameIdSet(codesOf(CardType::HuoSha), {20, 23, 26, 52, 53}), "火杀精确花色点数：♥4/7/10、♦4/5");
    checkInt("EX 雷杀 = 9", countType(CardType::LeiSha), 9);
    check(sameIdSet(codesOf(CardType::LeiSha), {4, 5, 6, 7, 8, 37, 38, 39, 40}), "雷杀精确花色点数：♠4-8、♣5-8");
    checkInt("EX 闪 = 9", countType(CardType::Shan), 9);
    check(sameIdSet(codesOf(CardType::Shan), {24, 25, 27, 28, 54, 55, 56, 58, 59}), "EX 闪精确花色点数：♥8/9/J/Q、♦6/7/8/10/J");
    checkInt("EX 桃 = 4", countType(CardType::Tao), 4);
    check(sameIdSet(codesOf(CardType::Tao), {21, 22, 50, 51}), "EX 桃精确花色点数：♥5/6、♦2/3");
    checkInt("EX 酒 = 5", countType(CardType::Jiu), 5);
    check(sameIdSet(codesOf(CardType::Jiu), {3, 9, 35, 41, 57}), "酒精确花色点数：♠3/9、♣3/9、♦9");
    checkInt("EX 铁索连环 = 6", countType(CardType::TieSuo), 6);
    check(sameIdSet(codesOf(CardType::TieSuo), {11, 12, 42, 43, 44, 45}), "铁索连环精确花色点数：♠J/Q、♣10/J/Q/K");
    checkInt("EX 火攻 = 3", countType(CardType::HuoGong), 3);
    check(sameIdSet(codesOf(CardType::HuoGong), {18, 19, 60}), "火攻精确花色点数：♥2/3、♦Q");
    checkInt("EX 兵粮寸断 = 2", countType(CardType::BingLiang), 2);
    check(sameIdSet(codesOf(CardType::BingLiang), {10, 36}), "兵粮寸断精确花色点数：♠10、♣4");
    checkInt("EX 无懈可击 = 3", countType(CardType::WuXieKeJi), 3);
    check(sameIdSet(codesOf(CardType::WuXieKeJi), {13, 17, 29}), "EX 无懈可击精确花色点数：♠K、♥A/K");
    check(sameIdSet(codesOf(CardType::GuDingDao), {1}) && cardCategory(CardType::GuDingDao) == CardCategory::Weapon && weaponRange(CardType::GuDingDao) == 2, "古锭刀：♠A、武器、攻击范围2");
    check(sameIdSet(codesOf(CardType::ZhuQueFan), {49}) && cardCategory(CardType::ZhuQueFan) == CardCategory::Weapon && weaponRange(CardType::ZhuQueFan) == 4, "朱雀羽扇：♦A、武器、攻击范围4");
    checkInt("EX 藤甲 = 2", countType(CardType::TengJia), 2);
    check(sameIdSet(codesOf(CardType::TengJia), {2, 34}), "藤甲精确花色点数：♠2、♣2");
    check(sameIdSet(codesOf(CardType::BaiYinShiZi), {33}) && cardCategory(CardType::BaiYinShiZi) == CardCategory::Armor, "白银狮子：♣A、防具");
    check(sameIdSet(codesOf(CardType::HuaLiu), {61}) && cardCategory(CardType::HuaLiu) == CardCategory::DefensiveHorse, "骅骝：♦K、+1 防御坐骑");
    checkInt("EX 总张数复核", countType(CardType::HuoSha) + countType(CardType::LeiSha) + countType(CardType::Shan) + countType(CardType::Tao) + countType(CardType::Jiu) + countType(CardType::TieSuo) + countType(CardType::HuoGong) + countType(CardType::BingLiang) + countType(CardType::WuXieKeJi) + countType(CardType::GuDingDao) + countType(CardType::ZhuQueFan) + countType(CardType::TengJia) + countType(CardType::BaiYinShiZi) + countType(CardType::HuaLiu), 52);
}

void testTieSuoRecast() {
    section("8b. 铁索连环重铸：置入弃牌堆并摸1张，不视为使用锦囊、不可无懈、不触发集智");
    Pool pool(DeckMode::Military);
    const int tie = pool.take(CardType::TieSuo, Suit::Club, 10);
    const int filler = pool.take(CardType::Tao);
    const int wuxie = pool.take(CardType::WuXieKeJi);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    if (tie < 0 || filler < 0 || wuxie < 0 || deck.size() < 4) { check(false, "关键牌可用"); return; }
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("huangyueying", Role::Lord, 3, {tie, filler}));
    setup.seats.push_back(makeSeat("simayi", Role::Rebel, 3, {wuxie}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) { check(false, "场景可加载"); return; }
    bool recastListed = false;
    bool recastSent = false;
    bool askedWuxie = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!recastSent) {
                recastListed = containsId(req.recastable, tie) && !containsId(req.recastable, filler);
                resp.type = ResponseType::Recast;
                resp.cardIds = {tie};
                recastSent = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        if (req.kind == RequestKind::AskWuxie) askedWuxie = true;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && recastSent && !unexpected, "铁索连环重铸流程完成，期间未产生无懈/其他请求");
    check(recastListed, "出牌阶段请求 recastable 仅列出手牌区带重铸标识的铁索连环");
    check(!askedWuxie, "重铸不可被无懈可击：对手持有无懈可击也未被询问");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("重铸未触发集智（事件无集智技能记录）", hasTextContaining(events, "集智") ? 1 : 0, 0);
    checkInt("重铸不视为使用锦囊（UseCard 事件 = 0）", countEvent(events, RenderEventType::UseCard), 0);
    check(hasTextContaining(events, "重铸"), "事件日志记录重铸");
    check(containsId(snapshotDiscardIds(snap), tie), "重铸的铁索连环置入弃牌堆");
    check(sameIdSet(snapshotHandIds(snap, 0), {filler, deck[0], deck[1], deck[2]}),
          "重铸后手牌 = 原手牌 + 摸牌阶段2张 - 铁索连环 + 重铸摸1张");
    check(sameIdSet(snapshotHandIds(snap, 1), {wuxie}), "对手无懈可击未被打出");
}

void testTieSuoUse() {
    section("8c. 铁索连环使用：指定1~2名角色横置/重置");
    Pool pool(DeckMode::Military);
    const int t1 = pool.take(CardType::TieSuo);
    const int t2 = pool.take(CardType::TieSuo);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {t1, t2}));
    setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
    setup.seats.push_back(makeSeat("zhaoyun", Role::Rebel, 4, {}));
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) { check(false, "场景可加载"); return; }
    int phase = 0;
    bool midOk = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (phase == 0) {
                const ActionOption* opt = findPlayActionTargets(req, CardType::TieSuo, "", t1, {1, 2});
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                phase = 1;
                return true;
            }
            if (phase == 1) {
                const GameSnapshot mid = engine.snapshot();
                midOk = mid.players[1].chained && mid.players[2].chained && !mid.players[0].chained;
                const ActionOption* opt = findPlayActionTargets(req, CardType::TieSuo, "", t2, {1});
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                phase = 2;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && !unexpected, "两次铁索连环使用完成");
    check(midOk, "第一次对两名角色使用铁索连环：seat1、seat2 横置");
    const GameSnapshot snap = engine.snapshot();
    check(!snap.players[1].chained && snap.players[2].chained && !snap.players[0].chained,
          "第二次对 seat1 使用铁索连环：seat1 重置解除连环，seat2 保持横置");
    const std::vector<int> disc = snapshotDiscardIds(snap);
    check(containsId(disc, t1) && containsId(disc, t2), "两张铁索连环结算后均进入弃牌堆");
}

void testChainPropagation() {
    section("8d. 连环传导：当前回合角色起逆时针、藤甲火伤+1、白银狮子锁1伤、重置与基数只影响当次");
    Pool pool(DeckMode::Military);
    const int huoSha = pool.take(CardType::HuoSha);
    const int teng1 = pool.take(CardType::TengJia);
    const int teng2 = pool.take(CardType::TengJia);
    const int baiyin = pool.take(CardType::BaiYinShiZi);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
    ScenarioSetup setup;
    ScenarioSeat s0 = makeSeat("lvmeng", Role::Rebel, 4, {}, {baiyin});
    s0.chained = true;
    ScenarioSeat s1 = makeSeat("ganning", Role::Renegade, 4, {});
    s1.chained = true;
    ScenarioSeat s2 = makeSeat("sunquan", Role::Lord, 4, {huoSha});
    ScenarioSeat s3 = makeSeat("zhangfei", Role::Rebel, 4, {}, {teng1});
    s3.chained = true;
    ScenarioSeat s4 = makeSeat("zhaoyun", Role::Rebel, 4, {}, {teng2});
    s4.chained = true;
    setup.seats = {s0, s1, s2, s3, s4};
    setup.deck = deck;
    setup.firstSeat = 2;  // 当前回合角色 seat2 使用火杀；传导应从 seat2 起逆时针绕桌
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) { check(false, "场景可加载"); return; }
    bool played = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 2) {
            if (!played) {
                const ActionOption* opt = findPlayActionTargets(req, CardType::HuoSha, "", huoSha, {3});
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && !unexpected, "火杀对横置的 seat3 结算完成");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("seat2 攻击者体力不变", snap.players[2].hp, 4);
    checkInt("seat3 原目标：藤甲火焰伤害 +1 → 受到 2 点", snap.players[3].hp, 2);
    checkInt("seat4 首个传导目标：藤甲再 +1 → 以基数2+1 受到 3 点", snap.players[4].hp, 1);
    checkInt("seat0 传导目标：白银狮子锁为 1 点（不改变后续基数）", snap.players[0].hp, 3);
    checkInt("seat1 最后传导目标：仍按原基数 2 受到 2 点", snap.players[1].hp, 2);
    check(!snap.players[0].chained && !snap.players[1].chained && !snap.players[2].chained &&
              !snap.players[3].chained && !snap.players[4].chained,
          "所有横置角色结算后均已重置");
    std::vector<int> dmgTargets;
    std::vector<int> dmgValues;
    bool natureOk = true;
    for (const RenderEvent& ev : events) {
        if (ev.type != RenderEventType::Damage) continue;
        dmgTargets.push_back(ev.target);
        dmgValues.push_back(ev.value);
        if (ev.value2 != static_cast<int>(DamageNature::Fire)) natureOk = false;
    }
    check(dmgTargets == std::vector<int>({3, 4, 0, 1}),
          "连环传导顺序：从当前回合角色 seat2 起逆时针 → seat3 原目标 → seat4 → seat0 → seat1");
    check(dmgValues == std::vector<int>({2, 3, 1, 2}),
          "各次实际伤害值：seat3=2（藤甲）、seat4=3（藤甲）、seat0=1（白银狮子锁伤）、seat1=2（原基数）");
    check(natureOk, "全部伤害事件保持火焰属性");
}

void testNonElementalNoChain() {
    section("8e. 普通伤害不触发连环传导，也不重置横置状态");
    Pool pool;
    const int sha = pool.take(CardType::Sha);
    const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
    ScenarioSetup setup;
    setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}));
    ScenarioSeat s1 = makeSeat("zhangfei", Role::Rebel, 4, {});
    s1.chained = true;
    ScenarioSeat s2 = makeSeat("zhaoyun", Role::Rebel, 4, {});
    s2.chained = true;
    setup.seats.push_back(s1);
    setup.seats.push_back(s2);
    setup.deck = deck;
    Engine engine(GameConfig{});
    if (!engine.beginScenario(setup)) { check(false, "场景可加载"); return; }
    bool played = false;
    bool unexpected = false;
    const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
        if (req.kind == RequestKind::PlayAction && req.player == 0) {
            if (!played) {
                const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                if (opt == nullptr) return false;
                applyOption(*opt, resp);
                played = true;
                return true;
            }
            return false;
        }
        if (req.kind == RequestKind::PlayAction) return false;
        unexpected = true;
        return false;
    });
    check(dr.ok && dr.stopped && played && !unexpected, "普通杀结算完成");
    const std::vector<RenderEvent> events = engine.drainEvents();
    const GameSnapshot snap = engine.snapshot();
    checkInt("seat1 受到普通伤害 1 点", snap.players[1].hp, 3);
    checkInt("seat2 未受到传导伤害", snap.players[2].hp, 4);
    check(snap.players[1].chained && snap.players[2].chained, "普通伤害后横置状态保持，不重置也不传导");
    checkInt("Damage 事件仅 1 次", countEvent(events, RenderEventType::Damage), 1);
}

void testJiuMechanics() {
    section("8f. 酒：出牌阶段限一次且下一张杀伤害+1；濒死自救不受次数限制且不置酒状态");
    {
        Pool pool(DeckMode::Military);
        const int jiu1 = pool.take(CardType::Jiu);
        const int jiu2 = pool.take(CardType::Jiu);
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {jiu1, jiu2, sha}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "酒增伤场景可加载"); return; }
        int phase = 0;
        bool drunkAfterJiu = false;
        bool secondJiuBlocked = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Jiu, "", jiu1);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                if (phase == 1) {
                    drunkAfterJiu = engine.snapshot().players[0].drunk;
                    secondJiuBlocked = true;
                    for (const ActionOption& a : req.actions) {
                        if (a.cardType == static_cast<int>(CardType::Jiu)) secondJiuBlocked = false;
                    }
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 2;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected, "酒增伤流程正常停止");
        check(drunkAfterJiu, "出牌阶段使用酒后 drunk = true");
        check(secondJiuBlocked, "同一回合内第二张【酒】不再列入出牌选项（每回合限一次）");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        checkInt("酒杀令张飞受到 2 点伤害", snap.players[1].hp, 2);
        check(!snap.players[0].drunk, "【杀】结算后消耗酒标记（drunk = false）");
        int dmgValue = 0;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Damage && ev.target == 1) dmgValue = ev.value;
        checkInt("Damage 事件伤害值 = 1+1 = 2", dmgValue, 2);
    }
    {
        Pool pool(DeckMode::Military);
        const int atkJiu = pool.take(CardType::Jiu);
        const int sha = pool.take(CardType::Sha);
        const int j1 = pool.take(CardType::Jiu);
        const int j2 = pool.take(CardType::Jiu);
        const int j3 = pool.take(CardType::Jiu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 1, {j1, j2, j3}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {atkJiu, sha}));
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "濒死酒自救场景可加载"); return; }
        int phase = 0;
        int taoSelfAsks = 0;
        bool firstCandidatesOk = false;
        bool secondCandidatesOk = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Jiu, "", atkJiu);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                if (phase == 1) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 2;
                    return true;
                }
                if (phase == 2) {
                    resp.type = ResponseType::EndPlay;
                    phase = 3;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "tao_self") {
                ++taoSelfAsks;
                if (taoSelfAsks == 1) {
                    firstCandidatesOk = containsId(req.cards, j1) && containsId(req.cards, j2) && containsId(req.cards, j3);
                    resp.type = ResponseType::RespondCard;
                    resp.cardIds = {j1};
                    return true;
                }
                if (taoSelfAsks == 2) {
                    secondCandidatesOk = containsId(req.cards, j2) && containsId(req.cards, j3) && !containsId(req.cards, j1);
                    resp.type = ResponseType::RespondCard;
                    resp.cardIds = {j2};
                    return true;
                }
                return false;
            }
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected, "酒杀濒死连续两【酒】自救流程正常停止");
        checkInt("处于濒死状态的 seat0 连续两次被询问自救", taoSelfAsks, 2);
        check(firstCandidatesOk && secondCandidatesOk, "两次自救候选均为手牌中的【酒】（第一次三张、第二次剩余两张）");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        check(snap.players[0].alive && snap.players[0].hp == 1, "seat0 濒死时连续使用两张【酒】脱离濒死，体力回复至 1");
        check(!snap.players[0].drunk, "濒死自救使用的【酒】不进入酒状态（drunk = false）");
        check(sameIdSet(snapshotHandIds(snap, 0), {j3, deck[2], deck[3]}), "seat0 剩余手牌 = 未使用的第三张酒 + 其摸牌阶段2张");
        check(containsId(snapshotDiscardIds(snap), j1) && containsId(snapshotDiscardIds(snap), j2), "自救用掉的两张【酒】进入弃牌堆");
        bool dmg2 = false;
        for (const RenderEvent& ev : events) {
            if (ev.type == RenderEventType::Damage && ev.target == 0 && ev.value == 2) dmg2 = true;
        }
        check(dmg2, "seat1 酒杀造成 2 点伤害使 seat0 体力降至 -1，需两张酒回复至 1");
    }
}

void testHuoGong() {
    section("8g. 火攻：目标展示手牌 → 使用者弃同花色手牌 → 1点火焰伤害（触发连环/藤甲）；可取消放弃");
    {
        Pool pool(DeckMode::Military);
        const int huoGong = pool.take(CardType::HuoGong, Suit::Diamond, 12);
        const int matchHeart = pool.take(CardType::Shan, Suit::Heart, 2);
        const int wrongCard = pool.take(CardType::Sha, Suit::Spade, 7);
        const int shownHeart = pool.take(CardType::Tao, Suit::Heart, 4);
        const int otherTargetCard = pool.take(CardType::Sha, Suit::Club, 2);
        const int teng = pool.take(CardType::TengJia);
        std::vector<int> deck;
        for (int i = 0; i < 6; ++i) { const int id = pool.take(CardType::Shan, Suit::Diamond); if (id >= 0) deck.push_back(id); }
        if (huoGong < 0 || matchHeart < 0 || wrongCard < 0 || shownHeart < 0 || otherTargetCard < 0 || teng < 0 || deck.size() < 4) {
            check(false, "火攻测试关键牌可用");
            return;
        }
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {huoGong, matchHeart, wrongCard}));
        ScenarioSeat t1 = makeSeat("zhangfei", Role::Rebel, 4, {shownHeart, otherTargetCard}, {teng});
        t1.chained = true;
        setup.seats.push_back(t1);
        ScenarioSeat t2 = makeSeat("zhaoyun", Role::Rebel, 4, {});
        t2.chained = true;
        setup.seats.push_back(t2);
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "火攻场景可加载"); return; }
        bool played = false;
        bool shownOk = false;
        bool candidatesOk = false;
        bool showcaseOk = false;
        bool showcaseSnapOk = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::HuoGong, "", huoGong, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseCards && req.purpose == "huogong_show" && req.player == 1) {
                shownOk = req.title == "火攻" && req.cards == std::vector<int>({shownHeart, otherTargetCard});
                resp.type = ResponseType::Choose;
                resp.cardIds = {shownHeart};
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.purpose == "huogong_discard" && req.player == 0) {
                candidatesOk = req.canCancel && req.cards == std::vector<int>({matchHeart});
                showcaseOk = req.showcaseCards.size() == 1 && req.showcaseCards[0].id == shownHeart &&
                             req.showcaseCards[0].type == CardType::Tao && req.showcaseCards[0].suit == Suit::Heart &&
                             req.showcaseCards[0].rank == 4;
                const GameSnapshot activeSnap = engine.snapshot();
                showcaseSnapOk = activeSnap.activeShowcase.size() == 1 && activeSnap.activeShowcase[0].id == shownHeart &&
                                 activeSnap.activeShowcase[0].type == CardType::Tao && activeSnap.activeShowcase[0].suit == Suit::Heart &&
                                 activeSnap.activeShowcase[0].rank == 4;
                resp.type = ResponseType::Choose;
                resp.cardIds = {matchHeart};
                return true;
            }
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && played && !unexpected, "火攻结算完成无意外请求");
        check(shownOk, "火攻先由目标角色从两张手牌中选择一张展示");
        check(candidatesOk, "火攻弃牌候选仅包含与展示牌同花色的手牌，且允许取消放弃");
        check(showcaseOk, "火攻弃牌请求持续携带完整展示牌实体（id/type/suit/rank）");
        check(showcaseSnapOk, "火攻展示牌同时进入 GameSnapshot.activeShowcase 持续透传");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        check(snap.activeShowcase.empty(), "火攻弃牌结算完成后 activeShowcase 自动清除");
        checkInt("seat1 原目标：火攻1点 + 藤甲火焰+1 = 受到 2 点", snap.players[1].hp, 2);
        checkInt("seat2 连环传导：同来源同属性同伤害值基数 2 → 受到 2 点", snap.players[2].hp, 2);
        check(!snap.players[1].chained && !snap.players[2].chained, "火攻火焰伤害触发连环后双方重置");
        check(sameIdSet(snapshotHandIds(snap, 1), {shownHeart, otherTargetCard}), "目标仅展示手牌，未失去所展示牌");
        check(sameIdSet(snapshotHandIds(snap, 0), {wrongCard, deck[0], deck[1]}), "seat0 使用火攻并弃置 matchHeart 后手牌正确");
        const std::vector<int> disc = snapshotDiscardIds(snap);
        check(containsId(disc, huoGong) && containsId(disc, matchHeart), "火攻实体牌与弃置的同花色手牌进入弃牌堆");
        bool dmgOk = true;
        std::vector<int> targets;
        std::vector<int> vals;
        for (const RenderEvent& ev : events) {
            if (ev.type != RenderEventType::Damage) continue;
            targets.push_back(ev.target);
            vals.push_back(ev.value);
            if (ev.value2 != static_cast<int>(DamageNature::Fire)) dmgOk = false;
        }
        check(targets == std::vector<int>({1, 2}) && vals == std::vector<int>({2, 2}) && dmgOk,
              "火攻伤害事件：先 seat1 后 seat2，均火焰属性值2（含藤甲与传导）");
    }
    {
        Pool pool(DeckMode::Military);
        const int huoGong = pool.take(CardType::HuoGong);
        const int matchHeart = pool.take(CardType::Shan, Suit::Heart, 2);
        const int targetCard = pool.take(CardType::Tao, Suit::Heart, 4);
        const int deckCard = pool.take(CardType::Shan, Suit::Diamond, 2);
        const int deckCard2 = pool.take(CardType::Shan, Suit::Diamond, 3);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {huoGong, matchHeart}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {targetCard}));
        setup.deck = {deckCard, deckCard2};
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "火攻取消场景可加载"); return; }
        bool played = false;
        bool cancelled = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::HuoGong, "", huoGong, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseCards && req.purpose == "huogong_show") {
                resp.type = ResponseType::Choose;
                resp.cardIds = {targetCard};
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.purpose == "huogong_discard") {
                cancelled = req.canCancel && req.showcaseCards.size() == 1 && req.showcaseCards[0].id == targetCard &&
                            req.showcaseCards[0].type == CardType::Tao && req.showcaseCards[0].suit == Suit::Heart && req.showcaseCards[0].rank == 4 &&
                            engine.snapshot().activeShowcase.size() == 1 && engine.snapshot().activeShowcase[0].id == targetCard;
                resp.type = ResponseType::Pass;
                return true;
            }
            return false;
        });
        check(dr.ok && dr.stopped && played && cancelled, "火攻取消：弃牌阶段可放弃，不弃牌也不造成伤害");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        check(snap.activeShowcase.empty(), "火攻取消结算后 activeShowcase 清除");
        checkInt("取消后 seat1 体力不变", snap.players[1].hp, 4);
        checkInt("取消后无伤害事件", countEvent(events, RenderEventType::Damage), 0);
        check(sameIdSet(snapshotHandIds(snap, 0), {matchHeart, deckCard, deckCard2}), "取消后同花色手牌仍保留在手中");
    }
}

void testBingLiang() {
    section("8h. 兵粮寸断：使用距离≤1受坐骑/马术影响；判定不为梅花跳过摸牌阶段、梅花失效");
    auto runRangeCase = [](const std::string& general, bool offensiveHorse, const std::vector<int>& expected) {
        Pool pool(DeckMode::Military);
        const int bing = pool.take(CardType::BingLiang);
        const int defHorse = pool.take(CardType::DiLu);
        const int offHorse = pool.take(CardType::ChiTu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat(general, Role::Lord, 4, {bing}, offensiveHorse ? std::vector<int>{offHorse} : std::vector<int>{}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {defHorse}));
        setup.seats.push_back(makeSeat("zhaoyun", Role::Rebel, 4, {}));
        setup.seats.push_back(makeSeat("ganning", Role::Renegade, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "兵粮距离场景可加载"); return; }
        std::vector<int> seen;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            (void)resp;
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                for (const ActionOption& a : req.actions) {
                    if (a.cardType != static_cast<int>(CardType::BingLiang) || a.cardIds != std::vector<int>{bing}) continue;
                    for (int t : a.targetIds) if (!containsId(seen, t)) seen.push_back(t);
                }
                return false;
            }
            return false;
        });
        std::string seenText;
        for (int t : seen) seenText += std::to_string(t) + " ";
        checkImpl(dr.stopped && sameIdSet(seen, expected), general + (offensiveHorse ? " + -1马" : "") + "：兵粮寸断合法目标集合符合距离计算", "seen=" + seenText);
    };
    runRangeCase("sunquan", false, {3});       // seat1 装备+1马使距离=2；seat2 基础距离2；仅 seat3 距离1
    runRangeCase("sunquan", true, {1, 2, 3});  // 进攻马-1：seat1 1+1-1=1，seat2 2-1=1，seat3 1
    runRangeCase("machao", false, {1, 2, 3});  // 马术-1：seat1 1+1-1=1，seat2 2-1=1，seat3 1

    auto runJudgeCase = [](bool clubJudge) {
        const std::string label = clubJudge ? "判定为梅花：兵粮寸断失效" : "判定不为梅花：跳过摸牌阶段";
        Pool pool(DeckMode::Military);
        const int bing = pool.take(CardType::BingLiang);
        const int judgeCard = clubJudge ? pool.take(CardType::Sha, Suit::Club) : pool.take(CardType::Sha, Suit::Spade);
        std::vector<int> deck;
        const int d0 = pool.take(CardType::Shan, Suit::Diamond);
        const int d1 = pool.take(CardType::Shan, Suit::Diamond);
        deck.push_back(d0);
        deck.push_back(d1);
        deck.push_back(judgeCard);
        std::vector<int> after;
        for (int i = 0; i < 4; ++i) { const int id = pool.take(CardType::Shan, Suit::Diamond); if (id >= 0) { after.push_back(id); deck.push_back(id); } }
        if (bing < 0 || judgeCard < 0 || after.size() < 2) { check(false, label + "：关键牌可用"); return; }
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {bing}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, label + "：场景可加载"); return; }
        int phase = 0;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::BingLiang, "", bing, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                resp.type = ResponseType::EndPlay;
                phase = 2;
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected, label + "：流程正常停止在张飞出牌阶段");
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        checkInt(label + "：当前回合角色 = seat1", snap.currentPlayer, 1);
        check(snapshotJudgeIds(snap, 1).empty(), label + "：兵粮寸断结算后离开判定区");
        check(containsId(snapshotDiscardIds(snap), bing) && containsId(snapshotDiscardIds(snap), judgeCard),
              label + "：兵粮寸断与判定牌进入弃牌堆");
        int p1Draws = 0;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Draw && ev.player == 1) ++p1Draws;
        if (clubJudge) {
            check(sameIdSet(snapshotHandIds(snap, 1), {after[0], after[1]}), label + "：张飞摸牌阶段正常摸两张");
            checkInt(label + "：张飞摸牌事件 = 1", p1Draws, 1);
            check(!hasTextContaining(events, "跳过摸牌阶段"), label + "：未跳过摸牌阶段");
        } else {
            check(snapshotHandIds(snap, 1).empty(), label + "：张飞跳过摸牌阶段，手牌为空");
            checkInt(label + "：张飞无摸牌事件", p1Draws, 0);
            check(hasTextContaining(events, "跳过摸牌阶段"), label + "：日志包含跳过摸牌阶段");
        }
    };
    runJudgeCase(true);
    runJudgeCase(false);
}

void testMilitaryEquipment() {
    section("8i. 军争装备：古锭刀/朱雀羽扇/藤甲/白银狮子/骅骝全部效果");
    // ---- 古锭刀：目标没有手牌时杀伤害+1 ----
    auto runGuding = [](bool targetHasHand) {
        Pool pool(DeckMode::Military);
        const int guding = pool.take(CardType::GuDingDao);
        const int sha = pool.take(CardType::Sha);
        const int extra = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}, {guding}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, targetHasHand ? std::vector<int>{extra} : std::vector<int>{}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "古锭刀场景可加载"); return; }
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            return false;
        });
        check(dr.ok && dr.stopped && played, std::string("古锭刀") + (targetHasHand ? "目标有手牌" : "目标空手牌") + "：流程正常");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        int dmg = 0;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Damage && ev.target == 1) dmg = ev.value;
        if (targetHasHand) {
            check(dmg == 1 && snap.players[1].hp == 3, "古锭刀：目标有手牌时伤害不加，仍为 1 点");
        } else {
            check(dmg == 2 && snap.players[1].hp == 2, "古锭刀：使用杀对空手牌目标造成伤害时 +1（1→2）");
        }
    };
    runGuding(false);
    runGuding(true);
    // ---- 朱雀羽扇：询问发动，普通杀改当火杀（对藤甲生效且火伤+1） ----
    {
        Pool pool(DeckMode::Military);
        const int zhuque = pool.take(CardType::ZhuQueFan);
        const int sha = pool.take(CardType::Sha);
        const int teng = pool.take(CardType::TengJia);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}, {zhuque}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {teng}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "朱雀羽扇场景可加载"); return; }
        int phase = 0;
        bool asked = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.purpose == "zhuque" && req.player == 0) {
                asked = req.skillId == "zhuque" && req.options.size() >= 2 && req.options[0] == "发动";
                resp.type = ResponseType::Choose;
                resp.option = 0;
                return true;
            }
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected && asked, "朱雀羽扇：使用普通杀时询问是否发动，选择发动后结算完成");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        checkInt("朱雀羽扇：普通杀转为火杀后对藤甲有效且藤甲火焰伤害+1 → 2 点", snap.players[1].hp, 2);
        bool useOk = false;
        bool dmgOk = false;
        for (const RenderEvent& ev : events) {
            if (ev.type == RenderEventType::UseCard && ev.cardId == sha && ev.cardType == static_cast<int>(CardType::HuoSha) && ev.skillId == "zhuque") useOk = true;
            if (ev.type == RenderEventType::Damage && ev.target == 1 && ev.value == 2 && ev.value2 == static_cast<int>(DamageNature::Fire)) dmgOk = true;
        }
        check(useOk && dmgOk, "朱雀羽扇：UseCard 为火杀且伤害事件为火焰 2 点");
    }
    // ---- 藤甲：南蛮入侵/万箭齐发无效；普通杀无效；青釭剑无视；火伤+1 ----
    {
        Pool pool(DeckMode::Military);
        const int nanman = pool.take(CardType::NanManRuQin);
        const int wanjian = pool.take(CardType::WanJianQiFa);
        const int teng = pool.take(CardType::TengJia);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {nanman, wanjian}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {teng}));
        setup.seats.push_back(makeSeat("zhaoyun", Role::Rebel, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "藤甲群攻场景可加载"); return; }
        int phase = 0;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                if (phase == 1) {
                    const ActionOption* opt = findPlayAction(req, CardType::WanJianQiFa, "", wanjian);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 2;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && !unexpected, "藤甲对南蛮入侵/万箭齐发无效：未向藤甲角色请求响应，流程完成");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        checkInt("藤甲角色免疫南蛮入侵与万箭齐发：体力保持 4", snap.players[1].hp, 4);
        checkInt("无藤甲角色 seat2 依次受到南蛮/万箭各1点 → 体力2", snap.players[2].hp, 2);
        checkInt("两次藤甲无效抵消事件", countEvent(events, RenderEventType::Nullify), 2);
        check(hasTextContaining(events, "藤甲") && hasTextContaining(events, "南蛮入侵") && hasTextContaining(events, "万箭齐发"),
              "事件文本记录藤甲令南蛮入侵/万箭齐发无效");
    }
    auto runShaVsTeng = [](bool withQinggang) {
        Pool pool(DeckMode::Military);
        const int sha = pool.take(CardType::Sha);
        const int teng = pool.take(CardType::TengJia);
        const int qinggang = pool.take(CardType::QingGangJian);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {sha}, withQinggang ? std::vector<int>{qinggang} : std::vector<int>{}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {teng}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "藤甲普杀场景可加载"); return; }
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            return false;
        });
        check(dr.ok && dr.stopped && played, std::string("藤甲普通杀") + (withQinggang ? "（青釭剑）" : "") + "：流程完成");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        if (withQinggang) {
            checkInt("青釭剑无视藤甲：普通杀生效造成 1 点伤害（体力3）", snap.players[1].hp, 3);
            checkInt("青釭剑无视藤甲：不产生藤甲无效事件", countEvent(events, RenderEventType::Nullify), 0);
            checkInt("青釭剑伤害事件 1 次", countEvent(events, RenderEventType::Damage), 1);
        } else {
            checkInt("藤甲令普通杀无效：体力保持 4", snap.players[1].hp, 4);
            checkInt("藤甲令普通杀无效：无伤害事件", countEvent(events, RenderEventType::Damage), 0);
            checkInt("藤甲令普通杀无效：Nullify 事件 = 1", countEvent(events, RenderEventType::Nullify), 1);
            check(hasTextContaining(events, "普通【杀】无效"), "事件文本说明普通杀被藤甲无效");
        }
    };
    runShaVsTeng(false);
    runShaVsTeng(true);
    {
        Pool pool(DeckMode::Military);
        const int huoSha = pool.take(CardType::HuoSha);
        const int teng = pool.take(CardType::TengJia);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {huoSha}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {teng}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "藤甲火杀场景可加载"); return; }
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::HuoSha, "", huoSha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            return false;
        });
        check(dr.ok && dr.stopped && played, "火杀对藤甲流程完成");
        const GameSnapshot snap = engine.snapshot();
        checkInt("藤甲受到火焰伤害 +1：火杀基础1 → 最终2点（体力2）", snap.players[1].hp, 2);
    }
    // ---- 白银狮子：锁伤1 + 失去时回复1体力 ----
    {
        Pool pool(DeckMode::Military);
        const int jiu = pool.take(CardType::Jiu);
        const int sha = pool.take(CardType::Sha);
        const int baiyin = pool.take(CardType::BaiYinShiZi);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {jiu, sha}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {baiyin}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "白银狮子锁伤场景可加载"); return; }
        int phase = 0;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Jiu, "", jiu);
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 1;
                    return true;
                }
                if (phase == 1) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    phase = 2;
                    return true;
                }
                return false;
            }
            return false;
        });
        check(dr.ok && dr.stopped, "酒杀命中白银狮子流程完成");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        int dmg = 0;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Damage && ev.target == 1) dmg = ev.value;
        check(dmg == 1 && snap.players[1].hp == 3, "白银狮子：酒杀基础伤害2 > 1 被改为1点（体力4→3）");
        check(hasTextContaining(events, "白银狮子") && hasTextContaining(events, "改为1点"), "事件文本记录白银狮子锁伤");
    }
    {
        Pool pool(DeckMode::Military);
        const int baiyin = pool.take(CardType::BaiYinShiZi);
        const int shun = pool.take(CardType::ShunShouQianYang);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {shun}));
        setup.seats.push_back(makeSeat("zhugeliang", Role::Rebel, 2, {}, {baiyin}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "白银狮子回血场景可加载"); return; }
        bool played = false;
        bool chose = false;
        bool unexpected = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::ShunShouQianYang, "", shun, {1});
                    if (opt == nullptr) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.purpose == "shunshou" && req.player == 0) {
                chose = req.optionCards == std::vector<int>({baiyin});
                resp.type = ResponseType::Choose;
                resp.option = 0;
                return true;
            }
            unexpected = true;
            return false;
        });
        check(dr.ok && dr.stopped && played && chose && !unexpected, "顺手牵羊获得白银狮子流程完成");
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(snapshotEquipIds(snap, 1).empty() && containsId(snapshotHandIds(snap, 0), baiyin), "seat1 的白银狮子被顺走后进入 seat0 手牌");
        checkInt("白银狮子失去后 seat1 回复1点体力：2→3", snap.players[1].hp, 3);
        bool healed = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Heal && ev.player == 1 && ev.value == 1) healed = true;
        check(healed, "产生 seat1 回复1点体力的事件");
    }
    // ---- 骅骝：+1 防御坐骑 ----
    {
        Pool pool(DeckMode::Military);
        const int hualiu = pool.take(CardType::HuaLiu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats.push_back(makeSeat("sunquan", Role::Lord, 4, {}));
        setup.seats.push_back(makeSeat("zhangfei", Role::Rebel, 4, {}, {hualiu}));
        setup.seats.push_back(makeSeat("zhaoyun", Role::Rebel, 4, {}));
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "骅骝场景可加载"); return; }
        checkInt("骅骝：其他角色计算与装备者的距离+1（3人局相邻 1→2）", engine.distance(0, 1), 2);
        checkInt("对照组：其他角色与未装备坐骑的 seat2 距离仍为1", engine.distance(0, 2), 1);
    }
}

#include "expansion_tests.inc"

struct AiRun {
    bool finished = false;
    int actions = 0;
    int errors = 0;
    int winnerSide = -1;
    std::string winnerText;
    std::string digest;
    ReplayData replay;
    std::string firstError;
};

AiRun runAiGame(GameConfig cfg, int maxActions) {
    cfg.humanSeats = 0;
    AiRun run;
    Engine engine(cfg);
    StandardAI ai;
    engine.start();
    auto collectErrors = [&run, &engine]() {
        std::vector<RenderEvent> events = engine.drainEvents();
        for (const RenderEvent& ev : events) {
            if (ev.type == RenderEventType::Error) {
                ++run.errors;
                if (run.firstError.empty()) run.firstError = ev.text;
            }
        }
    };
    collectErrors();
    while (!engine.finished() && engine.waiting() && run.actions < maxActions) {
        const GameSnapshot snap = engine.snapshot();
        const ActionRequest req = *engine.pendingRequest();
        ActionResponse resp = ai.decide(snap, req);
        resp.requestId = req.requestId;
        engine.submitResponse(resp);
        ++run.actions;
        collectErrors();
    }
    collectErrors();
    run.finished = engine.finished();
    const GameSnapshot snap = engine.snapshot();
    run.winnerSide = snap.winnerSide;
    run.winnerText = snap.winnerText;
    run.digest = snapshotDigest(snap);
    captureReplayMeta(run.replay, engine);
    run.replay.actions = engine.actionLog();
    return run;
}

void testAiAndReplay() {
    section("7. AI 自动对局 + 录像 Event Sourcing 重放一致性");

    struct GameCase {
        const char* label;
        std::uint32_t seed;
        int players;
        std::vector<std::string> heroes;
        std::vector<Role> roles;
        TurnTimerMode timerMode;
        int turnTimeMs;
    };
    std::vector<GameCase> cases;
    cases.push_back({"5人随机武将 seed=20261227", 20261227u, 5, {}, {}, TurnTimerMode::Unlimited, 30000});
    cases.push_back({"5人随机武将 seed=42", 42u, 5, {}, {}, TurnTimerMode::Unlimited, 30000});
    cases.push_back({"4人指定武将（曹操/刘备/孙权/吕布） seed=777", 777u, 4,
                     {"caocao", "liubei", "sunquan", "lvbu"}, {Role::Lord, Role::Rebel, Role::Rebel, Role::Renegade},
                     TurnTimerMode::Limited, 15000});

    for (std::size_t caseIndex = 0; caseIndex < cases.size(); ++caseIndex) {
        const GameCase& gc = cases[caseIndex];
        GameConfig cfg;
        cfg.seed = gc.seed;
        cfg.playerCount = gc.players;
        cfg.humanSeats = 0;
        cfg.timerMode = gc.timerMode;
        cfg.turnTimeMs = gc.turnTimeMs;
        cfg.forcedHeroes = gc.heroes;
        cfg.forcedRoles = gc.roles;

        std::cout << "  -- " << gc.label << " --\n";
        const AiRun run = runAiGame(cfg, 60000);
        checkImpl(run.finished, std::string("AI 完整打完一局：") + gc.label,
                  "动作数 " + std::to_string(run.actions) + "，未终局");
        checkImpl(run.errors == 0, std::string("对局零非法响应（无 Error 事件）：") + gc.label,
                  "错误 " + std::to_string(run.errors) + " 次，首个: " + run.firstError);
        check(run.winnerSide >= 0 && run.winnerSide <= 2, std::string("产生合法获胜方：") + gc.label);
        check(run.actions > 20, std::string("对局动作数 > 20：") + gc.label);

        // --- replay round trip ---
        const std::string text = serializeReplay(run.replay);
        ReplayData parsed;
        std::string parseError;
        const bool parsedOk = parseReplay(text, parsed, parseError);
        checkImpl(parsedOk, std::string("录像 JSON 解析成功：") + gc.label, parseError);
        if (!parsedOk) continue;
        checkInt("录像动作数量一致", static_cast<int>(parsed.actions.size()), run.actions);
        checkStr("录像摘要一致", parsed.finalDigest, run.digest);
        check(parsed.seats.size() == static_cast<std::size_t>(gc.players), "录像座位数量正确");
        check(parsed.finished && parsed.winnerSide == run.winnerSide, "录像终局信息一致");
        if (gc.timerMode == TurnTimerMode::Limited) {
            check(parsed.timerMode == TurnTimerMode::Limited && parsed.turnTimeMs == 15000, "录像保留限时设置与时长");
        }

        ReplayDriver driver;
        std::string replayError;
        const bool began = driver.begin(parsed, replayError);
        checkImpl(began, std::string("重放引擎初始化并校验座位：") + gc.label, replayError);
        if (!began) continue;
        const bool replayFinished = driver.stepToEnd();
        const GameSnapshot replayed = driver.engine().snapshot();
        const std::string replayDigest = snapshotDigest(replayed);
        checkImpl(replayFinished, std::string("重放执行至终局：") + gc.label,
                  "已执行 " + std::to_string(driver.cursor()) + "/" + std::to_string(driver.total()));
        checkImpl(replayDigest == run.digest, std::string("重放最终快照摘要完全一致：") + gc.label,
                  "原 " + run.digest + "，重放 " + replayDigest);
        check(replayed.finished && replayed.winnerSide == run.winnerSide && replayed.winnerText == run.winnerText,
              std::string("重放终局胜方与文案一致：") + gc.label);
        checkInt("重放消耗全部动作", driver.cursor(), run.actions);

        // --- internally inconsistent replay data must be rejected ---
        if (caseIndex == 0 && parsed.seats.size() > 1) {
            ReplayData bad = parsed;
            bad.seats[1].generalId = "__no_such_general__";
            ReplayDriver badDriver;
            std::string badError;
            const bool badBegan = badDriver.begin(bad, badError);
            check(!badBegan && !badError.empty(), "重放座位武将与引擎分配不一致时被校验拒绝");
        }
    }
}

int runAll() {
    std::cout << "================ SGS 规则引擎自测开始 ================\n";
    testDeck();
    testGenerals();
    testNestedDying();
    testDyingRescueOrder();
    testWuxie(true);
    testWuxie(false);
    testWuxieBeforeJudgement();
    testAoeIndependentWuxie();
    testGuicaiTiandu(true);
    testGuicaiTiandu(false);
    testJudgementOrderAndGuicaiTiandu();
    testWusheng();
    testWushengEquip();
    testWushengEquipResponse();
    testLongdanResponse();
    testRenwangQinggang();
    testBagua(true);
    testBagua(false);
    testZhuge();
    testQinglong();
    testGuanshi();
    testGuanshiEquipCost();
    testZhangba();
    testHanbing();
    testHanbingNoTriggers();
    testQilin();
    testQilinBeforeDamage();
    testWugu();
    testGuose();
    testGuoseEquip();
    testQixi();
    testQixiEquip();
    testQingguo();
    testJijiu();
    testZhizheng();
    testZhizhengEquip();
    testLiuliEquip();
    testLiuliKongcheng();
    testJianxiong();
    testJianxiongConversion();
    testLordRewards();
    testMilitaryDeck();
    testTieSuoRecast();
    testTieSuoUse();
    testChainPropagation();
    testNonElementalNoChain();
    testJiuMechanics();
    testHuoGong();
    testBingLiang();
    testMilitaryEquipment();
    testExpansionPacks();
    testFlipAndLoseHp();
    testWindShensuJushou();
    testWindLiegongKuanggu();
    testWindXiaoqiaoZhoutai();
    testWindZhangjiaoYuji();
    testFireGenerals();
    testFireGenerals2();
    testForestGenerals1();
    testForestGenerals2();
    testMountainGenerals1();
    testMountainGenerals2();
    testXiaojiEquipReplace();
    testLianyingImmediate();
    testRende();
    testGuanxing();
    testLockedSkillSmoke();
    testAiAndReplay();

    std::cout << "\n================ 自测汇总 ================\n";
    std::cout << "总检查项: " << gChecks << "，通过: " << (gChecks - gFailed) << "，失败: " << gFailed << "\n";
    if (gFailed > 0) {
        std::cout << "失败列表:\n";
        for (const std::string& line : gFailures) std::cout << "  - " << line << "\n";
    } else {
        std::cout << "全部 PASS\n";
    }
    return gFailed == 0 ? 0 : 1;
}

}  // namespace selftest

void printUsage() {
    std::cout << "用法: sgs_cli [选项]\n"
              << "  --selftest            运行完整自测套件（108 牌 / 25 将 / 嵌套结算 / 无懈 / 鬼才天妒 / 转化技与装备 / AI / 录像）\n"
              << "  --seed <N>            指定随机种子（默认 20261227）\n"
              << "  --players <2-8>       玩家人数（默认 5）\n"
              << "  --hero <武将id>       指定人类玩家武将（默认随机）\n"
              << "  --ai                  全 AI 观战（不进入人工输入）\n"
              << "  --timer <毫秒>        启用的回合限时设置（宿主侧配置；默认 0 = 无限时）\n"
              << "  --help                显示本帮助\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    bool selftest = false;
    bool aiOnly = false;
    GameConfig config;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--selftest") {
            selftest = true;
        } else if (arg == "--ai") {
            aiOnly = true;
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        } else if (arg == "--seed" && i + 1 < argc) {
            config.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--players" && i + 1 < argc) {
            config.playerCount = std::atoi(argv[++i]);
        } else if (arg == "--hero" && i + 1 < argc) {
            config.humanHero = argv[++i];
        } else if (arg == "--timer" && i + 1 < argc) {
            const int ms = std::atoi(argv[++i]);
            config.timerMode = ms > 0 ? TurnTimerMode::Limited : TurnTimerMode::Unlimited;
            config.turnTimeMs = ms > 0 ? ms : 30000;
        } else {
            std::cout << "未知参数: " << arg << "\n";
            printUsage();
            return 2;
        }
    }
    if (selftest) return selftest::runAll();
    config.humanSeats = aiOnly ? 0 : 1;
    if (config.playerCount < 2) config.playerCount = 2;
    if (config.playerCount > 8) config.playerCount = 8;
    return runInteractive(config);
}
