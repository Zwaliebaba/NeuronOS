// BrokerCore/NodeReader.cpp
#include "pch.h"
#include "BrokerCore/NodeReader.h"
#include "BrokerCore/BackupEgress.h"
#include "Encoding/PeerMessages.h"

#include "Crypto/HashKind.h"

#include <algorithm>
#include <expected>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

NodeReader::NodeReader(Platform::Port& _port, PeerSessions& _sessions, Encoding::RecoveryNode _node) noexcept
  : m_port(_port),
    m_sessions(_sessions),
    m_node(std::move(_node)),
    m_name(Encoding::NameOf(m_node.node.keys).value_or(Crypto::Hash256{}))
{
}

const Encoding::RecoveryNode& NodeReader::Node() const noexcept
{
  return m_node;
}

bool NodeReader::IsReached() const noexcept
{
  return m_isReached;
}

void NodeReader::Ask(const Encoding::NodeRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  if (m_isShown)
  {
    Send(_request, std::move(_onAnswer));
    return;
  }
  Send(m_node.permit,
       [this, request = _request, onAnswer = std::move(_onAnswer)](std::optional<Encoding::NodeAnswer>&& _answer) mutable
       {
         const auto* taken = _answer ? std::get_if<Encoding::NodePermitAnswer>(&*_answer) : nullptr;
         if (taken == nullptr || taken->status != Encoding::NodeStatus::Done)
         {
           onAnswer(std::nullopt);
           return;
         }
         m_isShown = true;
         Send(request, std::move(onAnswer));
       });
}

void NodeReader::Send(const Encoding::NodeRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  auto bytes =
    MayLeaveForRestore(_request)
      ? Encoding::WriteNodeRequest(_request)
      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Contradiction));
  auto record = bytes ? Encoding::WritePeerRequest(Encoding::PeerBackup{.request = std::move(*bytes)})
                      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
  // The callback is shared, so that it is still here to be told when the request was not taken.
  const auto onAnswer = std::make_shared<OnAnswer>(std::move(_onAnswer));
  const bool isAsked =
    record && m_sessions.AskMachine(
                m_name, std::move(*record), m_port.MonotonicNanoseconds() + NODE_READ_NANOSECONDS,
                [this, alive = std::weak_ptr<bool>(m_alive), onAnswer](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                {
                  if (alive.expired())
                  {
                    return;
                  }
                  const auto answer =
                    _outcome == Session::RequestOutcome::Answered
                      ? Encoding::ReadPeerAnswer(_bytes)
                      : std::expected<Encoding::PeerAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                  const auto* backup = answer ? std::get_if<Encoding::PeerBackupAnswer>(&*answer) : nullptr;
                  auto told =
                    backup != nullptr
                      ? Encoding::ReadNodeAnswer(backup->answer)
                      : std::expected<Encoding::NodeAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                  m_isReached = told.has_value();
                  if (!told)
                  {
                    // The connection may be gone, and with it what the node knew of the permission.
                    m_isShown = false;
                    (*onAnswer)(std::nullopt);
                    return;
                  }
                  (*onAnswer)(std::move(*told));
                });
  if (!isAsked)
  {
    m_isReached = false;
    m_isShown = false;
    (*onAnswer)(std::nullopt);
  }
}

void NodeReader::ReadItem(const Encoding::NodeItemName& _item, OnItem&& _onItem) noexcept
{
  ReadPiece(_item, {}, std::move(_onItem));
}

void NodeReader::ReadPiece(const Encoding::NodeItemName& _item, std::vector<std::uint8_t>&& _read, OnItem&& _onItem) noexcept
{
  const auto offsetBytes = static_cast<std::uint32_t>(_read.size());
  Ask(Encoding::NodeGet{.item = _item, .offsetBytes = offsetBytes},
      [this, _item, read = std::move(_read), onItem = std::move(_onItem)](std::optional<Encoding::NodeAnswer>&& _answer) mutable
      {
        const auto* got = _answer ? std::get_if<Encoding::NodeGetAnswer>(&*_answer) : nullptr;
        if (got == nullptr || got->status == Encoding::NodeStatus::Busy)
        {
          onItem(Read::NoAnswer, {});
          return;
        }
        // A piece is as large as a piece is, but for the last: so the next begins where the node takes a question.
        const std::size_t leftBytes = got->itemBytes > read.size() ? got->itemBytes - read.size() : 0;
        const bool isPiece = got->status == Encoding::NodeStatus::Done && got->itemBytes <= Encoding::NODE_ITEM_BYTES_MAX &&
                             !got->bytes.empty() && got->bytes.size() == std::min(leftBytes, Encoding::NODE_PIECE_BYTES_MAX);
        if (!isPiece)
        {
          onItem(Read::Missing, {});
          return;
        }
        read.insert(read.end(), got->bytes.begin(), got->bytes.end());
        if (read.size() < got->itemBytes)
        {
          ReadPiece(_item, std::move(read), std::move(onItem));
          return;
        }
        if (Encoding::NameOfNodeItem(_item.kind, read) != _item.name)
        {
          onItem(Read::Missing, {}); // a node that changed what it keeps has lost it
          return;
        }
        onItem(Read::Whole, std::move(read));
      });
}

