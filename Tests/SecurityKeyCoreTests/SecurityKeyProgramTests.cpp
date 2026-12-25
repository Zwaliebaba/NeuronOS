// Tests/SecurityKeyCoreTests/SecurityKeyProgramTests.cpp
//
// The process that asks a security key, on a simulated machine, with the test as the launcher, the broker, the person and
// the key (ADR-146).
#include "pch.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Encoding/SecurityKeyRecords.h"
#include "Platform/Port.h"
#include "SecurityKeyCore/SecurityKeyProgram.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/SimulatedSecurityKey.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SecurityKeyCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;
using Crypto::SecurityKeyPurpose;
using Encoding::SecurityKeyAskKind;
using Platform::SecurityKeyTask;

constexpr std::uint64_t A_SECOND = 1'000'000'000;
constexpr std::string_view INSTALLATION = "home";

Encoding::SecurityKeyAsk SignAsk(const Bytes& _credential)
{
  Encoding::SecurityKeyAsk ask{};
  ask.subject.fill(0x11);
  ask.credentials[0] = _credential;
  ask.credentialCount = 1;
  return ask;
}

Bytes RecordOf(const Encoding::SecurityKeyAsk& _ask)
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> record{};
  Assert::IsTrue(Encoding::WriteSecurityKeyAsk(_ask, record));
  return {record.begin(), record.end()};
}

struct Fixture
{
  SimulatedPlatform::SeededChoices choices{146};
  SimulatedPlatform::Simulation simulation;
  SimulatedPlatform::MachineNumber machine{};
  Platform::Port* port = nullptr;
  Platform::ChannelId broker{};
  SimulatedPlatform::ProcessNumber asker{};
  Bytes record;

  explicit Fixture(const SimulatedPlatform::SimulationSettings& _settings = {}, std::string_view _startupBytes = {})
    : simulation(choices, _settings)
  {
    simulation.AddProgram("ByHand", {});
    simulation.AddProgram("SecurityKey",
                          [](Platform::Port& _port) { return std::make_unique<SecurityKeyCore::SecurityKeyProgram>(_port); });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    machine = simulation.AddMachine(addresses);
    simulation.AddInstallation(machine, INSTALLATION);
    port = &simulation.PortOf(simulation.Launch(machine, "ByHand", ""));
    Assert::IsTrue(port->OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
    const auto screen = port->StartProcess({"ByHand", {}, {}, {.display = true}});
    const auto pair = port->CreateChannelPair();
    Assert::IsTrue(screen.has_value() && pair.has_value());
    broker = pair->first;
    const std::array channels{pair->second};
    Assert::IsTrue(port
                     ->StartProcess({"SecurityKey",
                                     channels,
                                     {reinterpret_cast<const std::uint8_t*>(_startupBytes.data()), _startupBytes.size()},
                                     {.securityKeys = true},
                                     *screen})
                     .has_value());
    asker = simulation.Running(machine, "SecurityKey").front();
  }

  /// The question that is out once this ask has arrived.
  SimulatedPlatform::AskedSecurityKey Ask(const Encoding::SecurityKeyAsk& _ask)
  {
    Assert::IsTrue(port->Send(broker, RecordOf(_ask)).has_value());
    Assert::IsTrue(simulation.RunUntil([&] { return simulation.SecurityKeyQuestionOf(asker) != nullptr; }, A_SECOND));
    return *simulation.SecurityKeyQuestionOf(asker);
  }

  /// The one message that the process sends: views of `record`.
  Encoding::SecurityKeyAnswer Answer(std::uint64_t _nanoseconds = A_SECOND)
  {
    const std::uint64_t until = port->MonotonicNanoseconds() + _nanoseconds;
    while (record.empty())
    {
      const Platform::Event event = port->Wait(until);
      if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
        record.assign(message->bytes.begin(), message->bytes.end());
      Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::ChannelClosed>(event),
                      L"no answer came");
    }
    const auto answer = Encoding::ReadSecurityKeyAnswer(record);
    Assert::IsTrue(answer.has_value());
    return answer.value_or(Encoding::SecurityKeyAnswer{});
  }

