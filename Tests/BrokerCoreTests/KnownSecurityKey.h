// Tests/BrokerCoreTests/KnownSecurityKey.h
//
// A security key that everybody knows, which answers what the broker asks as an honest one would (ADR-146). No real one has
// been near this. Its private key is a small number, and with the nonce 1 the r of a signature is the x of the curve's base
// point and s is the digest plus r that many times. The PIN is always right, and somebody always touches it.
#pragma once

#include "CppUnitTest.h"

#include "Crypto/P256Agreement.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeySignature.h"
#include "Encoding/SecurityKeyRecords.h"
#include "Tests/BrokerCoreTests/SecurityKeySays.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

/// SHA-256 as FIPS 180-4 writes it down. A real security key brings its own, and only Crypto hashes bare bytes with the
/// product's (AGENTS.md R28).
[[nodiscard]] inline SaidNumber Sha256Of(std::span<const std::uint8_t> _bytes)
{
  static constexpr std::array<std::uint32_t, 64> K{
    0x428A2F98, 0x71374491, 0xB5C0FBCF, 0xE9B5DBA5, 0x3956C25B, 0x59F111F1, 0x923F82A4, 0xAB1C5ED5, 0xD807AA98, 0x12835B01, 0x243185BE,
    0x550C7DC3, 0x72BE5D74, 0x80DEB1FE, 0x9BDC06A7, 0xC19BF174, 0xE49B69C1, 0xEFBE4786, 0x0FC19DC6, 0x240CA1CC, 0x2DE92C6F, 0x4A7484AA,
    0x5CB0A9DC, 0x76F988DA, 0x983E5152, 0xA831C66D, 0xB00327C8, 0xBF597FC7, 0xC6E00BF3, 0xD5A79147, 0x06CA6351, 0x14292967, 0x27B70A85,
    0x2E1B2138, 0x4D2C6DFC, 0x53380D13, 0x650A7354, 0x766A0ABB, 0x81C2C92E, 0x92722C85, 0xA2BFE8A1, 0xA81A664B, 0xC24B8B70, 0xC76C51A3,
    0xD192E819, 0xD6990624, 0xF40E3585, 0x106AA070, 0x19A4C116, 0x1E376C08, 0x2748774C, 0x34B0BCB5, 0x391C0CB3, 0x4ED8AA4A, 0x5B9CCA4F,
    0x682E6FF3, 0x748F82EE, 0x78A5636F, 0x84C87814, 0x8CC70208, 0x90BEFFFA, 0xA4506CEB, 0xBEF9A3F7, 0xC67178F2};
  std::array<std::uint32_t, 8> state{0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A, 0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19};
  SaidBytes message(_bytes.begin(), _bytes.end());
  message.push_back(0x80);
  message.resize((message.size() + 8 + 63) / 64 * 64);
  for (std::size_t index = 0; index < 8; ++index)
  {
    message[message.size() - 1 - index] = static_cast<std::uint8_t>(std::uint64_t{_bytes.size() * 8} >> (8 * index));
  }
  for (std::size_t block = 0; block < message.size(); block += 64)
  {
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 64; ++index)
    {
      if (index < 16)
      {
        for (std::size_t byte = 0; byte < 4; ++byte)
        {
          words[index] = words[index] << 8u | message[block + 4 * index + byte];
        }
        continue;
      }
      const std::uint32_t early = words[index - 15];
      const std::uint32_t late = words[index - 2];
      words[index] = words[index - 16] + (std::rotr(early, 7) ^ std::rotr(early, 18) ^ early >> 3u) + words[index - 7] +
                     (std::rotr(late, 17) ^ std::rotr(late, 19) ^ late >> 10u);
    }
    auto [a, b, c, d, e, f, g, h] = state;
    for (std::size_t round = 0; round < 64; ++round)
    {
      const std::uint32_t first =
        h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[round] + words[round];
      const std::uint32_t second = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      h = std::exchange(g, std::exchange(f, std::exchange(e, d + first)));
      d = std::exchange(c, std::exchange(b, std::exchange(a, first + second)));
    }
    const std::array<std::uint32_t, 8> added{a, b, c, d, e, f, g, h};
    std::ranges::transform(state, added, state.begin(), std::plus{});
  }
  SaidNumber hash{};
  for (std::size_t index = 0; index < hash.size(); ++index)
  {
    hash[index] = static_cast<std::uint8_t>(state[index / 4] >> (24 - 8 * (index % 4)));
  }
  return hash;
}

