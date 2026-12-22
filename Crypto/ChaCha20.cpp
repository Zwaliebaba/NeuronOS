// Crypto/ChaCha20.cpp
//
// Written from RFC 8439 sections 2.1 to 2.4 and draft-irtf-cfrg-xchacha-03 sections 2.2 and 2.3.
#include "pch.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace Neuron::Crypto
{

namespace
{

using State = std::array<std::uint32_t, 16>;

constexpr std::size_t DOUBLE_ROUND_COUNT = 10;

// Section 2.3: "expand 32-byte k", as four little-endian words.
constexpr std::array<std::uint32_t, 4> CONSTANTS{0x61707865u, 0x3320646Eu, 0x79622D32u, 0x6B206574u};

// Section 2.1.
void QuarterRound(State& _state, std::size_t _a, std::size_t _b, std::size_t _c, std::size_t _d) noexcept
{
  _state[_a] += _state[_b];
  _state[_d] = std::rotl(_state[_d] ^ _state[_a], 16);
  _state[_c] += _state[_d];
  _state[_b] = std::rotl(_state[_b] ^ _state[_c], 12);
  _state[_a] += _state[_b];
  _state[_d] = std::rotl(_state[_d] ^ _state[_a], 8);
  _state[_c] += _state[_d];
  _state[_b] = std::rotl(_state[_b] ^ _state[_c], 7);
}

// Section 2.3: twenty rounds, a column round and a diagonal round at a time.
void Permute(State& _state) noexcept
{
  for (std::size_t round = 0; round < DOUBLE_ROUND_COUNT; ++round)
  {
    QuarterRound(_state, 0, 4, 8, 12);
    QuarterRound(_state, 1, 5, 9, 13);
    QuarterRound(_state, 2, 6, 10, 14);
    QuarterRound(_state, 3, 7, 11, 15);
    QuarterRound(_state, 0, 5, 10, 15);
    QuarterRound(_state, 1, 6, 11, 12);
    QuarterRound(_state, 2, 7, 8, 13);
    QuarterRound(_state, 3, 4, 9, 14);
  }
}

// The state before the rounds: the constants, the key, and sixteen bytes that are the counter and the nonce.
void LoadConstantsAndKey(State& _state, std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key) noexcept
{
  std::ranges::copy(CONSTANTS, _state.begin());
  for (std::size_t index = 0; index < 8; ++index)
  {
    _state[index + 4] = CoreLibrary::LoadLe32(_key.data() + index * 4);
  }
}

} // namespace

bool ChaCha20Xor(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key, std::span<const std::uint8_t, CHACHA20_NONCE_BYTES> _nonce,
                 std::uint32_t _firstBlock, std::span<const std::uint8_t> _input, std::span<std::uint8_t> _output) noexcept
{
  const std::uint64_t blocksLeft = std::uint64_t{std::numeric_limits<std::uint32_t>::max()} - _firstBlock + 1;
  if (_input.size() != _output.size() || _input.size() > blocksLeft * CHACHA20_BLOCK_BYTES)
  {
    return false;
  }

  State initial{};
  LoadConstantsAndKey(initial, _key);
  initial[12] = _firstBlock;
  for (std::size_t index = 0; index < 3; ++index)
  {
    initial[index + 13] = CoreLibrary::LoadLe32(_nonce.data() + index * 4);
  }

  State working{};
  std::array<std::uint8_t, CHACHA20_BLOCK_BYTES> keyStream{};
  for (std::size_t offsetBytes = 0; offsetBytes < _input.size(); offsetBytes += CHACHA20_BLOCK_BYTES)
  {
    working = initial;
    Permute(working);
    for (std::size_t index = 0; index < working.size(); ++index)
    {
      CoreLibrary::StoreLe32(keyStream.data() + index * 4, working[index] + initial[index]);
    }
    const std::size_t byteCount = std::min(_input.size() - offsetBytes, CHACHA20_BLOCK_BYTES);
    for (std::size_t index = 0; index < byteCount; ++index)
    {
      _output[offsetBytes + index] = static_cast<std::uint8_t>(_input[offsetBytes + index] ^ keyStream[index]);
    }
    ++initial[12];
  }

  SecureWipeObject(initial);
  SecureWipeObject(working);
  SecureWipeObject(keyStream);
  return true;
}

void HChaCha20(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key, std::span<const std::uint8_t, 16> _nonce,
               std::span<std::uint8_t, CHACHA20_KEY_BYTES> _outKey) noexcept
{
  State state{};
  LoadConstantsAndKey(state, _key);
  for (std::size_t index = 0; index < 4; ++index)
  {
    state[index + 12] = CoreLibrary::LoadLe32(_nonce.data() + index * 4);
  }
  Permute(state);
  // The first and the last row, without adding the state before the rounds.
  for (std::size_t index = 0; index < 4; ++index)
  {
    CoreLibrary::StoreLe32(_outKey.data() + index * 4, state[index]);
    CoreLibrary::StoreLe32(_outKey.data() + 16 + index * 4, state[index + 12]);
  }
  SecureWipeObject(state);
}

bool XChaCha20Xor(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key, std::span<const std::uint8_t, XCHACHA20_NONCE_BYTES> _nonce,
                  std::uint32_t _firstBlock, std::span<const std::uint8_t> _input, std::span<std::uint8_t> _output) noexcept
{
  std::array<std::uint8_t, CHACHA20_KEY_BYTES> derivedKey{};
  HChaCha20(_key, _nonce.first<16>(), derivedKey);
  // The rest of the nonce, behind four zero bytes.
  std::array<std::uint8_t, CHACHA20_NONCE_BYTES> shortNonce{};
  std::ranges::copy(_nonce.last<8>(), shortNonce.begin() + 4);
  const bool isDone = ChaCha20Xor(derivedKey, shortNonce, _firstBlock, _input, _output);
  SecureWipeObject(derivedKey);
  return isDone;
}

} // namespace Neuron::Crypto
