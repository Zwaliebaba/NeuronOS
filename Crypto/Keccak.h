// Crypto/Keccak.h
//
// SHA3-256, SHA3-512, SHAKE128 and SHAKE256 (FIPS 202). They are here because ML-KEM and the hybrid key wrap are
// defined with them (ADR-039). They name nothing in NeuronCore: a thing's hash is BLAKE2b, taken through
// Crypto/HashKind.h (AGENTS.md R28), and nothing outside this project calls these.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// The four functions of FIPS 202 used here. Each is the same sponge with another rate and another suffix.
enum class KeccakFunction
{
  Sha3With256Bits,
  Sha3With512Bits,
  Shake128,
  Shake256
};

/// The sponge: bytes go in with Add, any number of times, and come out with Squeeze, any number of times. How either is
/// divided changes nothing. The state is wiped when the object is destroyed.
class Keccak
{
public:
  explicit Keccak(KeccakFunction _function) noexcept;
  ~Keccak();

  Keccak(const Keccak&) = delete;
  Keccak& operator=(const Keccak&) = delete;

  /// Not after the first Squeeze.
  void Add(std::span<const std::uint8_t> _piece) noexcept;

  /// The next bytes of the output. A SHA-3 hash is squeezed once, for its 32 or 64 bytes.
  void Squeeze(std::span<std::uint8_t> _out) noexcept;

private:
  void AddByte(std::size_t _offset, std::uint8_t _byte) noexcept;

  std::array<std::uint64_t, 25> m_state{};
  std::size_t m_rateBytes;
  std::size_t m_offset = 0;
  std::uint8_t m_suffix;
  bool m_isSqueezing = false;
};

} // namespace Neuron::Crypto
