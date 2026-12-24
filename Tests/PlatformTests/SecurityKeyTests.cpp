// Tests/PlatformTests/SecurityKeyTests.cpp
//
// Asking a security key through the platform (ADR-145, ADR-146). No machine that runs this suite has one, so there are
// two halves. What a platform would give back is made up here, to see what a port makes of it. And Tests/PortProbe is
// started as the process that asks, to see that Windows takes the question from it, and what it gave up.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include "Platform/SecurityKey.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

using Platform::SecurityKeyOutcome;
using Platform::SecurityKeyTask;
using Bytes = std::vector<std::uint8_t>;
using Said = Platform::SecurityKeySaid;

constexpr std::uint64_t PROBE_WAIT_NANOSECONDS = 60'000'000'000;

constexpr std::array<std::uint8_t, 180> DATA{};
constexpr std::array<std::uint8_t, 48> ID{};
constexpr std::array<std::uint8_t, 70> SIGNATURE{};
constexpr std::array<std::uint8_t, 32> SECRET{};

/// What a platform gives for a signature with a secret, and for a new credential, of which a test changes one thing.
Platform::SecurityKeySaid Signed()
{
  return {.way = Platform::SecurityKeyWay::Usb,
          .canGiveSecrets = false,
          .credential = ID,
          .authenticatorData = DATA,
          .signature = SIGNATURE,
          .secret = SECRET};
}
Platform::SecurityKeySaid Made()
{
  return {.way = Platform::SecurityKeyWay::Nfc, .canGiveSecrets = true, .authenticatorData = DATA};
}

template <typename Fn> SecurityKeyOutcome Judge(SecurityKeyTask _task, Platform::SecurityKeySaid _said, Fn _change)
{
  _change(_said);
  return Platform::JudgeSecurityKey(_task, _said);
}

/// A test that needs the probe, which Asan does not build. There it is marked as ignored, so that vstest counts it as skipped and not
/// as passed (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define PROBE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define PROBE_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

struct Probe
{
  Platform::ProcessId process{};
  Platform::ChannelId channel{};
};

std::span<const std::uint8_t> BytesOf(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

std::unique_ptr<Platform::Port> OpenLauncher()
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreSecurityKeyTests";
  std::filesystem::create_directories(folder);
  const std::u8string path = folder.u8string();
  auto port = Platform::OpenPort();
  Assert::IsTrue(port.has_value());
  Assert::IsTrue((*port)->OpenInstallation({reinterpret_cast<const std::uint8_t*>(path.data()), path.size()}).has_value());
  return std::move(*port);
}

Probe Start(Platform::Port& _port, std::string_view _does, const Platform::ProcessGrants& _grants,
            std::optional<Platform::ProcessId> _askingAt = std::nullopt)
{
  const auto pair = _port.CreateChannelPair();
  Assert::IsTrue(pair.has_value());
  const auto process = _port.StartProcess(
    {.program = "PortProbe", .channels = {&pair->second, 1}, .startupBytes = BytesOf(_does), .grants = _grants, .askingAt = _askingAt});
  if (!process)
    Assert::Fail(std::format(L"StartProcess failed with fault {}", static_cast<std::uint32_t>(process.error())).c_str());
  return {*process, pair->first};
}

/// What a probe reports until it is done.
std::string Reports(Platform::Port& _port, const Probe& _probe)
{
  std::string reports;
  for (;;)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS);
    if (const auto* message = std::get_if<Platform::MessageArrived>(&event); message != nullptr && message->channel == _probe.channel)
    {
      const std::string report(message->bytes.begin(), message->bytes.end());
      if (report == "done")
        return reports;
      reports += report + "\n";
      continue;
    }
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event))
      Assert::Fail(std::format(L"a probe ended with status {:#x}", ended->exitStatus).c_str());
    Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"the probe did not answer");
  }
}

/// What the probe writes that launches the one that asks, without carriage returns, and what it ends with.
std::string Launch(std::uint32_t& _outStatus)
{
  HMODULE suite = nullptr;
  std::array<wchar_t, 1024> module{};
  Assert::IsTrue(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&OpenLauncher), &suite) != FALSE);
  const DWORD length = GetModuleFileNameW(suite, module.data(), static_cast<DWORD>(module.size()));
  Assert::IsTrue(length > 0 && length < module.size());
  const std::filesystem::path program = std::filesystem::path(module.data()).replace_filename(L"PortProbe.exe");
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreSecurityKeyTests";
  std::filesystem::create_directories(folder);
  const std::filesystem::path written = folder / L"reports.txt";

  SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  const HANDLE output =
    CreateFileW(written.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherited, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  Assert::IsTrue(output != INVALID_HANDLE_VALUE);
  std::wstring commandLine = L"PortProbe launch\n" + folder.wstring(); // a line for each, as in start-up bytes
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdOutput = output;
  startup.hStdError = output;
  PROCESS_INFORMATION process{};
  const BOOL started =
    CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  CloseHandle(output);
  Assert::IsTrue(started != FALSE);
  CloseHandle(process.hThread);
  const DWORD waited = WaitForSingleObject(process.hProcess, static_cast<DWORD>(PROBE_WAIT_NANOSECONDS / 1'000'000));
  DWORD status = 0;
  GetExitCodeProcess(process.hProcess, &status);
  if (waited != WAIT_OBJECT_0)
    TerminateProcess(process.hProcess, 1);
  CloseHandle(process.hProcess);
  _outStatus = status;

  std::ifstream file(written, std::ios::binary);
  std::string reports(std::istreambuf_iterator<char>(file), {});
  std::erase(reports, '\r');
  return reports;
}

