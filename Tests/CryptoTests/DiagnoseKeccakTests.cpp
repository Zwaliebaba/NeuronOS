// Tests/CryptoTests/DiagnoseKeccakTests.cpp
//
// NOT FOR MAIN. A diagnosis of where SHA3-256's time follows its message on Intel's Xeon 8370C (ADR-101): the sponge
// taken apart, and messages of several shapes against random ones, measured as TimingTests.cpp measures.
#include "pch.h"

#if defined(NDEBUG) && defined(_M_X64)

#   include <intrin.h>

#   include "Crypto/Keccak.h"
#   include "Tests/CryptoTests/RandomInputs.h"
#   include "Tests/CryptoTests/SecretOperations.h"

#   include <algorithm>
#   include <array>
#   include <chrono>
#   include <cmath>
#   include <cstdint>
#   include <format>
#   include <functional>
#   include <memory>
#   include <optional>
#   include <random>
#   include <string>
#   include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr int PASS_COUNT = 5;
constexpr std::chrono::milliseconds ROUND_TIME{400};
constexpr std::size_t POOL_COUNT = 64;
constexpr std::size_t SAMPLES_MAX = 200'000;
constexpr std::size_t MESSAGE_BYTES = 200;

using Shape = std::function<void(Bytes&)>;

struct Variant
{
  std::string name;
  std::size_t secretBytes = MESSAGE_BYTES;
  std::function<void(std::span<const std::uint8_t>)> load;
  std::function<void()> run;
  Shape shapeA;
  Shape shapeB;
  // Sums over the passes.
  double differenceSum = 0;
  double tSquareSum = 0;
  double tSum = 0;
};

struct Sample
{
  double cycles = 0;
  bool isA = false;
  bool wasA = false;
};

std::uint64_t ReadCycles()
{
  _mm_lfence();
  const std::uint64_t cycles = __rdtsc();
  _mm_lfence();
  return cycles;
}

struct Welch
{
  double t = 0;
  double meanA = 0;
  double meanB = 0;
  double count = 0;
};

template <typename Keep> Welch Compare(const std::vector<Sample>& _samples, double _limit, const Keep& _keep)
{
  double sums[2]{};
  double squares[2]{};
  double counts[2]{};
  for (const Sample& sample : _samples)
  {
    if (sample.cycles > _limit || !_keep(sample))
    {
      continue;
    }
    const std::size_t group = sample.isA ? 0 : 1;
    sums[group] += sample.cycles;
    counts[group] += 1;
  }
  counts[0] = std::max(counts[0], 2.0);
  counts[1] = std::max(counts[1], 2.0);
  const double means[2]{sums[0] / counts[0], sums[1] / counts[1]};
  for (const Sample& sample : _samples)
  {
    if (sample.cycles > _limit || !_keep(sample))
    {
      continue;
    }
    const std::size_t group = sample.isA ? 0 : 1;
    squares[group] += (sample.cycles - means[group]) * (sample.cycles - means[group]);
  }
  const double error = std::sqrt(squares[0] / (counts[0] - 1) / counts[0] + squares[1] / (counts[1] - 1) / counts[1]);
  const double difference = means[0] - means[1];
  return {.t = error > 0 ? difference / error : 0, .meanA = means[0], .meanB = means[1], .count = counts[0] + counts[1]};
}

void Choose(bool _isA, const Bytes& _a, const Bytes& _b, Bytes& _outChosen)
{
  const volatile std::uint32_t kind = _isA ? 1u : 0u;
  const std::uint32_t mask = 0u - kind;
  for (std::size_t index = 0; index < _outChosen.size(); ++index)
  {
    _outChosen[index] = static_cast<std::uint8_t>((_a[index] & mask) | (_b[index] & ~mask));
  }
}

