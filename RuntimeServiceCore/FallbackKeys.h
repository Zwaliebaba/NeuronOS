// RuntimeServiceCore/FallbackKeys.h
//
// What holds the fallback key while a switch is made (ADR-078, "Where the fallback key is typed in"): it takes the key
// that the person wrote down, makes the next one for them to write down, and signs the one switch. In the product that
// is the process that holds the window, and until that is built nothing: a switch can't be made at the screen then. A
// test and an installation of fixtures hand in a key in software.
//
// A person types and writes, so every answer comes later, and maybe never. Switching's host is the one caller.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class FallbackKeys
{
public:
  /// The group of the key that the person typed in, or null: they gave up, or it is no key.
  using OnOpened = std::function<void(const Encoding::KeyGroup*)>;
  /// The commitment to the next key, once the person said that they wrote it down. Null when they gave up.
  using OnNext = std::function<void(const Crypto::Hash256*)>;
  /// The bytes of a SignatureRecord with the fallback key's signature alone, or null.
  using OnSigned = std::function<void(const std::vector<std::uint8_t>*)>;

  virtual ~FallbackKeys() = default;

  /// A key in software, which whoever runs this program could use without the person.
  [[nodiscard]] virtual bool IsStandIn() const noexcept = 0;

  // One of these runs at a time, and each answers once, maybe before the call returns.

  /// Takes the fallback key as the person wrote it down, if it is one that the identity committed to: `_commitments`
  /// are what the broker told of the inception and of every switch it holds.
  virtual void Open(std::span<const Crypto::Hash256> _commitments, OnOpened _onOpened) noexcept = 0;
  /// Makes the fallback key after this one and shows it to be written down. Only its commitment leaves.
  virtual void MakeNext(OnNext _onNext) noexcept = 0;
  /// Signs the name of a prepared switch with the key that was opened, and forgets that key: it is spent.
  virtual void Sign(const Crypto::Hash256& _name, OnSigned _onSigned) noexcept = 0;
  /// The person wants no more of it. What was typed in is forgotten.
  virtual void GiveUp() noexcept = 0;
};

} // namespace Neuron::RuntimeServiceCore
