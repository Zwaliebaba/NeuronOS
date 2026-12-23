// Tests/BrokerCoreTests/ApproverSignatureTests.cpp
//
// Which signature of a root key an approval takes (ADR-086): a security key's with a touch, with or without its PIN
// (ADR-104), and until such keys are here a software key's. No security key has been near this. The test signs as
// Tests/CryptoTests/SecurityKeySignatureTests.cpp does, with a key that everybody knows: with the private key 1 and the
// nonce 1 the public key and the point a signature names are the curve's base point, so r is its x, and s is the
// digest plus r, modulo the order of the group.
#include "pch.h"
#include "BrokerCore/ApprovalRules.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/Signature.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::CheckApproverSignature;
using BrokerCore::SignatureVerdict;
using Number = std::array<std::uint8_t, 32>;

constexpr Number BASE_X{0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2,
                        0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB, 0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96};
constexpr Number BASE_Y{0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A, 0x7C, 0x0F, 0x9E, 0x16,
                        0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5};
/// SHA-256 of "test", the name the key was made for.
constexpr Number RELYING_PARTY{0x9F, 0x86, 0xD0, 0x81, 0x88, 0x4C, 0x7D, 0x65, 0x9A, 0x2F, 0xEA, 0xA0, 0xC5, 0x5A, 0xD0, 0x15,
                               0xA3, 0xBF, 0x4F, 0x1B, 0x2B, 0x0B, 0x82, 0x2C, 0xD1, 0x5D, 0x6C, 0x15, 0xB0, 0xF0, 0x0A, 0x08};

constexpr auto SECURITY_KEY = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256);

/// The approval's name, and in base64url what the key was asked about: this name, or another.
constexpr Hash256 APPROVAL{0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
                           0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42};
constexpr std::string_view APPROVAL_CHALLENGE = "QkJCQkJCQkJCQkJCQkJCQkJCQkJCQkJCQkJCQkJCQkI";
constexpr std::string_view OTHER_CHALLENGE = "Q0NDQ0NDQ0NDQ0NDQ0NDQ0NDQ0NDQ0NDQ0NDQ0NDQ0M";

/// One use of the key: what it was asked about, its flags, 1 for a touch and 4 for the PIN, and the second half of the
/// signature, which Python's hashlib and integers worked out.
struct Use
{
  std::string_view challenge;
  std::uint8_t flags;
  Number secondHalf;
};
constexpr Use NOT_TOUCHED{APPROVAL_CHALLENGE, 0, {0xA0, 0x41, 0x69, 0xA4, 0x28, 0xAE, 0xBB, 0x58, 0x1B, 0xE1, 0xEE,
                                                  0x33, 0x0B, 0x4C, 0x78, 0x70, 0xF0, 0xA5, 0x23, 0x6C, 0x67, 0x07,
                                                  0x48, 0x3E, 0x17, 0xA5, 0xB7, 0x7E, 0xC4, 0x4E, 0x1E, 0xBC}};
constexpr Use TOUCHED{APPROVAL_CHALLENGE, 1, {0x60, 0x76, 0x7E, 0x01, 0xE5, 0xC4, 0x72, 0xEC, 0x0F, 0x8D, 0x38,
                                              0xFA, 0xDF, 0x29, 0xEB, 0xAE, 0x74, 0x5C, 0x77, 0xE0, 0x28, 0x69,
                                              0x2F, 0x40, 0xFF, 0x85, 0xDF, 0x7C, 0x50, 0x2C, 0xC7, 0x96}};
constexpr Use PIN_ALONE{APPROVAL_CHALLENGE, 4, {0x5A, 0xB6, 0xE2, 0x87, 0x2A, 0xFC, 0xBB, 0xC8, 0x26, 0xC8, 0xDB,
                                                0x0D, 0x1C, 0x70, 0x1C, 0x32, 0x50, 0x27, 0x1C, 0x96, 0xE5, 0x43,
                                                0x6E, 0x56, 0x20, 0x4E, 0x07, 0x77, 0x25, 0xF2, 0x76, 0xF8}};
constexpr Use TOUCHED_WITH_PIN{APPROVAL_CHALLENGE, 5, {0x2A, 0x3D, 0x57, 0x59, 0x84, 0xC4, 0x6E, 0xE1, 0xE2, 0xE5, 0xC6,
                                                       0xFF, 0xC8, 0xEB, 0x70, 0x3E, 0xC8, 0x30, 0x62, 0x19, 0x38, 0x7F,
                                                       0x83, 0x70, 0xE1, 0x17, 0x1C, 0xC4, 0x15, 0x7F, 0x3D, 0xF8}};
constexpr Use TOUCHED_FOR_ANOTHER{OTHER_CHALLENGE, 1, {0xBB, 0x3F, 0xB3, 0x51, 0x19, 0x4D, 0x5C, 0x83, 0x90, 0x10, 0x15,
                                                       0xAF, 0xFD, 0xD3, 0x78, 0x32, 0x77, 0x2D, 0xD5, 0x65, 0xBE, 0xBF,
                                                       0xB7, 0x8C, 0xA9, 0x23, 0xC5, 0xB3, 0xF4, 0xE7, 0xCE, 0x97}};