/// `_left` and `_right`, which is below the group's order, added modulo that order. As in Tests/CryptoTests/KnownP256Key.h.
[[nodiscard]] inline SaidNumber AddModuloOrder(const SaidNumber& _left, const SaidNumber& _right)
{
  constexpr SaidNumber ORDER{0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                             0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84, 0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51};
  std::array<unsigned, 33> sum{};
  for (std::size_t index = 32; index-- > 0;)
  {
    const unsigned digit = sum[index + 1] + _left[index] + _right[index];
    sum[index + 1] = digit & 0xFFu;
    sum[index] = digit >> 8u;
  }
  // The sum is below three times the order, so two subtractions are enough.
  for (int round = 0; round < 2; ++round)
  {
    std::array<unsigned, 33> difference{};
    unsigned borrow = 0;
    for (std::size_t index = 33; index-- > 0;)
    {
      const unsigned digit = sum[index] - (index == 0 ? 0u : ORDER[index - 1]) - borrow;
      difference[index] = digit & 0xFFu;
      borrow = (digit >> 8u) & 1u;
    }
    if (borrow == 0)
    {
      sum = difference;
    }
  }
  SaidNumber result{};
  std::transform(sum.begin() + 1, sum.end(), result.begin(), [](unsigned _digit) { return static_cast<std::uint8_t>(_digit); });
  return result;
}

class KnownSecurityKey
{
public:
  /// `_number` is its private key: a small one, and another for each security key.
  explicit KnownSecurityKey(std::uint8_t _number)
    : m_number(_number)
  {
    std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES> scalar{};
    scalar.back() = _number;
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(Crypto::P256PublicKey(scalar, m_point));
  }

  struct Held
  {
    Crypto::SecurityKeyPurpose purpose;
    SaidBytes id;
  };
  std::vector<Held> credentials;
  /// What it was asked, in turn.
  struct Use
  {
    Encoding::SecurityKeyAskKind kind;
    Crypto::SecurityKeyPurpose purpose;
    bool isPinAsked;
    std::size_t namedCount;
    Crypto::Hash256 subject;
  };
  std::vector<Use> uses;
  /// The level of credProtect that it says for a credential that gives secrets. An honest key of today says 3.
  std::uint8_t secretLevel = 3;

  /// Of the credential that signs, as a log names it (ADR-104).
  [[nodiscard]] std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> PublicKey() const
  {
    std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey{};
    const auto after = std::ranges::copy(m_point, publicKey.begin()).out;
    std::ranges::copy(Crypto::NameHashOf(Crypto::SecurityKeyPurpose::Signing), after);
    return publicKey;
  }

  /// Of a credential for another use, as a lock names it (ADR-146).
  [[nodiscard]] std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> PublicKeyFor(Crypto::SecurityKeyPurpose _purpose) const
  {
    std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey{};
    const auto after = std::ranges::copy(m_point, publicKey.begin()).out;
    std::ranges::copy(Crypto::NameHashOf(_purpose), after);
    return publicKey;
  }

  /// The secret that the credential of that ID gives for a salt.
  [[nodiscard]] static SaidNumber SecretOf(std::span<const std::uint8_t> _id, std::span<const std::uint8_t> _salt)
  {
    SaidBytes material(_id.begin(), _id.end());
    AppendTo(material, _salt);
    return Sha256Of(material);
  }

