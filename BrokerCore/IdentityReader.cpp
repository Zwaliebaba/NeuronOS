// BrokerCore/IdentityReader.cpp
#include "pch.h"
#include "BrokerCore/IdentityReader.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"
#include "Encoding/StandingCertificate.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/KeyEventShelf.h"
#include "Encoding/ServiceAnswer.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::RecordVerdict;

/// The largest answer a page may come in. The store cuts a list to what fits.
constexpr std::uint32_t PAGE_BYTES_MAX = std::uint32_t{16} * 1024 * 1024;

} // namespace

IdentityReader::IdentityReader(Platform::Port& _port, Neighbor& _store, OnRead&& _onRead) noexcept
  : m_port(_port),
    m_store(_store),
    m_onRead(std::move(_onRead))
{
}

template <class Result, class Request, class Fn> void IdentityReader::Ask(const Request& _request, Fn&& _goOn) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{_request});
  if (!record)
  {
    Fail("a question to the object store could not be written");
    return;
  }
  // Without a deadline: a store that is still reading its files is waited for, and the launcher ends an installation
  // whose store is gone.
  m_store.Call(std::move(*record), PAGE_BYTES_MAX, Ipc::NO_DEADLINE,
               [this, goOn = std::forward<Fn>(_goOn)](CallResult&& _result)
               {
                 auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                 auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                    std::unexpected(Encoding::EncodingFault::Truncated));
                 if (bytes != nullptr)
                 {
                   Crypto::SecureWipe(bytes->data(), bytes->size()); // one of them holds the keys (AGENTS.md R15)
                 }
                 Result* result =
                   answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Result>(&*answer->results) : nullptr;
                 if (result == nullptr)
                 {
                   Fail("the object store did not answer");
                   return;
                 }
                 goOn(std::move(*result));
               });
}

void IdentityReader::Fail(std::string_view _reason) noexcept
{
  m_onRead(nullptr, _reason);
}

void IdentityReader::Start() noexcept
{
  ReadMachines();
}

const Encoding::KnownMachines& IdentityReader::Machines() const noexcept
{
  return m_machines;
}

bool IdentityReader::HasNoDeviceKeys() const noexcept
{
  return m_hasNoDeviceKeys;
}

std::optional<Encoding::MachineKeys> IdentityReader::TakeMachineKeys() noexcept
{
  return std::exchange(m_machineKeys, std::nullopt);
}

KeyLock IdentityReader::TakeLock() noexcept
{
  return std::exchange(m_lock, KeyLock{});
}

bool IdentityReader::TakeForLock(std::span<const std::uint8_t> _kept, bool _isOfDevice) noexcept
{
  switch (m_lock.Take(_kept))
  {
  case KeyLock::Taken::Unreadable:
    Fail("the lock on this machine's keys can't be read");
    return false;
  case KeyLock::Taken::Locked:
  {
    // Reading stops here, and nothing past the lock was looked at. It goes on when somebody gives a secret that opens
    // one of the ways in (ADR-144).
    auto record = Encoding::ReadDeviceLockRecord(_kept);
    if (!record)
    {
      Fail("the lock on this machine's keys can't be read");
      return false;
    }
    m_shut = Shut{.record = std::move(*record), .kept = {_kept.begin(), _kept.end()}, .isOfDevice = _isOfDevice};
    if (_isOfDevice && m_shut->record.holds == Encoding::LockedKeys::Device)
    {
      // A device may receive while it is locked, if it kept a standing key when it was last unlocked.
      ReadStandingKeys();
    }
    else
    {
      Fail("this machine is locked");
    }
    return false;
  }
  case KeyLock::Taken::Open:
  case KeyLock::Taken::Unlocked:
    break;
  }
  return true;
}

bool IdentityReader::IsLocked() const noexcept
{
  return m_shut.has_value();
}

std::vector<Encoding::DeviceLockKind> IdentityReader::LockedWaysIn() const noexcept
{
  return m_shut ? WaysInOf(m_shut->record.locks) : std::vector<Encoding::DeviceLockKind>{};
}

