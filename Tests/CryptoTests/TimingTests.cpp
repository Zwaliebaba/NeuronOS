// Tests/CryptoTests/TimingTests.cpp
//
// How long the primitives take, measured on the optimized build (ADR-101). Each is run many times with one secret and
// many times with secrets drawn at random, in an order drawn at random, and Welch's t-test says whether the two take
// different times on average. The method is that of Reparaz, Balasch and Verbauwhede, "Dude, is my code constant time?"
// (2017).
//
// A large t in every round is a leak. A small one shows only that this measurement, on this processor, with this noise,
// did not see one. That no step depends on a secret is SecretStepsTests.cpp's to show, and does not rest on noise.
#include "pch.h"

#if defined(NDEBUG) && defined(_M_X64)

#   include <intrin.h>

#   include "Tests/CryptoTests/RandomInputs.h"
#   include "Tests/CryptoTests/SecretOperations.h"

#   include <algorithm>
#   include <chrono>
#   include <cmath>
#   include <cstdint>
#   include <format>
#   include <string>
#   include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr int ROUND_COUNT = 3;
constexpr std::chrono::milliseconds ROUND_TIME{400};
constexpr std::size_t SECRET_COUNT = 64;
constexpr std::size_t SAMPLES_MIN = 200;
constexpr std::size_t SAMPLES_MAX = 200'000;
// The paper calls a t above 4.5 suspicious. Many are measured here, on a machine that others use too, so a leak is a t
// this large in every round, with the same sign.
constexpr double LEAK_T = 10.0;

struct Sample
{
  double cycles = 0;
  bool isFixed = false;
};

struct Measurement
{
  double t = 0;
  double fixedMean = 0;
  double randomMean = 0;
  std::size_t sampleCount = 0;
};

std::uint64_t ReadCycles()
{
  _mm_lfence();
  const std::uint64_t cycles = __rdtsc();
  _mm_lfence();
  return cycles;
}

double SampleOnce(const SecretOperation& _operation, const Bytes& _secret)
{
  _operation.load(_secret);
  const std::uint64_t before = ReadCycles();
  _operation.run();
  return static_cast<double>(ReadCycles() - before);
}

Measurement Compare(std::vector<Sample>& _samples)
{
  // The slowest tenth is the machine doing something else in between, and would hide everything.
  std::ranges::sort(_samples, {}, &Sample::cycles);
  _samples.resize(_samples.size() * 9 / 10);
  double sums[2]{};
  double squares[2]{};
  double counts[2]{};
  for (const Sample& sample : _samples)
  {
    const std::size_t group = sample.isFixed ? 0 : 1;
    sums[group] += sample.cycles;
    counts[group] += 1;
  }
  // With hundreds of samples drawn at random there are always two of each. The compiler can't know that.
  counts[0] = std::max(counts[0], 2.0);
  counts[1] = std::max(counts[1], 2.0);
  const double means[2]{sums[0] / counts[0], sums[1] / counts[1]};
  for (const Sample& sample : _samples)
  {
    const std::size_t group = sample.isFixed ? 0 : 1;
    squares[group] += (sample.cycles - means[group]) * (sample.cycles - means[group]);
  }
  const double error = std::sqrt(squares[0] / (counts[0] - 1) / counts[0] + squares[1] / (counts[1] - 1) / counts[1]);
  // Without any spread, equal means are no difference and others are as large a one as there is.
  const double difference = means[0] - means[1];
  const double t = error > 0 ? difference / error : difference * LEAK_T * 1000;
  return {.t = t, .fixedMean = means[0], .randomMean = means[1], .sampleCount = _samples.size()};
}

// Copies one of the two into the same place, reading both and without a branch. So where the secret came from leaves the
// processor's caches and what it learned about branches the same for both kinds, and only the bytes differ.
void Choose(bool _isFixed, const Bytes& _fixed, const Bytes& _random, Bytes& _outChosen)
{
  const volatile std::uint32_t kind = _isFixed ? 1u : 0u; // volatile, or the compiler could make a branch of it
  const std::uint32_t mask = 0u - kind;
  for (std::size_t index = 0; index < _outChosen.size(); ++index)
  {
    _outChosen[index] = static_cast<std::uint8_t>((_fixed[index] & mask) | (_random[index] & ~mask));
  }
}

Measurement MeasureRound(const SecretOperation& _operation, RandomInputs& _inputs)
{
  const Bytes fixedSecret = _operation.special.empty() ? Bytes(_operation.secretBytes) : _operation.special.front();
  std::vector<Bytes> randomSecrets;
  for (std::size_t count = 0; count < SECRET_COUNT; ++count)
  {
    randomSecrets.push_back(_inputs.Draw(_operation.secretBytes));
  }
  std::vector<Sample> samples;
  samples.reserve(SAMPLES_MAX);
  Bytes chosen(_operation.secretBytes);
  const auto end = std::chrono::steady_clock::now() + ROUND_TIME;
  while (samples.size() < SAMPLES_MIN || (samples.size() < SAMPLES_MAX && std::chrono::steady_clock::now() < end))
  {
    const bool isFixed = _inputs.Below(2) == 0;
    const std::size_t index = _inputs.Below(SECRET_COUNT);
    Choose(isFixed, fixedSecret, randomSecrets[index], chosen);
    samples.push_back({.cycles = SampleOnce(_operation, chosen), .isFixed = isFixed});
  }
  return Compare(samples);
}

