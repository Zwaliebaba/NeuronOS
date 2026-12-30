// BrokerCore/Committer.h
//
// The one place where a number of this device's signing chain is given out (Design/Identity.md, "Device lifecycle";
// ADR-050). Commits are made strictly one after another: the next one is built only once the store has said that the last
// one is durable, or that it was refused. So a number is durable with its item before anything that carries it leaves,
// none is used twice, and none is lost.
//
// Where it can't be known what became of a commit, no further number may be given. The broker then ends, and learns from
// the store, when it starts again, where its chain stands.
#pragma once

#include "BrokerCore/ChainBook.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/Signer.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/SigningChain.h"
#include "PCode/Outcome.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// What one commit holds, and the item that takes the number, if one does: its kind, which is in its link, and its name.
/// The kind is the kind of the record that the plan's writer made, never one that a caller said (ADR-129).
struct CommitPlan
{
  std::vector<Encoding::CommitEntry> entries;
  std::optional<Encoding::LinkedItem> item;
};

struct CommitEnd
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  Encoding::CommitRefusal refusal;
};

class Committer
{
public:
  /// Makes the entries for the place the commit gets. None when it is no longer wanted: it has then told whoever waited
  /// for it, and no number is used.
  using Build = std::function<std::optional<CommitPlan>(const Encoding::ChainPlace&)>;
  using OnCommitted = std::function<void(CommitEnd&&)>;

  /// The chain book holds this device's chain already. What is passed outlives the committer. Without a signer, which
  /// is a locked device (ADR-144), a commit whose plan has an item for the chain is refused, and every other is made.
  Committer(Neighbor& _store, const Crypto::Hash256& _device, const Signer* _signer, ChainBook& _chains) noexcept;

  void Commit(Build&& _build, OnCommitted&& _onCommitted) noexcept;

  /// Starts the next commit, if none is under way.
  void Turn() noexcept;

  /// Something waits that Turn would start.
  [[nodiscard]] bool IsDue() const noexcept;
  /// It is unknown where this device's chain ends, and the broker has to end.
  [[nodiscard]] bool IsLost() const noexcept;
  /// Something the broker acts on already could not be made durable. It ends as it does when a commit is lost, and
  /// starts again with what the store holds.
  void GiveUp() noexcept;
  /// Whatever it served is over while the broker goes on (ADR-144: the lock of a locked device was opened). What
  /// waits is not made, and neither is what is asked from now on: each is told that it needs checking. The commit
  /// that is under way is told what the store says of it.
  void End() noexcept;

private:
  struct Waiting
  {
    Build build;
    OnCommitted onCommitted;
  };

  void Settle(CallResult&& _result, const std::optional<Encoding::ItemLink>& _link, const OnCommitted& _onCommitted) noexcept;

  Neighbor& m_store;
  Crypto::Hash256 m_device{};
  const Signer* m_signer; // none at a locked device, which commits nothing that takes a place on its chain
  ChainBook& m_chains;
  Encoding::ItemLink m_end;
  std::deque<Waiting> m_waiting;
  bool m_isUnderWay = false;
  bool m_isLost = false;
  bool m_hasEnded = false;
};

} // namespace Neuron::BrokerCore
