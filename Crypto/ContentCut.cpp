// Crypto/ContentCut.cpp
#include "pch.h"
#include "Crypto/ContentCut.h"

#include "Crypto/ChaCha20.h"
#include "Crypto/Hkdf.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>
#include <bit>
#include <string_view>

namespace Neuron::Crypto
{

namespace
{

constexpr std::string_view SECRET_LABEL = "NeuronCore cut secret 1";
constexpr std::string_view KEYS_LABEL = "NeuronCore cut keys 1";

[[nodiscard]] std::span<const std::uint8_t> BytesOf(std::string_view _text) noexcept
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

[[nodiscard]] std::uint64_t ReadU64(std::span<const std::uint8_t> _bytes) noexcept
{
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < 8; ++index)
  {
    value |= std::uint64_t{_bytes[index]} << (8 * index);
  }
  return value;
}

[[nodiscard]] std::uint32_t ReadU32(std::span<const std::uint8_t> _bytes) noexcept
{
  return static_cast<std::uint32_t>(_bytes[0]) | (static_cast<std::uint32_t>(_bytes[1]) << 8u) |
         (static_cast<std::uint32_t>(_bytes[2]) << 16u) | (static_cast<std::uint32_t>(_bytes[3]) << 24u);
}

/// The window's bytes as a polynomial at a secret point, modulo 2^31 - 1. Two windows that differ have the same value at two
/// points with a chance of about one in 2^50, which only makes their decisions equal. Nothing is looked up by a byte or a
/// secret (AGENTS.md R15).
class RollingHash
{
public:
  explicit RollingHash(std::uint64_t _point) noexcept
    : m_point(Reduce(_point)),
      m_leaving(1)
  {
    for (std::size_t count = 0; count < CUT_WINDOW_BYTES; ++count)
    {
      m_leaving = Reduce(m_leaving * m_point);
    }
  }

  void Add(std::uint8_t _entering, std::uint8_t _leaving) noexcept
  {
    // Below 2^62 + 2^8 + 2^39, and never negative.
    m_value = Reduce((m_value * m_point) + _entering + (PRIME * 256) - (_leaving * m_leaving));
  }

  [[nodiscard]] std::uint32_t Value() const noexcept
  {
    return static_cast<std::uint32_t>(m_value);
  }

private:
  static constexpr std::uint64_t PRIME = (std::uint64_t{1} << 31u) - 1;

  [[nodiscard]] static std::uint64_t Reduce(std::uint64_t _value) noexcept
  {
    _value = (_value & PRIME) + (_value >> 31u);
    _value = (_value & PRIME) + (_value >> 31u);
    _value = (_value & PRIME) + (_value >> 31u);
    // The prime itself is zero.
    const std::uint64_t isPrime = (_value + 1) >> 31u;
    return _value & (isPrime - 1);
  }

