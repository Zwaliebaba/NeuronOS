// Tests/EncodingTests/TokenTests.cpp: what a working key, a delegation and a host are allowed by.
#include "pch.h"
#include "Encoding/Credentials.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::PrincipalKind;
using Encoding::Token;

[[nodiscard]] Encoding::WorkingKeyCertificate SampleCertificate()
{
  return {.device = Name(0x11),
          .position = Position(),
          .workingKeys = Pair(),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Encoding::HostingDecision SampleHosting()
{
  return {.object = Name(0x91),
          .host = Name(0x92),
          .task = Name(0x93),
          .signer = Signer(),
          .position = Position(),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .after = {},
          .approval = {},
          .renewalOf = {}};
}

[[nodiscard]] Token TokenFromDevice()
{
  return {.issuer = {.kind = PrincipalKind::Device, .name = Name(0x11)},
          .signer = Signer(),
          .authority = {},
          .holder = {.kind = PrincipalKind::Agent, .name = Name(0x54)},
          .target = {.kind = Encoding::TargetKind::Object, .name = Name(0x51)},
          .rights = Encoding::RIGHT_INVOKE,
          .caveats = {},
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Token TokenFromActiveObject()
{
  Token token = TokenFromDevice();
  token.issuer = {.kind = PrincipalKind::ActiveObject, .name = Name(0x55)};
  token.authority = Encoding::Delegation{.token = Name(0x56), .hostingDecision = Name(0x57)};
  token.holder = {.kind = PrincipalKind::ActiveObject, .name = Name(0x58)};
  token.target = {.kind = Encoding::TargetKind::Component, .name = Name(0x59)};
  token.rights = Encoding::RIGHTS_ALL;
  token.caveats = {Encoding::RevokerCaveat{.revoker = Name(0x52)}, Encoding::RevokerCaveat{.revoker = Name(0x53)},
                   Encoding::BudgetCaveat{.costMicrocentsMax = 250'000}, Encoding::NotSensitiveCaveat{}};
  return token;
}

void RequireRefused(EncodingFault _fault, const Token& _token)
{
  RequireFault(_fault, Encoding::WriteToken(_token));
}

/// The item with a record of the two signatures the samples use.
[[nodiscard]] Encoding::Credential Signed(Encoding::CredentialKind _kind, std::string_view _hex)
{
  Encoding::Credential credential{.kind = _kind, .item = BytesOf(_hex), .signatures = {}};
  auto record = Encoding::ReadSignatureRecord(BytesOf(SAMPLE_SIGNATURES));
  Assert::IsTrue(record.has_value());
  record->subject = Encoding::NameOf(credential);
  credential.signatures = *Encoding::WriteSignatureRecord(*record);
  return credential;
}

[[nodiscard]] Encoding::Credentials SampleCredentials()
{
  Encoding::Credentials credentials{.items = {Signed(Encoding::CredentialKind::WorkingKeyCertificate, SAMPLE_CERTIFICATE),
                                              Signed(Encoding::CredentialKind::Token, SAMPLE_TOKEN_FROM_DEVICE),
                                              Signed(Encoding::CredentialKind::HostingDecision, SAMPLE_HOSTING),
                                              Signed(Encoding::CredentialKind::Approval, SAMPLE_MARK_NOT_SENSITIVE),
                                              Signed(Encoding::CredentialKind::Withdrawal, SAMPLE_TASK_IS_SENSITIVE),
                                              Signed(Encoding::CredentialKind::AgentDelegation, SAMPLE_AGENT_DELEGATION),
                                              Signed(Encoding::CredentialKind::TaskRegions, SAMPLE_TASK_REGIONS)}};
  std::ranges::sort(credentials.items, {}, [](const Encoding::Credential& _item) { return Encoding::NameOf(_item); });
  return credentials;
}

} // namespace

TEST_CLASS(TokenTests)
{
public:
  TEST_METHOD(ACertificateAndAHostingDecision)
  {
    RequireSample(SAMPLE_CERTIFICATE, SAMPLE_CERTIFICATE_HASH, Crypto::HashKind::WorkingKeyCertificate, SampleCertificate(),
                  Encoding::WriteWorkingKeyCertificate, Encoding::ReadWorkingKeyCertificate);
    RequireSample(SAMPLE_HOSTING, SAMPLE_HOSTING_HASH, Crypto::HashKind::HostingDecision, SampleHosting(), Encoding::WriteHostingDecision,
                  Encoding::ReadHostingDecision);
    Encoding::HostingDecision onANode = SampleHosting();
    onANode.after = {Name(0x96), Name(0x97)};
    onANode.approval = Name(0x95);
    onANode.renewalOf = Name(0x98);
    RequireSample(SAMPLE_HOSTING_ON_A_NODE, SAMPLE_HOSTING_ON_A_NODE_HASH, Crypto::HashKind::HostingDecision, onANode,
                  Encoding::WriteHostingDecision, Encoding::ReadHostingDecision);
  }

  TEST_METHOD(Tokens)
  {
    RequireSample(SAMPLE_TOKEN_FROM_DEVICE, SAMPLE_TOKEN_FROM_DEVICE_HASH, Crypto::HashKind::Token, TokenFromDevice(), Encoding::WriteToken,
                  Encoding::ReadToken);
    RequireSample(SAMPLE_TOKEN_FROM_ACTIVE_OBJECT, SAMPLE_TOKEN_FROM_ACTIVE_OBJECT_HASH, Crypto::HashKind::Token, TokenFromActiveObject(),
                  Encoding::WriteToken, Encoding::ReadToken);
  }

  TEST_METHOD(ANumberBetweenTheKindsIsNoCredential)
  {
    for (std::uint8_t number = 0; number < 16; ++number)
    {
      Encoding::Credential credential = Signed(Encoding::CredentialKind::Token, SAMPLE_TOKEN_FROM_DEVICE);
      credential.kind = static_cast<Encoding::CredentialKind>(number);
      Assert::AreEqual((number >= 1 && number <= 5) || number == 9 || number == 10,
                       Encoding::WriteCredentials({.items = {credential}}).has_value());
    }
  }

  TEST_METHOD(CredentialsOfEachKind)
  {
    RequireSample(SAMPLE_CREDENTIALS_OF_EACH_KIND, SampleCredentials(), Encoding::WriteCredentials, Encoding::ReadCredentials);
    Encoding::Credentials credentials = SampleCredentials();
    std::ranges::reverse(credentials.items);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteCredentials(credentials));
    credentials.items = {SampleCredentials().items[0], SampleCredentials().items[0]};
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteCredentials(credentials));
    credentials.items.clear();
    Assert::IsTrue(Encoding::WriteCredentials(credentials).has_value());
  }

  TEST_METHOD(EverythingThatExpiresEndsAfterItBegan)
  {
    Encoding::WorkingKeyCertificate certificate = SampleCertificate();
    certificate.expiresAtNanoseconds = certificate.issuedAtNanoseconds;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteWorkingKeyCertificate(certificate));
    Encoding::HostingDecision decision = SampleHosting();
    decision.issuedAtNanoseconds = 0;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteHostingDecision(decision));
    Token token = TokenFromDevice();
    token.expiresAtNanoseconds = std::uint64_t{1} << 63u;
    RequireRefused(EncodingFault::TimeOutOfRange, token);
  }

  TEST_METHOD(APositionNamesWhatWasSeenAndNeverTheSignerItself)
  {
    Encoding::WorkingKeyCertificate certificate = SampleCertificate();
    certificate.position.clear();
    Assert::IsTrue(Encoding::WriteWorkingKeyCertificate(certificate).has_value());
    // The event that added the device is the device's name, which the record has already.
    certificate.position = {Name(0x10), certificate.device, Name(0x12)};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteWorkingKeyCertificate(certificate));
    Encoding::HostingDecision decision = SampleHosting();
    decision.position = {decision.signer.device};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteHostingDecision(decision));
    decision.position = {Name(0x22), Name(0x21)};
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteHostingDecision(decision));
  }

  TEST_METHOD(ADeviceSignsForItselfAndForNoOtherDevice)
  {
    Token token = TokenFromDevice();
    token.issuer.name = Name(0x13);
    RequireRefused(EncodingFault::Contradiction, token);
  }

  TEST_METHOD(OnlyADeviceHasAuthorityOfItsOwn)
  {
    Token token = TokenFromActiveObject();
    token.authority.reset();
    RequireRefused(EncodingFault::Contradiction, token);
    token = TokenFromDevice();
    token.issuer.kind = PrincipalKind::Agent;
    RequireRefused(EncodingFault::Contradiction, token);
  }

  TEST_METHOD(AnActiveObjectIsHostedAndNothingElseIs)
  {
    Token token = TokenFromActiveObject();
    token.authority = Encoding::Delegation{.token = Name(0x56), .hostingDecision = {}};
    RequireRefused(EncodingFault::Contradiction, token);
    token = TokenFromActiveObject();
    token.issuer.kind = PrincipalKind::Agent;
    RequireRefused(EncodingFault::Contradiction, token);
    token.authority = Encoding::Delegation{.token = Name(0x56), .hostingDecision = {}};
    Assert::IsTrue(Encoding::WriteToken(token).has_value());
  }

  TEST_METHOD(ATokenGivesSomeRightAndNoneThatIsUnknown)
  {
    Token token = TokenFromDevice();
    token.rights = 0;
    RequireRefused(EncodingFault::UnknownNumber, token);
    token.rights = Encoding::RIGHTS_ALL + 1;
    RequireRefused(EncodingFault::UnknownNumber, token);
  }

  TEST_METHOD(CaveatsAreInOneOrder)
  {
    Token token = TokenFromActiveObject();
    std::swap(token.caveats[0], token.caveats[1]);
    RequireRefused(EncodingFault::NotInOrder, token);
    token.caveats = {Encoding::BudgetCaveat{.costMicrocentsMax = 1}, Encoding::BudgetCaveat{.costMicrocentsMax = 2}};
    RequireRefused(EncodingFault::NotInOrder, token);
    token.caveats = {Encoding::NotSensitiveCaveat{}, Encoding::BudgetCaveat{.costMicrocentsMax = 2}};
    RequireRefused(EncodingFault::NotInOrder, token);
    token.caveats = {Encoding::NotSensitiveCaveat{}, Encoding::NotSensitiveCaveat{}};
    RequireRefused(EncodingFault::NotInOrder, token);
  }
};

} // namespace Neuron::EncodingTests
