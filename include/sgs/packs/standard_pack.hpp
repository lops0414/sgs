#pragma once

#include "sgs/skill.hpp"
#include "sgs/types.hpp"

#include <vector>

namespace sgs {

// Standard 108-card deck builder (exact suit / rank / EX cards).
std::vector<Card> buildStandardDeck();
// 军争篇 EX 52 牌（id 为 0..51，合并时重新编号）与完整牌库（标准 108 / 军争 160）。
std::vector<Card> buildMilitaryExpansion();
std::vector<Card> buildGameDeck(DeckMode mode);

// 风火林山扩展武将及技能（按 GameConfig::expansionMask 开关注册）。
void installExpansionContent(Engine& engine);

// Standard pack: 108 cards + 25 generals + every standard skill.
class StandardPack final : public IExpansionPack {
public:
    std::string name() const override { return "standard"; }
    std::string version() const override { return "1.0"; }
    void install(Engine& engine) const override;
};

}  // namespace sgs