  std::uint64_t m_point;
  std::uint64_t m_leaving;
  std::uint64_t m_value = 0;
};

/// So many blocks of ChaCha20 are made at once, side by side: four times as fast as one after another, measured with
/// g++ at -O2.
constexpr std::size_t LANE_COUNT = 8;
using Lanes = std::array<std::uint32_t, LANE_COUNT>;

void QuarterRound(Lanes& _a, Lanes& _b, Lanes& _c, Lanes& _d) noexcept
{
  for (std::size_t lane = 0; lane < LANE_COUNT; ++lane)
  {
    _a[lane] += _b[lane];
    _d[lane] = std::rotl(_d[lane] ^ _a[lane], 16);
    _c[lane] += _d[lane];
    _b[lane] = std::rotl(_b[lane] ^ _c[lane], 12);
    _a[lane] += _b[lane];
    _d[lane] = std::rotl(_d[lane] ^ _a[lane], 8);
    _c[lane] += _d[lane];
    _b[lane] = std::rotl(_b[lane] ^ _c[lane], 7);
  }
}

/// For each lane, the first four bytes of ChaCha20's key stream under the key, with the two values as the first eight
/// bytes of the nonce.
[[nodiscard]] Lanes Decide(const std::array<std::uint32_t, 8>& _key, const Lanes& _first, const Lanes& _second) noexcept
{
  constexpr std::array<std::uint32_t, 4> CONSTANTS{0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
  std::array<Lanes, 16> state{};
  for (std::size_t word = 0; word < 4; ++word)
  {
    state[word].fill(CONSTANTS[word]);
  }
  for (std::size_t word = 0; word < 8; ++word)
  {
    state[4 + word].fill(_key[word]);
  }
  state[13] = _first;
  state[14] = _second;
  for (std::size_t round = 0; round < 10; ++round)
  {
    QuarterRound(state[0], state[4], state[8], state[12]);
    QuarterRound(state[1], state[5], state[9], state[13]);
    QuarterRound(state[2], state[6], state[10], state[14]);
    QuarterRound(state[3], state[7], state[11], state[15]);
    QuarterRound(state[0], state[5], state[10], state[15]);
    QuarterRound(state[1], state[6], state[11], state[12]);
    QuarterRound(state[2], state[7], state[8], state[13]);
    QuarterRound(state[3], state[4], state[9], state[14]);
  }
  Lanes result = state[0];
  for (std::uint32_t& lane : result)
  {
    lane += CONSTANTS[0];
  }
  return result;
}

} // namespace

void DeriveCutSecret(std::span<const std::uint8_t, 32> _contentKey, std::span<const std::uint8_t, 32> _object,
                     SecretBytes<CUT_SECRET_BYTES>& _outSecret) noexcept
{
  std::array<std::uint8_t, SECRET_LABEL.size() + 32> info{};
  std::ranges::copy(BytesOf(SECRET_LABEL), info.begin());
  std::ranges::copy(_object, info.begin() + SECRET_LABEL.size());
  static_cast<void>(HkdfExpand(_contentKey, info, _outSecret.Fill())); // one block, which HKDF always gives
}

std::uint64_t PaddedBytes(std::uint64_t _contentBytes) noexcept
{
  if (_contentBytes < 2 || _contentBytes >= (std::uint64_t{1} << 62u))
  {
    return _contentBytes;
  }
  const int exponent = std::bit_width(_contentBytes) - 1;
  const int kept = std::bit_width(static_cast<std::uint32_t>(exponent));
  if (exponent <= kept)
  {
    return _contentBytes;
  }
  const std::uint64_t mask = (std::uint64_t{1} << static_cast<std::uint32_t>(exponent - kept)) - 1;
  return (_contentBytes + mask) & ~mask;
}

ContentCut::ContentCut(const SecretBytes<CUT_SECRET_BYTES>& _secret, const CutBounds& _bounds) noexcept
  : m_bounds(_bounds)
{
  SecretBytes<80> keys;
  static_cast<void>(HkdfExpand(_secret.View(), BytesOf(KEYS_LABEL), keys.Fill()));
  std::ranges::copy(keys.View().subspan<0, 32>(), m_decisionKey.Fill().begin());
  std::ranges::copy(keys.View().subspan<32, 32>(), m_paddingKey.Fill().begin());
  std::ranges::copy(keys.View().subspan<64, 16>(), m_points.Fill().begin());
}

std::size_t ContentCut::PieceBytes(std::span<const std::uint8_t> _rest) const noexcept
{
  const std::size_t most = std::min(_rest.size(), m_bounds.pieceBytesMax);
  if (most <= m_bounds.pieceBytesMin)
  {
    return most;
  }
  std::array<std::uint32_t, 8> key{};
  for (std::size_t word = 0; word < key.size(); ++word)
  {
    key[word] = ReadU32(m_decisionKey.View().subspan(4 * word));
  }
  RollingHash first(ReadU64(m_points.View()));
  RollingHash second(ReadU64(m_points.View().subspan(8)));
  for (std::size_t index = m_bounds.pieceBytesMin - CUT_WINDOW_BYTES; index < m_bounds.pieceBytesMin; ++index)
  {
    first.Add(_rest[index], 0);
    second.Add(_rest[index], 0);
  }

  // A piece of `size` bytes ends where the window before that place says so.
  std::size_t piece = most;
  for (std::size_t size = m_bounds.pieceBytesMin; size < most && piece == most; size += LANE_COUNT)
  {
    Lanes firsts{};
    Lanes seconds{};
    const std::size_t count = std::min(LANE_COUNT, most - size);
    for (std::size_t lane = 0; lane < count; ++lane)
    {
      firsts[lane] = first.Value();
      seconds[lane] = second.Value();
      const std::uint8_t entering = _rest[size + lane];
      const std::uint8_t leaving = _rest[size + lane - CUT_WINDOW_BYTES];
      first.Add(entering, leaving);
      second.Add(entering, leaving);
    }
    const Lanes decided = Decide(key, firsts, seconds);
    for (std::size_t lane = 0; lane < count; ++lane)
    {
      if (decided[lane] % m_bounds.odds == 0)
      {
        piece = size + lane;
        break;
      }
    }
  }
  SecureWipeObject(key);
  return piece;
}

bool ContentCut::Pad(std::uint64_t _offsetBytes, std::span<std::uint8_t> _outPadding) const noexcept
{
  constexpr std::uint64_t PADDING_MAX = std::uint64_t{1} << 38u;
  if (_offsetBytes % CHACHA20_BLOCK_BYTES != 0 || _offsetBytes > PADDING_MAX || _outPadding.size() > PADDING_MAX - _offsetBytes)
  {
    return false;
  }
  if (_outPadding.empty())
  {
    return true;
  }
  std::ranges::fill(_outPadding, std::uint8_t{0});
  constexpr std::array<std::uint8_t, CHACHA20_NONCE_BYTES> NONCE{};
  return ChaCha20Xor(m_paddingKey.View(), NONCE, static_cast<std::uint32_t>(_offsetBytes / CHACHA20_BLOCK_BYTES), _outPadding, _outPadding);
}

} // namespace Neuron::Crypto
