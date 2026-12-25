// Tests/CryptoTests/SecretStepsTests.cpp
//
// No branch, loop bound, memory index or division depends on a secret (AGENTS.md R15), asked of the machine code rather
// than of the source (ADR-101): each operation is run one instruction at a time with different secrets, and has to take
// the same steps every time.
//
// Whether the recorder finds a leak is checked in every build, on functions that have one. The primitives are checked in
// the optimized build alone, because that is the code that ships.
#include "pch.h"

#if defined(_M_X64)

#   include "Tests/CryptoTests/RandomInputs.h"
#   include "Tests/CryptoTests/SecretOperations.h"
#   include "Tests/CryptoTests/StepRecorder.h"

#   include <algorithm>
#   include <array>
#   include <cstdint>
#   include <format>
#   include <string>
#   include <utility>
#   include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

void CallRun(void* _operation)
{
  static_cast<const SecretOperation*>(_operation)->run();
}

// Runs the operation with each secret. Empty when every run took the same steps, and else where they part.
std::string FindDifference(SecretOperation& _operation, const std::vector<Bytes>& _secrets, StepLog& _first, StepLog& _other)
{
  // Once unrecorded, so that nothing in the first recording is there because it is the first.
  _operation.load(_secrets.front());
  _operation.run();
  Assert::IsTrue(RecordSteps(CallRun, &_operation, _first));
  for (std::size_t index = 1; index < _secrets.size(); ++index)
  {
    _operation.load(_secrets[index]);
    Assert::IsTrue(RecordSteps(CallRun, &_operation, _other));
    Assert::IsTrue(_first.IsWhole() && _other.IsWhole(), L"there were more steps than there is room for");
    const auto [first, other] = std::ranges::mismatch(_first.Steps(), _other.Steps());
    if (first != _first.Steps().end() || other != _other.Steps().end())
    {
      // The instruction is named by how far it is from a function of this file, which the linker's map gives a place.
      const std::uint64_t anchor = reinterpret_cast<std::uint64_t>(&CallRun);
      const std::uint64_t instruction = first != _first.Steps().end() ? first->instruction : other->instruction;
      return std::format("{}: secret {} takes other steps than the first, from step {} on, at CallRun{:+}", _operation.name, index,
                         first - _first.Steps().begin(), static_cast<std::int64_t>(instruction - anchor));
    }
  }
  return {};
}

// The leaks a source can have, each in a function whose secret is one byte.
struct OneByte
{
  volatile std::uint8_t secret = 0;
  volatile std::uint32_t result = 0;
  std::array<volatile std::uint32_t, 256> table{};
};

std::string FindDifferenceIn(void (*_leak)(OneByte&))
{
  OneByte state;
  SecretOperation operation{.name = "one byte",
                            .secretBytes = 1,
                            .load = [&state](std::span<const std::uint8_t> _secret) { state.secret = _secret[0]; },
                            .run = [&state, _leak] { _leak(state); },
                            .special = {},
                            .keysHkdfWithItsSecret = false};
  // The sanitizer's build takes thousands of steps for a loop of 200.
  StepLog first(std::size_t{1} << 16u);
  StepLog other(std::size_t{1} << 16u);
  return FindDifference(operation, {{Bytes{3}, Bytes{3}, Bytes{200}}}, first, other);
}

#   if defined(NDEBUG)

// The longest operation takes about five million steps where this was written.
constexpr std::size_t STEPS_MAX = std::size_t{1} << 24u;
constexpr std::size_t SHORT_STEPS_MAX = 100'000;

// A secret of zeros, the special ones and as many random ones as asked for.
std::vector<Bytes> SecretsFor(const SecretOperation& _operation, std::size_t _randomCount, RandomInputs& _inputs)
{
  std::vector<Bytes> secrets{Bytes(_operation.secretBytes)};
  secrets.insert(secrets.end(), _operation.special.begin(), _operation.special.end());
  for (std::size_t count = 0; count < _randomCount; ++count)
  {
    secrets.push_back(_inputs.Draw(_operation.secretBytes));
  }
  return secrets;
}

#   endif

} // namespace

TEST_CLASS(SecretStepsTests)
{
public:
  TEST_METHOD(ARunWithNoLeakHasNoDifference)
  {
    Assert::IsTrue(FindDifferenceIn([](OneByte& _state) { _state.result = _state.secret * 77u + 5u; }).empty());
  }

  TEST_METHOD(ALoopBoundIsFound)
  {
    Assert::IsFalse(FindDifferenceIn(
                      [](OneByte& _state)
                      {
                        const std::uint32_t bound = _state.secret;
                        for (std::uint32_t count = 0; count < bound; ++count)
                        {
                          _state.result = count;
                        }
                      })
                      .empty());
  }

  TEST_METHOD(AMemoryIndexIsFound)
  {
    Assert::IsFalse(FindDifferenceIn([](OneByte& _state) { _state.result = _state.table[_state.secret]; }).empty());
  }

  TEST_METHOD(ADivisionIsFound)
  {
    // The divisor is not known to the compiler, or it would multiply instead.
    Assert::IsFalse(FindDifferenceIn(
                      [](OneByte& _state)
                      {
                        _state.table[0] = 7;
                        _state.result = _state.secret / _state.table[0];
                      })
                      .empty());
  }

#   if defined(NDEBUG)
  TEST_METHOD(NoStepOfAPrimitiveDependsOnItsSecret)
  {
    RandomInputs inputs;
    StepLog first(STEPS_MAX);
    StepLog other(STEPS_MAX);
    std::string differences;
    for (SecretOperation& operation : MakeSecretOperations())
    {
      // One random secret for each, and more where a step costs little: each takes the platform some microseconds.
      std::string difference = FindDifference(operation, SecretsFor(operation, 1, inputs), first, other);
      if (difference.empty() && first.Steps().size() < SHORT_STEPS_MAX)
      {
        difference = FindDifference(operation, SecretsFor(operation, 8, inputs), first, other);
      }
      Logger::WriteMessage(std::format("{}: {} steps\n", operation.name, first.Steps().size()).c_str());
      if (!difference.empty())
      {
        differences += difference + "\n";
      }
    }
    Logger::WriteMessage(differences.c_str());
    Assert::IsTrue(differences.empty(), inputs.Describe(L"a primitive's steps depend on its secret; the output says where").c_str());
  }
#   endif
};

} // namespace Neuron::CryptoTests

#endif