void MeasurePass(Variant& _variant, RandomInputs& _inputs, int _pass)
{
  std::vector<Bytes> poolA;
  std::vector<Bytes> poolB;
  for (std::size_t count = 0; count < POOL_COUNT; ++count)
  {
    poolA.push_back(_inputs.Draw(_variant.secretBytes));
    _variant.shapeA(poolA.back());
    poolB.push_back(_inputs.Draw(_variant.secretBytes));
    _variant.shapeB(poolB.back());
  }
  std::vector<Sample> samples;
  samples.reserve(SAMPLES_MAX);
  Bytes chosen(_variant.secretBytes);
  bool wasA = false;
  const auto end = std::chrono::steady_clock::now() + ROUND_TIME;
  while (samples.size() < 200 || (samples.size() < SAMPLES_MAX && std::chrono::steady_clock::now() < end))
  {
    const bool isA = _inputs.Below(2) == 0;
    Choose(isA, poolA[_inputs.Below(POOL_COUNT)], poolB[_inputs.Below(POOL_COUNT)], chosen);
    _variant.load(chosen);
    const std::uint64_t before = ReadCycles();
    _variant.run();
    const double cycles = static_cast<double>(ReadCycles() - before);
    samples.push_back({.cycles = cycles, .isA = isA, .wasA = wasA});
    wasA = isA;
  }
  std::vector<double> sorted;
  sorted.reserve(samples.size());
  for (const Sample& sample : samples)
  {
    sorted.push_back(sample.cycles);
  }
  const std::size_t kept = sorted.size() * 9 / 10;
  std::ranges::nth_element(sorted, sorted.begin() + static_cast<std::ptrdiff_t>(kept - 1));
  const double limit = sorted[kept - 1];
  const Welch all = Compare(samples, limit, [](const Sample&) { return true; });
  const Welch afterA = Compare(samples, limit, [](const Sample& _sample) { return _sample.wasA; });
  const Welch afterB = Compare(samples, limit, [](const Sample& _sample) { return !_sample.wasA; });
  _variant.differenceSum += all.meanA - all.meanB;
  _variant.tSum += all.t;
  _variant.tSquareSum += all.t * all.t;
  Logger::WriteMessage(std::format("DIAG {} | pass {} | t {:7.1f} | A {:9.2f} B {:9.2f} | A-B {:+7.2f} | after A {:+7.2f} after B {:+7.2f} | n {:.0f}\n",
                                   _variant.name, _pass, all.t, all.meanA, all.meanB, all.meanA - all.meanB, afterA.meanA - afterA.meanB,
                                   afterB.meanA - afterB.meanB, all.count)
                         .c_str());
}

// ---- Shapes of a message. Each is given random bytes.

void Random(Bytes&)
{
}

void Zeros(Bytes& _bytes)
{
  std::ranges::fill(_bytes, std::uint8_t{0});
}

Shape Filled(std::uint8_t _byte)
{
  return [_byte](Bytes& _bytes) { std::ranges::fill(_bytes, _byte); };
}

Shape ZeroRange(std::size_t _from, std::size_t _to)
{
  return [_from, _to](Bytes& _bytes)
  {
    for (std::size_t index = _from; index < _to && index < _bytes.size(); ++index)
    {
      _bytes[index] = 0;
    }
  };
}

// Every lane the same eight bytes: zero but for one byte.
Shape LanesOf(std::size_t _byteInLane, std::uint8_t _byte)
{
  return [_byteInLane, _byte](Bytes& _bytes)
  {
    for (std::size_t index = 0; index < _bytes.size(); ++index)
    {
      _bytes[index] = index % 8 == _byteInLane ? _byte : std::uint8_t{0};
    }
  };
}

// One message, the same in every pass and for every sample.
Shape OneMessage()
{
  return [](Bytes& _bytes)
  {
    std::mt19937_64 generator(20261226);
    for (std::uint8_t& byte : _bytes)
    {
      byte = static_cast<std::uint8_t>(generator() & 0xFFu);
    }
  };
}

