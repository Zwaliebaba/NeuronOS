// Tests/InstanceCoreTests/Requests.h
//
// The two requests of the runtime's, filled in for the test component of FakeRuntime.h.
#pragma once

#include "CppUnitTest.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Runtime/Component.h"
#include "Runtime/ComponentShape.h"
#include "Tests/InstanceCoreTests/FakeRuntime.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace Neuron::InstanceCoreTests
{

inline Encoding::StartInstance StartRequest()
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Encoding::StartInstance start;
  std::vector<std::uint8_t> file = AppComponent();
  Assert::IsFalse(file.empty(), L"the test component must assemble");
  const auto component = Runtime::Component::Verify(file);
  Assert::IsTrue(component.has_value(), L"the test component must verify");
  for (const Runtime::ComponentInterface& entry : component->Interfaces())
  {
    // The two imports, and then the token the component only ever receives.
    if (entry.role != PCode::InterfaceRole::Exported)
    {
      start.provided.push_back({.interfaceHash = entry.hash, .messageBytesMax = 65536});
    }
  }
  start.members.push_back({.component = std::move(file),
                           .shape = Runtime::ShapeOf(*component),
                           .imports = {Encoding::ProvidedImport{.providedIndex = 0, .handle = CONSOLE_HANDLE},
                                       Encoding::ProvidedImport{.providedIndex = 1, .handle = JOURNAL_HANDLE}}});
  start.memoryBytesMax = 1024;
  start.frameSlotCountMax = 32;
  start.receivedHandleCountMax = 1;
  return start;
}

inline Script::Step Step(const Encoding::RuntimeToInstance& _request, bool _isWaitedFor = true)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  auto record = Encoding::WriteRuntimeToInstance(_request);
  Assert::IsTrue(record.has_value(), L"the request must be writable");
  return {.record = std::move(*record), .isWaitedFor = _isWaitedFor};
}

inline Script::Step Enter(std::uint32_t _operation, bool _isWaitedFor = true)
{
  return Step(Encoding::EnterInstance{.memberIndex = 0, .interfaceIndex = 2, .operation = _operation, .handles = {}, .values = {}},
              _isWaitedFor);
}

/// The answer that says a call an instance made was done, with no results.
inline Encoding::InstanceToRuntimeAnswer Done()
{
  return {.results = Encoding::CallOutResults{}};
}

} // namespace Neuron::InstanceCoreTests
