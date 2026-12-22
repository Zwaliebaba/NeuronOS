// Tests/CryptoTests/FieldElement25519Tests.cpp
//
// The field modulo 2^255 - 19. The one product and the one inverse written out were worked out with Python's
// integers; the rest are laws the arithmetic has to obey, tried at the values where a carry or the last reduction could
// go wrong: next to 0, to p and to 2^255.
#include "pch.h"
#include "Crypto/FieldElement25519.h"
#include "Tests/CryptoTests/HexBytes.h"

#include <array>
#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Bytes32 = std::array<std::uint8_t, 32>;

constexpr Bytes32 A = HexBytes<32>("ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee483b");
constexpr Bytes32 B = HexBytes<32>("3e23e8160039594a33894f6564e1b1348bbd7a0088d42c4acb73eeaed59c001d");

constexpr std::array<Bytes32, 8> EDGES{HexBytes<32>("0000000000000000000000000000000000000000000000000000000000000000"),
                                       HexBytes<32>("0100000000000000000000000000000000000000000000000000000000000000"),
                                       // p - 1, p, p + 1 and 2^255 - 1.
                                       HexBytes<32>("ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                                       HexBytes<32>("edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                                       HexBytes<32>("eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                                       HexBytes<32>("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"), A, B};

} // namespace

TEST_CLASS(FieldElement25519Tests)
{
public:
  TEST_METHOD(KnownProductAndInverse)
  {
    const Crypto::FieldElement25519 a = Crypto::FieldFromBytes(A);
    const Crypto::FieldElement25519 b = Crypto::FieldFromBytes(B);
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldMultiply(a, b)) ==
                   HexBytes<32>("2456b4f3edff47b3f9a9b57a261f31e9e980e44d80d292976971caccf3bfb632"));
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldInvert(a)) ==
                   HexBytes<32>("182f4abbe01d32db8dfa1da61582b7df3ced1f3671b58c432709ae8732264f0d"));
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldPowerForRoot(a)) ==
                   HexBytes<32>("382eab5fcdfa6e95a3f8e3829eec60f62d4700a9b58f117996c43266897df073"));
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldMultiplySmall(a, 121665)) ==
                   HexBytes<32>("84ae9b27a5fe935cdad769d4c414f53af29da9a3376b28a62dc62f9f35476460"));
  }

  TEST_METHOD(ANumberFromPOnIsReduced)
  {
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldFromBytes(EDGES[3])) == EDGES[0]);
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldFromBytes(EDGES[4])) == EDGES[1]);
    Bytes32 eighteen{};
    eighteen[0] = 18;
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldFromBytes(EDGES[5])) == eighteen);
    // The largest number below p stays, and the top bit is no part of it.
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldFromBytes(EDGES[2])) == EDGES[2]);
    Bytes32 withTopBit = EDGES[2];
    withTopBit[31] = 0xFF;
    Assert::IsTrue(Crypto::FieldToBytes(Crypto::FieldFromBytes(withTopBit)) == EDGES[2]);
  }

  TEST_METHOD(TheLawsHoldAtTheEdges)
  {
    for (const Bytes32& left : EDGES)
    {
      for (const Bytes32& right : EDGES)
      {
        const Crypto::FieldElement25519 a = Crypto::FieldFromBytes(left);
        const Crypto::FieldElement25519 b = Crypto::FieldFromBytes(right);
        const Crypto::FieldElement25519 sum = Crypto::FieldAdd(a, b);
        const Crypto::FieldElement25519 difference = Crypto::FieldSubtract(a, b);
        Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldSubtract(sum, b), a));
        Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldAdd(difference, b), a));
        Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldMultiply(a, b), Crypto::FieldMultiply(b, a)));
        // (a + b)(a - b) = a^2 - b^2
        Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldMultiply(sum, difference),
                                          Crypto::FieldSubtract(Crypto::FieldSquare(a), Crypto::FieldSquare(b))));
      }
    }
  }

  TEST_METHOD(AnElementTimesItsInverseIsOne)
  {
    for (const Bytes32& bytes : EDGES)
    {
      const Crypto::FieldElement25519 a = Crypto::FieldFromBytes(bytes);
      const bool isZero = Crypto::FieldEqual(a, Crypto::FIELD_ZERO);
      Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldMultiply(a, Crypto::FieldInvert(a)), isZero ? Crypto::FIELD_ZERO : Crypto::FIELD_ONE));
    }
  }

  TEST_METHOD(SelectAndSwapFollowTheChoice)
  {
    const Crypto::FieldElement25519 a = Crypto::FieldFromBytes(A);
    const Crypto::FieldElement25519 b = Crypto::FieldFromBytes(B);
    Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldSelect(1, a, b), a));
    Assert::IsTrue(Crypto::FieldEqual(Crypto::FieldSelect(0, a, b), b));
    Crypto::FieldElement25519 first = a;
    Crypto::FieldElement25519 second = b;
    Crypto::FieldConditionalSwap(0, first, second);
    Assert::IsTrue(Crypto::FieldEqual(first, a) && Crypto::FieldEqual(second, b));
    Crypto::FieldConditionalSwap(1, first, second);
    Assert::IsTrue(Crypto::FieldEqual(first, b) && Crypto::FieldEqual(second, a));
  }
};

} // namespace Neuron::CryptoTests
