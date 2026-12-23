// BrokerCore/NodeReader.h
//
// How a machine reads at a storage node it is no served machine of (ADR-082, "Who may read once every device is
// lost"; ADR-083). It shows the permission a root key signed, once for each connection, and then asks. A node says
// nothing to a machine whose permission it does not take: it ends the connection, and the question ends unanswered.
//
// What may be asked is BrokerCore/BackupEgress.h's to say (MayLeaveForRestore), and Ask is the only place here that
// hands a request to a session.
#pragma once

#include "BrokerCore/PeerSessions.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/RecoveryNote.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <cstddef>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// What one question to a node has.
inline constexpr std::uint64_t NODE_READ_NANOSECONDS = std::uint64_t{30} * NANOSECONDS_PER_SECOND;

class NodeReader
{
public:
  /// The answer, or nothing where the node did not answer or answered what does not read.
  using OnAnswer = std::function<void(std::optional<Encoding::NodeAnswer>&&)>;

  /// The port and the sessions outlive this. The sessions have to know the node by its keys.
  NodeReader(Platform::Port& _port, PeerSessions& _sessions, Encoding::RecoveryNode _node) noexcept;

  NodeReader(const NodeReader&) = delete;
  NodeReader& operator=(const NodeReader&) = delete;

  void Ask(const Encoding::NodeRequest& _request, OnAnswer&& _onAnswer) noexcept;

  /// How the reading of one item ended.
  enum class Read : std::uint8_t
  {
    Whole,   // every byte, and they are what the name says
    Missing, // the node says it is not there, or what it gave is not what the name says
    NoAnswer // the node did not answer: asked again later
  };
  using OnItem = std::function<void(Read, std::vector<std::uint8_t>&&)>;
  /// An item of at most NODE_ITEM_BYTES_MAX, piece by piece, held against its name.
  void ReadItem(const Encoding::NodeItemName& _item, OnItem&& _onItem) noexcept;
  /// The names of all items of a kind, at most `_namesMax`, or nothing where the node did not answer to the end.
  void List(Encoding::NodeItemKind _kind, std::size_t _namesMax,
            std::function<void(std::optional<std::vector<Crypto::Hash256>>&&)>&& _onListed) noexcept;
  /// The holding's key events, at most `_eventsMax` and `_bytesMax`, or nothing.
  void ReadLog(std::size_t _eventsMax, std::size_t _bytesMax,
               std::function<void(std::optional<std::vector<Encoding::SignedRecord>>&&)>&& _onRead) noexcept;
  [[nodiscard]] const Encoding::RecoveryNode& Node() const noexcept;
  /// Whether the last question was answered.
  [[nodiscard]] bool IsReached() const noexcept;

private:
  void Send(const Encoding::NodeRequest& _request, OnAnswer&& _onAnswer) noexcept;
  void ReadPiece(const Encoding::NodeItemName& _item, std::vector<std::uint8_t>&& _read, OnItem&& _onItem) noexcept;
  void ListMore(Encoding::NodeItemKind _kind, std::size_t _namesMax, std::vector<Crypto::Hash256>&& _names,
                std::function<void(std::optional<std::vector<Crypto::Hash256>>&&)>&& _onListed) noexcept;
  void ReadLogMore(std::size_t _eventsMax, std::size_t _bytesMax, std::size_t _bytes, std::uint32_t _restartsLeft,
                   std::vector<Encoding::SignedRecord>&& _events,
                   std::function<void(std::optional<std::vector<Encoding::SignedRecord>>&&)>&& _onRead) noexcept;

  Platform::Port& m_port;
  PeerSessions& m_sessions;
  Encoding::RecoveryNode m_node;
  Crypto::Hash256 m_name{};
  bool m_isShown = false; // the permission was taken on the connection that stands, as far as this end knows
  bool m_isReached = false;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true); // so that an answer after this is gone finds nobody
};

} // namespace Neuron::BrokerCore
