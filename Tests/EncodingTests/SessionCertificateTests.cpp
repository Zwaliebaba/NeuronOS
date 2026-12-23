// Tests/EncodingTests/SessionCertificateTests.cpp
//
// What shows in a session who is at an end, against the bytes of a second writer, and each rule broken once.
#include "pch.h"
#include "Encoding/SessionCertificate.h"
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
    RequireSample(SAMPLE_MACHINE_SESSION_CERTIFICATE, SAMPLE_MACHINE_SESSION_CERTIFICATE_HASH,
                  Crypto::HashKind::MachineSessionCertificate, certificate, Encoding::WriteMachineSessionCertificate,
                  Encoding::ReadMachineSessionCertificate);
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
