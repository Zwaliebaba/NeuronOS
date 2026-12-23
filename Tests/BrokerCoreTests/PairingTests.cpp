// Tests/BrokerCoreTests/PairingTests.cpp
//
// Pairing by code (ADR-076): the two sides agree on a code, whoever changes anything between them does not, and a
// pairing lasts minutes and takes few wrong codes.
#include "pch.h"
#include "CppUnitTest.h"

#include "BrokerCore/Pairing.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <cstdint>
#include <optional>
#include <set>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::PairingApprover;
using BrokerCore::PairingJoiner;
using BrokerCore::PairingNonce;
using BrokerCore::PairingOpening;
using BrokerCore::PairingStep;

constexpr std::uint64_t START = 1000 * SECOND;

[[nodiscard]] PairingNonce Nonce(std::uint8_t _fill)
{
  PairingNonce nonce;
  nonce.fill(_fill);
  return nonce;
}

/// A device that asks to join, with keys of its own.
[[nodiscard]] PairingOpening Joining(std::uint8_t _key, std::uint8_t _nonce)
{
  return {.signingKeys = TestKey(_key).Group(),
          .unwrappingKeys = TestKey(static_cast<std::uint8_t>(_key + 100)).Group(),
          .joinerNonce = Nonce(_nonce)};
}

/// Another code than this one.
[[nodiscard]] std::uint32_t Other(std::uint32_t _code)
{
  return (_code + 1) % BrokerCore::PAIRING_CODE_END;
}

} // namespace

TEST_CLASS(PairingTests)
{
public:
  TEST_METHOD(BothSidesComeToTheSameCodeAndTheKeysAreAdmitted)
  {
    PairingJoiner joiner(Joining(40, 0x11));
    Assert::IsTrue(joiner.IsValid());
    Assert::IsFalse(joiner.Code().has_value(), L"a code was shown before the approving device answered");
    PairingApprover approver(joiner.Commitment(), Nonce(0x22), START);
    const PairingOpening* opening = joiner.TakeChallenge(approver.Challenge());
    Assert::IsTrue(opening != nullptr && approver.TakeOpening(*opening));
    const std::optional<std::uint32_t> code = joiner.Code();
    Assert::IsTrue(code.has_value() && *code < BrokerCore::PAIRING_CODE_END);
    Assert::IsTrue(approver.Admitted() == nullptr, L"keys were admitted before the code was typed");

    Assert::IsTrue(approver.TypeCode(code.value_or(0), START + 60 * SECOND) == PairingStep::Matches);
    const PairingOpening* admitted = approver.Admitted();
    Assert::IsTrue(admitted != nullptr && admitted->signingKeys == TestKey(40).Group());
  }

  TEST_METHOD(TheCodeIsOfTheseKeysAndThisPairingAlone)
  {
    // The same device pairs again, and another device pairs in its place: each time another code. Six digits can be
    // alike by chance, so this looks at the hash's inputs one at a time and asks only that most of them differ.
    const auto commitment = [](const PairingOpening& _opening) { return BrokerCore::PairingCommitmentOf(_opening).value_or(Hash256{}); };
    const PairingOpening first = Joining(40, 0x11);
    std::set<std::uint32_t> codes;
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), Nonce(0x22), first.joinerNonce));
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), Nonce(0x23), first.joinerNonce)); // another answer
    const PairingOpening again = Joining(40, 0x12);                                             // the joining device's other random bytes
    codes.insert(BrokerCore::PairingCodeOf(commitment(again), Nonce(0x22), again.joinerNonce));
    const PairingOpening other = Joining(41, 0x11); // another key
    codes.insert(BrokerCore::PairingCodeOf(commitment(other), Nonce(0x22), other.joinerNonce));
    PairingOpening unwrapping = first; // another key to wrap for
    unwrapping.unwrappingKeys = TestKey(99).Group();
    codes.insert(BrokerCore::PairingCodeOf(commitment(unwrapping), Nonce(0x22), unwrapping.joinerNonce));
    Assert::IsTrue(codes.size() >= 4);
    Assert::IsTrue(commitment(first) != commitment(again) && commitment(first) != commitment(other) &&
                   commitment(first) != commitment(unwrapping));
  }

  TEST_METHOD(WhoeverStandsBetweenHasToChooseBeforeItSees)
  {
    // The one between sends the approving device a commitment to its own keys, and plays the approving device to the
    // joining one.
    PairingJoiner joiner(Joining(40, 0x11));
    const PairingOpening forged = Joining(66, 0x77);
    PairingApprover approver(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), Nonce(0x22), START);

    // It can't open its commitment with other keys once it has seen the challenge: the pairing is over.
    PairingApprover changed(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), Nonce(0x22), START);
    Assert::IsFalse(changed.TakeOpening(Joining(67, 0x77)));
    Assert::IsTrue(changed.TypeCode(0, START) == PairingStep::Ended);

    // It answers the joining device once, before that device has opened anything, and gets no second answer in.
    Assert::IsTrue(joiner.TakeChallenge(Nonce(0x55)) != nullptr);
    Assert::IsTrue(joiner.TakeChallenge(Nonce(0x56)) == nullptr, L"the joining device took a second challenge");

    // Both codes are fixed now. You read the joining device's and type it, and it is not the forged pairing's.
    Assert::IsTrue(approver.TakeOpening(forged));
    const std::uint32_t shown = joiner.Code().value_or(0);
    const std::uint32_t forgedCode =
      BrokerCore::PairingCodeOf(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), Nonce(0x22), forged.joinerNonce);
    Assert::AreNotEqual(shown, forgedCode); // by the choice of this test's bytes: it is one chance in a million otherwise
    Assert::IsTrue(approver.TypeCode(shown, START + SECOND) == PairingStep::Mismatch);
    Assert::IsTrue(approver.Admitted() == nullptr);
  }

  TEST_METHOD(APairingLastsMinutesAndTakesFewWrongCodes)
  {
    PairingJoiner joiner(Joining(40, 0x11));
    const auto begin = [&joiner](std::uint64_t _now)
    {
      PairingApprover approver(joiner.Commitment(), Nonce(0x22), _now);
      return approver;
    };
    const PairingOpening* opening = joiner.TakeChallenge(Nonce(0x22));
    Assert::IsTrue(opening != nullptr);
    const std::uint32_t code = joiner.Code().value_or(0);

    // Three wrong codes end it, and the right one is then too late.
    PairingApprover clumsy = begin(START);
    Assert::IsTrue(clumsy.TakeOpening(*opening));
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Ended);
    Assert::IsTrue(clumsy.TypeCode(code, START) == PairingStep::Ended);
    Assert::IsTrue(clumsy.Admitted() == nullptr);

    // Two wrong ones and then the right one are taken.
    PairingApprover careful = begin(START);
    Assert::IsTrue(careful.TakeOpening(*opening));
    Assert::IsTrue(careful.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(careful.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(careful.TypeCode(code, START + BrokerCore::PAIRING_NANOSECONDS - 1) == PairingStep::Matches);

    // After five minutes the right code is taken no more, and neither is a code before anything was opened.
    PairingApprover late = begin(START);
    Assert::IsTrue(late.TakeOpening(*opening));
    Assert::IsFalse(late.IsOver(START + BrokerCore::PAIRING_NANOSECONDS - 1));
    Assert::IsTrue(late.TypeCode(code, START + BrokerCore::PAIRING_NANOSECONDS) == PairingStep::Ended);
    PairingApprover unopened = begin(START);
    Assert::IsTrue(unopened.TypeCode(code, START) == PairingStep::Ended);
  }
};

} // namespace Neuron::BrokerCoreTests
