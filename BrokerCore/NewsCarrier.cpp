// BrokerCore/NewsCarrier.cpp
#include "pch.h"
#include "BrokerCore/NewsCarrier.h"

#include "BrokerCore/LiftCarrier.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/KeyEvent.h"

#include <algorithm>
#include <expected>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint64_t SECOND = 1'000'000'000;
constexpr std::uint64_t MESSAGE_NANOSECONDS = 30 * SECOND;
constexpr std::uint64_t PAGE_NANOSECONDS = 30 * SECOND;
constexpr std::uint32_t PAGE_BYTES_MAX = std::uint32_t{8} * 1024 * 1024;
/// How many pages of its credentials a store is asked for one telling. A store with more tells no suspension by itself.
constexpr std::size_t PAGES_MAX = 1024;

[[nodiscard]] Crypto::Hash256 NameOf(const Encoding::SignedRecord& _event) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

} // namespace

NewsMessages NewsMessagesOf(std::span<const Encoding::SignedRecord> _log, std::span<const Crypto::Hash256> _news) noexcept
{
  NewsMessages messages;
  // A removal goes with what it rests on, as a lift does. A suspension is left out of those, and what it rests on is
  // sent in its place: the events that added its signer and the device.
  std::vector<Crypto::Hash256> sent;
  for (const Encoding::SignedRecord& event : _log)
  {
    if (std::ranges::find(_news, NameOf(event)) == _news.end())
    {
      continue;
    }
    const auto read = Encoding::ReadKeyEvent(event.record);
    if (!read)
    {
      continue;
    }
    if (const auto* suspension = std::get_if<Encoding::SuspendDevice>(&read->body))
    {
      messages.suspensions.push_back(event);
      messages.certificates.push_back(suspension->signer.certificate);
      const std::vector<Crypto::Hash256> rested = Encoding::WhatItRestsOn(*read);
      sent.insert(sent.end(), rested.begin(), rested.end());
    }
    else
    {
      sent.push_back(NameOf(event));
    }
  }
  messages.events = LiftMessages(_log, sent);
  return messages;
}

struct NewsCarrier::Telling
{
  Crypto::Hash256 device{};
  NewsMessages messages;
  std::vector<Encoding::SignedRecord> certificates; // as they were found, for the suspensions in their order
  std::size_t pageCount = 0;
};

NewsCarrier::NewsCarrier(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void NewsCarrier::Find() noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  std::map<Crypto::Hash256, Awaited> awaited;
  std::vector<Crypto::Hash256> names;
  // A device that only reads tells nobody anything (ADR-083).
  for (const Crypto::Hash256& device : identity.isReadOnly ? std::vector<Crypto::Hash256>{} : identity.log.DevicesWithNews())
  {
    if (device == identity.Self())
    {
      continue;
    }
    const auto before = m_devices.find(device);
    awaited.emplace(device, before != m_devices.end() ? before->second : Awaited{});
    names.push_back(device);
  }
  m_devices = std::move(awaited);
  m_parts.sessions.SetAwaitingNews(names);
}

