// Tests/RuntimeTests/InstanceStartTests.cpp
//
// Starting an instance of several components (ADR-006, ADR-009): what is refused, and that a refused start has
// written nothing. Whoever starts the instance says what each import is bound to, and the runtime holds every
// binding against the interface it is for before it writes a byte.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/CallHelpers.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using Runtime::StartFault;

// Exports an interface the client does not import.
constexpr std::string_view STRANGER = R"pasm(
.version 1
.memory 64
.frames 8
.data
.u64 0x1111111111111111
.interface Stranger fused export
  .operation Hello write
    .export Hello
.end
.function Hello returns params 1 slots 2
    const32 s1, 1
    ret     s1
.end
)pasm";

// The same interface as the service's but for one thing: the name of its last operation. Its hash is another.
[[nodiscard]] std::string AlmostTheServiceText()
{
  std::string text = ServiceText();
  const std::size_t operation = text.find(".operation Flag");
  text.replace(operation, std::string_view(".operation Flag").size(), ".operation Flap");
  const std::size_t exported = text.find(".export Flag");
  text.replace(exported, std::string_view(".export Flag").size(), ".export Flap");
  const std::size_t function = text.find(".function Flag");
  text.replace(function, std::string_view(".function Flag").size(), ".function Flap");
  return text;
}

constexpr std::string_view SPLITTABLE_IMPORT = R"pasm(
.version 1
.memory 64
.frames 8
.data
.u64 0x2222222222222222
.interface Far splittable import
  .operation Hello write
.end
.function F params 0 slots 1
    retv
.end
)pasm";

constexpr std::string_view SPLITTABLE_EXPORT = R"pasm(
.version 1
.memory 64
.frames 8
.data
.u64 0x2222222222222222
.interface Far splittable export
  .operation Hello write
    .export Hello
.end
.function Hello returns params 1 slots 2
    const32 s1, 1
    ret     s1
.end
)pasm";

// An interface that passes a handle, and the interface the handle is of, which is in the list only to be named.
constexpr std::string_view PASSES_A_HANDLE = R"pasm(
.version 1
.memory 64
.frames 8
.data
.u64 0x3333333333333333
.interface Store fused export
  .operation Open write
    .result value handle give Reader
    .export Open
.end
.interface Reader fused named
  .operation Next read
.end
.function Open returns params 2 slots 3
    const32 s2, 1
    ret     s2
.end
)pasm";

// The same without the other interface: it passes a handle of itself.
constexpr std::string_view PASSES_ITSELF = R"pasm(
.version 1
.memory 64
.frames 8
.data
.u64 0x3333333333333333
.interface Store fused export
  .operation Twin write
    .result value handle lend self
    .export Twin
.end
.function Twin returns params 2 slots 3
    const32 s2, 1
    ret     s2
.end
)pasm";

void Expect(StartFault _expected, const std::vector<Group::Part>& _parts, const std::vector<Group::Provides>& _provided = {},
            std::uint64_t _frameSlotCountMax = TEST_FRAME_SLOT_COUNT_MAX)
{
  const std::pair<StartFault, std::uint64_t> started = Group::StartFaultOf(_parts, _provided, _frameSlotCountMax);
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(started.first));
  if (_expected == StartFault::None)
  {
    Assert::AreNotEqual(std::uint64_t{0}, started.second, L"a start writes the memory images, and one of them is not all zero");
  }
  else
  {
    Assert::AreEqual(std::uint64_t{0}, started.second, L"a start that is refused has written nothing");
  }
}

[[nodiscard]] Runtime::ImportBinding Binding(std::uint32_t _target, std::uint32_t _index, std::uint32_t _interfaceIndex)
{
  return Runtime::ImportBinding{.target = static_cast<Runtime::ImportTarget>(_target), .index = _index, .interfaceIndex = _interfaceIndex};
}

} // namespace