// Every lane the same random eight bytes.
void RepeatedLane(Bytes& _bytes)
{
  for (std::size_t index = 8; index < _bytes.size(); ++index)
  {
    _bytes[index] = _bytes[index % 8];
  }
}

// ---- What is run.

struct State
{
  std::array<std::uint8_t, MESSAGE_BYTES> secret{};
  std::array<std::uint8_t, MESSAGE_BYTES> output{};
  std::array<std::uint8_t, MESSAGE_BYTES> open{};
  std::optional<Crypto::Keccak> sponge;
};

std::shared_ptr<State> MakeState()
{
  auto state = std::make_shared<State>();
  std::mt19937_64 generator(1226);
  for (std::uint8_t& byte : state->open)
  {
    byte = static_cast<std::uint8_t>(generator() & 0xFFu);
  }
  return state;
}

Variant Whole(std::string _name, Crypto::KeccakFunction _function, std::size_t _outputBytes, Shape _shapeA, Shape _shapeB, bool _isWaiting = false)
{
  auto state = MakeState();
  Logger::WriteMessage(std::format("ADDRESS {} secret {:#x} output {:#x}\n", _name, reinterpret_cast<std::uintptr_t>(state->secret.data()),
                                   reinterpret_cast<std::uintptr_t>(state->output.data()))
                         .c_str());
  return {.name = std::move(_name),
          .load =
            [state, _isWaiting](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret, state->secret.begin());
            if (_isWaiting)
            {
              _mm_mfence();
              volatile int wait = 0;
              while (wait < 200)
              {
                const int next = wait + 1;
                wait = next;
              }
              _mm_mfence();
            }
          },
          .run =
            [state, _function, _outputBytes]
          {
            Crypto::Keccak hash(_function);
            hash.Add(state->secret);
            hash.Squeeze(std::span(state->output).first(_outputBytes));
          },
          .shapeA = std::move(_shapeA),
          .shapeB = std::move(_shapeB)};
}

// The operation as the timing test has it.
Variant AsTested(const std::string& _operationName)
{
  for (const SecretOperation& operation : MakeSecretOperations())
  {
    if (operation.name == _operationName)
    {
      return {.name = "as tested " + _operationName + ", zeros/random",
              .secretBytes = operation.secretBytes,
              .load = operation.load,
              .run = operation.run,
              .shapeA = Zeros,
              .shapeB = Random};
    }
  }
  return {};
}

template <typename Load, typename Run> Variant Piece(std::string _name, const Load& _load, const Run& _run, Shape _shapeA = Zeros, Shape _shapeB = Random)
{
  auto state = MakeState();
  return {.name = std::move(_name),
          .load =
            [state, _load](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret, state->secret.begin());
            _load(*state);
          },
          .run = [state, _run] { _run(*state); },
          .shapeA = std::move(_shapeA),
          .shapeB = std::move(_shapeB)};
}