bool IdentityReader::Unlock(Encoding::DeviceLockKind _kind,
                            std::span<const std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> _secret) noexcept
{
  if (!m_shut || !m_lock.Open(m_shut->record, _kind, _secret))
  {
    return false;
  }
  const Shut shut = std::move(*m_shut);
  m_shut.reset();
  // Whatever was read while it was locked is read again: the store may hold more by now, and the identity that was
  // given out is the caller's to end.
  m_standing.reset();
  m_identity.reset();
  m_eventCount = 0;
  m_waitingEvents.clear();
  m_waitingCredentials = {};
  m_chainsToRead.clear();
  if (shut.isOfDevice)
  {
    TakeDeviceKeys(shut.kept);
  }
  else
  {
    TakeMachineKeys(shut.kept);
  }
  return true;
}

const Encoding::DeviceLockRecord* IdentityReader::LockedRecord() const noexcept
{
  return m_shut ? &m_shut->record : nullptr;
}

std::optional<Encoding::StandingKeys> IdentityReader::TakeStandingKeys() noexcept
{
  return std::exchange(m_standing, std::nullopt);
}

const Crypto::Hash256& IdentityReader::IdentityName() const noexcept
{
  static constexpr Crypto::Hash256 NONE{};
  return m_keys ? m_keys->identity : m_shut ? m_shut->record.identity : NONE;
}

void IdentityReader::ReadStandingKeys() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_STANDING_KEYS},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 auto standing = _read.bytes ? Encoding::ReadStandingKeys(*_read.bytes)
                                                             : std::expected<Encoding::StandingKeys, Encoding::EncodingFault>(
                                                                 std::unexpected(Encoding::EncodingFault::Truncated));
                                 if (!standing)
                                 {
                                   Fail("this machine is locked"); // and it receives nothing until it is unlocked
                                   return;
                                 }
                                 m_standing = std::move(*standing);
                                 ReadFloor();
                               });
}

