// BrokerCore/CredentialBook.cpp
#include "pch.h"
#include "BrokerCore/CredentialBook.h"
#include "BrokerCore/SignatureCheck.h"
#include "Encoding/Keys.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <set>
#include <span>
#include <utility>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::CredentialKind;
using Encoding::RecordVerdict;

} // namespace

CredentialBook::CredentialBook(KeyLog& _log) noexcept
  : m_log(_log)
{
}

CredentialBook::Taken CredentialBook::Take(const Encoding::Credentials& _credentials) noexcept
{
  Taken taken;
  taken.verdicts.assign(_credentials.items.size(), RecordVerdict::NotYet);
  // They stand in the order of their names, so a certificate may come after what was signed under it. Every round but
  // the last settles at least one item, and there are at most CREDENTIALS_MAX of them.
  bool hasMoved = true;
  while (hasMoved)
  {
    hasMoved = false;
    for (std::size_t index = 0; index < _credentials.items.size(); ++index)
    {
      if (taken.verdicts[index] != RecordVerdict::NotYet)
      {
        continue;
      }
      const Encoding::Credential& item = _credentials.items[index];
      const Crypto::Hash256 name = Encoding::NameOf(item);
      const bool isNew = !m_items.contains(name);
      taken.verdicts[index] = TakeOne(name, item);
      if (taken.verdicts[index] == RecordVerdict::Taken && isNew)
      {
        taken.added.items.push_back(item);
      }
      hasMoved = hasMoved || taken.verdicts[index] != RecordVerdict::NotYet;
    }
  }
  std::ranges::sort(taken.added.items, {}, [](const Encoding::Credential& _item) { return Encoding::NameOf(_item); });
  return taken;
}

RecordVerdict CredentialBook::TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept
{
  if (m_items.contains(_name))
  {
    return RecordVerdict::Taken;
  }
  const std::size_t itemBytes = _item.item.size() + _item.signatures.size();
  if (m_items.size() >= CREDENTIALS_HELD_MAX || itemBytes > CREDENTIAL_BYTES_HELD_MAX - m_bytes)
  {
    return RecordVerdict::NotYet;
  }
  RecordVerdict verdict = RecordVerdict::Taken;
  if (_item.kind == CredentialKind::WorkingKeyCertificate)
  {
    verdict = m_log.TakeCertificate(_item.item, _item.signatures);
  }
  else
  {
    const auto signatures = Encoding::ReadSignatureRecord(_item.signatures);
    if (!signatures || signatures->subject != _name || signatures->groups.size() != 1)
    {
      return RecordVerdict::Refused;
    }
    const Encoding::KeyGroup* workingKeys = m_log.FindWorkingKeys(signatures->groups[0].keyGroup);
    if (workingKeys == nullptr)
    {
      return RecordVerdict::NotYet;
    }
    switch (CheckGroup(*workingKeys, _name, signatures->groups[0]))
    {
    case SignatureVerdict::Holds:
      break;
    case SignatureVerdict::Unsupported:
      return RecordVerdict::NotYet;
    case SignatureVerdict::Fails:
      return RecordVerdict::Refused;
    }
    // Who signed it is known, and now it is read. It has to say the same.
    const auto judgeSigner = [&](const Encoding::SigningDevice& _signer)
    {
      const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(_signer.certificate);
      if (certificate == nullptr)
      {
        return RecordVerdict::NotYet;
      }
      return certificate->device == _signer.device && certificate->workingKeys == *workingKeys ? RecordVerdict::Taken
                                                                                               : RecordVerdict::Refused;
    };
    if (_item.kind == CredentialKind::Token)
    {
      auto token = Encoding::ReadToken(_item.item);
      verdict = token ? judgeSigner(token->signer) : RecordVerdict::Refused;
      if (verdict == RecordVerdict::Taken)
      {
        m_tokens[_name] = std::move(*token);
      }
    }
    else
    {
      auto decision = Encoding::ReadHostingDecision(_item.item);
      verdict = decision ? judgeSigner(decision->signer) : RecordVerdict::Refused;
      if (verdict == RecordVerdict::Taken)
      {
        m_hostingDecisions[_name] = std::move(*decision);
      }
    }
  }
  if (verdict == RecordVerdict::Taken)
  {
    m_items[_name] = _item;
    m_bytes += itemBytes;
  }
  return verdict;
}

const Encoding::Token* CredentialBook::FindToken(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_tokens.find(_name);
  return found == m_tokens.end() ? nullptr : &found->second;
}

const Encoding::HostingDecision* CredentialBook::FindHostingDecision(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_hostingDecisions.find(_name);
  return found == m_hostingDecisions.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, Encoding::Token>& CredentialBook::Tokens() const noexcept
{
  return m_tokens;
}

const std::map<Crypto::Hash256, Encoding::HostingDecision>& CredentialBook::HostingDecisions() const noexcept
{
  return m_hostingDecisions;
}

std::optional<Encoding::Credentials> CredentialBook::Collect(const Crypto::Hash256& _certificate,
                                                             const std::vector<Encoding::Delegation>& _delegations) const noexcept
{
  std::set<Crypto::Hash256> names{_certificate};
  std::vector<Encoding::Delegation> waiting = _delegations;
  while (!waiting.empty())
  {
    const Encoding::Delegation next = std::move(waiting.back());
    waiting.pop_back();
    if (names.size() > Encoding::CREDENTIALS_MAX)
    {
      return std::nullopt;
    }
    if (next.hostingDecision)
    {
      const Encoding::HostingDecision* decision = FindHostingDecision(*next.hostingDecision);
      if (decision == nullptr)
      {
        return std::nullopt;
      }
      names.insert(*next.hostingDecision);
      names.insert(decision->signer.certificate);
    }
    const Encoding::Token* token = FindToken(next.token);
    if (token == nullptr)
    {
      return std::nullopt;
    }
    if (!names.insert(next.token).second)
    {
      continue; // its own authority is in already
    }
    names.insert(token->signer.certificate);
    if (token->authority)
    {
      waiting.push_back(*token->authority);
    }
  }
  if (names.size() > Encoding::CREDENTIALS_MAX)
  {
    return std::nullopt;
  }
  Encoding::Credentials collected;
  for (const Crypto::Hash256& name : names)
  {
    const auto item = m_items.find(name);
    if (item == m_items.end())
    {
      return std::nullopt;
    }
    collected.items.push_back(item->second);
  }
  return collected;
}

std::optional<std::uint64_t> CredentialBook::NextExpiryNanoseconds(std::uint64_t _nowNanoseconds) const noexcept
{
  std::optional<std::uint64_t> next;
  const auto consider = [&next, _nowNanoseconds](std::uint64_t _expiryNanoseconds)
  {
    if (_expiryNanoseconds > _nowNanoseconds && (!next || _expiryNanoseconds < *next))
    {
      next = _expiryNanoseconds;
    }
  };
  for (const auto& [name, token] : m_tokens)
  {
    consider(token.expiresAtNanoseconds);
  }
  for (const auto& [name, decision] : m_hostingDecisions)
  {
    consider(decision.expiresAtNanoseconds);
  }
  return next;
}

} // namespace Neuron::BrokerCore