TEST_CLASS(InstanceStartTests)
{
public:
  TEST_METHOD(AnInstanceOfNothingIsNotStarted)
  {
    const auto started = Runtime::Instance::Start({}, {}, Runtime::InstanceLimits{.frameSlotCountMax = TEST_FRAME_SLOT_COUNT_MAX});
    Assert::IsFalse(started.has_value());
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::NoComponent), static_cast<std::uint32_t>(started.error()));

    // And neither is one with a component that is not there.
    const std::unique_ptr<Runtime::Component> service = VerifiedComponent(ServiceText());
    std::vector<std::uint8_t> memory(static_cast<std::size_t>(service->Header().memoryBytes));
    const Runtime::InstanceComponent parts[2] = {{.component = service.get(), .memory = memory, .imports = {}},
                                                 {.component = nullptr, .memory = {}, .imports = {}}};
    const auto withNothing = Runtime::Instance::Start(parts, {}, Runtime::InstanceLimits{.frameSlotCountMax = TEST_FRAME_SLOT_COUNT_MAX});
    Assert::IsFalse(withNothing.has_value());
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::NoComponent), static_cast<std::uint32_t>(withNothing.error()));
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{memory[0]});
  }

  TEST_METHOD(EveryImportIsBoundOnceAndNothingElseIs)
  {
    const std::string client = ClientText();
    const std::string service = ServiceText();
    Expect(StartFault::None, {{client, {Group::ToComponent(1, 0)}}, {service, {}}});
    Expect(StartFault::WrongImportCount, {{client, {}}, {service, {}}});
    Expect(StartFault::WrongImportCount, {{client, {Group::ToComponent(1, 0), Group::ToComponent(1, 0)}}, {service, {}}});
    // The service imports nothing, so a binding handed in with it is one too many.
    Expect(StartFault::WrongImportCount, {{client, {Group::ToComponent(1, 0)}}, {service, {Group::ToComponent(0, 0)}}});
    Expect(StartFault::WrongImportCount, {{service, {Group::ToProvided(0)}}});
  }

  TEST_METHOD(ABindingNamesAnExportOfAComponentOrAProvidedInterface)
  {
    const std::string client = ClientText();
    const std::string service = ServiceText();
    // A component that is not there, and a place that is not in the component's list.
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(2, 0)}}, {service, {}}});
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(0xFFFFFFFFu, 0)}}, {service, {}}});
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(1, 1)}}, {service, {}}});
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(1, 0xFFFFFFFFu)}}, {service, {}}});
    // An interface the other side imports is not one it offers: the client's own import, and another client's.
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(0, 0)}}, {service, {}}});
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToComponent(1, 0)}}, {client, {Group::ToComponent(0, 0)}}});
    // A provided interface that is not there, or named with a place it does not have.
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToProvided(0)}}, {service, {}}});
    Expect(StartFault::NoSuchTarget, {{client, {Group::ToProvided(1)}}, {service, {}}}, {Group::Provides{.part = 1, .interfaceIndex = 0}});
    Expect(StartFault::NoSuchTarget, {{client, {Binding(1, 0, 1)}}, {service, {}}}, {Group::Provides{.part = 1, .interfaceIndex = 0}});
    // A kind of target there is none of.
    Expect(StartFault::NoSuchTarget, {{client, {Binding(2, 1, 0)}}, {service, {}}}, {Group::Provides{.part = 1, .interfaceIndex = 0}});
    Expect(StartFault::NoSuchTarget, {{client, {Binding(0xFFFFFFFFu, 1, 0)}}, {service, {}}});
    // The same interface provided by the test is a target like any other.
    Expect(StartFault::None, {{client, {Group::ToProvided(0)}}, {service, {}}}, {Group::Provides{.part = 1, .interfaceIndex = 0}});
    Expect(StartFault::None, {{client, {Binding(1, 0, 0)}}}, {Group::Provides{.part = 0, .interfaceIndex = 0}});
  }

  TEST_METHOD(ABindingToAnotherInterfaceIsRefused)
  {
    const std::string client = ClientText();
    const std::string service = ServiceText();
    const std::string almost = AlmostTheServiceText();
    Expect(StartFault::InterfaceMismatch, {{client, {Group::ToComponent(1, 0)}}, {STRANGER, {}}});
    // One operation's name is enough to make it another interface.
    Expect(StartFault::InterfaceMismatch, {{client, {Group::ToComponent(1, 0)}}, {almost, {}}});
    // The interface is right and the wrong one is also there: only the one that is bound counts.
    Expect(StartFault::None, {{client, {Group::ToComponent(2, 0)}}, {almost, {}}, {service, {}}});
    Expect(StartFault::InterfaceMismatch, {{client, {Group::ToComponent(1, 0)}}, {almost, {}}, {service, {}}});
    // A provided interface is held to the same.
    Expect(StartFault::InterfaceMismatch, {{client, {Group::ToProvided(0)}}, {STRANGER, {}}},
           {Group::Provides{.part = 1, .interfaceIndex = 0}});
  }

  TEST_METHOD(EveryComponentIsCheckedBeforeAnyIsWritten)
  {
    const std::string client = ClientText();
    const std::string service = ServiceText();
    // The client is in order, and its memory image would be written first. The second component is what is wrong.
    Expect(StartFault::InterfaceMismatch,
           {{client, {Group::ToComponent(1, 0)}}, {service, {}}, {client, {Group::ToComponent(3, 0)}}, {STRANGER, {}}});
    // The service declares 64 frame slots and the stranger 8.
    Expect(StartFault::FrameSlotsOverLimit, {{STRANGER, {}}, {service, {}}}, {}, 63);
    Expect(StartFault::None, {{STRANGER, {}}, {service, {}}}, {}, 64);
    // The ceiling is for each component, not for all of them together.
    Expect(StartFault::None, {{STRANGER, {}}, {service, {}}, {service, {}}, {service, {}}}, {}, 64);
  }

  TEST_METHOD(TheSecondComponentsMemoryIsHeldToItsDeclaredSizeToo)
  {
    const std::unique_ptr<Runtime::Component> stranger = VerifiedComponent(STRANGER);
    const std::unique_ptr<Runtime::Component> service = VerifiedComponent(ServiceText());
    std::vector<std::uint8_t> first(static_cast<std::size_t>(stranger->Header().memoryBytes));
    for (const std::size_t secondBytes : {std::size_t{4095}, std::size_t{4097}, std::size_t{0}})
    {
      std::vector<std::uint8_t> second(secondBytes);
      const Runtime::InstanceComponent parts[2] = {{.component = stranger.get(), .memory = first, .imports = {}},
                                                   {.component = service.get(), .memory = second, .imports = {}}};
      const auto started = Runtime::Instance::Start(parts, {}, Runtime::InstanceLimits{.frameSlotCountMax = TEST_FRAME_SLOT_COUNT_MAX});
      Assert::IsFalse(started.has_value());
      Assert::AreEqual(static_cast<std::uint32_t>(StartFault::MemoryWrongSize), static_cast<std::uint32_t>(started.error()));
      Assert::AreEqual(std::uint32_t{0}, std::uint32_t{first[0]}, L"the first component's image was not written");
    }
  }

  TEST_METHOD(ASplittableLinkLeavesTheInstance)
  {
    // Either side of one starts: the embedding program is the way across.
    Expect(StartFault::None, {{SPLITTABLE_IMPORT, {Group::ToProvided(0)}}}, {Group::Provides{.part = 0, .interfaceIndex = 0}});
    Expect(StartFault::None, {{SPLITTABLE_EXPORT, {}}});
    // Both in one instance, joined to each other, do not: each side is placed on its own.
    Expect(StartFault::SplittableInside, {{SPLITTABLE_IMPORT, {Group::ToComponent(1, 0)}}, {SPLITTABLE_EXPORT, {}}});
    // The two may share an instance when the link between them goes out of it.
    Expect(StartFault::None, {{SPLITTABLE_IMPORT, {Group::ToProvided(0)}}, {SPLITTABLE_EXPORT, {}}},
           {Group::Provides{.part = 0, .interfaceIndex = 0}});
  }

  TEST_METHOD(WhatAnInterfaceMayNotSayOfItsHandles)
  {
    // Each of these verifies: the helper fails the test otherwise.
    Expect(StartFault::None, {{PASSES_A_HANDLE, {}}});
    // A handle that comes back is given: there is no call left for it to be lent for.
    Expect(StartFault::LentResult, {{PASSES_ITSELF, {}}});
    Expect(StartFault::LentResult, {{STRANGER, {}}, {PASSES_ITSELF, {}}});
    // A call on a fused handle takes no deadline, so such a handle does not cross to where it would need one.
    std::string text(PASSES_A_HANDLE);
    text.replace(text.find("Store fused"), std::string_view("Store fused").size(), "Store splittable");
    Expect(StartFault::FusedAcrossSplittable, {{text, {}}});
    text.replace(text.find("Reader fused"), std::string_view("Reader fused").size(), "Reader splittable");
    Expect(StartFault::None, {{text, {}}});
    // The other way round is no such thing: a splittable handle is as good across a fused link.
    text.replace(text.find("Store splittable"), std::string_view("Store splittable").size(), "Store fused");
    Expect(StartFault::None, {{text, {}}});
  }
};

} // namespace Neuron::RuntimeTests
