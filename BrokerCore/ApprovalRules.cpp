// BrokerCore/ApprovalRules.cpp
#include "pch.h"
#include "BrokerCore/ApprovalRules.h"

#include "Crypto/SecurityKeySignature.h"
#include "Crypto/Signature.h"

#include <algorithm>
#include <cstddef>

namespace Neuron::BrokerCore
{
namespace
{

/// The answer for one key, and in `_outPresence` what it says about who used it where the signature is genuine.
[[nodiscard]] Crypto::SignatureFault Check(const Crypto::PublicKeyView& _key, const Crypto::Hash256& _approval,
                                           const Crypto::SignatureView& _signature, KeyPresence& _outPresence) noexcept
{
  _outPresence = KeyPresence::SoftwareKey;
  if (_key.algorithm != Crypto::SignatureAlgorithm::SecurityKeyP256)
  {
    return Crypto::VerifySignature(_key, _approval, _signature);
  }
  Crypto::SecurityKeyUse use;
  const Crypto::SignatureFault fault = Crypto::VerifySecurityKeySignature(_key, _approval, _signature, use);
  _outPresence = !use.isTouched ? KeyPresence::NotTouched : use.isUserVerified ? KeyPresence::TouchedWithPin : KeyPresence::Touched;
  return fault;
}

} // namespace

SignatureVerdict CheckApproverSignature(const Encoding::KeyGroup& _rootKey, const Crypto::Hash256& _approval,
                                        const Encoding::GroupSignature& _signature) noexcept
{
  if (_rootKey.keys.empty() || _rootKey.keys.size() != _signature.signatures.size())
  {
    return SignatureVerdict::Fails;
  }
  SignatureVerdict verdict = SignatureVerdict::Holds;
  for (std::size_t index = 0; index < _rootKey.keys.size(); ++index)
  {
    const Encoding::PublicKey& key = _rootKey.keys[index];
    const Encoding::Signature& signature = _signature.signatures[index];
    if (key.algorithm != signature.algorithm)
    {
      return SignatureVerdict::Fails;
    }
    const auto algorithm = static_cast<Crypto::SignatureAlgorithm>(key.algorithm);
    KeyPresence presence = KeyPresence::SoftwareKey;
    const Crypto::SignatureFault fault = Check({algorithm, key.bytes}, _approval, {algorithm, signature.bytes}, presence);
    if (fault == Crypto::SignatureFault::UnsupportedAlgorithm)
    {
      verdict = SignatureVerdict::Unsupported; // another key of the group may still say no, and a no is final
    }
    else if (fault != Crypto::SignatureFault::None || !IsEnoughToApprove(presence))
    {
      return SignatureVerdict::Fails;
    }
  }
  return verdict;
}

bool IsApproverInForce(const Rules::JudgedLog& _log, const Crypto::Hash256& _rootKey) noexcept
{
  return !_log.isContested && std::ranges::contains(_log.rootKeys, _rootKey);
}

} // namespace Neuron::BrokerCore
