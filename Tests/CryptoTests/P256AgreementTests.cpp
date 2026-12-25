// Tests/CryptoTests/P256AgreementTests.cpp
//
// Multiplying a point of P-256 by a secret number, and the blinding of ADR-146 (AGENTS.md R15). The known answers are
// RFC 5903's, section 8.1, and Project Wycheproof's (WycheproofP256Agreement.h), whose terms are in VectorLicenses.md.
// A blinded agreement has no published answers: what it must give is the ordinary agreement, which has. The edge cases
// below are this suite's own.
#include "pch.h"
#include "Crypto/P256Agreement.h"

#include "Crypto/EcdsaP256.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/RandomInputs.h"
#include "Tests/CryptoTests/TestBytes.h"
#include "Tests/CryptoTests/WycheproofP256Agreement.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Number = std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES>;
using Point = std::array<std::uint8_t, Crypto::P256_POINT_BYTES>;
using Shared = Crypto::SecretBytes<Crypto::P256_SHARED_BYTES>;

constexpr int ROUND_COUNT = 8;

// The group's order n, and the field's prime p, big-endian (SP 800-186 section 3.2.1.3).
constexpr Number ORDER = HexBytes<32>("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");
constexpr Number PRIME = HexBytes<32>("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff");
constexpr Number ZERO{};
constexpr Number EVERY_BIT = HexBytes<32>("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

// The base point G, and its negative: the same x, and p less its y.
constexpr Point BASE = HexBytes<65>("04"
                                    "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                                    "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
constexpr Point BASE_NEGATIVE = HexBytes<65>("04"
                                             "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                                             "b01cbd1c01e58065711814b583f061e9d431cca994cea1313449bf97c840ae0a");

// The point whose x is 0: its y is a root of b, worked out for this test.
constexpr Point AT_ZERO = HexBytes<65>("04"
                                       "0000000000000000000000000000000000000000000000000000000000000000"
                                       "66485c780e2f83d72433bd5d84a06bb6541c2af31dae871728bf856a174f93f4");

// RFC 5903 section 8.1: the private keys i and r, their public keys, and the point both sides reach.
constexpr Number RFC_I = HexBytes<32>("c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433");
constexpr Point RFC_GI = HexBytes<65>("04"
                                      "dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c3772581180"
                                      "5271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3");
constexpr Number RFC_R = HexBytes<32>("c6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53");
constexpr Point RFC_GR = HexBytes<65>("04"
                                      "d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf63"
                                      "56fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab");
constexpr Point RFC_GIR = HexBytes<65>("04"
                                       "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de"
                                       "522bde0af0d8585b8def9c183b5ae38f50235206a8674ecb5d98edb20eb153a2");

constexpr Number NumberOf(std::uint8_t _value)
{
  Number number{};
  number.back() = _value;
  return number;
}

// `_number` with `_value` added to, or with `_isLess` taken from, its last byte, which must have the room.
constexpr Number Beside(Number _number, std::uint8_t _value, bool _isLess = false)
{
  _number.back() = static_cast<std::uint8_t>(_isLess ? _number.back() - _value : _number.back() + _value);
  return _number;
}

constexpr Number ORDER_LESS_ONE = Beside(ORDER, 1, true);

Number XOf(const Point& _point)
{
  Number x{};
  std::copy_n(_point.begin() + 1, x.size(), x.begin());
  return x;
}

bool IsZeros(std::span<const std::uint8_t> _bytes)
{
  return std::ranges::all_of(_bytes, [](std::uint8_t _byte) { return _byte == 0; });
}

// The agreement, or nothing when it is refused. A refusal must leave zeros, and that is checked here for all of them.
std::optional<Number> Agree(const Number& _scalar, const Point& _publicKey)
{
  Shared shared;
  std::ranges::fill(shared.Fill(), std::uint8_t{0xA5});
  if (!Crypto::P256Agree(_scalar, _publicKey, shared))
  {
    Assert::IsTrue(IsZeros(shared.View()), L"a refused agreement left something behind");
    return std::nullopt;
  }
  Number x{};
  std::ranges::copy(shared.View(), x.begin());
  return x;
}

std::optional<Point> PublicKey(const Number& _scalar)
{
  Point point{};
  point.fill(0xA5);
  if (!Crypto::P256PublicKey(_scalar, point))
  {
    Assert::IsTrue(IsZeros(point), L"a refused public key left something behind");
    return std::nullopt;
  }
  return point;
}

std::optional<Point> Blind(const Point& _point, const Number& _blinding)
{
  Point blinded{};
  blinded.fill(0xA5);
  if (!Crypto::P256Blind(_point, _blinding, blinded))
  {
    Assert::IsTrue(IsZeros(blinded), L"a refused blinding left something behind");
    return std::nullopt;
  }
  return blinded;
}

std::optional<Number> Unblind(const Number& _blindedShared, const Number& _blinding)
{
  Shared shared;
  std::ranges::fill(shared.Fill(), std::uint8_t{0xA5});
  if (!Crypto::P256Unblind(_blindedShared, _blinding, shared))
  {
    Assert::IsTrue(IsZeros(shared.View()), L"a refused unblinding left something behind");
    return std::nullopt;
  }
  Number x{};
  std::ranges::copy(shared.View(), x.begin());
  return x;
}

// What was taken, for a check that has no meaning without it.
template <typename T> T Taken(const std::optional<T>& _answer, const wchar_t* _what = L"refused")
{
  if (!_answer.has_value())
  {
    Assert::Fail(_what);
  }
  return _answer.value_or(T{});
}

// A number that is a scalar, drawn as a caller draws one.
Number DrawScalar(RandomInputs& _inputs)
{
  Number scalar = _inputs.DrawArray<Crypto::P256_SCALAR_BYTES>();
  while (!Crypto::IsP256Scalar(scalar))
  {
    scalar = _inputs.DrawArray<Crypto::P256_SCALAR_BYTES>();
  }
  return scalar;
}

} // namespace

TEST_CLASS(P256AgreementTests)
{
public:
  TEST_METHOD(Rfc5903Section81)
  {
    Assert::IsTrue(PublicKey(RFC_I) == RFC_GI);
    Assert::IsTrue(PublicKey(RFC_R) == RFC_GR);
    Assert::IsTrue(Agree(RFC_I, RFC_GR) == XOf(RFC_GIR));
    Assert::IsTrue(Agree(RFC_R, RFC_GI) == XOf(RFC_GIR));
    // The RFC gives the y of the common point as well, which only the blinding writes.
    Assert::IsTrue(Blind(RFC_GR, RFC_I) == RFC_GIR);
    Assert::IsTrue(Blind(RFC_GI, RFC_R) == RFC_GIR);
  }

  TEST_METHOD(EveryWycheproofCase)
  {
    for (const WycheproofP256AgreementCase& wycheproofCase : WYCHEPROOF_P256_AGREEMENT)
    {
      Number privateKey{};
      Point publicKey{};
      std::ranges::copy(BytesFromHex(wycheproofCase.privateKey), privateKey.begin());
      std::ranges::copy(BytesFromHex(wycheproofCase.publicKey), publicKey.begin());
      const std::optional<Number> shared = Agree(privateKey, publicKey);
      const std::wstring which = std::format(L"Wycheproof case {}", wycheproofCase.number);
      if (wycheproofCase.shared.empty())
      {
        Assert::IsFalse(shared.has_value(), which.c_str());
        Assert::IsFalse(Blind(publicKey, privateKey).has_value(), which.c_str());
        continue;
      }
      Assert::IsTrue(ToBytes(Taken(shared, which.c_str())) == BytesFromHex(wycheproofCase.shared), which.c_str());
    }
  }

  // Each case once more through the blinding, with the case's own private key as the other side: what comes back is
  // what the agreement gives. The blinding is the same for all of them, because drawing it is not what is tested.
  TEST_METHOD(EveryWycheproofCaseBlinded)
  {
    for (const WycheproofP256AgreementCase& wycheproofCase : WYCHEPROOF_P256_AGREEMENT)
    {
      if (wycheproofCase.shared.empty())
      {
        continue;
      }
      Number privateKey{};
      Point publicKey{};
      std::ranges::copy(BytesFromHex(wycheproofCase.privateKey), privateKey.begin());
      std::ranges::copy(BytesFromHex(wycheproofCase.publicKey), publicKey.begin());
      const std::wstring which = std::format(L"Wycheproof case {}", wycheproofCase.number);
      const Point blinded = Taken(Blind(publicKey, RFC_R), which.c_str());
      const Number blindedShared = Taken(Agree(privateKey, blinded), which.c_str());
      const Number shared = Taken(Unblind(blindedShared, RFC_R), which.c_str());
      Assert::IsTrue(ToBytes(shared) == BytesFromHex(wycheproofCase.shared), which.c_str());
    }
  }

  TEST_METHOD(AScalarIsAtLeastOneAndBelowTheOrder)
  {
    for (const Number& scalar : {NumberOf(1), NumberOf(2), ORDER_LESS_ONE, RFC_I})
    {
      Assert::IsTrue(Crypto::IsP256Scalar(scalar));
      Assert::IsTrue(PublicKey(scalar).has_value());
      Assert::IsTrue(Agree(scalar, RFC_GI).has_value());
      Assert::IsTrue(Blind(RFC_GI, scalar).has_value());
      Assert::IsTrue(Unblind(XOf(RFC_GI), scalar).has_value());
    }
    for (const Number& number : {ZERO, ORDER, Beside(ORDER, 1), PRIME, EVERY_BIT})
    {
      Assert::IsFalse(Crypto::IsP256Scalar(number));
      Assert::IsFalse(PublicKey(number).has_value());
      Assert::IsFalse(Agree(number, RFC_GI).has_value());
      Assert::IsFalse(Blind(RFC_GI, number).has_value());
      Assert::IsFalse(Unblind(XOf(RFC_GI), number).has_value());
    }
  }

  TEST_METHOD(TheSmallestAndTheLargestScalar)
  {
    // 1 times a point is the point, and n - 1 times it is its negative, which has the same x.
    Assert::IsTrue(PublicKey(NumberOf(1)) == BASE);
    Assert::IsTrue(PublicKey(ORDER_LESS_ONE) == BASE_NEGATIVE);
    Assert::IsTrue(Blind(RFC_GI, NumberOf(1)) == RFC_GI);
    Assert::IsTrue(Agree(NumberOf(1), RFC_GI) == XOf(RFC_GI));
    Assert::IsTrue(Agree(ORDER_LESS_ONE, RFC_GI) == XOf(RFC_GI));
    Assert::IsTrue(Unblind(XOf(RFC_GI), NumberOf(1)) == XOf(RFC_GI));
    Assert::IsTrue(Unblind(XOf(RFC_GI), ORDER_LESS_ONE) == XOf(RFC_GI));
    // 2 goes through the doubling of the point itself.
    const Point twice = Taken(PublicKey(NumberOf(2)));
    Assert::IsTrue(Crypto::IsEcdsaP256PublicKey(twice));
    Assert::IsTrue(Blind(BASE, NumberOf(2)) == twice);
    Assert::IsTrue(Agree(NumberOf(2), BASE) == XOf(twice));
    // And the negative of a point agrees as the point does.
    Assert::IsTrue(Agree(RFC_I, BASE_NEGATIVE) == XOf(RFC_GI));
  }

  TEST_METHOD(APublicKeyIsAPointOfTheCurveInOneForm)
  {
    Assert::IsTrue(Agree(RFC_I, RFC_GR).has_value());
    for (const std::uint8_t first : {std::uint8_t{0x00}, std::uint8_t{0x02}, std::uint8_t{0x03}, std::uint8_t{0x05}, std::uint8_t{0x06}})
    {
      Point other = RFC_GR;
      other[0] = first;
      Assert::IsFalse(Agree(RFC_I, other).has_value());
      Assert::IsFalse(Blind(other, RFC_I).has_value());
    }
    // Each bit of x and of y in turn: none of them leaves a point of the curve.
    for (std::size_t bit = 8; bit < RFC_GR.size() * 8; bit += 7)
    {
      Point other = RFC_GR;
      other[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
      Assert::IsFalse(Agree(RFC_I, other).has_value());
      Assert::IsFalse(Blind(other, RFC_I).has_value());
    }
    // A coordinate is below p. The curve has a point whose x is 0, and (p, y), which is the same modulo p, is refused.
    Assert::IsTrue(Agree(RFC_I, AT_ZERO).has_value());
    Point xIsPrime = AT_ZERO;
    std::ranges::copy(PRIME, xIsPrime.begin() + 1);
    Assert::IsFalse(Agree(RFC_I, xIsPrime).has_value());
    Assert::IsFalse(Blind(xIsPrime, RFC_I).has_value());
    Point yIsPrime = BASE;
    std::ranges::copy(PRIME, yIsPrime.begin() + 33);
    Assert::IsFalse(Agree(RFC_I, yIsPrime).has_value());
    // All zeros is how some write the point at infinity. It is no point here.
    Assert::IsFalse(Agree(RFC_I, Point{}).has_value());
    Point zeros{};
    zeros[0] = 0x04;
    Assert::IsFalse(Agree(RFC_I, zeros).has_value());
    Assert::IsFalse(Blind(zeros, RFC_I).has_value());
  }

  TEST_METHOD(UnblindingGivesTheAgreementWithThePointItself)
  {
    RandomInputs inputs;
    for (int round = 0; round < ROUND_COUNT; ++round)
    {
      // The lock's point, the chip's key and the blinding.
      const Point point = Taken(PublicKey(DrawScalar(inputs)));
      const Number chip = DrawScalar(inputs);
      const Number blinding = DrawScalar(inputs);

      const Point blinded = Taken(Blind(point, blinding), inputs.Describe(L"no blinded point").c_str());
      Assert::IsTrue(Crypto::IsEcdsaP256PublicKey(blinded), inputs.Describe(L"a blinded point off the curve").c_str());
      Assert::IsTrue(Agree(blinding, point) == XOf(blinded), inputs.Describe(L"another x than the agreement's").c_str());

      const Number blindedShared = Taken(Agree(chip, blinded));
      const Number shared = Taken(Unblind(blindedShared, blinding), inputs.Describe(L"not unblinded").c_str());
      Assert::IsTrue(Agree(chip, point) == shared, inputs.Describe(L"another secret than the agreement's").c_str());
      // What the chip's process sees is not what opens the lock, and neither is it with another blinding.
      Assert::IsFalse(blindedShared == shared);
      Assert::IsFalse(Unblind(blindedShared, DrawScalar(inputs)) == shared);
    }
  }

  TEST_METHOD(BothSidesAgree)
  {
    RandomInputs inputs;
    for (int round = 0; round < ROUND_COUNT; ++round)
    {
      const Number mine = DrawScalar(inputs);
      const Number theirs = DrawScalar(inputs);
      const Point myPublicKey = Taken(PublicKey(mine));
      const Point theirPublicKey = Taken(PublicKey(theirs));
      Assert::IsTrue(Crypto::IsEcdsaP256PublicKey(myPublicKey), inputs.Describe(L"a public key off the curve").c_str());
      const Number shared = Taken(Agree(mine, theirPublicKey));
      Assert::IsTrue(Agree(theirs, myPublicKey) == shared, inputs.Describe(L"two secrets").c_str());
      Assert::IsTrue(Blind(BASE, mine) == myPublicKey, inputs.Describe(L"another point than the public key").c_str());
    }
  }

  TEST_METHOD(AnXThatComesBackIsOnTheCurve)
  {
    // x^3 - 3x + b is a square for x = 0, 5 and 6, and none for 1, 2, 3 and 4.
    for (const std::uint8_t x : {std::uint8_t{0}, std::uint8_t{5}, std::uint8_t{6}})
    {
      Assert::IsTrue(Unblind(NumberOf(x), RFC_R).has_value());
    }
    for (const std::uint8_t x : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}, std::uint8_t{4}})
    {
      Assert::IsFalse(Unblind(NumberOf(x), RFC_R).has_value());
    }
    // Below p: 0 is taken, and p, which is the same modulo p, is refused, as is all there is above it.
    Assert::IsFalse(Unblind(PRIME, RFC_R).has_value());
    Assert::IsFalse(Unblind(Beside(PRIME, 1), RFC_R).has_value());
    Assert::IsFalse(Unblind(EVERY_BIT, RFC_R).has_value());
    // What is below p and on the curve is taken whoever made it, and gives what the agreement would have given.
    Assert::IsTrue(Unblind(XOf(AT_ZERO), RFC_R).has_value());
    Assert::IsTrue(Unblind(XOf(BASE), RFC_R).has_value());
    // One bit of a genuine answer changed gives another secret or none, and never the genuine one.
    const Number blindedShared = Taken(Agree(RFC_I, Taken(Blind(RFC_GI, RFC_R))));
    const Number genuine = Taken(Unblind(blindedShared, RFC_R));
    Assert::IsTrue(Agree(RFC_I, RFC_GI) == genuine);
    for (std::size_t bit = 0; bit < blindedShared.size() * 8; bit += 5)
    {
      Number other = blindedShared;
      other[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
      Assert::IsFalse(Unblind(other, RFC_R) == genuine);
    }
  }
};

} // namespace Neuron::CryptoTests