  /// What the process ends with within a second, unless another time is given.
  std::optional<std::uint32_t> End(std::uint64_t _nanoseconds = A_SECOND)
  {
    static_cast<void>(simulation.RunUntil([&] { return simulation.ExitStatus(asker).has_value(); }, _nanoseconds));
    return simulation.ExitStatus(asker);
  }
};

} // namespace

TEST_CLASS(SecurityKeyProgramTests)
{
public:
  TEST_METHOD(ASignatureIsAskedForAndHandedOn)
  {
    Fixture fixture;
    const Bytes credential(48, 0x22);
    Encoding::SecurityKeyAsk ask = SignAsk(credential);
    ask.isPinRequired = false;
    const auto asked = fixture.Ask(ask);
    Assert::IsTrue(asked.task == SecurityKeyTask::Sign);
    Assert::IsTrue(asked.name == Crypto::NameOf(SecurityKeyPurpose::Signing));
    Assert::IsTrue(asked.clientData == Crypto::SigningClientData(ask.subject));
    Assert::IsTrue(asked.credentials.size() == 1 && asked.credentials[0] == credential);
    Assert::IsTrue(asked.number.empty());
    Assert::IsFalse(asked.isPinRequired);

    const Bytes data(37, 0x33);
    const Bytes signature(70, 0x44);
    fixture.simulation.ReplySecurityKey(fixture.asker,
                                        {.credential = credential, .authenticatorData = data, .signature = signature, .secret = {}});
    const auto answer = fixture.Answer();
    Assert::IsTrue(answer.outcome == Encoding::SecurityKeyOutcome::Answered);
    Assert::IsTrue(std::ranges::equal(answer.credential, credential));
    Assert::IsTrue(std::ranges::equal(answer.authenticatorData, data));
    Assert::IsTrue(std::ranges::equal(answer.signatureInDer, signature));
    Assert::IsTrue(answer.secret.empty());

    fixture.port->CloseChannel(fixture.broker);
    Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_ANSWERED);
  }

  TEST_METHOD(ASecretIsAskedForUnderItsOwnName)
  {
    Fixture fixture;
    const Bytes credential(16, 0x22);
    Encoding::SecurityKeyAsk ask = SignAsk(credential);
    ask.kind = SecurityKeyAskKind::GiveSecret;
    ask.purpose = SecurityKeyPurpose::UnlockingSecret;
    ask.fresh.fill(0x55);
    const auto asked = fixture.Ask(ask);
    Assert::IsTrue(asked.task == SecurityKeyTask::GiveSecret);
    Assert::IsTrue(asked.name == Crypto::NameOf(SecurityKeyPurpose::UnlockingSecret));
    Assert::IsTrue(asked.clientData == Crypto::SecretClientData(SecurityKeyPurpose::UnlockingSecret, ask.subject, ask.fresh));
    Assert::IsTrue(std::ranges::equal(asked.number, ask.subject));
    Assert::IsTrue(asked.isPinRequired);

    const Bytes secret(32, 0x66);
    fixture.simulation.ReplySecurityKey(
      fixture.asker, {.credential = credential, .authenticatorData = Bytes(37), .signature = Bytes(71, 1), .secret = secret});
    const auto answer = fixture.Answer();
    Assert::IsTrue(std::ranges::equal(answer.secret, secret));
  }

  TEST_METHOD(ANewCredentialIsAskedForWithThoseThatExist)
  {
    Fixture fixture;
    const Bytes held(20, 0x22);
    Encoding::SecurityKeyAsk ask = SignAsk(held);
    ask.kind = SecurityKeyAskKind::MakeCredential;
    ask.purpose = SecurityKeyPurpose::RecoverySecret;
    const auto asked = fixture.Ask(ask);
    Assert::IsTrue(asked.task == SecurityKeyTask::MakeCredential);
    Assert::IsTrue(asked.name == Crypto::NameOf(SecurityKeyPurpose::RecoverySecret));
    Assert::IsTrue(asked.clientData == Crypto::MakingClientData(SecurityKeyPurpose::RecoverySecret, ask.subject));
    Assert::IsTrue(asked.credentials.size() == 1 && asked.credentials[0] == held);
    fixture.simulation.ReplySecurityKey(fixture.asker, {.outcome = Platform::SecurityKeyOutcome::AlreadyHeld});
    Assert::IsTrue(fixture.Answer().outcome == Encoding::SecurityKeyOutcome::AlreadyHeld);
    fixture.port->CloseChannel(fixture.broker);
    Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_ANSWERED);
  }

  /// Only the one that signs is kept by the key, and it says what it is and when it was made.
  TEST_METHOD(TheCredentialThatSignsStaysOnTheKey)
  {
    Encoding::SecurityKeyAsk ask{.kind = SecurityKeyAskKind::MakeCredential, .purpose = SecurityKeyPurpose::Signing};
    ask.subject.fill(0x11);
    Fixture fixture;
    const auto signing = fixture.Ask(ask);
    Assert::IsTrue(signing.isDiscoverable);
    const std::chrono::sys_time<std::chrono::nanoseconds> now{std::chrono::nanoseconds(fixture.port->WallClockNanoseconds())};
    const std::string day = std::format("{:%F}", std::chrono::floor<std::chrono::days>(now));
    Assert::AreEqual("NeuronCore root key, " + day + ", do not delete", signing.title);
    fixture.simulation.ReplySecurityKey(fixture.asker, {.outcome = Platform::SecurityKeyOutcome::KeyFull});
    Assert::IsTrue(fixture.Answer().outcome == Encoding::SecurityKeyOutcome::KeyFull);

    Fixture other;
    ask.purpose = SecurityKeyPurpose::UnlockingSecret;
    Assert::IsFalse(other.Ask(ask).isDiscoverable);
  }

  TEST_METHOD(ASignatureCanBeAskedForWithoutAnId)
  {
    Fixture fixture;
    Encoding::SecurityKeyAsk ask{};
    ask.subject.fill(0x11);
    const auto asked = fixture.Ask(ask);
    Assert::IsTrue(asked.task == SecurityKeyTask::Sign && asked.credentials.empty() && asked.isPinRequired);
  }

  TEST_METHOD(EveryOtherOutcomeIsSaidAndIsNoAnswer)
  {
    using From = Platform::SecurityKeyOutcome;
    using To = Encoding::SecurityKeyOutcome;
    for (const auto& [from, to] : {std::pair{From::GivenUp, To::GivenUp}, std::pair{From::NotASecurityKey, To::NotASecurityKey},
                                   std::pair{From::PlatformTooOld, To::WindowsTooOld}, std::pair{From::Refused, To::Refused}})
    {
      Fixture fixture;
      const Bytes credential(16, 0x22);
      static_cast<void>(fixture.Ask(SignAsk(credential)));
      fixture.simulation.ReplySecurityKey(fixture.asker, {.outcome = from});
      Assert::IsTrue(fixture.Answer().outcome == to);
      fixture.port->CloseChannel(fixture.broker);
      Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_NOT_ANSWERED);
    }
  }

  TEST_METHOD(AnAnswerThatIsNoneIsRefused)
  {
    Fixture fixture;
    const Bytes credential(16, 0x22);
    static_cast<void>(fixture.Ask(SignAsk(credential)));
    fixture.simulation.ReplySecurityKey(fixture.asker,
                                        {.credential = credential, .authenticatorData = Bytes(1025), .signature = Bytes(70), .secret = {}});
    Assert::IsTrue(fixture.Answer().outcome == Encoding::SecurityKeyOutcome::Refused);
  }

  /// The person is given two minutes, and the broker is told.
  TEST_METHOD(AQuestionNobodyComesForIsGivenUp)
  {
    Fixture fixture;
    const Bytes credential(16, 0x22);
    static_cast<void>(fixture.Ask(SignAsk(credential)));
    fixture.simulation.RunFor(115 * A_SECOND);
    Assert::IsFalse(fixture.simulation.SecurityKeyQuestionOf(fixture.asker)->isGivenUp);
    Assert::IsTrue(fixture.Answer(10 * A_SECOND).outcome == Encoding::SecurityKeyOutcome::GivenUp);
  }

  TEST_METHOD(AnEndOfTheBrokerIsTheEndOfTheQuestion)
  {
    Fixture fixture;
    const Bytes credential(16, 0x22);
    static_cast<void>(fixture.Ask(SignAsk(credential)));
    fixture.port->CloseChannel(fixture.broker);
    Assert::IsTrue(fixture.simulation.RunUntil(
      [&]
      {
        const auto* const asked = fixture.simulation.SecurityKeyQuestionOf(fixture.asker);
        return asked != nullptr && asked->isGivenUp;
      },
      A_SECOND));
    Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_NOT_ANSWERED);
  }

  /// A platform that doesn't let go of the question can't keep the process.
  TEST_METHOD(APlatformThatDoesNotAnswerIsWaitedForASecond)
  {
    SimulatedPlatform::SimulationSettings settings;
    settings.securityKeyGiveUp = {60 * A_SECOND, 60 * A_SECOND};
    Fixture fixture(settings);
    const Bytes credential(16, 0x22);
    static_cast<void>(fixture.Ask(SignAsk(credential)));
    fixture.port->CloseChannel(fixture.broker);
    Assert::IsFalse(fixture.End(A_SECOND / 2).has_value());
    Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_NOT_ANSWERED);
  }

  TEST_METHOD(ABrokerThatDoesNotCloseIsNotWaitedFor)
  {
    Fixture fixture;
    const Bytes credential(16, 0x22);
    static_cast<void>(fixture.Ask(SignAsk(credential)));
    fixture.simulation.ReplySecurityKey(
      fixture.asker, {.credential = credential, .authenticatorData = Bytes(37), .signature = Bytes(70, 1), .secret = {}});
    Assert::IsTrue(fixture.Answer().outcome == Encoding::SecurityKeyOutcome::Answered);
    Assert::IsTrue(fixture.End(2 * A_SECOND) == Encoding::STATUS_SECURITY_KEY_ANSWERED);
  }

  TEST_METHOD(ABrokerThatNeverAsksIsNotWaitedForForever)
  {
    Fixture fixture;
    Assert::IsFalse(fixture.End(110 * A_SECOND).has_value());
    Assert::IsTrue(fixture.End(15 * A_SECOND) == Encoding::STATUS_SECURITY_KEY_NOT_ANSWERED);
  }

  TEST_METHOD(AnythingButOneAskEndsIt)
  {
    const Bytes credential(16, 0x22);
    {
      Fixture fixture;
      Assert::IsTrue(fixture.port->Send(fixture.broker, Bytes(Encoding::SECURITY_KEY_ASK_BYTES)).has_value());
      Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_BROKEN_CONTRACT);
    }
    {
      Fixture fixture;
      static_cast<void>(fixture.Ask(SignAsk(credential)));
      Assert::IsTrue(fixture.port->Send(fixture.broker, RecordOf(SignAsk(credential))).has_value());
      Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_BROKEN_CONTRACT);
    }
    Fixture fixture({}, "something");
    Assert::IsTrue(fixture.End() == Encoding::STATUS_SECURITY_KEY_BAD_START);
  }
};

} // namespace Neuron::SecurityKeyCoreTests
