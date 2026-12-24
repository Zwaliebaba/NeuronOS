// Session/SessionEvent.h
//
// What a session hands to whoever owns it: requests that arrived, requests that ended, and datagrams to send.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "Session/PeerName.h"

#include <cstdint>
#include <variant>
#include <vector>

namespace Neuron::Session
{

/// A request this machine made. Never zero, and never given twice in one process's life.
using RequestId = std::uint64_t;

enum class RequestOutcome : std::uint8_t
{
  Answered,    // and here is the answer
  Unreachable, // no part of the request was ever sent (Design/Failure.md, "Outcomes")
  TimedOut     // a part of it was sent or all of it, and no answer came: whether it was carried out is unknown
};

/// Where the answer to a request that arrived has to go. It is worth nothing on another machine or after a restart.
struct Exchange
{
  Encoding::ConnectionId connection = 0;
  std::uint64_t number = 0;

  bool operator==(const Exchange&) const = default;
};

struct RequestArrived
{
  Exchange exchange;
  PeerName peer; // who asks, as far as the cipher proves it
  std::vector<std::uint8_t> request;
};

/// Every request ends in exactly one of these.
struct RequestEnded
{
  RequestId id = 0;
  RequestOutcome outcome = RequestOutcome::Unreachable;
  std::vector<std::uint8_t> answer; // of an answered request, and empty otherwise
};

/// Names one Reach, from the same row of numbers as the requests.
struct ReachEnded
{
  RequestId id = 0;
  bool isReached = false;
};

/// Where a machine was dialled, another one answered and showed who it is, as fully as the one asked for would have.
/// Told once for a dial. The dial goes on: whoever saw the hello could answer it, and the one asked for may still.
struct AnotherAnswered
{
  PeerName asked;
  PeerName shown;
  Encoding::PeerAddress address;
};

using SessionEvent = std::variant<RequestArrived, RequestEnded, ReachEnded, AnotherAnswered>;

struct OutgoingDatagram
{
  Encoding::PeerAddress address;
  std::vector<std::uint8_t> bytes;
};

} // namespace Neuron::Session
