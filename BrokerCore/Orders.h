// BrokerCore/Orders.h
//
// The writes of objects whose order an heir decides, as the object store holds them (ADR-077). The order of such an
// object is judged over all of its writes at once (Rules/DecidedOrder.h), so they are read from the store and kept
// here while they are of use.
//
// A check asks for the order it needs and may find that it is not here, or was read before the check began. It then
// says so and does nothing else, the store is asked for what it has taken since, and the check is made again from the
// start (BrokerCore/CheckRunner.h).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Rules/DecidedOrder.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

/// The writes kept over all objects (AGENTS.md R16). The orders of other objects are dropped when there would be more,
/// and read again when they are asked for. One object with more writes than Rules::ORDER_ENTRY_CEILING is not judged.
inline constexpr std::size_t ORDER_WRITES_MAX = Rules::ORDER_ENTRY_CEILING;

/// What is kept of one write.
struct OrderWrite
{
  Crypto::Hash256 name{};
  /// The one change it follows, all zero where that is the creation. A write that follows several or none has no place
  /// in an order.
  std::optional<Crypto::Hash256> follows;
  Encoding::SigningDevice signer;
  Encoding::ChainPlace place;
  Encoding::LogPosition position;
};

struct HeldOrder
{
  std::vector<OrderWrite> writes; // as the store took them
  std::uint64_t readCount = 0;    // how many of the store's were read for them
  bool isTooLong = false;

  /// What the rules make of them. It holds for one pass (Orders::BeginPass).
  std::uint64_t judgedInPass = 0;
  Rules::OrderJudgment judgment;
  std::map<Crypto::Hash256, Rules::EntryStanding> standings;

  /// The head this broker told the store last.
  std::optional<Crypto::Hash256> statedHead;

  std::uint64_t readAt = 0;
};

class Orders
{
public:
  /// The order of an object, read no earlier than the check began that is being made, or none: then it is noted for
  /// TakeMissing. Outside a check whatever is held will do.
  [[nodiscard]] HeldOrder* Find(const Crypto::Hash256& _object) noexcept;

  /// The objects that were asked for, each once with how many of its writes are here. They are forgotten with it.
  [[nodiscard]] std::vector<std::pair<Crypto::Hash256, std::uint64_t>> TakeMissing() noexcept;

  /// Takes what the store answered for an object from `_start` on. Returns from where to read on, or none when that was
  /// all. A store that holds fewer than were read has been replaced, and all is read again.
  [[nodiscard]] std::optional<std::uint64_t> Take(const Crypto::Hash256& _object, std::uint64_t _start,
                                                  const Encoding::WritesRead& _read) noexcept;
  /// The store has no such object, or did not answer: it has no writes, as far as this check goes.
  void TakeNone(const Crypto::Hash256& _object) noexcept;

  /// A check begins: what was read before now is too old for it. The number says when.
  [[nodiscard]] std::uint64_t BeginCheck() noexcept;
  /// The check that began at `_beganAt` is being made, or none is (zero).
  void SetCheck(std::uint64_t _beganAt) noexcept;
  /// What was judged before now is judged again: the log, the chains or the certificates may be others.
  void BeginPass() noexcept;
  [[nodiscard]] std::uint64_t Pass() const noexcept;

  /// This device has written to the object, so what is here is short of it.
  void Outdate(const Crypto::Hash256& _object) noexcept;

private:
  void MakeRoom(const Crypto::Hash256& _object) noexcept;

  std::map<Crypto::Hash256, HeldOrder> m_orders;
  std::map<Crypto::Hash256, std::uint64_t> m_missing;
  std::size_t m_writeCount = 0;
  std::uint64_t m_now = 0;
  std::uint64_t m_checkBeganAt = 0;
  std::uint64_t m_pass = 1;
};

} // namespace Neuron::BrokerCore
