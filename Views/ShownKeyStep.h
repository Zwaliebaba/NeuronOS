// Views/ShownKeyStep.h
//
// What the person is to do with a security key, while something waits for it (ADR-107).
#pragma once

#include "Crypto/Hash256.h"

#include <cstdint>
#include <optional>

namespace Neuron::Views
{

/// What is to be done now, or how it ended.
enum class RootKeyStage : std::uint8_t
{
  Touch = 1,        // put this key in and touch it: the window of the system is there, or comes at once
  SwapKeys = 2,     // take the key out, put the other one in, and say so
  Done = 3,         // this and the rest end it
  NotAnswered = 4,  // given up, or nobody touched it in time. Nothing was done
  AlreadyYours = 5, // the key that is in is a root key of yours, or was one
  NotUsable = 6,    // no security key that NeuronCore can use, or one that broke a rule
  NotPossible = 7,  // nothing here can ask one
  TooSoon = 8,      // asked too often: later it works again
  KeyFull = 9,      // the security key has no room for another one
  CannotTell = 10,  // a root key of yours that this device doesn't know was not there, so the new one could be that same one
  NotPrepared = 11, // what was to be signed is not known any more: it has to be prepared and asked about anew
  OtherKey = 12     // the security key that answered holds none of the root keys that were asked
};

struct ShownKeyStep
{
  std::optional<Crypto::Hash256> rootKey; // that signs, or none where any does. While a new one is made, one of yours that it
                                          // is compared with
  bool isMaking = false;                  // a new one
  RootKeyStage stage = RootKeyStage::Touch;
  std::uint32_t step = 0; // zero where it isn't said
  std::uint32_t stepCount = 0;
  bool hasOther = false; // another root key could sign it as well

  bool operator==(const ShownKeyStep&) const = default;
};

} // namespace Neuron::Views
