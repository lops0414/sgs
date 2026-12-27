#pragma once

#include "sgs/skill.hpp"
#include "sgs/types.hpp"

#include <vector>

namespace sgs {

// Standard 108-card deck builder (exact suit / rank / EX cards).
std::vector<Card> buildStandardDeck();

// Standard pack: 108 cards + 25 generals + every standard skill.
class StandardPack final : public IExpansionPack {
public:
    std::string name() const override { return "standard"; }
    std::string version() const override { return "1.0"; }
    void install(Engine& engine) const override;
};

}  // namespace sgs
