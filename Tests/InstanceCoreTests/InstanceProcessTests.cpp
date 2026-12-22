// Tests/InstanceCoreTests/InstanceProcessTests.cpp
//
// The instance's process itself, started confined through the real port, with a stand-in for the runtime (ADR-025,
// ADR-058). The program is an application, built in Debug and Release and not in Asan, so the suite's Asan run skips
// what needs it.
#include "pch.h"

#include "PCode/Outcome.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "Tests/InstanceCoreTests/FakeRuntime.h"
#include "Tests/InstanceCoreTests/Requests.h"

#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::InstanceCoreTests
{

TEST_CLASS(InstanceProcessTests)
{
public:
  TEST_METHOD(AConfinedProcessRunsAComponentThatPrints)
  {
#if defined(__SANITIZE_ADDRESS__)
    Logger::WriteMessage("Instance is not built in Asan: skipped\n");
#else
    const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreInstanceTests";
    std::filesystem::create_directories(folder);
    const std::u8string installation = folder.u8string();

    Script script;
    script.steps = {Step(StartRequest()), Enter(RUN)};
    script.serve = [](const Encoding::CallOut&) { return std::optional(Done()); };

    auto port = Platform::OpenPort();
    Assert::IsTrue(port.has_value(), L"OpenPort failed");
    FakeRuntime runtime(**port, script, std::string(installation.begin(), installation.end()));
    const std::uint32_t status = Platform::RunProgram(**port, runtime);

    Assert::IsFalse(script.hasTimedOut, L"the instance did not answer in time");
    Assert::AreEqual(std::uint32_t{0}, status, L"the stand-in could not start the instance");
    Assert::AreEqual(std::size_t{1}, script.calls.size());
    Assert::AreEqual(std::size_t{2}, script.answers.size());
    Assert::IsTrue(script.instanceExit.has_value());
    Assert::AreEqual(static_cast<std::uint32_t>(InstanceCore::InstanceExit::Closed), script.instanceExit.value_or(UINT32_MAX));
#endif
  }
};

} // namespace Neuron::InstanceCoreTests