// Whether every round found a difference, and the same one.
bool IsLeaking(const SecretOperation& _operation, RandomInputs& _inputs)
{
  int slowerCount = 0;
  int fasterCount = 0;
  for (int round = 0; round < ROUND_COUNT; ++round)
  {
    const Measurement measured = MeasureRound(_operation, _inputs);
    slowerCount += measured.t > LEAK_T ? 1 : 0;
    fasterCount += measured.t < -LEAK_T ? 1 : 0;
    Logger::WriteMessage(std::format("{}: t = {:.1f}, {:.0f} cycles against {:.0f}, {} samples\n", _operation.name, measured.t,
                                     measured.fixedMean, measured.randomMean, measured.sampleCount)
                           .c_str());
  }
  return slowerCount == ROUND_COUNT || fasterCount == ROUND_COUNT;
}

} // namespace

TEST_CLASS(TimingTests)
{
public:
  // The comparison AGENTS.md R15 forbids, which stops at the first byte that differs. If this isn't seen, nothing is.
  TEST_METHOD(AnEarlyExitIsSeen)
  {
    constexpr std::size_t COMPARED_BYTES = 256;
    Bytes secret(COMPARED_BYTES);
    volatile bool isEqual = false;
    const SecretOperation operation{.name = "A comparison that stops early",
                                    .secretBytes = COMPARED_BYTES,
                                    .load = [&secret](std::span<const std::uint8_t> _secret)
                                    { std::ranges::copy(_secret, secret.begin()); },
                                    .run =
                                      [&secret, &isEqual]
                                    {
                                      const volatile std::uint8_t* bytes = secret.data();
                                      std::size_t index = 0;
                                      while (index < COMPARED_BYTES && bytes[index] == 0)
                                      {
                                        ++index;
                                      }
                                      isEqual = index == COMPARED_BYTES;
                                    },
                                    .special = {}};
    RandomInputs inputs;
    Assert::IsTrue(IsLeaking(operation, inputs));
  }

  TEST_METHOD(DiagnoseTimes)
  {
    RandomInputs inputs;
    for (const SecretOperation& operation : MakeSecretOperations())
    {
      if (operation.name != "HKDF" && operation.name != "Content cipher, opening" && operation.name != "SHAKE256")
      {
        continue;
      }
      for (int round = 0; round < 6; ++round)
      {
        const Bytes zeros(operation.secretBytes);
        const Bytes ones(operation.secretBytes, 0x5A);
        std::vector<Bytes> first;
        std::vector<Bytes> second;
        for (std::size_t count = 0; count < SECRET_COUNT; ++count)
        {
          first.push_back(inputs.Draw(operation.secretBytes));
          second.push_back(inputs.Draw(operation.secretBytes));
        }
        const std::vector<Bytes> manyZeros(SECRET_COUNT, zeros);
        const std::vector<Bytes> manyOnes(SECRET_COUNT, ones);
        const std::vector<Bytes> oneFirst(SECRET_COUNT, first.front());
        const std::vector<Bytes> oneSecond(SECRET_COUNT, second.front());
        const auto measure = [&](const std::vector<Bytes>& _left, const std::vector<Bytes>& _right)
        {
          std::vector<Sample> samples;
          samples.reserve(SAMPLES_MAX);
          Bytes chosen(operation.secretBytes);
          const auto end = std::chrono::steady_clock::now() + ROUND_TIME;
          while (samples.size() < SAMPLES_MAX && std::chrono::steady_clock::now() < end)
          {
            const bool isFixed = inputs.Below(2) == 0;
            const std::size_t index = inputs.Below(SECRET_COUNT);
            Choose(isFixed, _left[index], _right[index], chosen);
            samples.push_back({.cycles = SampleOnce(operation, chosen), .isFixed = isFixed});
          }
          const Measurement got = Compare(samples);
          return std::format("{:6.1f} ({:+.1f})", got.t, got.fixedMean - got.randomMean);
        };
        Logger::WriteMessage(
          std::format("DIAG {} zeros/pool {} | one/pool {} | pool/pool {} | one/other {} | zeros/one {} | 5A/one {} | zeros/zeros {}\n",
                      operation.name, measure(manyZeros, first), measure(oneFirst, second), measure(first, second),
                      measure(oneFirst, oneSecond), measure(manyZeros, oneFirst), measure(manyOnes, oneFirst),
                      measure(manyZeros, manyZeros))
            .c_str());
      }
    }
  }

  TEST_METHOD(NoPrimitiveTakesATimeThatDependsOnItsSecret)
  {
    RandomInputs inputs;
    std::wstring leaking;
    for (const SecretOperation& operation : MakeSecretOperations())
    {
      if (IsLeaking(operation, inputs))
      {
        leaking += std::wstring(operation.name.begin(), operation.name.end()) + L"; ";
      }
    }
    Assert::IsTrue(leaking.empty(), (L"the time depends on the secret of: " + leaking).c_str());
  }
};

} // namespace Neuron::CryptoTests

#endif