bool IdentityReader::IsStandingKeyHeld() const noexcept
{
  if (!m_shut || !m_standing)
  {
    return false;
  }
  // The names beside the lock are under its seal, but nobody has opened it. Whoever writes to the disk writes them
  // and the standing key alike, so what holds them together is the log: the certificate is one of this device that
  // the log holds, its working key signed for the standing key, and the secrets are that key's.
  const Encoding::DeviceLockRecord& record = m_shut->record;
  const KeyLog& log = m_identity->log;
  const auto standing = Encoding::ReadStandingCertificate(m_standing->certificate);
  const Encoding::WorkingKeyCertificate* working = standing ? log.FindCertificate(standing->signer.certificate) : nullptr;
  const Encoding::AddDevice* device = log.FindDevice(record.device);
  const auto machine = device != nullptr ? Encoding::NameOf(device->signingKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  const auto signatures = Encoding::ReadSignatureRecord(m_standing->signatures);
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::StandingCertificate, m_standing->certificate);
  const auto workingKeys =
    working != nullptr ? Encoding::NameOf(working->workingKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (working == nullptr || !machine || *machine != record.machine || !workingKeys || !signatures || signatures->subject != name ||
      signatures->groups.size() != 1 || signatures->groups[0].keyGroup != *workingKeys || standing->signer.device != record.device ||
      standing->signer.certificate != record.certificate || working->device != record.device ||
      standing->standingKeys == working->workingKeys || standing->standingKeys == device->signingKeys ||
      standing->standingKeys.keys.size() != m_standing->secrets.size() || m_identity->clock.IsTooFarAhead(standing->issuedAtNanoseconds) ||
      m_identity->clock.HasPassed(standing->expiresAtNanoseconds) ||
      standing->expiresAtNanoseconds - std::min(standing->issuedAtNanoseconds, standing->expiresAtNanoseconds) >
        STANDING_CERTIFICATE_NANOSECONDS ||
      !log.IsAccepted(record.device) || !log.IsCertifiedAfterLifts(record.device, working->position) ||
      CheckGroup(working->workingKeys, name, signatures->groups[0]) != SignatureVerdict::Holds)
  {
    return false;
  }
  for (std::size_t index = 0; index < m_standing->secrets.size(); ++index)
  {
    const Encoding::SigningSecret& secret = m_standing->secrets[index];
    const Encoding::PublicKey& named = standing->standingKeys.keys[index];
    if (secret.algorithm != static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519) || secret.algorithm != named.algorithm ||
        secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
    {
      return false;
    }
    const Crypto::SigningKey key(secret.Bytes().first<Crypto::ED25519_SEED_BYTES>());
    const Crypto::PublicKeyView made = key.PublicKey();
    if (!std::ranges::equal(made.bytes, named.bytes))
    {
      return false;
    }
  }
  return true;
}

void IdentityReader::TakeMachineKeys(std::span<const std::uint8_t> _kept) noexcept
{
  auto keys = m_lock.ReadMachineKeys(_kept);
  if (!keys)
  {
    // New ones in their place would be another machine than the one somebody was told of.
    Fail("the machine's keys can't be read");
    return;
  }
  m_machineKeys = std::move(*keys);
  m_hasNoDeviceKeys = true;
  Fail("this machine is no device of anyone's yet");
}

void IdentityReader::TakeDeviceKeys(std::span<const std::uint8_t> _kept) noexcept
{
  auto keys = m_lock.ReadDeviceKeys(_kept);
  if (!keys)
  {
    Fail("the device keys can't be read");
    return;
  }
  m_keys = std::move(*keys);
  ReadFloor();
}

void IdentityReader::ReadMachines() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_KNOWN_MACHINES},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   auto machines = Encoding::ReadKnownMachines(*_read.bytes);
                                   if (!machines)
                                   {
                                     // Going on without them would look to the person like machines that are away.
                                     Fail("the list of machines known by their keys can't be read");
                                     return;
                                   }
                                   m_machines = std::move(*machines);
                                 }
                                 ReadWithheld();
                               });
}

void IdentityReader::ReadWithheld() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_WITHHELD_DEVICES},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   auto withheld = Encoding::ReadWithheldDevices(*_read.bytes);
                                   if (!withheld)
                                   {
                                     // Going on without them would take a suspended device for one of yours.
                                     Fail("the list of devices that were suspended when this one joined can't be read");
                                     return;
                                   }
                                   m_withheldBy = withheld->teller;
                                   m_withheld = std::move(withheld->devices);
                                 }
                                 ReadRecoveryNote();
                               });
}

void IdentityReader::ReadRecoveryNote() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_RECOVERY_NOTE},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   auto note = Encoding::ReadRecoveryNote(*_read.bytes);
                                   if (!note)
                                   {
                                     // Going on without it would let a device write that came back from a backup nobody
                                     // has judged.
                                     Fail("the note of the backup this device came back from can't be read");
                                     return;
                                   }
                                   m_recoveryNote = std::move(*note);
                                 }
                                 ReadAddresses();
                               });
}

void IdentityReader::ReadAddresses() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_DEVICE_ADDRESSES},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   // An address is a hint. Without them the devices are found as on a first start.
                                   if (auto addresses = Encoding::ReadDeviceAddresses(*_read.bytes))
                                   {
                                     m_addresses = std::move(*addresses);
                                   }
                                 }
                                 ReadTrail();
                               });
}

void IdentityReader::ReadTrail() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_AUDIT_MARK},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   const auto mark = Encoding::ReadAuditMark(*_read.bytes);
                                   if (!mark)
                                   {
                                     // Going on without it would hide that the log has a gap.
                                     Fail("the note of where this device's audit log stands can't be read");
                                     return;
                                   }
                                   m_trail = *mark;
                                 }
                                 ReadKeys();
                               });
}

