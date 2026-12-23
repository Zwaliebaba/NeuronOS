// BrokerCore/ApprovalRules.h
//
// Two rules about approvals that are the owner's to settle (ADR-041, ADR-086). Each stands in one function here and
// nowhere else, built as ADR-041 recommends, so that another answer changes one function and its tests.
#pragma once

#include "BrokerCore/SignatureCheck.h"
#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>

namespace Neuron::BrokerCore
{

/// What is known of the person when a root key signed.
enum class KeyPresence : std::uint8_t
{
  SoftwareKey,    // nothing: the key is a file, as in the tests, until security keys are here
  NotTouched,     // a security key signed, and says that nobody touched it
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
  case KeyPresence::NotTouched:
    return false;
  }
  return false;
}

/// Whether a root key gave the approval of this name: every key of its group signed it, and each that is a security key
/// says of its use what IsEnoughToApprove asks (ADR-104). CheckGroup would ask for the PIN as well.
[[nodiscard]] SignatureVerdict CheckApproverSignature(const Encoding::KeyGroup& _rootKey, const Crypto::Hash256& _approval,
                                                      const Encoding::GroupSignature& _signature) noexcept;

/// Open: whether an approval ends when the root key that gave it is removed. As recommended, it does. While the identity
/// is contested no root key speaks for you, and none of its approvals counts until that is settled.
[[nodiscard]] bool IsApproverInForce(const Rules::JudgedLog& _log, const Crypto::Hash256& _rootKey) noexcept;

} // namespace Neuron::BrokerCore
