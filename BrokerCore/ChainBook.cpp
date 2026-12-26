// BrokerCore/ChainBook.cpp
#include "pch.h"
#include "BrokerCore/ChainBook.h"
#include "BrokerCore/SignatureCheck.h"
#include "Encoding/Keys.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>

namespace Neuron::BrokerCore
{
namespace
{

/// The number of a link among these, the first of which has `_firstNumber`.
[[nodiscard]] std::optional<std::uint64_t> NumberIn(const std::vector<Crypto::Hash256>& _links, std::uint64_t _firstNumber,
                                                    const Crypto::Hash256& _link) noexcept
{
  const auto found = std::ranges::find(_links, _link);
  if (found == _links.end())
  {
    return std::nullopt;
  }
  return _firstNumber + static_cast<std::uint64_t>(found - _links.begin());
}

} // namespace

ChainBook::ChainBook(const KeyLog& _log) noexcept
  : m_log(_log)
{
}

std::uint64_t ChainBook::Take(const Crypto::Hash256& _device, const Encoding::ChainStretch& _stretch,
                              std::span<const std::vector<std::uint8_t>> _signatures, bool _isShelvedTaken) noexcept
{
  const auto signedNumber = [this, &_device]
  {
    std::uint64_t highest = 0;
    const auto chain = m_chains.find(_device);
    if (chain != m_chains.end())
    {
      for (const auto& [certificate, number] : chain->second.signedUpTo)
      {
        highest = std::max(highest, number);
      }
    }
    return highest;
  };

  Encoding::ItemLink held = EndOf(_device);
  std::uint64_t forkNumber = 0; // the first number at which the stretch is not what is held
  const std::uint64_t startNumber = _stretch.start.number;
  const bool isStartHeld =
    startNumber == 0 ? _stretch.start.hash == Crypto::Hash256{} : LinkAt(_device, startNumber) == std::optional(_stretch.start.hash);
  const bool isKnown = m_log.FindDevice(_device) != nullptr || (_isShelvedTaken && m_log.FindShelvedDevice(_device) != nullptr);
  if (!isKnown || !isStartHeld)
  {
    return 0;
  }

  // The links are worked out, never taken from whoever sent them.
  std::vector<Crypto::Hash256> links;
  links.reserve(_stretch.items.size());
  Encoding::ItemLink last = _stretch.start;
  for (const Encoding::LinkedItem& item : _stretch.items)
  {
    last = {.number = last.number + 1,
            .hash = Encoding::LinkOf(_device, {.number = last.number + 1, .previous = last.hash}, item.kind, item.name)};
    if (forkNumber == 0 && last.number <= held.number && LinkAt(_device, last.number) != std::optional(last.hash))
    {
      forkNumber = last.number;
    }
    links.push_back(last.hash);
  }
  if (forkNumber != 0 && !NamesBranch(_device, forkNumber, startNumber, links))
  {
    return 0; // a fork: what is held stays, and no signature over that says anything for this
  }
  if (forkNumber != 0)
  {
    // A root key named this branch. The other one is given up from where the two part, once this one is known to be
    // signed: below.
    held = {.number = forkNumber - 1, .hash = {}};
  }

  struct SignedLink
  {
    std::uint64_t number;
    Crypto::Hash256 certificate;
  };
  std::vector<SignedLink> signedLinks;
  for (const std::vector<std::uint8_t>& bytes : _signatures)
  {
    const auto signatures = Encoding::ReadSignatureRecord(bytes);
    if (!signatures || signatures->groups.size() != 1)
    {
      continue;
    }
    std::optional<std::uint64_t> number = NumberIn(links, startNumber + 1, signatures->subject);
    if (!number)
    {
      // The latest signature of an older working key may lie on a link that was held before.
      const auto chain = m_chains.find(_device);
      number = chain == m_chains.end() ? std::nullopt : NumberIn(chain->second.links, 1, signatures->subject);
      if (forkNumber != 0 && number && *number >= forkNumber)
      {
        number = std::nullopt; // a link of the branch that is given up
      }
    }
    if (!number)
    {
      continue;
    }
    const Encoding::KeyGroup* workingKeys = m_log.FindWorkingKeys(signatures->groups[0].keyGroup);
    if (workingKeys == nullptr || CheckGroup(*workingKeys, signatures->subject, signatures->groups[0]) != SignatureVerdict::Holds)
    {
      continue;
    }
    for (const Crypto::Hash256& certificate : m_log.CertificatesOf(_device, *workingKeys))
    {
      signedLinks.push_back({.number = *number, .certificate = certificate});
    }
  }

  std::uint64_t highest = 0;
  for (const SignedLink& link : signedLinks)
  {
    highest = std::max(highest, link.number);
  }
  if (highest == 0)
  {
    // None of these signatures holds for this device. That its items are known to be signed says nothing for the
    // signatures, and whoever asks may keep those as they are shown.
    return std::min(signedNumber(), startNumber);
  }
  if (highest > held.number && highest - held.number > CHAIN_LINKS_MAX - m_linkCount)
  {
    return std::min(signedNumber(), last.number);
  }
  Chain& chain = m_chains[_device];
  if (forkNumber != 0)
  {
    if (highest < forkNumber)
    {
      return 0; // nothing of the named branch is signed beyond what both have
    }
    m_linkCount -= chain.links.size() - (forkNumber - 1);
    chain.links.resize(forkNumber - 1);
    for (auto& [certificate, signedUpTo] : chain.signedUpTo)
    {
      signedUpTo = std::min(signedUpTo, forkNumber - 1);
    }
  }
  for (std::uint64_t number = held.number + 1; number <= highest; ++number)
  {
    chain.links.push_back(links[number - startNumber - 1]);
    ++m_linkCount;
  }
  for (const SignedLink& link : signedLinks)
  {
    std::uint64_t& signedUpTo = chain.signedUpTo[link.certificate];
    signedUpTo = std::max(signedUpTo, link.number);
  }
  return std::min(signedNumber(), last.number);
}

bool ChainBook::NamesBranch(const Crypto::Hash256& _device, std::uint64_t _forkNumber, std::uint64_t _startNumber,
                            std::span<const Crypto::Hash256> _links) const noexcept
{
  const Rules::JudgedLog& judged = m_log.Judged();
  for (std::size_t index = 0; index < judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = judged.events[index];
    // Only what a root key signed: a suspension is a device's word, and a thief's device would name the thief's branch.
    const bool isRootCut = (event.kind == Rules::KeyEventKind::Remove && Rules::IsRemovalInForce(judged, index)) ||
                           (judged.standings[index] == Rules::EventStanding::Counts &&
                            (event.kind == Rules::KeyEventKind::AcceptHeld ||
                             (event.kind == Rules::KeyEventKind::Lift && event.accepts == Rules::LiftAccepts::UpToLink)));
    if (isRootCut && event.subject == _device && event.link.number >= _forkNumber && event.link.number > _startNumber &&
        event.link.number - _startNumber <= _links.size() && _links[event.link.number - _startNumber - 1] == event.link.hash)
    {
      return true;
    }
  }
  return false;
}

void ChainBook::Append(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate, const Encoding::ItemLink& _link) noexcept
{
  Chain& chain = m_chains[_device];
  if (_link.number != chain.links.size() + 1 || m_linkCount >= CHAIN_LINKS_MAX)
  {
    return;
  }
  chain.links.push_back(_link.hash);
  ++m_linkCount;
  chain.signedUpTo[_certificate] = _link.number;
}

Encoding::ItemLink ChainBook::EndOf(const Crypto::Hash256& _device) const noexcept
{
  const auto chain = m_chains.find(_device);
  if (chain == m_chains.end() || chain->second.links.empty())
  {
    return {};
  }
  return {.number = chain->second.links.size(), .hash = chain->second.links.back()};
}

std::optional<Crypto::Hash256> ChainBook::LinkAt(const Crypto::Hash256& _device, std::uint64_t _number) const noexcept
{
  const auto chain = m_chains.find(_device);
  if (chain == m_chains.end() || _number == 0 || _number > chain->second.links.size())
  {
    return std::nullopt;
  }
  return chain->second.links[_number - 1];
}

std::uint64_t ChainBook::SignedUpTo(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate) const noexcept
{
  const auto chain = m_chains.find(_device);
  if (chain == m_chains.end())
  {
    return 0;
  }
  const auto number = chain->second.signedUpTo.find(_certificate);
  return number == chain->second.signedUpTo.end() ? 0 : number->second;
}

std::vector<Rules::ChainItem> ChainBook::ItemsOf(const Crypto::Hash256& _device) const noexcept
{
  std::vector<Rules::ChainItem> items;
  const Rules::JudgedLog& log = m_log.Judged();
  bool hasCut = false;
  for (std::size_t index = 0; index < log.events.size(); ++index)
  {
    const Rules::KeyEvent& event = log.events[index];
    // A removal can keep its cut while the identity is contested, where nothing else counts.
    const bool isSuspension = event.kind == Rules::KeyEventKind::Suspend && log.standings[index] == Rules::EventStanding::Counts;
    hasCut = hasCut || (event.subject == _device && (isSuspension || Rules::IsRemovalInForce(log, index)));
  }
  const auto chain = m_chains.find(_device);
  if (!hasCut || chain == m_chains.end())
  {
    return items;
  }
  items.reserve(chain->second.links.size());
  Crypto::Hash256 previous{};
  for (const Crypto::Hash256& link : chain->second.links)
  {
    items.push_back({.number = items.size() + 1, .hash = link, .previous = previous});
    previous = link;
  }
  return items;
}

} // namespace Neuron::BrokerCore