void Append(Bytes& _bytes, std::span<const std::uint8_t> _more)
{
  _bytes.insert(_bytes.end(), _more.begin(), _more.end());
}

[[nodiscard]] Encoding::PublicKey SecurityKey()
{
  Encoding::PublicKey key{.algorithm = SECURITY_KEY, .bytes = {0x04}};
  Append(key.bytes, BASE_X);
  Append(key.bytes, BASE_Y);
  Append(key.bytes, RELYING_PARTY);
  return key;
}

[[nodiscard]] Encoding::Signature SignedBySecurityKey(const Use& _use)
{
  Encoding::Signature signature{.algorithm = SECURITY_KEY, .bytes = {BASE_X.begin(), BASE_X.end()}};
  Append(signature.bytes, _use.secondHalf);
  Append(signature.bytes, std::array<std::uint8_t, 4>{37, 0, 0, 0}); // how long the authenticator data is
  Append(signature.bytes, RELYING_PARTY);
  Append(signature.bytes, std::array<std::uint8_t, 5>{_use.flags, 0, 0, 0, 9});
  const std::string clientData = R"({"type":"webauthn.get","challenge":")" + std::string(_use.challenge) + R"("})";
  signature.bytes.insert(signature.bytes.end(), clientData.begin(), clientData.end());
  return signature;
}

[[nodiscard]] Hash256 NameOfGroup(const Encoding::KeyGroup& _group)
{
  return *Encoding::NameOf(_group);
}

[[nodiscard]] SignatureVerdict Check(const Encoding::KeyGroup& _group, std::vector<Encoding::Signature> _signatures)
{
  return CheckApproverSignature(_group, APPROVAL, {.keyGroup = NameOfGroup(_group), .signatures = std::move(_signatures)});
}

} // namespace

TEST_CLASS(ApproverSignatureTests)
{
public:
  // The answer that is open with the owner: a touch without the PIN is enough here, and never for a key event.
  TEST_METHOD(ATouchApprovesWithAndWithoutThePin)
  {
    const Encoding::KeyGroup group{.keys = {SecurityKey()}};
    const Encoding::Signature touched = SignedBySecurityKey(TOUCHED);
    const Encoding::Signature withPin = SignedBySecurityKey(TOUCHED_WITH_PIN);
    Assert::IsTrue(Check(group, {touched}) == SignatureVerdict::Holds);
    Assert::IsTrue(Check(group, {withPin}) == SignatureVerdict::Holds);
    const Hash256 name = NameOfGroup(group);
    Assert::IsTrue(BrokerCore::CheckGroup(group, APPROVAL, {.keyGroup = name, .signatures = {touched}}) == SignatureVerdict::Fails);
    Assert::IsTrue(BrokerCore::CheckGroup(group, APPROVAL, {.keyGroup = name, .signatures = {withPin}}) == SignatureVerdict::Holds);
  }

  TEST_METHOD(ASecurityKeyThatNobodyTouchedApprovesNothing)
  {
    const Encoding::KeyGroup group{.keys = {SecurityKey()}};
    Assert::IsTrue(Check(group, {SignedBySecurityKey(NOT_TOUCHED)}) == SignatureVerdict::Fails);
    Assert::IsTrue(Check(group, {SignedBySecurityKey(PIN_ALONE)}) == SignatureVerdict::Fails);
  }

  TEST_METHOD(ATouchForSomethingElseApprovesNothing)
  {
    const Encoding::KeyGroup group{.keys = {SecurityKey()}};
    Assert::IsTrue(Check(group, {SignedBySecurityKey(TOUCHED_FOR_ANOTHER)}) == SignatureVerdict::Fails);
    Assert::IsTrue(Check(group, {}) == SignatureVerdict::Fails);
  }

  // Every key of a group signs, and a software key beside it makes up for no touch.
  TEST_METHOD(EveryKeyOfAGroupHasToApprove)
  {
    const TestKey software(1);
    Encoding::KeyGroup group = software.Group();
    group.keys.push_back(SecurityKey());
    const auto record = Encoding::ReadSignatureRecord(software.Sign(APPROVAL));
    Assert::IsTrue(record.has_value());
    const Encoding::Signature ofSoftware = record->groups.front().signatures.front();
    Assert::IsTrue(Check(software.Group(), {ofSoftware}) == SignatureVerdict::Holds);
    Assert::IsTrue(Check(group, {ofSoftware, SignedBySecurityKey(TOUCHED)}) == SignatureVerdict::Holds);
    Assert::IsTrue(Check(group, {ofSoftware, SignedBySecurityKey(NOT_TOUCHED)}) == SignatureVerdict::Fails);
    Assert::IsTrue(Check(group, {SignedBySecurityKey(TOUCHED), ofSoftware}) == SignatureVerdict::Fails);
  }
};

} // namespace Neuron::BrokerCoreTests
