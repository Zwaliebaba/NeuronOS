// Tests/SessionTests/SimulatedLink.h
//
// Two or more endpoints with a network between them that a test decides everything about, and the part of a network gate
// that the session relies on: it answers a knock with a cookie, checks the cookie of a hello, and passes a handshake
// message on when all its pieces are there. Time stands still but for Run, and one seed gives one run.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/SessionContent.h"
#include "Session/Endpoint.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::SessionTests
{

inline constexpr std::uint64_t MILLISECOND = 1'000'000;
inline constexpr std::uint64_t SECOND = 1'000 * MILLISECOND;
inline constexpr std::uint64_t ONE_WAY_NANOSECONDS = 10 * MILLISECOND;

using Bytes = std::vector<std::uint8_t>;

[[nodiscard]] inline Crypto::Hash256 DeviceName(std::uint8_t _machine)
{
  Crypto::Hash256 name{};
  name.fill(static_cast<std::uint8_t>(_machine + 1));
  return name;
}

[[nodiscard]] inline Encoding::PeerAddress AddressOf(std::uint8_t _machine)
{
  Encoding::PeerAddress address;
  address.ipv6[15] = static_cast<std::uint8_t>(_machine + 1);
  address.portNumber = 4000;
  return address;
}

/// SplitMix64: one seed gives one row of numbers.
class SeededNumbers
{
public:
  explicit SeededNumbers(std::uint64_t _seed) noexcept
    : m_state(_seed)
  {
  }

  [[nodiscard]] std::uint64_t Next() noexcept
  {
    m_state += 0x9E3779B97F4A7C15u;
    std::uint64_t mixed = m_state;
    mixed = (mixed ^ (mixed >> 30u)) * 0xBF58476D1CE4E5B9u;
    mixed = (mixed ^ (mixed >> 27u)) * 0x94D049BB133111EBu;
    return mixed ^ (mixed >> 31u);
  }

private:
  std::uint64_t m_state;
};

class SeededRandomness : public Session::Randomness
{
public:
  explicit SeededRandomness(std::uint64_t _seed) noexcept
    : m_numbers(_seed)
  {
  }

  [[nodiscard]] bool Fill(std::span<std::uint8_t> _outBytes) noexcept override
  {
    for (std::uint8_t& byte : _outBytes)
    {
      byte = static_cast<std::uint8_t>(m_numbers.Next() & 0xFFu);
    }
    return !isBroken;
  }

  bool isBroken = false;

private:
  SeededNumbers m_numbers;
};

/// What the network does with one datagram: when each copy of it arrives, counted from when it was sent.
using Fate = std::vector<std::uint64_t>;

struct Machine
{
  explicit Machine(std::uint8_t _index, std::uint64_t _seed)
    : randomness(_seed),
      endpoint(std::make_unique<Session::Endpoint>(DeviceName(_index), randomness))
  {
  }

  SeededRandomness randomness;
  std::unique_ptr<Session::Endpoint> endpoint;
  std::map<Session::RequestId, Session::RequestEnded> ended;
  std::map<Session::RequestId, std::uint64_t> endedAt;
  std::map<Session::RequestId, bool> reached;
  std::vector<Session::RequestArrived> arrived;
  std::map<std::tuple<std::uint16_t, Encoding::ConnectionId, std::size_t>, std::map<std::uint8_t, Bytes>> pieces;
  std::uint8_t cookieFill = 0xC0;
  bool isOff = false;
};

class SimulatedLink
{
public:
  explicit SimulatedLink(std::uint8_t _machineCount = 2, std::uint64_t _seed = 1)
    : fateOf([](std::uint8_t, std::uint8_t, const Bytes&) { return Fate{ONE_WAY_NANOSECONDS}; }),
      onArrived([](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
                { _link.AnswerWithTheSame(_machine, _request); }),
      m_seed(_seed)
  {
    for (std::uint8_t index = 0; index < _machineCount; ++index)
    {
      machines.push_back(std::make_unique<Machine>(index, _seed + std::uint64_t{index} * 1000));
    }
    for (const auto& machine : machines)
    {
      machine->endpoint->SetPeers(EveryDevice());
    }
  }

  [[nodiscard]] std::vector<Crypto::Hash256> EveryDevice() const
  {
    std::vector<Crypto::Hash256> devices(machines.size());
    for (std::size_t index = 0; index < devices.size(); ++index)
    {
      devices[index] = DeviceName(static_cast<std::uint8_t>(index));
    }
    return devices;
  }

  [[nodiscard]] Session::Endpoint& At(std::uint8_t _machine)
  {
    return *machines[_machine]->endpoint;
  }

  /// Asks, and fails the test when the request is not taken.
  Session::RequestId Ask(std::uint8_t _from, std::uint8_t _to, Bytes _request, std::uint64_t _timeLeftNanoseconds)
  {
    const auto id = At(_from).Ask(DeviceName(_to), AddressOf(_to), std::move(_request), now + _timeLeftNanoseconds, now);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(id.has_value(), L"the request was not taken");
    return *id;
  }

  void AnswerWithTheSame(std::uint8_t _machine, const Session::RequestArrived& _request)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(
      At(_machine).Answer(_request.exchange, Bytes(_request.request), now + 30 * SECOND), L"the answer was not taken");
  }

  /// A process that starts again: its session has forgotten everything.
  void Restart(std::uint8_t _machine)
  {
    ++m_restartCount;
    const auto ended = machines[_machine]->ended;
    machines[_machine] = std::make_unique<Machine>(_machine, m_seed + 1'000'000u * m_restartCount);
    machines[_machine]->ended = ended;
    At(_machine).SetPeers(EveryDevice());
  }

  void Run(std::uint64_t _nanoseconds)
  {
    RunUntil(now + _nanoseconds, [] { return false; });
  }

  /// Lets time pass until something holds, or the end comes.
  template <class Fn> void RunUntil(std::uint64_t _endNanoseconds, const Fn& _isDone)
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    while (true)
    {
      while (Settle())
      {
      }
      if (_isDone())
      {
        return;
      }
      std::uint64_t next = m_onTheWay.empty() ? UINT64_MAX : m_onTheWay.begin()->first.first;
      for (const auto& machine : machines)
      {
        const std::uint64_t wake = machine->endpoint->NextWakeNanoseconds();
        Assert::IsTrue(machine->isOff || wake > now, L"an endpoint that has just run wants to run again at once");
        next = machine->isOff ? next : std::min(next, wake);
      }
      if (next > _endNanoseconds)
      {
        now = std::max(now, _endNanoseconds);
        return;
      }
      now = std::max(now, next);
      while (!m_onTheWay.empty() && m_onTheWay.begin()->first.first <= now)
      {
        Travelling datagram = std::move(m_onTheWay.begin()->second);
        m_onTheWay.erase(m_onTheWay.begin());
        if (alter)
        {
          alter(datagram.bytes);
        }
        Deliver(datagram);
      }
    }
  }

  [[nodiscard]] const Session::RequestEnded* EndOf(std::uint8_t _machine, Session::RequestId _id) const
  {
    const auto entry = machines[_machine]->ended.find(_id);
    return entry != machines[_machine]->ended.end() ? &entry->second : nullptr;
  }

  std::vector<std::unique_ptr<Machine>> machines;
  std::uint64_t now = 1000 * SECOND;
  std::function<Fate(std::uint8_t, std::uint8_t, const Bytes&)> fateOf;
  std::function<void(SimulatedLink&, std::uint8_t, const Session::RequestArrived&)> onArrived;
  /// Changes a datagram on its way, when a test sets it.
  std::function<void(Bytes&)> alter;
  std::size_t sentCount = 0;
  std::size_t sentBytes = 0;
  /// The first byte of every piece of a request that a machine handed to its gate, whatever became of it.
  std::set<std::pair<std::uint8_t, std::uint8_t>> requestBytesSent;

private:
  struct Travelling
  {
    std::uint8_t from;
    std::uint8_t to;
    Bytes bytes;
  };

  /// One round of every endpoint and what it hands out. False when nothing came of it.
  bool Settle()
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    bool isBusy = false;
    for (std::size_t place = 0; place < machines.size(); ++place)
    {
      const auto index = static_cast<std::uint8_t>(place);
      Machine& machine = *machines[index];
      if (machine.isOff)
      {
        continue;
      }
      machine.endpoint->Advance(now);
      for (Session::OutgoingDatagram& datagram : machine.endpoint->TakeDatagrams())
      {
        isBusy = true;
        const auto to = static_cast<std::uint8_t>(datagram.address.ipv6[15] - 1);
        NoteRequestBytes(index, datagram.bytes);
        Travel(index, to, std::move(datagram.bytes));
      }
      for (Session::SessionEvent& event : machine.endpoint->TakeEvents())
      {
        isBusy = true;
        if (auto* ended = std::get_if<Session::RequestEnded>(&event); ended != nullptr)
        {
          Assert::IsFalse(machine.ended.contains(ended->id), L"a request ended twice");
          machine.endedAt[ended->id] = now;
          machine.ended.emplace(ended->id, std::move(*ended));
        }
        else if (const auto* reach = std::get_if<Session::ReachEnded>(&event); reach != nullptr)
        {
          Assert::IsTrue(machine.reached.emplace(reach->id, reach->isReached).second, L"a reach ended twice");
        }
        else if (auto* arrived = std::get_if<Session::RequestArrived>(&event); arrived != nullptr)
        {
          machine.arrived.push_back(*arrived);
          onArrived(*this, index, *arrived);
        }
      }
    }
    return isBusy;
  }

  void NoteRequestBytes(std::uint8_t _from, const Bytes& _bytes)
  {
    const auto datagram = Encoding::ReadDatagram(_bytes);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(datagram.has_value(), L"an endpoint sent what is no datagram");
    const auto* sealed = std::get_if<Encoding::SealedDatagram>(&*datagram);
    if (sealed == nullptr)
    {
      return;
    }
    const auto content = Encoding::ReadSessionContent(sealed->sealed.first(sealed->sealed.size() - Crypto::AEAD_TAG_BYTES));
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(content.has_value(), L"an endpoint sealed what can't be read");
    for (const Encoding::SessionItem& item : content->items)
    {
      const auto* piece = std::get_if<Encoding::MessagePiece>(&item);
      if (piece != nullptr && !piece->message.isAnswer)
      {
        requestBytesSent.emplace(_from, piece->bytes.front());
      }
    }
  }

  void Travel(std::uint8_t _from, std::uint8_t _to, Bytes&& _bytes)
  {
    ++sentCount;
    sentBytes += _bytes.size();
    for (const std::uint64_t delay : fateOf(_from, _to, _bytes))
    {
      m_onTheWay.emplace(std::pair{now + delay, m_order}, Travelling{.from = _from, .to = _to, .bytes = _bytes});
      ++m_order;
    }
  }

  void Deliver(const Travelling& _datagram)
  {
    if (_datagram.to >= machines.size() || machines[_datagram.to]->isOff)
    {
      return;
    }
    Machine& machine = *machines[_datagram.to];
    const auto read = Encoding::ReadDatagram(_datagram.bytes);
    if (!read)
    {
      return;
    }
    Encoding::Cookie cookie{};
    cookie.fill(machine.cookieFill);
    if (const auto* knock = std::get_if<Encoding::KnockDatagram>(&*read); knock != nullptr)
    {
      GiveCookie(_datagram, knock->starterId, cookie);
    }
    else if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&*read); hello != nullptr)
    {
      if (hello->cookie != cookie)
      {
        GiveCookie(_datagram, hello->starterId, cookie);
        return;
      }
      Collect(machine, _datagram, hello->starterId, hello->place, read->index());
    }
    else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&*read); reply != nullptr)
    {
      Collect(machine, _datagram, reply->answererId, reply->place, read->index());
    }
    else if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&*read); finish != nullptr)
    {
      Collect(machine, _datagram, finish->answererId, finish->place, read->index());
    }
    else
    {
      machine.endpoint->Receive(AddressOf(_datagram.from), std::vector<Bytes>{_datagram.bytes}, now);
    }
  }

  void GiveCookie(const Travelling& _asked, Encoding::ConnectionId _starterId, const Encoding::Cookie& _cookie)
  {
    auto bytes = Encoding::WriteDatagram(Encoding::CookieDatagram{.starterId = _starterId, .cookie = _cookie});
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(bytes.has_value());
    Travel(_asked.to, _asked.from, *std::move(bytes));
  }

  void Collect(Machine& _machine, const Travelling& _datagram, Encoding::ConnectionId _id, Encoding::PiecePlace _place, std::size_t _kind)
  {
    const std::tuple key{static_cast<std::uint16_t>(_datagram.from), _id, _kind};
    auto& pieces = _machine.pieces[key];
    pieces[_place.index] = _datagram.bytes;
    if (pieces.size() < _place.count)
    {
      return;
    }
    std::vector<Bytes> message;
    for (const auto& [index, bytes] : pieces)
    {
      message.push_back(bytes);
    }
    _machine.pieces.erase(key);
    _machine.endpoint->Receive(AddressOf(_datagram.from), message, now);
  }

  std::uint64_t m_seed;
  std::uint64_t m_restartCount = 0;
  std::uint64_t m_order = 0;
  std::map<std::pair<std::uint64_t, std::uint64_t>, Travelling> m_onTheWay; // by when it arrives, and then in order
};

} // namespace Neuron::SessionTests
