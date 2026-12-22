// Encoding/StubEpoch.h
//
// THE FIRST STAGE'S STAND-IN FOR A KEY EPOCH (Design/ActiveObjects.md, "What the first stage is made of"; ADR-050).
// Every object has one epoch and no record of it, and nothing is encrypted under it. Its name is worked out from the
// object's alone, so the runtime, the broker and the fixture tool say the same without asking each other. P20 replaces
// it with the name of a real EpochRecord, which no name made here can be: a record is longer than what is hashed here.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"

namespace Neuron::Encoding
{

[[nodiscard]] inline Crypto::Hash256 StubEpochOf(const Crypto::Hash256& _object) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::EpochRecord, _object);
}

} // namespace Neuron::Encoding
