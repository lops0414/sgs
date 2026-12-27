#pragma once

#include "sgs/interfaces.hpp"

namespace sgs {

// AI is intentionally decoupled from Engine: it only receives an immutable
// GameSnapshot and the pending ActionRequest, and returns a legal response.
class IAIController {
public:
    virtual ~IAIController() = default;
    virtual ActionResponse decide(const GameSnapshot& snapshot, const ActionRequest& request) = 0;
};

class StandardAI final : public IAIController {
public:
    ActionResponse decide(const GameSnapshot& snapshot, const ActionRequest& request) override;
};

}  // namespace sgs
