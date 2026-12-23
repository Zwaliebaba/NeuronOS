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
constexpr std::uint64_t END = START + BrokerCore::PAIRING_NANOSECONDS;
/// The identity that the approving device is of, and another.
constexpr Hash256 HOME{0x48};
constexpr Hash256 ELSEWHERE{0x49};
// The name of the keys that the approving device shows for its session.
constexpr Hash256 KEYS{0x77};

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
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    const PairingOpening* opening = joiner.TakeChallenge(HOME, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr && approver.TakeOpening(*opening));
    const std::optional<std::uint32_t> code = joiner.Code();
    Assert::IsTrue(code.has_value() && *code < BrokerCore::PAIRING_CODE_END);
    Assert::IsTrue(approver.Admitted(START) == nullptr, L"keys were admitted before the code was typed");

    Assert::IsTrue(approver.TypeCode(code.value_or(0), START + 60 * SECOND) == PairingStep::Matches);
    const PairingOpening* admitted = approver.Admitted(START + 60 * SECOND);
    Assert::IsTrue(admitted != nullptr && admitted->signingKeys == TestKey(40).Group());
  }

  TEST_METHOD(TheCodeIsOfTheseKeysAndThisPairingAlone)
  {
    // The same device pairs again, and another device pairs in its place: each time another code. Six digits can be
    // alike by chance, so this looks at the hash's inputs one at a time and asks only that most of them differ.
    const auto commitment = [](const PairingOpening& _opening) { return BrokerCore::PairingCommitmentOf(_opening).value_or(Hash256{}); };
    const PairingOpening first = Joining(40, 0x11);
    std::set<std::uint32_t> codes;
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), HOME, KEYS, Nonce(0x22), first.joinerNonce));
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), HOME, KEYS, Nonce(0x23), first.joinerNonce)); // another answer
    const PairingOpening again = Joining(40, 0x12); // the joining device's other random bytes
    codes.insert(BrokerCore::PairingCodeOf(commitment(again), HOME, KEYS, Nonce(0x22), again.joinerNonce));
    const PairingOpening other = Joining(41, 0x11); // another key
    codes.insert(BrokerCore::PairingCodeOf(commitment(other), HOME, KEYS, Nonce(0x22), other.joinerNonce));
    PairingOpening unwrapping = first; // another key to wrap for
    unwrapping.unwrappingKeys = TestKey(99).Group();
    codes.insert(BrokerCore::PairingCodeOf(commitment(unwrapping), HOME, KEYS, Nonce(0x22), unwrapping.joinerNonce));
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), ELSEWHERE, KEYS, Nonce(0x22), first.joinerNonce));     // another identity
    codes.insert(BrokerCore::PairingCodeOf(commitment(first), HOME, Hash256{0x78}, Nonce(0x22), first.joinerNonce)); // answered by another
    Assert::IsTrue(codes.size() >= 6);
    Assert::IsTrue(commitment(first) != commitment(again) && commitment(first) != commitment(other) &&
                   commitment(first) != commitment(unwrapping));
  }

  TEST_METHOD(WhoeverStandsBetweenHasToChooseBeforeItSees)
  {
    // The one between sends the approving device a commitment to its own keys, and plays the approving device to the
    // joining one.
    PairingJoiner joiner(Joining(40, 0x11));
    const PairingOpening forged = Joining(66, 0x77);
    PairingApprover approver(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), HOME, KEYS, Nonce(0x22), END);

    // It can't open its commitment with other keys once it has seen the challenge: the pairing is over.
    PairingApprover changed(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), HOME, KEYS, Nonce(0x22), END);
    Assert::IsFalse(changed.TakeOpening(Joining(67, 0x77)));
    Assert::IsTrue(changed.TypeCode(0, START) == PairingStep::Ended);

    // It answers the joining device once, before that device has opened anything, and gets no second answer in.
    Assert::IsTrue(joiner.TakeChallenge(HOME, KEYS, Nonce(0x55)) != nullptr);
    Assert::IsTrue(joiner.TakeChallenge(HOME, KEYS, Nonce(0x56)) == nullptr, L"the joining device took a second challenge");

    // Both codes are fixed now. You read the joining device's and type it, and it is not the forged pairing's.
    Assert::IsTrue(approver.TakeOpening(forged));
    const std::uint32_t shown = joiner.Code().value_or(0);
    const std::uint32_t forgedCode =
      BrokerCore::PairingCodeOf(BrokerCore::PairingCommitmentOf(forged).value_or(Hash256{}), HOME, KEYS, Nonce(0x22), forged.joinerNonce);
    Assert::AreNotEqual(shown, forgedCode); // by the choice of this test's bytes: it is one chance in a million otherwise
    Assert::IsTrue(approver.TypeCode(shown, START + SECOND) == PairingStep::Mismatch);
    Assert::IsTrue(approver.Admitted(START + SECOND) == nullptr);
  }

  TEST_METHOD(APairingLastsMinutesAndTakesFewWrongCodes)
  {
    PairingJoiner joiner(Joining(40, 0x11));
    const auto begin = [&joiner](std::uint64_t _now)
    {
      PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), _now + BrokerCore::PAIRING_NANOSECONDS);
      return approver;
    };
    const PairingOpening* opening = joiner.TakeChallenge(HOME, KEYS, Nonce(0x22));
    Assert::IsTrue(opening != nullptr);
    const std::uint32_t code = joiner.Code().value_or(0);

    // Three wrong codes end it, and the right one is then too late.
    PairingApprover clumsy = begin(START);
    Assert::IsTrue(clumsy.TakeOpening(*opening));
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Mismatch);
    Assert::IsTrue(clumsy.TypeCode(Other(code), START) == PairingStep::Ended);
    Assert::IsTrue(clumsy.TypeCode(code, START) == PairingStep::Ended);
    Assert::IsTrue(clumsy.Admitted(START) == nullptr);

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
  }

  TEST_METHOD(ACodeTypedBeforeTheOpeningArrivedCostsNothing)
  {
    // The joining device shows its code as soon as it was answered, and its opening may still be on the way.
    PairingJoiner joiner(Joining(40, 0x11));
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    const PairingOpening* opening = joiner.TakeChallenge(HOME, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr);
    const std::uint32_t code = joiner.Code().value_or(0);
    for (int typed = 0; typed < 5; ++typed)
    {
      Assert::IsTrue(approver.TypeCode(code, START) == PairingStep::Waiting, L"a code with nothing to compare it to counted");
    }
    Assert::IsFalse(approver.IsOver(START));
    Assert::IsTrue(approver.TakeOpening(*opening));
    Assert::IsTrue(approver.TypeCode(code, START + SECOND) == PairingStep::Matches);
    // Too late it is over all the same.
    PairingApprover late(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    Assert::IsTrue(late.TypeCode(code, END) == PairingStep::Ended);
  }

  TEST_METHOD(APairingThatIsOverAdmitsNothing)
  {
    PairingJoiner joiner(Joining(40, 0x11));
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    const PairingOpening* opening = joiner.TakeChallenge(HOME, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr && approver.TakeOpening(*opening));
    Assert::IsTrue(approver.TypeCode(joiner.Code().value_or(0), START) == PairingStep::Matches);
    Assert::IsTrue(approver.Admitted(END - 1) != nullptr);
    Assert::IsTrue(approver.Admitted(END) == nullptr, L"a pairing that is over still handed out its keys");
  }

  TEST_METHOD(TheCodeIsOfTheIdentityTheApprovingDeviceNamed)
  {
    // Whoever stands between passes the commitment, the random bytes and the opening on unchanged, and names an identity
    // of its own to the joining device. Then the two codes differ, and the person sees it.
    PairingJoiner joiner(Joining(40, 0x11));
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    const PairingOpening* opening = joiner.TakeChallenge(ELSEWHERE, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr && approver.TakeOpening(*opening));
    Assert::IsTrue(joiner.Identity() == std::optional(ELSEWHERE));
    Assert::IsTrue(approver.TypeCode(joiner.Code().value_or(0), START) == PairingStep::Mismatch,
                   L"the code did not say whose identity the joining device was told");
    Assert::IsTrue(approver.Admitted(START) == nullptr);
  }

  TEST_METHOD(TheJoiningDeviceIsToldByYouThatTheCodeMatched)
  {
    PairingJoiner joiner(Joining(40, 0x11));
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    const PairingOpening* opening = joiner.TakeChallenge(HOME, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr && approver.TakeOpening(*opening));
    // There is no number to bring before the code matched, and none once the pairing is over.
    Assert::IsFalse(approver.Confirmation(START).has_value());
    Assert::IsTrue(approver.TypeCode(joiner.Code().value_or(0), START) == PairingStep::Matches);
    const std::optional<std::uint32_t> confirmation = approver.Confirmation(START);
    Assert::IsTrue(confirmation.has_value());
    Assert::IsFalse(approver.Confirmation(END).has_value());
    // It is another number than the code, and of the same pairing.
    Assert::AreNotEqual(joiner.Code().value_or(0), confirmation.value_or(0));
    Assert::IsFalse(joiner.IsConfirmed());
    Assert::IsTrue(joiner.TypeConfirmation(Other(confirmation.value_or(0))) == PairingStep::Mismatch);
    Assert::IsFalse(joiner.IsConfirmed());
    Assert::IsTrue(joiner.TypeConfirmation(confirmation.value_or(0)) == PairingStep::Matches);
    Assert::IsTrue(joiner.IsConfirmed());
  }

  TEST_METHOD(ANumberFromAnotherPairingConfirmsNothing)
  {
    // Whoever answered the joining device named another identity, or gave it other random bytes: the number that the
    // approving device shows is then not the one the joining device expects. Three wrong ones end it.
    PairingJoiner joiner(Joining(40, 0x11));
    PairingApprover approver(joiner.Commitment(), HOME, KEYS, Nonce(0x22), END);
    Assert::IsTrue(joiner.TypeConfirmation(0) == PairingStep::Ended, L"a number was taken before there was a pairing");
    const PairingOpening* opening = joiner.TakeChallenge(ELSEWHERE, KEYS, approver.Challenge());
    Assert::IsTrue(opening != nullptr);
    const std::uint32_t shown = BrokerCore::PairingConfirmationOf(joiner.Commitment(), HOME, KEYS, Nonce(0x22), opening->joinerNonce);
    Assert::IsTrue(joiner.TypeConfirmation(shown) == PairingStep::Mismatch);
    Assert::IsTrue(joiner.TypeConfirmation(shown) == PairingStep::Mismatch);
    Assert::IsTrue(joiner.TypeConfirmation(shown) == PairingStep::Ended);
    const std::uint32_t own = BrokerCore::PairingConfirmationOf(joiner.Commitment(), ELSEWHERE, KEYS, Nonce(0x22), opening->joinerNonce);
    Assert::IsTrue(joiner.TypeConfirmation(own) == PairingStep::Ended, L"the right number was taken after three wrong ones");
    Assert::IsFalse(joiner.IsConfirmed());
  }
};

} // namespace Neuron::BrokerCoreTests