std::wstring Wide(std::string_view _text)
{
  return {_text.begin(), _text.end()};
}

} // namespace

TEST_CLASS(SecurityKeyTests)
{
public:
  TEST_METHOD(AWholeAnswerIsTaken)
  {
    Assert::IsTrue(Platform::JudgeSecurityKey(SecurityKeyTask::GiveSecret, Signed()) == SecurityKeyOutcome::Answered);
    Assert::IsTrue(Platform::JudgeSecurityKey(SecurityKeyTask::MakeCredential, Made()) == SecurityKeyOutcome::Answered);
    Assert::IsTrue(Judge(SecurityKeyTask::Sign, Signed(), [](Said& _said) { _said.secret = {}; }) == SecurityKeyOutcome::Answered);
  }

  /// A phone, Windows Hello, a program that keeps passkeys, and a platform that says nothing of the way.
  TEST_METHOD(OnlyWhatCameOverUsbOrNfcIsASecurityKeys)
  {
    for (const auto way : {Platform::SecurityKeyWay::Unsaid, Platform::SecurityKeyWay::Other})
    {
      const auto change = [way](Said& _said) { _said.way = way; };
      Assert::IsTrue(Judge(SecurityKeyTask::GiveSecret, Signed(), change) == SecurityKeyOutcome::NotASecurityKey);
      Assert::IsTrue(Judge(SecurityKeyTask::MakeCredential, Made(), change) == SecurityKeyOutcome::NotASecurityKey);
    }
  }

  TEST_METHOD(AnAnswerWithAPartTooManyOrTooFewIsRefused)
  {
    const auto isRefused = [](SecurityKeyTask _task, const Said& _said, auto _change)
    { return Judge(_task, _said, _change) == SecurityKeyOutcome::Refused; };
    const auto asItIs = [](Said&) {};
    Assert::IsTrue(isRefused(SecurityKeyTask::Sign, Signed(), asItIs)); // a secret nobody asked for
    Assert::IsTrue(isRefused(SecurityKeyTask::GiveSecret, Signed(), [](Said& _said) { _said.secret = {}; }));
    Assert::IsTrue(isRefused(SecurityKeyTask::GiveSecret, Signed(), [](Said& _said) { _said.secret = _said.secret.first(31); }));
    Assert::IsTrue(isRefused(SecurityKeyTask::GiveSecret, Signed(), [](Said& _said) { _said.signature = {}; }));
    Assert::IsTrue(isRefused(SecurityKeyTask::GiveSecret, Signed(), [](Said& _said) { _said.credential = {}; }));
    Assert::IsTrue(isRefused(SecurityKeyTask::GiveSecret, Signed(), [](Said& _said) { _said.authenticatorData = {}; }));
    Assert::IsTrue(isRefused(SecurityKeyTask::MakeCredential, Made(), [](Said& _said) { _said.canGiveSecrets = false; }));
    Assert::IsTrue(isRefused(SecurityKeyTask::MakeCredential, Made(), [](Said& _said) { _said.secret = SECRET; }));
  }

  TEST_METHOD(AnAnswerLargerThanAKeysIsRefused)
  {
    const Bytes large(2000);
    const auto of = [&large](std::size_t _bytes) { return std::span<const std::uint8_t>(large).first(_bytes); };
    const auto judge = [](auto _change) { return Judge(SecurityKeyTask::GiveSecret, Signed(), _change); };
    using enum SecurityKeyOutcome;
    Assert::IsTrue(judge([&](Said& _said) { _said.authenticatorData = of(Platform::SECURITY_KEY_DATA_BYTES_MAX); }) == Answered);
    Assert::IsTrue(judge([&](Said& _said) { _said.authenticatorData = of(Platform::SECURITY_KEY_DATA_BYTES_MAX + 1); }) == Refused);
    Assert::IsTrue(judge([&](Said& _said) { _said.signature = of(Platform::SECURITY_KEY_SIGNATURE_BYTES_MAX); }) == Answered);
    Assert::IsTrue(judge([&](Said& _said) { _said.signature = of(Platform::SECURITY_KEY_SIGNATURE_BYTES_MAX + 1); }) == Refused);
    Assert::IsTrue(judge([&](Said& _said) { _said.credential = of(Platform::SECURITY_KEY_ID_BYTES_MAX); }) == Answered);
    Assert::IsTrue(judge([&](Said& _said) { _said.credential = of(Platform::SECURITY_KEY_ID_BYTES_MAX + 1); }) == Refused);
    Assert::IsTrue(judge([&](Said& _said) { _said.secret = of(64); }) == Refused);
  }

  TEST_METHOD(AQuestionThatIsNoneIsRefused)
  {
    const Bytes id(255);
    const Bytes number(32);
    const Bytes data(100);
    const std::array<std::span<const std::uint8_t>, 9> named{id, id, id, id, id, id, id, id, id};
    const Platform::SecurityKeyQuestion sign{.task = SecurityKeyTask::Sign,
                                             .name = "trial.invalid",
                                             .title = "A trial",
                                             .clientData = data,
                                             .credentials = std::span(named).first(8),
                                             .number = {},
                                             .isPinRequired = false};
    Assert::IsTrue(Platform::IsSecurityKeyQuestion(sign));
    const auto isRefused = [](Platform::SecurityKeyQuestion _question, auto _change)
    {
      _change(_question);
      return !Platform::IsSecurityKeyQuestion(_question);
    };
    using Question = Platform::SecurityKeyQuestion;
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.credentials = named; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.credentials = {}; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.number = number; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.name = ""; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.name = "two\nlines"; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.clientData = {}; }));
    Assert::IsTrue(isRefused(sign, [&](Question& _question) { _question.task = static_cast<SecurityKeyTask>(4); }));

    Question secret = sign;
    secret.task = SecurityKeyTask::GiveSecret;
    secret.number = number;
    secret.isPinRequired = true;
    Assert::IsTrue(Platform::IsSecurityKeyQuestion(secret));
    Assert::IsTrue(isRefused(secret, [&](Question& _question) { _question.isPinRequired = false; }));
    Assert::IsTrue(isRefused(secret, [&](Question& _question) { _question.number = std::span(number).first(31); }));
    Question make = secret;
    make.task = SecurityKeyTask::MakeCredential;
    make.credentials = {};
    Assert::IsTrue(Platform::IsSecurityKeyQuestion(make));
  }

  TEST_METHOD(AProcessThatWasNotGrantedItIsDenied)
  {
    const auto port = OpenLauncher();
    const auto asked = port->AskSecurityKey({});
    Assert::IsTrue(!asked && asked.error() == Platform::PortFault::Denied);
    port->GiveUpSecurityKey(); // there is nothing to give up
  }

  /// It is started at a window, granted this alone, or not at all.
  PROBE_TEST_METHOD(TheGrantComesAloneAndWithAProcess)
  {
    const auto port = OpenLauncher();
    const Probe shown = Start(*port, "display", {.display = true});
    static_cast<void>(Reports(*port, shown));
    const auto isInvalid = [&](const Platform::ProcessGrants& _grants, std::optional<Platform::ProcessId> _askingAt)
    {
      const auto started = port->StartProcess(
        {.program = "PortProbe", .channels = {}, .startupBytes = BytesOf("wait"), .grants = _grants, .askingAt = _askingAt});
      return !started && started.error() == Platform::PortFault::Invalid;
    };
    Assert::IsTrue(isInvalid({.securityKeys = true}, std::nullopt));
    Assert::IsTrue(isInvalid({.securityKeys = true}, Platform::ProcessId{12345}));
    Assert::IsTrue(isInvalid({.network = true, .securityKeys = true}, shown.process));
    Assert::IsTrue(isInvalid({.storage = true, .securityKeys = true}, shown.process));
    Assert::IsTrue(isInvalid({.receivesChannels = true, .securityKeys = true}, shown.process));
    Assert::IsTrue(isInvalid({.display = true, .securityKeys = true}, shown.process));
    Assert::IsTrue(isInvalid({}, shown.process));
  }

  /// Windows takes the question and shows its window, which is why there is nothing to report until it is given up.
  /// The launcher is a process of its own here. In the test runner, Windows refuses to start a process that may make no code
  /// (ERROR_DYNAMIC_CODE_BLOCKED), and in any other it doesn't (ADR-146).
  PROBE_TEST_METHOD(AQuestionIsAskedAtAnotherProcesssWindowAndGivenUp)
  {
    std::uint32_t status = 0;
    const std::string reports = Launch(status);
    Assert::AreEqual(std::string("container no\n"
                                 "administrator no\n"
                                 "owner itself\n"
                                 "integrity 0x2000\n"
                                 "privileges 1\n" // to pass through folders, which every account has
                                 "process denied\n"
                                 "code denied\n"
                                 "still asked\n"
                                 "ended 2\n"),
                     reports, Wide(reports).c_str());
    Assert::AreEqual<std::uint32_t>(0u, status);
  }
};

} // namespace Neuron::PlatformTests
