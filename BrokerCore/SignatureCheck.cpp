// BrokerCore/SignatureCheck.cpp
#include "pch.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/Signature.h"

#include <cstddef>

namespace Neuron::BrokerCore
{

SignatureVerdict CheckGroup(const Encoding::KeyGroup& _group, const Crypto::Hash256& _subject,
                            const Encoding::GroupSignature& _signature) noexcept
{
  if (_group.keys.empty() || _group.keys.size() != _signature.signatures.size())
  {
    return SignatureVerdict::Fails;
  }
  SignatureVerdict verdict = SignatureVerdict::Holds;
  for (std::size_t index = 0; index < _group.keys.size(); ++index)
  {
    const Encoding::PublicKey& key = _group.keys[index];
    const Encoding::Signature& signature = _signature.signatures[index];
    if (key.algorithm != signature.algorithm)
    {
      return SignatureVerdict::Fails;
    }
    const auto algorithm = static_cast<Crypto::SignatureAlgorithm>(key.algorithm);
    switch (Crypto::VerifySignature({algorithm, key.bytes}, _subject, {algorithm, signature.bytes}))
    {
    case Crypto::SignatureFault::None:
      break;
    case Crypto::SignatureFault::UnsupportedAlgorithm:
      // Another key of the group may still say no, and a no is final.
      verdict = SignatureVerdict::Unsupported;
      break;
    case Crypto::SignatureFault::Refused:
      return SignatureVerdict::Fails;
    }
  }
  return verdict;
}

} // namespace Neuron::BrokerCore