std::vector<Variant> MakeVariants()
{
  using enum Crypto::KeccakFunction;
  std::vector<Variant> variants;
  // Controls.
  variants.push_back(AsTested("SHA3-256"));
  variants.push_back(AsTested("SHAKE256"));
  variants.push_back(AsTested("BLAKE2b-512"));
  variants.push_back(AsTested("SHA-256"));
  variants.push_back(Whole("SHA3-256 zeros/zeros", Sha3With256Bits, 32, Zeros, Zeros));
  variants.push_back(Whole("SHA3-256 random/random", Sha3With256Bits, 32, Random, Random));
  // The whole of SHA3-256, by the message.
  variants.push_back(Whole("SHA3-256 zeros/random", Sha3With256Bits, 32, Zeros, Random));
  variants.push_back(Whole("SHA3-256 zeros/random, waiting", Sha3With256Bits, 32, Zeros, Random, true));
  variants.push_back(Whole("SHA3-256 one message/random", Sha3With256Bits, 32, OneMessage(), Random));
  variants.push_back(Whole("SHA3-256 zeros/one message", Sha3With256Bits, 32, Zeros, OneMessage()));
  variants.push_back(Whole("SHA3-256 first block zero/random", Sha3With256Bits, 32, ZeroRange(0, 136), Random));
  variants.push_back(Whole("SHA3-256 rest zero/random", Sha3With256Bits, 32, ZeroRange(136, 200), Random));
  variants.push_back(Whole("SHA3-256 lane 0 zero/random", Sha3With256Bits, 32, ZeroRange(0, 8), Random));
  variants.push_back(Whole("SHA3-256 lanes 0-3 zero/random", Sha3With256Bits, 32, ZeroRange(0, 32), Random));
  variants.push_back(Whole("SHA3-256 lanes 0-7 zero/random", Sha3With256Bits, 32, ZeroRange(0, 64), Random));
  variants.push_back(Whole("SHA3-256 lanes 9-16 zero/random", Sha3With256Bits, 32, ZeroRange(72, 136), Random));
  variants.push_back(Whole("SHA3-256 lanes 1-16 zero/random", Sha3With256Bits, 32, ZeroRange(8, 136), Random));
  variants.push_back(Whole("SHA3-256 bytes 01/random", Sha3With256Bits, 32, Filled(0x01), Random));
  variants.push_back(Whole("SHA3-256 bytes FF/random", Sha3With256Bits, 32, Filled(0xFF), Random));
  variants.push_back(Whole("SHA3-256 bytes 5A/random", Sha3With256Bits, 32, Filled(0x5A), Random));
  variants.push_back(Whole("SHA3-256 lanes of 1/random", Sha3With256Bits, 32, LanesOf(0, 0x01), Random));
  variants.push_back(Whole("SHA3-256 lanes of top bit/random", Sha3With256Bits, 32, LanesOf(7, 0x80), Random));
  variants.push_back(Whole("SHA3-256 repeated lane/random", Sha3With256Bits, 32, RepeatedLane, Random));
  variants.push_back(Whole("SHA3-256 zeros/bytes FF", Sha3With256Bits, 32, Zeros, Filled(0xFF)));
  // The other functions and sizes of output.
  variants.push_back(Whole("SHAKE256 to 200 zeros/random", Shake256, 200, Zeros, Random));
  variants.push_back(Whole("SHAKE256 to 200 first block zero/random", Shake256, 200, ZeroRange(0, 136), Random));
  variants.push_back(Whole("SHAKE256 to 200 rest zero/random", Shake256, 200, ZeroRange(136, 200), Random));
  variants.push_back(Whole("SHAKE256 to 32 zeros/random", Shake256, 32, Zeros, Random));
  variants.push_back(Whole("SHAKE256 to 136 zeros/random", Shake256, 136, Zeros, Random));
  variants.push_back(Whole("SHAKE256 to 137 zeros/random", Shake256, 137, Zeros, Random));
  variants.push_back(Whole("SHA3-256 to 200 zeros/random", Sha3With256Bits, 200, Zeros, Random));
  variants.push_back(Whole("SHA3-512 zeros/random", Sha3With512Bits, 64, Zeros, Random));
  variants.push_back(Whole("SHAKE128 to 32 zeros/random", Shake128, 32, Zeros, Random));
  // The sponge taken apart. All zeros/random.
  variants.push_back(Piece("piece: made and destroyed", [](State&) {}, [](State&) { Crypto::Keccak hash(Sha3With256Bits); }));
  variants.push_back(Piece("piece: made, 135 bytes, destroyed", [](State&) {},
                           [](State& _state)
                           {
                             Crypto::Keccak hash(Sha3With256Bits);
                             hash.Add(std::span(_state.secret).first(135));
                           }));
  variants.push_back(Piece("piece: 135 bytes into a new sponge", [](State& _state) { _state.sponge.emplace(Sha3With256Bits); },
                           [](State& _state) { _state.sponge->Add(std::span(_state.secret).first(135)); }));
  variants.push_back(Piece("piece: 136 bytes into a new sponge, permuting", [](State& _state) { _state.sponge.emplace(Sha3With256Bits); },
                           [](State& _state) { _state.sponge->Add(std::span(_state.secret).first(136)); }));
  variants.push_back(Piece(
    "piece: permuting alone, the state being the secret",
    [](State& _state)
    {
      _state.sponge.emplace(Sha3With256Bits);
      _state.sponge->Add(std::span(_state.secret).first(135));
    },
    [](State& _state) { _state.sponge->Add(std::span(_state.open).first(1)); }));
  variants.push_back(Piece(
    "piece: 64 bytes into a permuted open state",
    [](State& _state)
    {
      _state.sponge.emplace(Sha3With256Bits);
      _state.sponge->Add(std::span(_state.open).first(136));
    },
    [](State& _state) { _state.sponge->Add(std::span(_state.secret).first(64)); }));
  variants.push_back(Piece(
    "piece: the last 64 bytes and squeezing, after the first block",
    [](State& _state)
    {
      _state.sponge.emplace(Sha3With256Bits);
      _state.sponge->Add(std::span(_state.secret).first(136));
    },
    [](State& _state)
    {
      _state.sponge->Add(std::span(_state.secret).last(64));
      _state.sponge->Squeeze(std::span(_state.output).first(32));
    }));
  variants.push_back(Piece(
    "piece: squeezing alone, after all 200",
    [](State& _state)
    {
      _state.sponge.emplace(Sha3With256Bits);
      _state.sponge->Add(_state.secret);
    },
    [](State& _state) { _state.sponge->Squeeze(std::span(_state.output).first(32)); }));
  variants.push_back(Piece(
    "piece: destroying alone, after all 200 and squeezing",
    [](State& _state)
    {
      _state.sponge.emplace(Sha3With256Bits);
      _state.sponge->Add(_state.secret);
      _state.sponge->Squeeze(std::span(_state.output).first(32));
    },
    [](State& _state) { _state.sponge.reset(); }));
  return variants;
}