const Encoding::AuditMark& IdentityReader::Trail() const noexcept
{
  return m_trail;
}

const Encoding::DeviceAddresses& IdentityReader::Addresses() const noexcept
{
  return m_addresses;
}

std::optional<Encoding::RecoveryNote> IdentityReader::TakeRecoveryNote() noexcept
{
  return std::exchange(m_recoveryNote, std::nullopt);
}

void IdentityReader::ReadMachineKeys() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_MACHINE_KEYS},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   if (TakeForLock(*_read.bytes, false))
                                   {
                                     TakeMachineKeys(*_read.bytes);
                                   }
                                   Crypto::SecureWipe(_read.bytes->data(), _read.bytes->size());
                                   return;
                                 }
                                 m_hasNoDeviceKeys = true;
                                 Fail("this machine is no device of anyone's yet");
                               });
}

void IdentityReader::ReadKeys() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_DEVICE_KEYS},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 if (!_read.bytes)
                                 {
                                   ReadMachineKeys();
                                   return;
                                 }
                                 if (TakeForLock(*_read.bytes, true))
                                 {
                                   TakeDeviceKeys(*_read.bytes);
                                 }
                                 Crypto::SecureWipe(_read.bytes->data(), _read.bytes->size());
                               });
}

void IdentityReader::ReadFloor() noexcept
{
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KEPT_TIME_FLOOR},
                               [this](Encoding::KeptValueRead&& _read)
                               {
                                 std::optional<Encoding::TimeFloor> floor;
                                 if (_read.bytes)
                                 {
                                   const auto kept = Encoding::ReadTimeFloor(*_read.bytes);
                                   if (!kept)
                                   {
                                     // Going on without it would bring expired tokens back.
                                     Fail("the time floor can't be read");
                                     return;
                                   }
                                   floor = *kept;
                                 }
                                 m_identity = std::make_unique<LocalIdentity>(m_port, IdentityName(), floor);
                                 m_identity->log.KeepShelf();
                                 m_identity->log.ReadStore(true);
                                 ReadEvents(0);
                               });
}

void IdentityReader::ReadEvents(std::uint64_t _start) noexcept
{
  Ask<Encoding::KeyEventsRead>(Encoding::ReadKeyEvents{_start},
                               [this, _start](Encoding::KeyEventsRead&& _read)
                               {
                                 m_eventCount += _read.events.size();
                                 if (m_eventCount > Rules::KEY_EVENT_CEILING || (_read.events.empty() && !_read.isLast))
                                 {
                                   Fail("the key-event log is longer than this build judges");
                                   return;
                                 }
                                 for (Encoding::SignedRecord& event : _read.events)
                                 {
                                   if (m_identity->log.TakeEvent(event) != RecordVerdict::Taken)
                                   {
                                     m_waitingEvents.push_back(std::move(event));
                                   }
                                 }
                                 if (_read.isLast)
                                 {
                                   ReadCredentials(0);
                                 }
                                 else
                                 {
                                   ReadEvents(_start + _read.events.size());
                                 }
                               });
}

void IdentityReader::ReadCredentials(std::uint64_t _start) noexcept
{
  Ask<Encoding::StoredCredentialsRead>(
    Encoding::ReadStoredCredentials{_start},
    [this, _start](Encoding::StoredCredentialsRead&& _read)
    {
      auto page = Encoding::ReadCredentials(_read.credentials);
      if (!page || (!_read.isLast && _read.next <= _start))
      {
        Fail("the credentials can't be read");
        return;
      }
      const CredentialBook::Taken taken = m_identity->credentials.Take(*page);
      for (std::size_t index = 0; index < page->items.size(); ++index)
      {
        // What cites a certificate of a later page is tried again at the end, and
        // so is what names a device whose own event still waits.
        if ((taken.verdicts[index] == RecordVerdict::NotYet || taken.verdicts[index] == RecordVerdict::Spent) &&
            m_waitingCredentials.items.size() < CREDENTIALS_HELD_MAX)
        {
          m_waitingCredentials.items.push_back(std::move(page->items[index]));
        }
      }
      if (_read.isLast)
      {
        m_shelvesToRead = m_identity->log.RootKeyNames();
        ReadShelves();
      }
      else
      {
        ReadCredentials(_read.next);
      }
    });
}

