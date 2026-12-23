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

#   if defined(_WIN32)
#      define NOMINMAX
#      define WIN32_LEAN_AND_MEAN
#      include <windows.h>
#   endif

#   include <intrin.h>

#   include "Crypto/Blake2b.h"
#   include "Crypto/Hkdf.h"
#   include "Crypto/SecureWipe.h"
#   include "Tests/CryptoTests/RandomInputs.h"
#   include "Tests/CryptoTests/SecretOperations.h"

#   include <algorithm>
#   include <chrono>
#   include <cmath>
#   include <cstdint>
#   include <cstring>
#   include <format>
#   include <memory>
#   include <random>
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
  // Both kinds of secret come from a place of their own, so that fetching one is as much work as fetching the other.
  const std::vector<Bytes> fixedSecrets(SECRET_COUNT, fixedSecret);
  const auto end = std::chrono::steady_clock::now() + ROUND_TIME;
  while (samples.size() < SAMPLES_MIN || (samples.size() < SAMPLES_MAX && std::chrono::steady_clock::now() < end))
  {
    const bool isFixed = _inputs.Below(2) == 0;
    const std::size_t index = _inputs.Below(SECRET_COUNT);
    samples.push_back({.cycles = SampleOnce(_operation, isFixed ? fixedSecrets[index] : randomSecrets[index]), .isFixed = isFixed});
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

// ---- TEMPORARY DIAGNOSIS, to be reverted ----

using Piece = std::span<const std::uint8_t>;
using HmacFunction = void (*)(Piece, std::span<const Piece>, std::span<std::uint8_t, Crypto::HMAC_BYTES>) noexcept;
HmacFunction volatile g_hmac = &Crypto::HmacBlake2b;
void* volatile g_escape = nullptr;

enum class Shape
{
  Plain,
  Barrier
};

template <Shape S> void LocalHmac(Piece _key, std::span<const Piece> _message, std::span<std::uint8_t, Crypto::HMAC_BYTES> _outMac) noexcept
{
  std::array<std::uint8_t, Crypto::BLAKE2B_BLOCK_BYTES> innerPad{};
  if (_key.size() > innerPad.size())
  {
    Crypto::Blake2bStream keyStream;
    keyStream.Add(_key);
    keyStream.Finish(std::span<std::uint8_t, Crypto::BLAKE2B_BLOCK_BYTES>(innerPad).first<Crypto::HMAC_BYTES>());
  }
  else
  {
    std::ranges::copy(_key, innerPad.begin());
  }
  std::array<std::uint8_t, Crypto::BLAKE2B_BLOCK_BYTES> outerPad = innerPad;
  for (std::size_t index = 0; index < innerPad.size(); ++index)
  {
    innerPad[index] = static_cast<std::uint8_t>(innerPad[index] ^ 0x36);
    outerPad[index] = static_cast<std::uint8_t>(outerPad[index] ^ 0x5C);
  }
  std::array<std::uint8_t, Crypto::HMAC_BYTES> innerHash{};
  Crypto::Blake2bStream inner;
  inner.Add(innerPad);
  for (const Piece piece : _message)
  {
    if constexpr (S == Shape::Barrier)
    {
      _mm_lfence();
    }
    inner.Add(piece);
  }
  if constexpr (S == Shape::Barrier)
  {
    _mm_lfence();
  }
  inner.Finish(innerHash);
  Crypto::Blake2bStream outer;
  outer.Add(outerPad);
  outer.Add(innerHash);
  outer.Finish(_outMac);
  Crypto::SecureWipeObject(innerPad);
  Crypto::SecureWipeObject(outerPad);
  Crypto::SecureWipeObject(innerHash);
}

template <Shape S> bool LocalExpand(Piece _key, Piece _info, std::span<std::uint8_t> _out) noexcept
{
  std::array<std::uint8_t, Crypto::HMAC_BYTES> previous{};
  Piece previousBytes;
  std::array<std::uint8_t, 1> counter{};
  while (!_out.empty())
  {
    if constexpr (S == Shape::Barrier)
    {
      _mm_lfence();
    }
    ++counter[0];
    const std::array<Piece, 3> message{previousBytes, _info, counter};
    LocalHmac<S>(_key, message, previous);
    previousBytes = previous;
    const std::size_t takenBytes = std::min(_out.size(), previous.size());
    std::copy_n(previous.begin(), takenBytes, _out.begin());
    _out = _out.subspan(takenBytes);
  }
  if constexpr (S == Shape::Barrier)
  {
    _mm_lfence();
  }
  Crypto::SecureWipeObject(previous);
  return true;
}

// HMAC of exactly three pieces, with no loop over them.
void LocalHmac3(Piece _key, Piece _first, Piece _second, Piece _third, std::span<std::uint8_t, Crypto::HMAC_BYTES> _outMac) noexcept
{
  std::array<std::uint8_t, Crypto::BLAKE2B_BLOCK_BYTES> innerPad{};
  std::ranges::copy(_key.first(std::min(_key.size(), innerPad.size())), innerPad.begin());
  std::array<std::uint8_t, Crypto::BLAKE2B_BLOCK_BYTES> outerPad = innerPad;
  for (std::size_t index = 0; index < innerPad.size(); ++index)
  {
    innerPad[index] = static_cast<std::uint8_t>(innerPad[index] ^ 0x36);
    outerPad[index] = static_cast<std::uint8_t>(outerPad[index] ^ 0x5C);
  }
  std::array<std::uint8_t, Crypto::HMAC_BYTES> innerHash{};
  Crypto::Blake2bStream inner;
  inner.Add(innerPad);
  inner.Add(_first);
  inner.Add(_second);
  inner.Add(_third);
  inner.Finish(innerHash);
  Crypto::Blake2bStream outer;
  outer.Add(outerPad);
  outer.Add(innerHash);
  outer.Finish(_outMac);
  Crypto::SecureWipeObject(innerPad);
  Crypto::SecureWipeObject(outerPad);
  Crypto::SecureWipeObject(innerHash);
}

bool LocalExpandFixed(Piece _key, Piece _info, std::span<std::uint8_t> _out) noexcept
{
  std::array<std::uint8_t, Crypto::HMAC_BYTES> previous{};
  Piece previousBytes;
  std::array<std::uint8_t, 1> counter{};
  while (!_out.empty())
  {
    ++counter[0];
    LocalHmac3(_key, previousBytes, _info, counter, previous);
    previousBytes = previous;
    const std::size_t takenBytes = std::min(_out.size(), previous.size());
    std::copy_n(previous.begin(), takenBytes, _out.begin());
    _out = _out.subspan(takenBytes);
  }
  Crypto::SecureWipeObject(previous);
  return true;
}

// The library's HMAC, called where it can't be inlined, with the pieces in a frame whose layout is chosen here: what
// lies behind the third piece is the last result, sixteen zeros, or sixteen bytes that are no part of the work.
struct AdjacentFrame
{
  std::array<Piece, 3> message{};
  std::array<std::uint8_t, Crypto::HMAC_BYTES> previous{};
};
struct GuardedFrame
{
  std::array<Piece, 3> message{};
  std::array<std::uint64_t, 2> guard{};
  std::array<std::uint8_t, Crypto::HMAC_BYTES> previous{};
};
struct PlantedFrame
{
  std::array<Piece, 3> message{};
  std::array<std::uint8_t, 16> planted{};
  std::array<std::uint64_t, 2> guard{};
  std::array<std::uint8_t, Crypto::HMAC_BYTES> previous{};
};

template <typename Frame> bool FrameExpand(Frame& _frame, Piece _key, Piece _info, std::span<std::uint8_t> _out) noexcept
{
  g_escape = &_frame;
  const HmacFunction hmac = g_hmac;
  Piece previousBytes;
  std::array<std::uint8_t, 1> counter{};
  while (!_out.empty())
  {
    ++counter[0];
    _frame.message = std::array<Piece, 3>{previousBytes, _info, counter};
    hmac(_key, _frame.message, _frame.previous);
    previousBytes = _frame.previous;
    const std::size_t takenBytes = std::min(_out.size(), _frame.previous.size());
    std::copy_n(_frame.previous.begin(), takenBytes, _out.begin());
    _out = _out.subspan(takenBytes);
  }
  Crypto::SecureWipeObject(_frame.previous);
  return true;
}

template <std::size_t SecretCount> struct DiagBuffers
{
  std::array<std::uint8_t, SecretCount> secret{};
  std::array<std::uint8_t, 200> output{};
  bool isDone = false;
};

template <std::size_t SecretCount, typename Run> SecretOperation MakeDiag(std::string _name, const Run& _run)
{
  auto buffers = std::make_shared<DiagBuffers<SecretCount>>();
  return {.name = std::move(_name),
          .secretBytes = SecretCount,
          .load = [buffers](std::span<const std::uint8_t> _secret) { std::ranges::copy(_secret, buffers->secret.begin()); },
          .run = [buffers, _run] { _run(*buffers); },
          .special = {}};
}

// The mean time of each secret, less the mean of them all, from samples taken in an order drawn at random.
std::string Levels(const SecretOperation& _operation, const std::vector<Bytes>& _secrets, RandomInputs& _inputs, bool _readsAll = true)
{
  struct Timed
  {
    double cycles = 0;
    std::size_t kind = 0;
  };
  constexpr std::size_t TIMED_MAX = 1'200'000;
  std::vector<Timed> samples;
  samples.reserve(TIMED_MAX);
  Bytes chosen(_operation.secretBytes);
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
  while (samples.size() < 1000 || (samples.size() < TIMED_MAX && std::chrono::steady_clock::now() < end))
  {
    const std::size_t kind = _inputs.Below(_secrets.size());
    if (_readsAll)
    {
      // Every secret is read for every byte, and none decides a branch or an address: only the bytes differ.
      for (std::size_t index = 0; index < chosen.size(); ++index)
      {
        std::uint32_t byte = 0;
        for (std::size_t other = 0; other < _secrets.size(); ++other)
        {
          const volatile std::uint32_t isChosen = other == kind ? 1u : 0u;
          byte |= _secrets[other][index] & (0u - isChosen);
        }
        chosen[index] = static_cast<std::uint8_t>(byte);
      }
    }
    else
    {
      std::ranges::copy(_secrets[kind], chosen.begin());
    }
    samples.push_back({.cycles = SampleOnce(_operation, chosen), .kind = kind});
  }
  std::vector<double> all;
  all.reserve(samples.size());
  for (const Timed& sample : samples)
  {
    all.push_back(sample.cycles);
  }
  const std::size_t kept = all.size() * 9 / 10;
  std::nth_element(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(kept), all.end());
  const double limit = all[kept];
  std::vector<double> sums(_secrets.size());
  std::vector<double> squares(_secrets.size());
  std::vector<double> counts(_secrets.size());
  double repeatedSum = 0;
  double repeatedCount = 0;
  std::size_t kindBefore = _secrets.size();
  for (const Timed& sample : samples)
  {
    if (sample.cycles < limit)
    {
      sums[sample.kind] += sample.cycles;
      squares[sample.kind] += sample.cycles * sample.cycles;
      counts[sample.kind] += 1;
      if (sample.kind == kindBefore)
      {
        repeatedSum += sample.cycles;
        repeatedCount += 1;
      }
    }
    kindBefore = sample.kind;
  }
  double meanOfAll = 0;
  double variance = 0;
  double count = 0;
  for (std::size_t kind = 0; kind < _secrets.size(); ++kind)
  {
    counts[kind] = std::max(counts[kind], 2.0);
    sums[kind] /= counts[kind];
    meanOfAll += sums[kind] / static_cast<double>(_secrets.size());
    variance += (squares[kind] / counts[kind] - sums[kind] * sums[kind]) / static_cast<double>(_secrets.size());
    count += counts[kind] / static_cast<double>(_secrets.size());
  }
  std::string text = std::format("LEVELS {:<14} mean {:6.0f} error {:4.1f} |", _operation.name, meanOfAll, std::sqrt(std::max(variance, 0.0) / count));
  for (std::size_t kind = 0; kind < _secrets.size(); ++kind)
  {
    text += std::format(" {:+6.1f}", sums[kind] - meanOfAll);
  }
  text += std::format(" | repeated {:+.1f}", repeatedSum / std::max(repeatedCount, 1.0) - meanOfAll);
  return text + "\n";
}

// Zeros over the stack below the caller, further down than the work reaches.
__declspec(noinline) void ScrubStack() noexcept
{
  volatile std::uint8_t area[16384];
  for (std::size_t index = 0; index < sizeof(area); ++index)
  {
    area[index] = 0;
  }
}

// A pattern over part of the stack below the caller, and zeros over the rest of the first 4096 bytes. `_from` and `_to`
// count bytes down from the top of the area.
std::uint64_t g_fillTop = 0;
__declspec(noinline) void FillStack(std::span<const std::uint8_t> _pattern, std::size_t _from, std::size_t _to) noexcept
{
  constexpr std::size_t AREA = 4096;
  volatile std::uint8_t area[AREA];
  for (std::size_t distance = 0; distance < AREA; ++distance)
  {
    const bool isInside = distance >= _from && distance < _to;
    area[AREA - 1 - distance] = isInside ? _pattern[distance % _pattern.size()] : static_cast<std::uint8_t>(0);
  }
  g_fillTop = reinterpret_cast<std::uint64_t>(&area[0]) + AREA;
}

using ExpandFunction = bool (*)(Piece, Piece, std::span<std::uint8_t>) noexcept;

// The library's code as an earlier build made it: the same instructions, at other addresses. The workflow says where.
struct OldCode
{
  HmacFunction hmac = nullptr;
  ExpandFunction expand = nullptr;
};

OldCode LoadOldCode()
{
  OldCode code;
#   if defined(_WIN32)
  wchar_t path[1024]{};
  wchar_t hmacText[64]{};
  wchar_t expandText[64]{};
  if (GetEnvironmentVariableW(L"NEURON_OLD_DLL", path, 1024) == 0 || GetEnvironmentVariableW(L"NEURON_OLD_HMAC", hmacText, 64) == 0 ||
      GetEnvironmentVariableW(L"NEURON_OLD_EXPAND", expandText, 64) == 0)
  {
    return code;
  }
  const HMODULE module = LoadLibraryW(path);
  if (module == nullptr)
  {
    return code;
  }
  const std::uint64_t base = reinterpret_cast<std::uint64_t>(module);
  code.hmac = reinterpret_cast<HmacFunction>(base + std::wcstoull(hmacText, nullptr, 16));
  code.expand = reinterpret_cast<ExpandFunction>(base + std::wcstoull(expandText, nullptr, 16));
#   else
  code.expand = &Crypto::HkdfExpand;
#   endif
  return code;
}

Bytes PointerAndLength(std::uint64_t _pointer, std::uint64_t _length)
{
  Bytes bytes(16);
  for (std::size_t index = 0; index < 8; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>((_pointer >> (8 * index)) & 0xFFu);
    bytes[8 + index] = static_cast<std::uint8_t>((_length >> (8 * index)) & 0xFFu);
  }
  return bytes;
}

// ---- END OF TEMPORARY DIAGNOSIS ----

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

  TEST_METHOD(DiagnoseLevels)
  {
    // The same keys in every process and on every machine: zeros, 0x5A, and six from a fixed seed.
    std::vector<Bytes> keys{Bytes(64), Bytes(64, 0x5A)};
    std::mt19937_64 fixedGenerator(20261223);
    for (int count = 0; count < 30; ++count)
    {
      Bytes key(64);
      for (std::uint8_t& byte : key)
      {
        byte = static_cast<std::uint8_t>(fixedGenerator() & 0xFFu);
      }
      keys.push_back(key);
    }
    static const std::array<std::uint8_t, 64> FIXED_KEY = [] {
      std::array<std::uint8_t, 64> key{};
      for (std::size_t index = 0; index < key.size(); ++index)
      {
        key[index] = static_cast<std::uint8_t>(index * 7 + 1);
      }
      return key;
    }();
    static const std::array<std::uint8_t, 1> ONE{1};

    static const OldCode old = LoadOldCode();
    std::vector<SecretOperation> operations;
    operations.push_back(MakeDiag<64>("expand200", [](auto& _b) { _b.isDone = Crypto::HkdfExpand(_b.secret, {}, _b.output); }));
    if (old.expand != nullptr)
    {
      // A known answer first: the old code is the code that is meant.
      std::array<std::uint8_t, 200> mine{};
      std::array<std::uint8_t, 200> theirs{};
      Assert::IsTrue(Crypto::HkdfExpand(FIXED_KEY, {}, mine));
      Assert::IsTrue(old.expand(FIXED_KEY, {}, theirs));
      Assert::IsTrue(mine == theirs, L"the old code is not HKDF");
      // What is done before the time is taken: the same work with another key that is always the same (Other) or with the
      // same key (Same), then zeros over the result's place (Clear) and over the stack the work uses (Scrub).
      // What is done between putting the key in place and taking the time: nothing, the same work with the same key
      // (Same), a wait that touches no memory (Wait), or the instruction that waits until every write has reached memory
      // (Drain).
      struct Before
      {
        bool same = false;       // the key is the secret, and the same work is done with it first
        bool fill = false;       // the secret goes over the stack, between `from` and `to`; the key is fixed
        std::size_t from = 0;
        std::size_t to = 0;
        bool fillOutput = false; // the secret goes over the result's place; the key is fixed
        bool zeroStack = false;  // zeros over the stack after everything else
        bool zeroOutput = false; // zeros over the result's place after everything else
        bool newCode = false;
      };
      const auto add = [&operations](std::string _name, Before _before)
      {
        auto buffers = std::make_shared<DiagBuffers<64>>();
        operations.push_back({.name = std::move(_name),
                              .secretBytes = 64,
                              .load =
                                [buffers, _before](std::span<const std::uint8_t> _secret)
                              {
                                if (_before.same)
                                {
                                  std::ranges::copy(_secret, buffers->secret.begin());
                                  buffers->isDone = _before.newCode ? Crypto::HkdfExpand(buffers->secret, {}, buffers->output)
                                                                    : old.expand(buffers->secret, {}, buffers->output);
                                }
                                else
                                {
                                  std::ranges::copy(FIXED_KEY, buffers->secret.begin());
                                }
                                if (_before.fillOutput)
                                {
                                  for (std::size_t index = 0; index < buffers->output.size(); ++index)
                                  {
                                    buffers->output[index] = _secret[index % _secret.size()];
                                  }
                                }
                                if (_before.zeroOutput)
                                {
                                  buffers->output.fill(0);
                                }
                                if (_before.fill)
                                {
                                  FillStack(_secret, _before.from, _before.to);
                                }
                                if (_before.zeroStack)
                                {
                                  FillStack(_secret, 0, 0);
                                }
                              },
                              .run =
                                [buffers, _before]
                              {
                                buffers->isDone = _before.newCode ? Crypto::HkdfExpand(buffers->secret, {}, buffers->output)
                                                                  : old.expand(buffers->secret, {}, buffers->output);
                              },
                              .special = {}});
      };
      add("old-same", {.same = true});
      add("same-zstack", {.same = true, .zeroStack = true});
      add("same-zout", {.same = true, .zeroOutput = true});
      add("same-zboth", {.same = true, .zeroStack = true, .zeroOutput = true});
      add("fixed-zero", {.zeroStack = true});
      add("fill-all", {.fill = true, .from = 0, .to = 4096});
      add("fill-0", {.fill = true, .from = 0, .to = 256});
      add("fill-256", {.fill = true, .from = 256, .to = 512});
      add("fill-512", {.fill = true, .from = 512, .to = 768});
      add("fill-768", {.fill = true, .from = 768, .to = 1024});
      add("fill-1024", {.fill = true, .from = 1024, .to = 1536});
      add("fill-out", {.fillOutput = true, .zeroStack = true});
      add("new-fill-all", {.fill = true, .from = 0, .to = 4096, .newCode = true});
      add("new-same", {.same = true, .newCode = true});
    }
    int local = 0;
    Logger::WriteMessage(std::format("PLACES stack {:#x} code {:#x} hkdf {:#x} old hkdf {:#x} old hmac {:#x}\n",
                                     reinterpret_cast<std::uint64_t>(&local), reinterpret_cast<std::uint64_t>(&PointerAndLength),
                                     reinterpret_cast<std::uint64_t>(static_cast<HmacFunction>(g_hmac)),
                                     reinterpret_cast<std::uint64_t>(old.expand), reinterpret_cast<std::uint64_t>(old.hmac))
                           .c_str());
    RandomInputs inputs;
    for (int round = 0; round < 2; ++round)
    {
      for (const SecretOperation& operation : operations)
      {
        Logger::WriteMessage(Levels(operation, keys, inputs).c_str());
      }
    Logger::WriteMessage(std::format("FILLTOP {:#x}\n", g_fillTop).c_str());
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