std::string ProcessorName()
{
  int registers[4]{};
  std::string name;
  for (unsigned int leaf = 0x80000002u; leaf <= 0x80000004u; ++leaf)
  {
    __cpuid(registers, static_cast<int>(leaf));
    for (const int part : registers)
    {
      for (unsigned int shift = 0; shift < 32; shift += 8)
      {
        const char letter = static_cast<char>((static_cast<unsigned int>(part) >> shift) & 0xFFu);
        if (letter != '\0')
        {
          name.push_back(letter);
        }
      }
    }
  }
  return name;
}

} // namespace

TEST_CLASS(DiagnoseKeccakTests)
{
public:
  TEST_METHOD(DiagnoseKeccakTimes)
  {
    int registers[4]{};
    __cpuid(registers, 1);
    const unsigned int signature = static_cast<unsigned int>(registers[0]);
    __cpuidex(registers, 7, 0);
    Logger::WriteMessage(std::format("DIAG processor: {} | signature {:#x} | leaf 7 edx {:#x}\n", ProcessorName(), signature,
                                     static_cast<unsigned int>(registers[3]))
                           .c_str());
    RandomInputs inputs;
    std::vector<Variant> variants = MakeVariants();
    for (int pass = 0; pass < PASS_COUNT; ++pass)
    {
      for (Variant& variant : variants)
      {
        MeasurePass(variant, inputs, pass);
      }
    }
    for (const Variant& variant : variants)
    {
      Logger::WriteMessage(std::format("SUMMARY {:62} | mean A-B {:+7.2f} | mean t {:7.1f} | rms t {:6.1f}\n", variant.name,
                                       variant.differenceSum / PASS_COUNT, variant.tSum / PASS_COUNT,
                                       std::sqrt(variant.tSquareSum / PASS_COUNT))
                             .c_str());
    }
  }
};

} // namespace Neuron::CryptoTests

#endif