  /// The message that the asking process sends back.
  [[nodiscard]] SaidBytes Answer(std::span<const std::uint8_t> _ask)
  {
    const auto ask = Encoding::ReadSecurityKeyAsk(_ask);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(ask.has_value());
    if (!ask)
    {
      return {};
    }
    uses.push_back({.kind = ask->kind,
                    .purpose = ask->purpose,
                    .isPinAsked = ask->isPinRequired,
                    .namedCount = ask->credentialCount,
                    .subject = ask->subject});
    const auto named = std::span(ask->credentials).first(ask->credentialCount);
    const auto mayAnswer = [&](const Held& _held)
    {
      return _held.purpose == ask->purpose &&
             std::ranges::any_of(named, [&_held](std::span<const std::uint8_t> _id) { return std::ranges::equal(_id, _held.id); });
    };
    if (ask->kind == Encoding::SecurityKeyAskKind::MakeCredential)
    {
      return std::ranges::any_of(credentials, mayAnswer) ? OutcomeMessage(Encoding::SecurityKeyOutcome::AlreadyHeld) : Make(ask->purpose);
    }
    // Without a name the one that it keeps itself answers.
    const auto held = std::ranges::find_if(credentials, [&](const Held& _held)
                                           { return named.empty() ? _held.purpose == ask->purpose : mayAnswer(_held); });
    if (held == credentials.end())
    {
      return OutcomeMessage(Encoding::SecurityKeyOutcome::Refused);
    }
    Said said;
    said.credential = held->id;
    AppendTo(said.authenticatorData, Crypto::NameHashOf(ask->purpose));
    AppendTo(said.authenticatorData,
             std::array<std::uint8_t, 5>{static_cast<std::uint8_t>(ask->isPinRequired ? 5 : 1), 0, 0, 0, ++m_counter});
    const bool isSecret = ask->kind == Encoding::SecurityKeyAskKind::GiveSecret;
    Sign(said, isSecret ? Crypto::SecretClientData(ask->purpose, ask->subject, ask->fresh) : Crypto::SigningClientData(ask->subject));
    if (isSecret)
    {
      const auto secret = SecretOf(held->id, ask->subject);
      said.secret.assign(secret.begin(), secret.end());
    }
    return said.Message();
  }

private:
  [[nodiscard]] SaidBytes Make(Crypto::SecurityKeyPurpose _purpose)
  {
    SaidBytes id(16, m_number);
    id.back() = static_cast<std::uint8_t>(credentials.size() + 1);
    credentials.push_back({.purpose = _purpose, .id = id});
    Said said;
    AppendTo(said.authenticatorData, Crypto::NameHashOf(_purpose));
    AppendTo(said.authenticatorData, std::array<std::uint8_t, 5>{0xC5, 0, 0, 0, 0});
    AppendTo(said.authenticatorData, SaidBytes(16, 0x11)); // the model
    AppendTo(said.authenticatorData, std::array<std::uint8_t, 2>{0, static_cast<std::uint8_t>(id.size())});
    AppendTo(said.authenticatorData, id);
    AppendTo(said.authenticatorData, std::array<std::uint8_t, 10>{0xA5, 0x01, 0x02, 0x03, 0x26, 0x20, 0x01, 0x21, 0x58, 0x20});
    AppendTo(said.authenticatorData, std::span(m_point).subspan<1, 32>());
    AppendTo(said.authenticatorData, std::array<std::uint8_t, 3>{0x22, 0x58, 0x20});
    AppendTo(said.authenticatorData, std::span(m_point).subspan<33, 32>());
    if (_purpose == Crypto::SecurityKeyPurpose::Signing)
    {
      AppendTo(said.authenticatorData, std::array<std::uint8_t, 14>{0xA1, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', 2});
    }
    else
    {
      // credProtect at the level this key says for its secrets, and hmac-secret.
      AppendTo(said.authenticatorData,
               std::array<std::uint8_t, 14>{0xA2, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', secretLevel});
      AppendTo(said.authenticatorData, std::array<std::uint8_t, 13>{0x6B, 'h', 'm', 'a', 'c', '-', 's', 'e', 'c', 'r', 'e', 't', 0xF5});
    }
    return said.Message();
  }

  void Sign(Said& _said, std::span<const std::uint8_t> _clientData) const
  {
    SaidBytes message = _said.authenticatorData;
    AppendTo(message, Sha256Of(_clientData));
    SaidNumber secondHalf = Sha256Of(message);
    for (std::uint8_t times = 0; times < m_number; ++times)
    {
      secondHalf = AddModuloOrder(secondHalf, SAID_X);
    }
    AppendInDer(_said.signatureInDer, secondHalf);
  }

  /// r, which is below 0x80 at its front, and s with the zero of its sign and without zeros that say nothing.
  static void AppendInDer(SaidBytes& _signature, const SaidNumber& _secondHalf)
  {
    const auto front = std::ranges::find_if(_secondHalf, [](std::uint8_t _byte) { return _byte != 0; });
    SaidBytes second(front, _secondHalf.end());
    if (second.front() >= 0x80)
    {
      second.insert(second.begin(), 0);
    }
    _signature = {0x30, static_cast<std::uint8_t>(36 + second.size()), 0x02, 32};
    AppendTo(_signature, SAID_X);
    AppendTo(_signature, std::array<std::uint8_t, 2>{0x02, static_cast<std::uint8_t>(second.size())});
    AppendTo(_signature, second);
  }

  std::uint8_t m_number;
  std::uint8_t m_counter = 0;
  std::array<std::uint8_t, Crypto::P256_POINT_BYTES> m_point{};
};

} // namespace Neuron::BrokerCoreTests
