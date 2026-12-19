// Tests/RuntimeTests/RunHelpers.h
//
// What every test of the interpreter does with a program: assemble its text, have the verifier accept it, start an
// instance on memory the test keeps, and run a function to see what comes back. The programs are P-code's text form,
// written in the tests themselves (ADR-005).
#pragma once

#include "CppUnitTest.h"
#include "Assembler/Assembler.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "Runtime/Component.h"
#include "Runtime/Instance.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::RuntimeTests
{

inline constexpr std::uint64_t NO_BUDGET = std::numeric_limits<std::uint64_t>::max();
inline constexpr std::uint64_t TEST_FRAME_SLOT_COUNT_MAX = 1u << 20u;

/// What a test says when an expectation fails: the instruction or the program it was about.
inline std::wstring Wide(std::string_view _text)
{
  return std::wstring(_text.begin(), _text.end());
}

/// The component a text assembles to, once the verifier has accepted it. At an address that stays, because an instance
/// points to its component.
inline std::unique_ptr<Runtime::Component> VerifiedComponent(std::string_view _text)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto file = Assembler::Assemble(_text);
  if (!file.has_value())
  {
    Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(file.error().fault), L"the text must assemble");
    Assert::Fail(L"the text must assemble");
  }
  auto verified = Runtime::Component::Verify(*file);
  if (!verified.has_value())
  {
    Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(verified.error().fault), L"the verifier must accept the program");
    Assert::Fail(L"the verifier must accept the program");
  }
  return std::make_unique<Runtime::Component>(std::move(*verified));
}

/// A component assembled from its text, verified and started, with the memory the test keeps for it.
class Program
{
public:
  explicit Program(std::string_view _text, std::uint64_t _frameSlotCountMax = TEST_FRAME_SLOT_COUNT_MAX)
    : m_component(VerifiedComponent(_text))
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    m_memory.resize(static_cast<std::size_t>(m_component->Header().memoryBytes));
    auto started = Runtime::Instance::Start(*m_component, m_memory, Runtime::InstanceLimits{.frameSlotCountMax = _frameSlotCountMax});
    if (!started.has_value())
    {
      Assert::Fail(L"the instance must start");
    }
    m_instance = std::make_unique<Runtime::Instance>(std::move(*started));
  }

  [[nodiscard]] Runtime::Instance& Instance()
  {
    return *m_instance;
  }

  /// The instance's memory, from its first address.
  [[nodiscard]] std::vector<std::uint8_t>& Memory()
  {
    return m_memory;
  }

  /// The byte at an address of the instance's memory, as a number the test framework can print.
  [[nodiscard]] std::uint32_t ByteAt(std::uint64_t _address) const
  {
    return m_memory[static_cast<std::size_t>(_address - PCode::MEMORY_BASE_ADDRESS)];
  }

  /// Enters a function and runs it without a budget.
  [[nodiscard]] Runtime::RunResult Call(std::uint32_t _functionNumber, std::initializer_list<std::uint64_t> _arguments)
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const std::span<const std::uint64_t> arguments(_arguments.begin(), _arguments.size());
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered),
                     static_cast<std::uint32_t>(m_instance->Enter(_functionNumber, arguments)), L"the function must be entered");
    return m_instance->Run(NO_BUDGET);
  }

  /// What a function returns. Fails the test when the call does not return.
  [[nodiscard]] std::uint64_t Returns(std::uint32_t _functionNumber, std::initializer_list<std::uint64_t> _arguments)
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const Runtime::RunResult result = Call(_functionNumber, _arguments);
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned), static_cast<std::uint32_t>(result.status),
                     L"the call must return");
    return result.value;
  }

private:
  std::unique_ptr<Runtime::Component> m_component;
  std::vector<std::uint8_t> m_memory;
  std::unique_ptr<Runtime::Instance> m_instance;
};

/// The call stopped the instance as this kind of fault, in this function, at this instruction.
inline void ExpectFaultAt(const Runtime::RunResult& _result, PCode::FaultKind _kind, std::uint32_t _functionNumber,
                          std::uint32_t _instructionIndex)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Faulted), static_cast<std::uint32_t>(_result.status),
                   L"the instance must stop as a fault");
  Assert::AreEqual(static_cast<std::uint32_t>(_kind), static_cast<std::uint32_t>(_result.fault.kind));
  Assert::AreEqual(_functionNumber, _result.fault.functionNumber);
  Assert::AreEqual(_instructionIndex, _result.fault.instructionIndex);
}

/// A program of one function, number 1, that has 4096 bytes of memory and room for a few frames.
inline std::string OneFunction(std::string_view _signature, std::string_view _lines)
{
  return ".version 1\n.memory 4096\n.frames 64\n.function F " + std::string(_signature) + "\n" + std::string(_lines) + "\n.end\n";
}

/// The text of a function that applies one instruction to its two parameters. The slot for the result starts as all
/// ones, so an instruction that left any of it alone would be seen.
inline std::string BinaryText(std::string_view _instruction)
{
  return OneFunction("returns params 2 slots 3", "const64 s2, -1\n" + std::string(_instruction) + " s2, s0, s1\nret s2");
}

/// The same for an instruction of one operand. The operand is moved out of slot 0, which is then all ones, so an
/// instruction that read a field it does not have would be seen too.
inline std::string UnaryText(std::string_view _instruction)
{
  return OneFunction("returns params 1 slots 4",
                     "mov s3, s0\nconst64 s0, -1\nconst64 s1, -1\n" + std::string(_instruction) + " s1, s3\nret s1");
}

/// `_instruction` with `_b` and `_c` in its slots gives `_expected`.
inline void ExpectBinary(std::string_view _instruction, std::uint64_t _b, std::uint64_t _c, std::uint64_t _expected)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Program program(BinaryText(_instruction));
  Assert::AreEqual(_expected, program.Returns(1, {_b, _c}), Wide(_instruction).c_str());
}

/// `_instruction` with `_b` in its slot gives `_expected`.
inline void ExpectUnary(std::string_view _instruction, std::uint64_t _b, std::uint64_t _expected)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Program program(UnaryText(_instruction));
  Assert::AreEqual(_expected, program.Returns(1, {_b}), Wide(_instruction).c_str());
}

/// `_instruction` with `_b` and `_c` in its slots stops the instance as a fault of this kind, at the instruction.
inline void ExpectBinaryFault(std::string_view _instruction, std::uint64_t _b, std::uint64_t _c, PCode::FaultKind _kind)
{
  Program program(BinaryText(_instruction));
  ExpectFaultAt(program.Call(1, {_b, _c}), _kind, 1, 1);
}

} // namespace Neuron::RuntimeTests