void IdentityReader::ReadShelves() noexcept
{
  // What was kept of the events that a root key's event took away (ADR-148), for each key that the events name as a
  // root key. A shelf gives nothing any standing, so one that can't be read is passed over: the log is then as it
  // would be had nothing been kept.
  if (m_shelvesToRead.empty())
  {
    // A shelf that was read may name a key that has one of its own: of a replacement that was made void.
    for (const Crypto::Hash256& rootKey : m_identity->log.RootKeyNames())
    {
      if (!m_shelvesRead.contains(rootKey))
      {
        m_shelvesToRead.push_back(rootKey);
      }
    }
  }
  if (m_shelvesToRead.empty())
  {
    SettleLog();
    return;
  }
  const Crypto::Hash256 rootKey = m_shelvesToRead.back();
  m_shelvesToRead.pop_back();
  m_shelvesRead.insert(rootKey);
  Ask<Encoding::KeptValueRead>(Encoding::ReadKeptValue{Encoding::KeptShelfName(rootKey)},
                               [this, rootKey](Encoding::KeptValueRead&& _read)
                               {
                                 if (_read.bytes)
                                 {
                                   auto shelf = Encoding::ReadKeyEventShelf(*_read.bytes);
                                   m_identity->log.TakeShelf(rootKey, shelf ? std::move(*shelf) : Encoding::KeyEventShelf{});
                                 }
                                 ReadShelves();
                               });
}

void IdentityReader::SettleLog() noexcept
{
  // A suspension needs the certificate it was signed under, and a certificate may cite a later event: each round takes
  // what the last one made possible, and there are no more rounds than records.
  std::size_t waitingCount = 0;
  do
  {
    waitingCount = m_waitingEvents.size() + m_waitingCredentials.items.size();
    std::erase_if(m_waitingEvents,
                  [this](const Encoding::SignedRecord& _event) { return m_identity->log.TakeEvent(_event) == RecordVerdict::Taken; });
    const CredentialBook::Taken taken = m_identity->credentials.Take(m_waitingCredentials);
    std::size_t index = 0;
    std::erase_if(m_waitingCredentials.items,
                  [&taken, &index](const Encoding::Credential&)
                  {
                    const RecordVerdict verdict = taken.verdicts[index++];
                    return verdict != RecordVerdict::NotYet && verdict != RecordVerdict::Spent;
                  });
  } while (m_waitingEvents.size() + m_waitingCredentials.items.size() < waitingCount);

  // A suspension is judged under its signer's certificate, and the store may hold the one without the other: it had no
  // room, or the power went between the two. Such a suspension is one this device has not heard of yet. The store drops
  // it, and sync brings it again with its certificate. What a root key signed rests on events alone, and has to hold.
  std::erase_if(m_waitingEvents,
                [this](const Encoding::SignedRecord& _event)
                {
                  const auto event = Encoding::ReadKeyEvent(_event.record);
                  if (!event || !std::holds_alternative<Encoding::SuspendDevice>(event->body))
                  {
                    return false;
                  }
                  m_identity->log.GiveUp(Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record));
                  return true;
                });

  m_identity->log.Judge();
  // After a power cut the store can hold again what makes an event on the shelf count.
  m_identity->log.OfferShelf();
  m_identity->log.ReadStore(false);
  if (!m_waitingEvents.empty() || !m_identity->log.Judged().hasInception)
  {
    // The store keeps only what this broker took. One that no longer holds means that the store or this build is not
    // what it was, and to leave a removal out would give back what it took away.
    Fail("the key-event log does not hold");
    return;
  }
  m_identity->clock.TakeLowering(m_identity->log.Judged());
  std::erase(m_withheld, m_keys ? m_keys->device : m_shut ? m_shut->record.device : Crypto::Hash256{});
  // A copy: a device that is unlocked later is read again, and the list is read once.
  m_identity->log.Withhold(std::vector(m_withheld), m_withheldBy);

  if (m_shut)
  {
    // Locked: no key was read, and none is. The device goes by the names beside its lock, which the log has to bear out.
    if (!IsStandingKeyHeld())
    {
      m_identity.reset();
      m_standing.reset();
      Fail("this machine is locked");
      return;
    }
    m_identity->lockedSelf = m_shut->record.device;
    ReadChainsOfDevices();
    return;
  }
  std::string_view reason;
  m_identity->signer = m_keys ? Signer::Open(*m_keys, m_identity->log, reason) : nullptr;
  m_identity->hasFixtureKeys = m_keys && (m_lock.IsThere() ? m_lock.IsStandIn() : m_keys->sealing == Encoding::KeySealing::Open);
  m_identity->lock = std::move(m_lock);
  m_identity->unwrapper = m_keys && m_identity->signer ? Unwrapper::Open(*m_keys, m_identity->log, reason) : nullptr;
  m_keys.reset();
  if (m_identity->signer == nullptr || m_identity->unwrapper == nullptr)
  {
    Fail(reason);
    return;
  }
  ReadChainsOfDevices();
}

