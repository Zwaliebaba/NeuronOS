// Session/Randomness.h
//
// The platform's generator, as the session sees it (AGENTS.md R15). The session does not know the platform contract,
// so whoever owns the session passes its port's generator on, and a test a counted one.
#pragma once

#include <cstdint>
#include <span>

namespace Neuron::Session
{

class Randomness
{
public:
  Randomness() = default;
  virtual ~Randomness() = default;
  Randomness(const Randomness&) = delete;
  Randomness& operator=(const Randomness&) = delete;

  /// False when the generator failed, and then nothing is drawn from it.
  [[nodiscard]] virtual bool Fill(std::span<std::uint8_t> _outBytes) noexcept = 0;
};

} // namespace Neuron::Session
