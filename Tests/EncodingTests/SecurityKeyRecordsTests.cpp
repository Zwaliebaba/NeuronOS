// Tests/EncodingTests/SecurityKeyRecordsTests.cpp
//
// The two records between the broker and SecurityKey (ADR-146). The expected bytes are put together here, field by field,
// and not by the writer that is tested.
#include "pch.h"
#include "Encoding/SecurityKeyRecords.h"
#include "Tests/EncodingTests/SampleValues.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Crypto::SecurityKeyPurpose;
using Encoding::SecurityKeyAnswer;
using Encoding::SecurityKeyAsk;
using Encoding::SecurityKeyAskKind;
using Encoding::SecurityKeyOutcome;
using Bytes = std::vector<std::uint8_t>;

// As many bytes as asked for, all the same.
template <std::size_t Count> consteval std::array<std::uint8_t, Count> Filled(std::uint8_t _fill)
{
  std::array<std::uint8_t, Count> bytes{};
  bytes.fill(_fill);
  return bytes;
}

constexpr std::array<std::uint8_t, 16> FIRST_ID = Filled<16>(0xA1);
constexpr std::array<std::uint8_t, 255> LONGEST_ID = Filled<255>(0xA2);

SecurityKeyAsk SignAsk()
{
  SecurityKeyAsk ask{
    .kind = SecurityKeyAskKind::Sign, .purpose = SecurityKeyPurpose::Signing, .isPinRequired = false, .subject = Name(0x51)};
  ask.credentials[0] = FIRST_ID;
  ask.credentials[1] = LONGEST_ID;
  ask.credentialCount = 2;
  return ask;
}

SecurityKeyAsk SecretAsk()
{
  SecurityKeyAsk ask{.kind = SecurityKeyAskKind::GiveSecret,
                     .purpose = SecurityKeyPurpose::RecoverySecret,
                     .isPinRequired = true,
                     .subject = Name(0x52),
                     .fresh = Name(0x53)};
  ask.credentials[0] = FIRST_ID;
  ask.credentialCount = 1;
  return ask;
}

SecurityKeyAsk MakeAsk()
{
  return {.kind = SecurityKeyAskKind::MakeCredential, .purpose = SecurityKeyPurpose::UnlockingSecret, .subject = Name(0x54)};
}

// `_value` with zeros behind it, in a room of `_roomBytes`.
void AppendRoom(Bytes& _bytes, std::span<const std::uint8_t> _value, std::size_t _roomBytes)
{
  _bytes.insert(_bytes.end(), _value.begin(), _value.end());
  _bytes.resize(_bytes.size() + _roomBytes - _value.size());
}

Bytes Written(const SecurityKeyAsk& _ask)
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
  Assert::IsTrue(Encoding::WriteSecurityKeyAsk(_ask, bytes));
  return Bytes(bytes.begin(), bytes.end());
}

Bytes Written(const SecurityKeyAnswer& _answer)
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ANSWER_BYTES> bytes{};
  Assert::IsTrue(Encoding::WriteSecurityKeyAnswer(_answer, bytes));
  return Bytes(bytes.begin(), bytes.end());
}

void RequireRefused(const SecurityKeyAsk& _ask)
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
  bytes.fill(0xFF);
  Assert::IsFalse(Encoding::WriteSecurityKeyAsk(_ask, bytes));
  Assert::IsTrue(std::ranges::all_of(bytes, [](std::uint8_t _byte) { return _byte == 0; }));
}

void RequireRefused(const SecurityKeyAnswer& _answer)
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ANSWER_BYTES> bytes{};
  bytes.fill(0xFF);
  Assert::IsFalse(Encoding::WriteSecurityKeyAnswer(_answer, bytes));
  Assert::IsTrue(std::ranges::all_of(bytes, [](std::uint8_t _byte) { return _byte == 0; }));
}

} // namespace