void NodeReader::List(Encoding::NodeItemKind _kind, std::size_t _namesMax,
                      std::function<void(std::optional<std::vector<Crypto::Hash256>>&&)>&& _onListed) noexcept
{
  ListMore(_kind, _namesMax, {}, std::move(_onListed));
}

void NodeReader::ListMore(Encoding::NodeItemKind _kind, std::size_t _namesMax, std::vector<Crypto::Hash256>&& _names,
                          std::function<void(std::optional<std::vector<Crypto::Hash256>>&&)>&& _onListed) noexcept
{
  const std::optional<Crypto::Hash256> after = _names.empty() ? std::nullopt : std::optional(_names.back());
  Ask(Encoding::NodeList{.kind = _kind, .after = after},
      [this, _kind, _namesMax, after, names = std::move(_names),
       onListed = std::move(_onListed)](std::optional<Encoding::NodeAnswer>&& _answer) mutable
      {
        const auto* listed = _answer ? std::get_if<Encoding::NodeListAnswer>(&*_answer) : nullptr;
        // The names ascend, so a node that says the same ones again can't keep this going.
        const bool isInOrder =
          listed != nullptr && std::ranges::is_sorted(listed->names) && (listed->names.empty() || !after || *after < listed->names.front());
        if (listed == nullptr || listed->status != Encoding::NodeStatus::Done || !isInOrder || (listed->names.empty() && !listed->isLast))
        {
          onListed(std::nullopt);
          return;
        }
        for (const Crypto::Hash256& name : listed->names)
        {
          if (names.size() < _namesMax)
          {
            names.push_back(name);
          }
        }
        if (listed->isLast || names.size() >= _namesMax)
        {
          onListed(std::move(names));
          return;
        }
        ListMore(_kind, _namesMax, std::move(names), std::move(onListed));
      });
}

void NodeReader::ReadLog(std::size_t _eventsMax, std::size_t _bytesMax,
                         std::function<void(std::optional<std::vector<Encoding::SignedRecord>>&&)>&& _onRead) noexcept
{
  ReadLogMore(_eventsMax, _bytesMax, 0, 4, {}, std::move(_onRead));
}

void NodeReader::ReadLogMore(std::size_t _eventsMax, std::size_t _bytesMax, std::size_t _bytes, std::uint32_t _restartsLeft,
                             std::vector<Encoding::SignedRecord>&& _events,
                             std::function<void(std::optional<std::vector<Encoding::SignedRecord>>&&)>&& _onRead) noexcept
{
  const std::optional<Crypto::Hash256> after =
    _events.empty() ? std::nullopt : std::optional(Crypto::HashOf(Crypto::HashKind::KeyEvent, _events.back().record));
  Ask(Encoding::NodeLogRead{.after = after},
      [this, _eventsMax, _bytesMax, _bytes, _restartsLeft, events = std::move(_events),
       onRead = std::move(_onRead)](std::optional<Encoding::NodeAnswer>&& _answer) mutable
      {
        const auto* read = _answer ? std::get_if<Encoding::NodeLogReadAnswer>(&*_answer) : nullptr;
        if (read != nullptr && read->status == Encoding::NodeStatus::NotThere && _restartsLeft != 0)
        {
          // The node dropped the event this went on after: from the beginning.
          ReadLogMore(_eventsMax, _bytesMax, 0, _restartsLeft - 1, {}, std::move(onRead));
          return;
        }
        if (read == nullptr || read->status != Encoding::NodeStatus::Done || (read->events.empty() && !read->isLast))
        {
          onRead(std::nullopt);
          return;
        }
        std::size_t bytes = _bytes;
        for (const Encoding::SignedRecord& event : read->events)
        {
          bytes += event.record.size() + event.signatures.size();
          if (events.size() == _eventsMax || bytes > _bytesMax)
          {
            onRead(std::nullopt); // more than a device's log holds: not a log this machine can become a device of
            return;
          }
          events.push_back(event);
        }
        if (read->isLast)
        {
          onRead(std::move(events));
          return;
        }
        ReadLogMore(_eventsMax, _bytesMax, bytes, _restartsLeft, std::move(events), std::move(onRead));
      });
}

} // namespace Neuron::BrokerCore