void NewsCarrier::Turn() noexcept
{
  if (!m_hasLooked || m_revision != m_parts.identity.log.Revision())
  {
    m_hasLooked = true;
    m_revision = m_parts.identity.log.Revision();
    Find();
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  for (auto& [device, awaited] : m_devices)
  {
    if (awaited.isBusy || !m_parts.sessions.IsThereForNews(device))
    {
      continue;
    }
    if (now < awaited.notBeforeNanoseconds)
    {
      // It was told a moment ago. Coming again and again gets it nothing, and costs this end a handshake each time.
      m_parts.sessions.EndNews(device);
      continue;
    }
    awaited.isBusy = true;
    Read(device);
  }
}

void NewsCarrier::Read(const Crypto::Hash256& _device) noexcept
{
  // The events with their signatures are the store's: the log here holds what they say, and not their bytes.
  ReadStoredKeyEvents(m_parts.port, m_parts.store, CARRIED_LOG_EVENTS_MAX, CARRIED_LOG_BYTES_MAX,
                      [this, _device](StoredKeyEvents&& _events)
                      {
                        if (!m_devices.contains(_device))
                        {
                          return; // the log has changed since: there is nothing to tell it any more
                        }
                        const std::vector<Crypto::Hash256> news = m_parts.identity.log.NewsOf(_device);
                        if (!_events || news.empty())
                        {
                          End(_device);
                          return;
                        }
                        // R16: one telling, for as long as the store and the device take.
                        auto telling = std::make_shared<Telling>();
                        telling->device = _device;
                        telling->messages = NewsMessagesOf(*_events, news);
                        if (telling->messages.suspensions.empty())
                        {
                          Send(std::move(telling));
                        }
                        else
                        {
                          telling->certificates.resize(telling->messages.suspensions.size());
                          ReadCertificates(std::move(telling), 0);
                        }
                      });
}

void NewsCarrier::ReadCertificates(std::shared_ptr<Telling> _telling, std::uint64_t _start) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadStoredCredentials{_start}});
  m_parts.store.Call(
    std::move(record).value_or(std::vector<std::uint8_t>{}), PAGE_BYTES_MAX, m_parts.port.MonotonicNanoseconds() + PAGE_NANOSECONDS,
    [this, telling = std::move(_telling), _start](CallResult&& _result) mutable
    {
      const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
      auto answer =
        bytes != nullptr
          ? Encoding::ReadBrokerToStoreAnswer(*bytes)
          : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      const auto* read = answer && answer->outcome == PCode::Outcome::Done && answer->results
                           ? std::get_if<Encoding::StoredCredentialsRead>(&*answer->results)
                           : nullptr;
      auto page = read != nullptr
                    ? Encoding::ReadCredentials(read->credentials)
                    : std::expected<Encoding::Credentials, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      ++telling->pageCount;
      if (!page || (!read->isLast && (read->next <= _start || telling->pageCount == PAGES_MAX)))
      {
        // Without the certificates no suspension can be checked by whoever is sent it. What needs none is sent.
        telling->messages.suspensions.clear();
        Send(std::move(telling));
        return;
      }
      for (Encoding::Credential& credential : page->items)
      {
        if (credential.kind != Encoding::CredentialKind::WorkingKeyCertificate)
        {
          continue;
        }
        const Crypto::Hash256 name = Encoding::NameOf(credential);
        for (std::size_t index = 0; index < telling->messages.certificates.size(); ++index)
        {
          if (telling->messages.certificates[index] == name)
          {
            telling->certificates[index] = {.record = credential.item, .signatures = credential.signatures};
          }
        }
      }
      if (read->isLast)
      {
        Send(std::move(telling));
      }
      else
      {
        ReadCertificates(std::move(telling), read->next);
      }
    });
}

void NewsCarrier::Send(std::shared_ptr<Telling> _telling) noexcept
{
  Telling& telling = *_telling;
  if (!m_devices.contains(telling.device))
  {
    return;
  }
  // The key events first, then each suspension whose certificate the store held.
  std::optional<Encoding::PeerRequest> next;
  if (!telling.messages.events.empty())
  {
    next = Encoding::PeerRequest{std::move(telling.messages.events.front())};
    telling.messages.events.pop_front();
  }
  while (!next && !telling.messages.suspensions.empty())
  {
    Encoding::PeerSuspension suspension{.certificate = std::move(telling.certificates.back()),
                                        .suspension = std::move(telling.messages.suspensions.back())};
    telling.certificates.pop_back();
    telling.messages.suspensions.pop_back();
    if (!suspension.certificate.record.empty())
    {
      next = Encoding::PeerRequest{std::move(suspension)};
    }
  }
  auto record = next
                  ? Encoding::WritePeerRequest(*next)
                  : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  const Crypto::Hash256 device = telling.device;
  const bool isAsked =
    record &&
    m_parts.sessions.TellNews(device, std::move(*record), m_parts.port.MonotonicNanoseconds() + MESSAGE_NANOSECONDS,
                              [this, telling = std::move(_telling)](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&&) mutable
                              {
                                // What it answered says nothing, and is not read. One that
                                // does not answer is sent no more.
                                const Crypto::Hash256 told = telling->device;
                                if (_outcome == Session::RequestOutcome::Answered)
                                {
                                  Send(std::move(telling));
                                }
                                else
                                {
                                  End(told);
                                }
                              });
  if (!isAsked)
  {
    End(device); // everything was sent, or the device is gone
  }
}

void NewsCarrier::End(const Crypto::Hash256& _device) noexcept
{
  m_parts.sessions.EndNews(_device);
  const auto awaited = m_devices.find(_device);
  if (awaited == m_devices.end())
  {
    return;
  }
  awaited->second.isBusy = false;
  awaited->second.notBeforeNanoseconds = m_parts.port.MonotonicNanoseconds() + awaited->second.waitNanoseconds;
  awaited->second.waitNanoseconds = std::min(awaited->second.waitNanoseconds * 2, NEWS_LAST_WAIT_NANOSECONDS);
}

} // namespace Neuron::BrokerCore
