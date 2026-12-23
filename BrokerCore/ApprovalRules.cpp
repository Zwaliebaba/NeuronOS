// BrokerCore/ApprovalRules.cpp
#include "pch.h"
#include "BrokerCore/ApprovalRules.h"

#include <algorithm>

namespace Neuron::BrokerCore
{

bool IsApproverInForce(const Rules::JudgedLog& _log, const Crypto::Hash256& _rootKey) noexcept
{
  return !_log.isContested && std::ranges::contains(_log.rootKeys, _rootKey);
}

} // namespace Neuron::BrokerCore
