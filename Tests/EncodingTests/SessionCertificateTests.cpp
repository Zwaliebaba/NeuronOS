// Tests/EncodingTests/SessionCertificateTests.cpp
//
// What shows in a session who is at an end, against the bytes of a second writer, and each rule broken once.
#include "pch.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/StandingCertificate.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;
using Encoding::EncodingFault;

[[nodiscard]] Encoding::SessionCertificate SampleSession()
{
  Encoding::SessionCertificate certificate{.signer = Signer(),
                                           .sessionKey = {},
                                           .issuedAtNanoseconds = START_NANOSECONDS,
                                           .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
  certificate.sessionKey.fill(0xA7);
  return certificate;
}

} // namespace

TEST_CLASS(SessionCertificateTests)
{
public:
  TEST_METHOD(TheBytesOfASessionCertificate)
  {
    RequireSample(SAMPLE_SESSION_CERTIFICATE, SAMPLE_SESSION_CERTIFICATE_HASH, Crypto::HashKind::SessionCertificate, SampleSession(),
                  Encoding::WriteSessionCertificate, Encoding::ReadSessionCertificate);
  }

  TEST_METHOD(TheBytesOfAProofAndAnIntroduction)
  {
    const auto proof = Encoding::ReadSessionProof(BytesOf(SAMPLE_SESSION_PROOF));
    Assert::IsTrue(proof.has_value());
    Assert::IsTrue(proof->machineKeys == Pair());
    Assert::IsTrue(proof->workingKeyCertificate == BytesOf(SAMPLE_CERTIFICATE));
    Assert::IsTrue(proof->sessionCertificate == BytesOf(SAMPLE_SESSION_CERTIFICATE));
    RequireSample(SAMPLE_SESSION_PROOF, *proof, Encoding::WriteSessionProof, Encoding::ReadSessionProof);
    RequireSample(SAMPLE_INTRODUCTION,
                  Encoding::SessionIntroduction{.starterId = 7, .answererId = 9, .proof = BytesOf(SAMPLE_SESSION_PROOF)},
                  Encoding::WriteSessionIntroduction, Encoding::ReadSessionIntroduction);
  }

  TEST_METHOD(TheBytesOfAMachinesCertificateAndItsProof)
  {
    Encoding::MachineSessionCertificate certificate{.machine = Encoding::NameOf(Pair()).value_or(Crypto::Hash256{}),
                                                    .sessionKey = {},
                                                    .issuedAtNanoseconds = START_NANOSECONDS,
                                                    .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
    certificate.sessionKey.fill(0xA7);
    RequireSample(SAMPLE_MACHINE_SESSION_CERTIFICATE, SAMPLE_MACHINE_SESSION_CERTIFICATE_HASH, Crypto::HashKind::MachineSessionCertificate,
                  certificate, Encoding::WriteMachineSessionCertificate, Encoding::ReadMachineSessionCertificate);
    // The same bytes are no certificate of a device's session key, and the same certificate has another name as one.
    Assert::IsFalse(Encoding::ReadSessionCertificate(BytesOf(SAMPLE_MACHINE_SESSION_CERTIFICATE)).has_value());
    Assert::IsTrue(Crypto::HashOf(Crypto::HashKind::SessionCertificate, BytesOf(SAMPLE_MACHINE_SESSION_CERTIFICATE)) !=
                   Crypto::HashOf(Crypto::HashKind::MachineSessionCertificate, BytesOf(SAMPLE_MACHINE_SESSION_CERTIFICATE)));

    const auto proof = Encoding::ReadSessionProof(BytesOf(SAMPLE_MACHINE_PROOF));
    Assert::IsTrue(proof.has_value());
    Assert::IsTrue(proof->machineKeys == Pair() && proof->workingKeyCertificate.empty() && proof->workingKeySignatures.empty());
    Assert::IsTrue(proof->sessionCertificate == BytesOf(SAMPLE_MACHINE_SESSION_CERTIFICATE));
    RequireSample(SAMPLE_MACHINE_PROOF, *proof, Encoding::WriteSessionProof, Encoding::ReadSessionProof);
  }

  TEST_METHOD(AProofHasItsMachineKeysAndBothPartsOfTheWorkingKeyOrNeither)
  {
    const auto refused = [](EncodingFault _fault, auto&& _change)
    {
      auto proof = Encoding::ReadSessionProof(BytesOf(SAMPLE_SESSION_PROOF));
      Assert::IsTrue(proof.has_value());
      _change(*proof);
      RequireFault(_fault, Encoding::WriteSessionProof(*proof));
    };
    refused(EncodingFault::CountOutOfRange, [](auto& _proof) { _proof.machineKeys.keys.clear(); });
    refused(EncodingFault::Contradiction, [](auto& _proof) { _proof.workingKeyCertificate.clear(); });
    refused(EncodingFault::Contradiction, [](auto& _proof) { _proof.workingKeySignatures.clear(); });
    refused(EncodingFault::SizeOutOfRange, [](auto& _proof) { _proof.sessionCertificate.clear(); });
    refused(EncodingFault::SizeOutOfRange, [](auto& _proof) { _proof.sessionSignatures.clear(); });
  }

  TEST_METHOD(ASessionCertificateNamesItsSignerItsKeyAndItsTime)
  {
    const auto refused = [](EncodingFault _fault, auto&& _change)
    {
      Encoding::SessionCertificate certificate = SampleSession();
      _change(certificate);
      RequireFault(_fault, Encoding::WriteSessionCertificate(certificate));
    };
    refused(EncodingFault::NameMissing, [](auto& _certificate) { _certificate.signer.device = {}; });
    refused(EncodingFault::NameMissing, [](auto& _certificate) { _certificate.signer.certificate = {}; });
    refused(EncodingFault::NameMissing, [](auto& _certificate) { _certificate.sessionKey = {}; });
    refused(EncodingFault::TimeOutOfRange,
            [](auto& _certificate) { _certificate.expiresAtNanoseconds = _certificate.issuedAtNanoseconds - 1; });
  }

  TEST_METHOD(TheBytesOfALockedDevicesCertificatesAndItsProof)
  {
    const Encoding::StandingCertificate standing{.signer = Signer(),
                                                 .standingKeys = Pair(),
                                                 .issuedAtNanoseconds = START_NANOSECONDS,
                                                 .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
    RequireSample(SAMPLE_STANDING_CERTIFICATE, SAMPLE_STANDING_CERTIFICATE_HASH, Crypto::HashKind::StandingCertificate, standing,
                  Encoding::WriteStandingCertificate, Encoding::ReadStandingCertificate);
    Encoding::LockedSessionCertificate session{.device = Name(0x11),
                                               .standingCertificate = Name(0x13),
                                               .sessionKey = {},
                                               .issuedAtNanoseconds = START_NANOSECONDS,
                                               .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
    session.sessionKey.fill(0xA7);
    RequireSample(SAMPLE_LOCKED_SESSION_CERTIFICATE, SAMPLE_LOCKED_SESSION_CERTIFICATE_HASH, Crypto::HashKind::LockedSessionCertificate,
                  session, Encoding::WriteLockedSessionCertificate, Encoding::ReadLockedSessionCertificate);

    const auto proof = Encoding::ReadLockedSessionProof(BytesOf(SAMPLE_LOCKED_PROOF));
    Assert::IsTrue(proof.has_value());
    Assert::IsTrue(proof->machineKeys == Pair() && proof->workingKeyCertificate == BytesOf(SAMPLE_CERTIFICATE));
    Assert::IsTrue(proof->standingCertificate == BytesOf(SAMPLE_STANDING_CERTIFICATE));
    Assert::IsTrue(proof->sessionCertificate == BytesOf(SAMPLE_LOCKED_SESSION_CERTIFICATE));
    RequireSample(SAMPLE_LOCKED_PROOF, *proof, Encoding::WriteLockedSessionProof, Encoding::ReadLockedSessionProof);

    // The two proofs are told apart by how they begin, and neither reads as the other.
    Assert::IsTrue(Encoding::IsLockedSessionProof(BytesOf(SAMPLE_LOCKED_PROOF)));
    Assert::IsFalse(Encoding::IsLockedSessionProof(BytesOf(SAMPLE_SESSION_PROOF)));
    Assert::IsFalse(Encoding::IsLockedSessionProof(BytesOf(SAMPLE_MACHINE_PROOF)));
    Assert::IsFalse(Encoding::IsLockedSessionProof(Bytes{2}));
    Assert::IsFalse(Encoding::ReadSessionProof(BytesOf(SAMPLE_LOCKED_PROOF)).has_value());
    Assert::IsFalse(Encoding::ReadLockedSessionProof(BytesOf(SAMPLE_SESSION_PROOF)).has_value());
    // A locked session's certificate has the layout of a device's: three names and a lifetime. What keeps a signature
    // over the one from being one over the other is the kind of the hash, as everywhere (ADR-003).
    Assert::IsTrue(Crypto::HashOf(Crypto::HashKind::SessionCertificate, BytesOf(SAMPLE_LOCKED_SESSION_CERTIFICATE)) !=
                   Crypto::HashOf(Crypto::HashKind::LockedSessionCertificate, BytesOf(SAMPLE_LOCKED_SESSION_CERTIFICATE)));

    // Every link of a locked device's proof is there.
    for (auto part : {&Encoding::LockedSessionProof::workingKeyCertificate, &Encoding::LockedSessionProof::workingKeySignatures,
                      &Encoding::LockedSessionProof::standingCertificate, &Encoding::LockedSessionProof::standingSignatures,
                      &Encoding::LockedSessionProof::sessionCertificate, &Encoding::LockedSessionProof::sessionSignatures})
    {
      Encoding::LockedSessionProof without = *proof;
      (without.*part).clear();
      Assert::IsFalse(Encoding::WriteLockedSessionProof(without).has_value());
    }
    Encoding::LockedSessionCertificate nameless = session;
    nameless.standingCertificate = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteLockedSessionCertificate(nameless));
    nameless = session;
    nameless.device = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteLockedSessionCertificate(nameless));
    Encoding::StandingCertificate backwards = standing;
    backwards.expiresAtNanoseconds = backwards.issuedAtNanoseconds;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteStandingCertificate(backwards));
  }

  TEST_METHOD(AnIntroductionHasBothIdsAndAProofThatFits)
  {
    const Bytes proof(1, std::uint8_t{1});
    RequireFault(EncodingFault::NameMissing, Encoding::WriteSessionIntroduction({.starterId = 0, .answererId = 9, .proof = proof}));
    RequireFault(EncodingFault::NameMissing, Encoding::WriteSessionIntroduction({.starterId = 7, .answererId = 0, .proof = proof}));
    Assert::IsFalse(Encoding::WriteSessionIntroduction({.starterId = 7, .answererId = 9, .proof = {}}).has_value());

    // The largest proof makes the largest introduction, to the byte.
    Bytes largest(Encoding::SESSION_PROOF_BYTES_MAX, std::uint8_t{1});
    const auto written = Encoding::WriteSessionIntroduction({.starterId = 7, .answererId = 9, .proof = largest});
    Assert::IsTrue(written.has_value());
    Assert::AreEqual(Encoding::SESSION_INTRODUCTION_BYTES_MAX, written->size());
    largest.push_back(1);
    Assert::IsFalse(Encoding::WriteSessionIntroduction({.starterId = 7, .answererId = 9, .proof = largest}).has_value());
  }
};

} // namespace Neuron::EncodingTests
