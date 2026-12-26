// Tools/OutsideMock/MockMachine.h
//
// A machine that is not yours, for tests: untrusted compute, or an outside system that books, pays and sends in its own
// memory (Design/Execution.md, "Egress"; ADR-093). It answers the messages such a machine is sent. A test tells it to
// fail in one of Design/Failure.md's ways or to lie, and sees what it really did.
//
// NOTHING HERE IS REAL. It opens no socket, reaches no provider and moves no money.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideMessages.h"
#include "Tools/OutsideMock/ConfinedRun.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::OutsideMock
{

/// What goes wrong with the next order. Of the first ones a test says whether the work was done all the same.
enum class Mishap : std::uint8_t
{
  None,
  AnswerLost,    // it says nothing
  NotConfirmed,  // the provider behind it did not say
  NeedsChecking, // it doesn't know itself
  Rejected,      // from here on nothing was done
  Busy,
  NotCommitted,
  Conflict,
  UnsupportedVersion
};

/// What it is dishonest about.
enum class Lie : std::uint8_t
{
  None,
  BrokenSignature,
  AnotherKey,        // signed by a key that is not the one written down
  AnotherName,       // it says it is another machine
  OldStatement,      // the last statement again, which was honest
  AnotherRegion,     // than the one written down
  AnotherComponent,  // it says it ran something else
  NoComponent,       // it gives a result and says nothing ran
  UncalledComponent, // it names a component where none was sent
  UnaskedAnswer,     // it says it answered the component for an interface it was not to answer for
  FalseResult,
  FalseOutcome,         // another outcome than the component's
  HiddenAnswers,        // it answered the component and doesn't say so
  FalseAnswers,         // it says it answered the component something else
  NotAnOutcomeOfIts,    // that you are waiting for an approval, which is not for it to say
  NeuronCoresDetail,    // a detail that is NeuronCore's own
  DoneAndDidNothing,    // of an effect
  NeverAndDidIt,        // to a lookup
  SpentMoreThanAllowed, // of an effect
  Gibberish
};

struct Deed
{
  std::size_t count = 0; // how often it was done
  std::uint64_t spentMicrocents = 0;
  std::vector<std::uint8_t> receipt;
  std::vector<Encoding::OrderField> fields;
};

class MockMachine
{
public:
  /// Signs a hash, as a SignatureRecord.
  using Sign = std::function<std::vector<std::uint8_t>(const Crypto::Hash256&)>;

  /// What it is, as whoever adds it is told. Its interface's promises are kept as they stand there.
  MockMachine(const Encoding::OutsideMachine& _entry, Sign&& _sign) noexcept;

  /// Answers a PeerRequest with a PeerAnswer, or says nothing.
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> Answer(std::span<const std::uint8_t> _request,
                                                                std::uint64_t _nowNanoseconds) noexcept;

  Mishap mishap = Mishap::None;
  bool isDoneAllTheSame = true; // where the mishap leaves that open
  Lie lie = Lie::None;
  Sign otherSign;                         // for Lie::AnotherKey
  std::uint64_t price = 0;                // of an effect, no more of it than the order allows
  std::vector<std::uint8_t> result{0x0C}; // what an order that no component computes is answered with
  std::map<Crypto::Hash256, std::function<ConfinedAnswer(const ConfinedCall&)>> hosts; // what it answers components, by interface

  /// What it really did, by intent.
  [[nodiscard]] const std::map<Crypto::Hash256, Deed>& Deeds() const noexcept;
  /// Every message that reached it, as it came.
  [[nodiscard]] const std::vector<std::vector<std::uint8_t>>& Received() const noexcept;

private:
  [[nodiscard]] Encoding::OutsideStatement Do(const Encoding::OutsideQuestion& _question, const Encoding::OutsideOrder& _order,
                                              std::uint64_t _nowNanoseconds) noexcept;
  void Run(const Encoding::OutsideOrder& _order, Encoding::OutsideStatement& _outStatement) const noexcept;
  void CauseEffect(const Encoding::OutsideIntent& _intent, const Encoding::OutsideOrder& _order, std::uint64_t _nowNanoseconds,
                   Encoding::OutsideStatement& _outStatement) noexcept;
  void LookUp(const Encoding::OutsideIntent& _intent, Encoding::OutsideStatement& _outStatement) noexcept;
  void Bend(Encoding::OutsideStatement& _statement) const noexcept;

  Encoding::OutsideMachine m_entry;
  Crypto::Hash256 m_name{};
  Sign m_sign;
  std::map<Crypto::Hash256, Deed> m_deeds;
  std::set<Crypto::Hash256> m_closed; // intents it said never happened, which it does no more
  std::vector<std::vector<std::uint8_t>> m_received;
  std::vector<std::uint8_t> m_lastStatement;
};

} // namespace Neuron::OutsideMock
