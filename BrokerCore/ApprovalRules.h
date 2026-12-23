// BrokerCore/ApprovalRules.h
//
// Two rules about approvals that are the owner's to settle (ADR-041, ADR-086). Each stands in one function here and
// nowhere else, built as ADR-041 recommends, so that another answer changes one function and its tests.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>

namespace Neuron::BrokerCore
{

/// What is known of the person when a root key signed.
enum class KeyPresence : std::uint8_t
{
  SoftwareKey,    // nothing: the key is a file, as in the tests, until security keys are here
  Touched,        // somebody touched the security key
  TouchedWithPin, // and gave its PIN
};

/// Open: whether a touch without the PIN is enough for a sensitive approval. As recommended, it is.
[[nodiscard]] constexpr bool IsEnoughToApprove(KeyPresence _presence) noexcept
{
  switch (_presence)
  {
  case KeyPresence::SoftwareKey:
  case KeyPresence::Touched:
  case KeyPresence::TouchedWithPin:
    return true;
  }
  return false;
}

/// Open: whether an approval ends when the root key that gave it is removed. As recommended, it does. While the identity
/// is contested no root key speaks for you, and none of its approvals counts until that is settled.
[[nodiscard]] bool IsApproverInForce(const Rules::JudgedLog& _log, const Crypto::Hash256& _rootKey) noexcept;

} // namespace Neuron::BrokerCore
