// Tests/SystemTests/AppTests.cpp
//
// An app of several components between two whole installations: it starts only if you published it and every one of its
// links matches (Design/BuildPlan.md, P32; ADR-096, ADR-097). The components are compiled by ncc, and every process runs
// the program that its own main runs.
#include "pch.h"
#include "PCode/Outcome.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include <array>
#include <cstdint>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

constexpr std::uint64_t CALLER_NANOSECONDS_MAX = 200 * SECOND;

/// The interface between the two halves of the merge object. It is fused: a call across it is one inside an instance.
constexpr std::string_view POSTER_HEADER = R"(#pragma once
#include <stdint.h>
#include "Nc/Nc.h"
struct NC_INTERFACE(NC_FUSED) Poster;
typedef struct Poster Poster;
NcResult PosterAdd(Poster* _poster, int64_t _amount, int64_t* _outValue) NC_WRITE;
NcResult PosterRead(Poster* _poster, int64_t* _outValue) NC_READ;
)";

/// The half that is called. It is handed nothing itself.
constexpr std::string_view FRONT_SOURCE = R"(#include <stdint.h>
#include "Poster/Poster.h"
#include "Tally/Tally.h"
NcResult TallyRecord(Tally* _tally, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outValue, uint32_t* _outIsOwed)
{
  (void)_tally;
  (void)_waitNanoseconds;
  *_outIsOwed = 0;
  return PosterAdd(NC_IMPORT(Poster), _amount, _outValue);
}
NcResult TallyRead(Tally* _tally, uint64_t _waitNanoseconds, int64_t* _outValue)
{
  (void)_tally;
  (void)_waitNanoseconds;
  return PosterRead(NC_IMPORT(Poster), _outValue);
}
)";

/// The half that holds the counter and the way to the ledger.
constexpr std::string_view POSTER_SOURCE = R"(#include <stdint.h>
#include "Ledger/Ledger.h"
#include "Nc/NcCounter.h"
#include "Poster/Poster.h"
NcResult PosterAdd(Poster* _poster, int64_t _amount, int64_t* _outValue)
{
  (void)_poster;
  NcResult result = NcCounterAdd(NC_IMPORT(NcCounter), _amount);
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }
  int64_t total = 0;
  result = LedgerPost(NC_IMPORT(Ledger), 2'000'000'000, _amount, &total);
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }
  return NcCounterRead(NC_IMPORT(NcCounter), _outValue);
}
NcResult PosterRead(Poster* _poster, int64_t* _outValue)
{
  (void)_poster;
  return NcCounterRead(NC_IMPORT(NcCounter), _outValue);
}
)";

[[nodiscard]] FixtureCore::FixtureState Build(std::span<const std::uint8_t> _merge, std::vector<std::span<const std::uint8_t>> _helpers,
                                              FixtureCore::AppFlaw _flaw)
{
  const DemonstratorComponents& components = Demonstrator();
  const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                .issuedAtSeconds = 1'800'000'000,
                                                .mergeComponent = _merge,
                                                .centralComponent = components.ledger,
                                                .callerComponent = components.caller,
                                                .helperComponents = std::move(_helpers),
                                                .flaw = _flaw});
  Assert::IsTrue(built.has_value(), L"the fixture must build");
  return built ? *built : FixtureCore::FixtureState{};
}

/// That no component of the app ran on either machine, and that the reason was said.
void RequireNothingRan(const FixtureCore::FixtureState& _fixture, PCode::Detail _reason)
{
  SimulatedPair pair(1, {}, _fixture);
  pair.LaunchBoth();
  pair.RequireSaid(Side::Edge,
                   std::format("program 1 did not run to its end: outcome {}, detail {}",
                               static_cast<std::uint32_t>(PCode::Outcome::Rejected), static_cast<std::uint32_t>(_reason)),
                   CALLER_NANOSECONDS_MAX);
  pair.Simulation().RunFor(10 * SECOND);
  for (const Side side : BOTH_SIDES)
  {
    if (pair.HasSaid(side, "caller: ") || pair.HasSaid(side, "tally: ") || pair.HasSaid(side, "ledger: "))
    {
      pair.Fail("a component of an app that may not start has run");
    }
    Assert::IsTrue(pair.WritesOf(side, _fixture.names.mergeObject).empty(), L"nothing was written to the merge object");
    Assert::IsTrue(pair.WritesOf(side, _fixture.names.centralObject).empty(), L"nothing was written to the central object");
  }
}

} // namespace

TEST_CLASS(AppTests)
{
public:
  TEST_METHOD(AnAppWithAFusedPairStartsAndServes)
  {
    const std::array front{WrittenSource{.name = "Apps/Poster/Poster.h", .text = POSTER_HEADER, .isCompiled = false},
                           WrittenSource{.name = "Apps/Front/Front.c", .text = FRONT_SOURCE}};
    const std::array poster{WrittenSource{.name = "Apps/Poster/Poster.h", .text = POSTER_HEADER, .isCompiled = false},
                            WrittenSource{.name = "Apps/Poster/Poster.c", .text = POSTER_SOURCE}};
    const std::vector<std::uint8_t> frontComponent = CompileApp("Front", front);
    const std::vector<std::uint8_t> posterComponent = CompileApp("Poster", poster);
    const FixtureCore::FixtureState fixture = Build(frontComponent, {posterComponent}, FixtureCore::AppFlaw::None);
    SimulatedPair pair(1, {}, fixture);
    pair.LaunchBoth();
    pair.RequireSaid(Side::Edge, "program 1 ended with status 0", CALLER_NANOSECONDS_MAX);
    Assert::IsTrue(pair.HasSaid(Side::Edge, "caller: record: done, the tally is 1"), L"the front answers what its helper counted");
    Assert::IsTrue(pair.HasSaid(Side::Center, "ledger: posted 1, total 1"), L"and its helper reached the ledger");
    Assert::IsTrue(pair.IsReconciled(), L"one write each");
  }

  TEST_METHOD(AnAppThatOnlyTheNodeSignedStartsNowhere)
  {
    RequireNothingRan(Build(Demonstrator().tally, {}, FixtureCore::AppFlaw::SignedByTheNode), PCode::Detail::NotPublished);
  }

  TEST_METHOD(AnAppWithALinkThatDoesNotMatchStartsNowhere)
  {
    RequireNothingRan(Build(Demonstrator().tally, {}, FixtureCore::AppFlaw::LinkToTheWrongExporter), PCode::Detail::LinkMismatch);
  }
};

} // namespace Neuron::SystemTests