void IdentityReader::ReadChainsOfDevices() noexcept
{
  for (const Rules::KeyEvent& event : m_identity->log.Judged().events)
  {
    if (event.kind == Rules::KeyEventKind::AddDevice)
    {
      m_chainsToRead.push_back(event.id);
    }
  }
  if (m_identity->log.FindDevice(m_identity->Self()) == nullptr)
  {
    // This device's addition is on the shelf. Its own chain is read all the same: what it commits goes on from there.
    m_chainsToRead.push_back(m_identity->Self());
  }
  ReadChains();
}

void IdentityReader::ReadChains() noexcept
{
  if (m_chainsToRead.empty())
  {
    m_onRead(std::move(m_identity), {});
    return;
  }
  m_stretch = {};
  m_chainSignatures.clear();
  ReadChain(0);
}

void IdentityReader::ReadChain(std::uint64_t _after) noexcept
{
  Ask<Encoding::ChainRead>(Encoding::ReadChain{.device = m_chainsToRead.back(), .after = _after},
                           [this, _after](Encoding::ChainRead&& _read)
                           {
                             // The signature lies on the last link, which may be pages away, so they are put together
                             // before any of it is believed.
                             const std::size_t itemCount = m_stretch.items.size() + _read.stretch.items.size();
                             if ((_read.stretch.items.empty() && !_read.isLast) || _read.stretch.start.number != _after ||
                                 itemCount > CHAIN_LINKS_MAX)
                             {
                               Fail("a signing chain can't be read");
                               return;
                             }
                             m_stretch.items.insert(m_stretch.items.end(), _read.stretch.items.begin(), _read.stretch.items.end());
                             m_chainSignatures = std::move(_read.signatures);
                             if (_read.isLast)
                             {
                               FinishChain();
                             }
                             else
                             {
                               ReadChain(itemCount);
                             }
                           });
}

void IdentityReader::FinishChain() noexcept
{
  const Crypto::Hash256 device = m_chainsToRead.back();
  m_chainsToRead.pop_back();
  static_cast<void>(m_identity->chains.Take(device, m_stretch, m_chainSignatures, device == m_identity->Self()));
  // This device signs the last link of every commit. If the end of its chain is not one that it signed, then a number
  // would be given to a chain that is not its own, and the next signature would vouch for all of it.
  if (device == m_identity->Self() && m_identity->chains.EndOf(device).number != m_stretch.items.size())
  {
    Fail("the end of this device's signing chain is not signed by it");
    return;
  }
  ReadChains();
}

} // namespace Neuron::BrokerCore
