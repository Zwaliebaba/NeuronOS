// Tools/SimulatedPlatform/Choices.h
//
// Every decision a simulation makes that a real platform would make by chance: which of two things happens first, how
// long a message takes, whether a datagram is lost, how much of an unflushed store survives (ADR-045). A run is a
// function of these answers and of the test, and of nothing else.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Neuron::SimulatedPlatform
{

inline constexpr std::uint32_t CERTAIN_PER_MILLION = 1'000'000;

/// 64-bit numbers from one seed, by the published SplitMix64 generator. For tests only: nothing about it is secret
/// (AGENTS.md R15).
class SeededNumbers
{
public:
  explicit SeededNumbers(std::uint64_t _seed) noexcept;

  [[nodiscard]] std::uint64_t Next() noexcept;

private:
  std::uint64_t m_state;
};

/// Where a simulation's decisions come from.
class Choices
{
public:
  virtual ~Choices();

  Choices(const Choices&) = delete;
  Choices& operator=(const Choices&) = delete;
  Choices(Choices&&) = delete;
  Choices& operator=(Choices&&) = delete;

  /// One of _count things, from 0. One thing is no decision, and 0 is its answer.
  [[nodiscard]] virtual std::uint64_t Pick(std::uint64_t _count) noexcept = 0;

  /// Whether something happens that does so this many times in a million.
  [[nodiscard]] virtual bool Happens(std::uint32_t _perMillion) noexcept = 0;

  /// A number from _first to _last, both included.
  [[nodiscard]] virtual std::uint64_t Between(std::uint64_t _first, std::uint64_t _last) noexcept = 0;

  /// What a simulated process's own random bytes are made from.
  [[nodiscard]] virtual std::uint64_t Seed() const noexcept = 0;

protected:
  Choices() = default;
};

/// Decisions drawn from one seed: the same seed gives the same run.
class SeededChoices final : public Choices
{
public:
  explicit SeededChoices(std::uint64_t _seed) noexcept;

  [[nodiscard]] std::uint64_t Pick(std::uint64_t _count) noexcept override;
  [[nodiscard]] bool Happens(std::uint32_t _perMillion) noexcept override;
  [[nodiscard]] std::uint64_t Between(std::uint64_t _first, std::uint64_t _last) noexcept override;
  [[nodiscard]] std::uint64_t Seed() const noexcept override;

private:
  std::uint64_t m_seed;
  SeededNumbers m_numbers;
};

/// Decisions taken every way there is, one run after another, up to a bound on how many are explored in one run:
///
///   ExploredChoices choices(8);
///   do
///   {
///     Simulation simulation(choices);
///     ...
///   } while (choices.NextRun());
///
/// Something that may happen is tried both ways, however unlikely it is, and a number is tried at both ends of its
/// range and not between them. Decisions after the bound take their first answer, and Truncated says that there were some.
class ExploredChoices final : public Choices
{
public:
  explicit ExploredChoices(std::size_t _decisionCountMax) noexcept;

  [[nodiscard]] std::uint64_t Pick(std::uint64_t _count) noexcept override;
  [[nodiscard]] bool Happens(std::uint32_t _perMillion) noexcept override;
  [[nodiscard]] std::uint64_t Between(std::uint64_t _first, std::uint64_t _last) noexcept override;
  [[nodiscard]] std::uint64_t Seed() const noexcept override;

  /// Goes on to the next run, or says that every run has been made.
  [[nodiscard]] bool NextRun() noexcept;

  [[nodiscard]] std::uint64_t RunCount() const noexcept;

  /// Whether any run so far had more decisions than the bound, so that not every way was tried.
  [[nodiscard]] bool Truncated() const noexcept;

  /// Whether any run so far was asked something else than the run it repeats the start of. The code under test then
  /// depends on something outside the simulation, and its runs show nothing.
  [[nodiscard]] bool Diverged() const noexcept;

private:
  struct Decision
  {
    std::uint64_t answer;
    std::uint64_t count;
  };

  std::size_t m_decisionCountMax;
  std::vector<Decision> m_decisions;
  std::size_t m_next = 0;
  std::uint64_t m_runCount = 1;
  bool m_truncated = false;
  bool m_diverged = false;
};

} // namespace Neuron::SimulatedPlatform