TEST_CLASS(SecurityKeyRecordsTests)
{
public:
  TEST_METHOD(AnAskIsTheseBytes)
  {
    Bytes expected{1, 0, 2, 1, 0};
    AppendRoom(expected, Name(0x51), 32);
    AppendRoom(expected, {}, 32);
    expected.push_back(2);
    expected.push_back(16);
    AppendRoom(expected, FIRST_ID, 255);
    expected.push_back(255);
    AppendRoom(expected, LONGEST_ID, 255);
    AppendRoom(expected, {}, 6 * std::size_t{256});
    Assert::AreEqual(std::size_t{2118}, expected.size());
    Assert::IsTrue(Written(SignAsk()) == expected);

    const std::optional<SecurityKeyAsk> read = Encoding::ReadSecurityKeyAsk(expected);
    Assert::IsTrue(read.has_value());
    if (read)
    {
      Assert::IsTrue(read->kind == SecurityKeyAskKind::Sign && read->purpose == SecurityKeyPurpose::Signing && !read->isPinRequired);
      Assert::IsTrue(read->subject == Name(0x51) && read->credentialCount == 2);
      Assert::IsTrue(std::ranges::equal(read->credentials[0], FIRST_ID) && std::ranges::equal(read->credentials[1], LONGEST_ID));
    }
  }

  TEST_METHOD(EachAskComesBack)
  {
    for (const SecurityKeyAsk& ask : {SignAsk(), SecretAsk(), MakeAsk()})
    {
      const Bytes bytes = Written(ask);
      const std::optional<SecurityKeyAsk> read = Encoding::ReadSecurityKeyAsk(bytes);
      Assert::IsTrue(read.has_value());
      if (read)
      {
        Assert::IsTrue(Written(*read) == bytes);
      }
    }
  }

  TEST_METHOD(AnAskThatMakesNoSenseIsRefused)
  {
    SecurityKeyAsk ask = SignAsk();
    ask.credentialCount = 0;
    RequireRefused(ask);
    ask.isPinRequired = true; // whichever the key keeps
    ask.credentials = {};
    Assert::IsTrue(Encoding::ReadSecurityKeyAsk(Written(ask)).has_value());
    ask = SignAsk();
    ask.credentialCount = Encoding::SECURITY_KEY_CREDENTIALS_MAX + 1;
    RequireRefused(ask);
    ask = SignAsk();
    ask.credentials[1] = {};
    RequireRefused(ask);
    const Bytes tooLong(256, 0xA3);
    ask.credentials[1] = tooLong;
    RequireRefused(ask);
    // A signature under the name of a secret, and fresh bytes that nobody asked for.
    ask = SignAsk();
    ask.purpose = SecurityKeyPurpose::RecoverySecret;
    RequireRefused(ask);
    ask.purpose = SecurityKeyPurpose{4};
    RequireRefused(ask);
    ask = SignAsk();
    ask.fresh = Name(1);
    RequireRefused(ask);

    ask = SecretAsk();
    ask.purpose = SecurityKeyPurpose::Signing;
    RequireRefused(ask);
    ask = SecretAsk();
    ask.isPinRequired = false;
    RequireRefused(ask);
    ask = SecretAsk();
    ask.fresh = {};
    RequireRefused(ask);
    ask = SecretAsk();
    ask.credentialCount = 0;
    RequireRefused(ask);

    ask = MakeAsk();
    ask.isPinRequired = false;
    RequireRefused(ask);
    ask = MakeAsk();
    ask.fresh = Name(1);
    RequireRefused(ask);
    ask = MakeAsk();
    ask.kind = SecurityKeyAskKind{4};
    RequireRefused(ask);
  }

  TEST_METHOD(AnyOtherAskIsNotRead)
  {
    const Bytes bytes = Written(SignAsk());
    const auto isReadWith = [&bytes](std::size_t _index, std::uint8_t _value)
    {
      Bytes changed = bytes;
      changed.at(_index) = _value;
      return Encoding::ReadSecurityKeyAsk(changed).has_value();
    };
    Assert::IsFalse(isReadWith(0, 2), L"another version");
    Assert::IsFalse(isReadWith(1, 1), L"another version");
    Assert::IsFalse(isReadWith(2, 0), L"no kind");
    Assert::IsFalse(isReadWith(2, 4), L"no kind");
    Assert::IsFalse(isReadWith(3, 0), L"no purpose");
    Assert::IsFalse(isReadWith(4, 2), L"no yes or no");
    Assert::IsFalse(isReadWith(69, 1), L"a credential that isn't counted");
    Assert::IsFalse(isReadWith(69, 3), L"a credential that isn't there");
    Assert::IsFalse(isReadWith(69, 9), L"nine credentials");
    Assert::IsFalse(isReadWith(71 + 16, 1), L"something behind an ID");
    Assert::IsFalse(isReadWith(2117, 1), L"something in the last room");
    Assert::IsFalse(Encoding::ReadSecurityKeyAsk(std::span(bytes).first(bytes.size() - 1)).has_value());
    Bytes longer = bytes;
    longer.push_back(0);
    Assert::IsFalse(Encoding::ReadSecurityKeyAsk(longer).has_value());
    Assert::IsFalse(Encoding::ReadSecurityKeyAsk({}).has_value());
  }

  TEST_METHOD(AnAnswerIsTheseBytes)
  {
    const Bytes data(300, 0xB1);
    const Bytes der(70, 0xB2);
    const Bytes secret(32, 0xB3);
    const SecurityKeyAnswer answer{
      .outcome = SecurityKeyOutcome::Answered, .credential = FIRST_ID, .authenticatorData = data, .signatureInDer = der, .secret = secret};
    Bytes expected{1, 0, 1, 16};
    AppendRoom(expected, FIRST_ID, 255);
    expected.push_back(0x2C);
    expected.push_back(0x01);
    AppendRoom(expected, data, 1024);
    expected.push_back(70);
    AppendRoom(expected, der, 72);
    expected.push_back(32);
    AppendRoom(expected, secret, 32);
    Assert::AreEqual(std::size_t{1391}, expected.size());
    Assert::IsTrue(Written(answer) == expected);

    const std::optional<SecurityKeyAnswer> read = Encoding::ReadSecurityKeyAnswer(expected);
    Assert::IsTrue(read.has_value());
    if (read)
    {
      Assert::IsTrue(read->outcome == SecurityKeyOutcome::Answered && std::ranges::equal(read->credential, FIRST_ID));
      Assert::IsTrue(std::ranges::equal(read->authenticatorData, data) && std::ranges::equal(read->signatureInDer, der) &&
                     std::ranges::equal(read->secret, secret));
    }
  }

  TEST_METHOD(AnAnswerHoldsWhatItsOutcomeAllows)
  {
    const Bytes data(37, 0xB1);
    const Bytes der(8, 0xB2);
    const Bytes secret(32, 0xB3);
    for (const SecurityKeyOutcome outcome :
         {SecurityKeyOutcome::GivenUp, SecurityKeyOutcome::AlreadyHeld, SecurityKeyOutcome::NotASecurityKey,
          SecurityKeyOutcome::WindowsTooOld, SecurityKeyOutcome::Refused, SecurityKeyOutcome::KeyFull})
    {
      Assert::IsTrue(Encoding::ReadSecurityKeyAnswer(Written(SecurityKeyAnswer{.outcome = outcome})).has_value());
      RequireRefused(SecurityKeyAnswer{.outcome = outcome, .authenticatorData = data});
      RequireRefused(SecurityKeyAnswer{.outcome = outcome, .secret = secret});
    }
    const SecurityKeyAnswer made{.outcome = SecurityKeyOutcome::Answered, .authenticatorData = data};
    Assert::IsTrue(Encoding::ReadSecurityKeyAnswer(Written(made)).has_value());
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome{0}});
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome{8}});
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome::Answered});
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome::Answered, .credential = FIRST_ID, .authenticatorData = data});
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome::Answered, .authenticatorData = data, .signatureInDer = der});
    RequireRefused(SecurityKeyAnswer{.outcome = SecurityKeyOutcome::Answered, .authenticatorData = data, .secret = secret});
    SecurityKeyAnswer whole{.outcome = SecurityKeyOutcome::Answered,
                            .credential = FIRST_ID,
                            .authenticatorData = data,
                            .signatureInDer = der,
                            .secret = std::span(secret).first(31)};
    RequireRefused(whole);
    whole.secret = secret;
    const Bytes tooMuchData(1025, 0xB1);
    whole.authenticatorData = tooMuchData;
    RequireRefused(whole);
    whole.authenticatorData = data;
    const Bytes tooLongDer(73, 0xB2);
    whole.signatureInDer = tooLongDer;
    RequireRefused(whole);
  }

  TEST_METHOD(AnyOtherAnswerIsNotRead)
  {
    const Bytes data(37, 0xB1);
    const Bytes bytes = Written(SecurityKeyAnswer{.outcome = SecurityKeyOutcome::Answered, .authenticatorData = data});
    const auto isReadWith = [&bytes](std::size_t _index, std::uint8_t _value)
    {
      Bytes changed = bytes;
      changed.at(_index) = _value;
      return Encoding::ReadSecurityKeyAnswer(changed).has_value();
    };
    Assert::IsFalse(isReadWith(300, 1), L"something behind the data");
    Assert::IsFalse(isReadWith(0, 2), L"another version");
    Assert::IsFalse(isReadWith(2, 2), L"cancelled, with an answer");
    Assert::IsFalse(isReadWith(2, 0), L"no outcome");
    Assert::IsFalse(isReadWith(4, 1), L"something in an empty room");
    Assert::IsFalse(isReadWith(259, 36), L"a byte behind the data");
    Assert::IsFalse(isReadWith(260, 0xFF), L"a size beyond the room");
    Assert::IsFalse(isReadWith(1390, 1), L"something in the secret's room");
    Assert::IsFalse(Encoding::ReadSecurityKeyAnswer(std::span(bytes).first(bytes.size() - 1)).has_value());
    Assert::IsFalse(Encoding::ReadSecurityKeyAnswer({}).has_value());
  }
};

} // namespace Neuron::EncodingTests
