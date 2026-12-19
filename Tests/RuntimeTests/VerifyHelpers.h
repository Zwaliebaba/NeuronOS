// Tests/RuntimeTests/VerifyHelpers.h
//
// What every test of the verifier does with the bytes it wrote: hand them to Component::Verify and say what came
// back.
#pragma once

#include "CppUnitTest.h"
#include "Runtime/Component.h"
#include "Tests/RuntimeTests/ComponentBytes.h"

#include <cstdint>

namespace Neuron::RuntimeTests
{

/// The refusal, or an error whose fault is None when the component was accepted.
inline Runtime::VerifyError VerifyBytes(const Bytes& _file)
{
  const auto verified = Runtime::Component::Verify(_file);
  return verified.has_value() ? Runtime::VerifyError{} : verified.error();
}

inline void ExpectFault(Runtime::VerifyFault _expected, const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(VerifyBytes(_file).fault));
}

inline void ExpectAccepted(const Bytes& _file)
{
  ExpectFault(Runtime::VerifyFault::None, _file);
}

/// A fault in a function's code, with where it was found.
inline void ExpectFaultAt(Runtime::VerifyFault _expected, std::uint32_t _functionNumber, std::uint32_t _instructionIndex,
                          const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const Runtime::VerifyError error = VerifyBytes(_file);
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(error.fault));
  Assert::AreEqual(_functionNumber, error.functionNumber);
  Assert::AreEqual(_instructionIndex, error.instructionIndex);
}

/// A fault in the constants section, with the entry it was found at.
inline void ExpectConstantFault(Runtime::VerifyFault _expected, std::uint64_t _constantIndex, const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const Runtime::VerifyError error = VerifyBytes(_file);
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(error.fault));
  Assert::AreEqual(_constantIndex, error.constantIndex);
}

} // namespace Neuron::RuntimeTests
