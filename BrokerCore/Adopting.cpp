// BrokerCore/Adopting.cpp
#include "pch.h"
#include "BrokerCore/Adopting.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Platform/Program.h"

#include <algorithm>
#include <array>
#include <expected>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using PCode::Outcome;

constexpr std::uint64_t SECOND = 1'000'000'000;
constexpr std::uint32_t KEYS_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::DEVICE_KEYS_BYTES_MAX) + 256;
constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);

} // namespace

Adopting::Adopting(Platform::Port& _port, Neighbor& _store, const TrustedClock& _clock, const MachineSigner& _signer,
                   const KeyLock& _lock) noexcept
  : m_port(_port),
    m_store(_store),
    m_clock(_clock),
    m_signer(_signer),
    m_lock(_lock)
{
}

void Adopting::End(bool _wasAsked, std::string_view _why) noexcept
{
  m_adoption.reset();
  if (OnEnd onEnd = std::exchange(m_onEnd, nullptr))
  {
    onEnd(_wasAsked, _why);
  }
}

void Adopting::Begin(Adoption&& _adoption, OnEnd&& _onEnd) noexcept
{
  m_adoption = std::move(_adoption);
  m_onEnd = std::move(_onEnd);
  // An earlier try may have left key events in the store: it keeps them in parts, and the keys with the last. What is
  // there and is in this log is not kept twice. Anything else is of another identity, or was dropped from this one's
  // log as spent since, and this machine can't become a device over it.
  ReadStoredKeyEvents(m_port, m_store, PAIRING_LOG_EVENTS_MAX, PAIRING_LOG_BYTES_MAX,
                      [this](StoredKeyEvents&& _held)
                      {
                        if (!m_adoption)
                        {
                          return;
                        }
                        if (!_held)
                        {
                          End(false, "This machine was not made a device: the object store did not say which key events it holds.");
                          return;
                        }
                        for (const Encoding::SignedRecord& held : *_held)
                        {
                          if (std::erase(m_adoption->events, held) == 0)
                          {
                            End(false, "This machine was not made a device: its store holds key events of an earlier try that are "
                                       "not in the log it was handed. Erase its store and begin again.");
                            return;
                          }
                        }
                        CommitPart();
                      });
}

void Adopting::CommitPart() noexcept
{
  if (!m_adoption)
  {
    return;
  }
  // As many of the first events as one commit holds. They are in an order in which each rests on those before it, so
  // the store takes each part. The last part goes with the keys.
  std::vector<Encoding::SignedRecord>& events = m_adoption->events;
  std::size_t count = 0;
  std::size_t byteCount = 0;
  while (count < events.size() && count < COMMIT_PART_EVENTS_MAX)
  {
    byteCount += events[count].record.size() + events[count].signatures.size();
    if (byteCount > COMMIT_PART_BYTES_MAX && count > 0)
    {
      break;
    }
    ++count;
  }
  if (count == events.size())
  {
    ReadKeys();
    return;
  }
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.reserve(count * 2);
  for (std::size_t index = 0; index < count; ++index)
  {
    commit->entries.emplace_back(Encoding::CommitKeyEvent{std::move(events[index].record)});
    commit->entries.emplace_back(Encoding::CommitSignatures{std::move(events[index].signatures)});
  }
  events.erase(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(count));
  auto record = Encoding::WriteBrokerToStore(request);
  if (!record)
  {
    End(false, "This machine was not made a device: a part of the log is more than one commit holds.");
    return;
  }
  m_store.Call(std::move(*record), 4096, Ipc::NO_DEADLINE,
               [this](CallResult&& _result)
               {
                 const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                         : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                             std::unexpected(Encoding::EncodingFault::Truncated));
                 if (!answer || answer->outcome != Outcome::Done)
                 {
                   // What was kept so far stays, and makes no device: a later try finds it and goes on from there.
                   End(false, "This machine was not made a device: the object store did not keep the log it was handed.");
                   return;
                 }
                 CommitPart();
               });
}

void Adopting::ReadKeys() noexcept
{
  // The keys are with the store, and held here only while the certificate is signed and they are written anew.
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_MACHINE_KEYS}});
  m_store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), KEYS_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
               [this](CallResult&& _result)
               {
                 const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                 const auto* read = answer && answer->results ? std::get_if<Encoding::KeptValueRead>(&*answer->results) : nullptr;
                 const auto keys =
                   read != nullptr && read->bytes
                     ? m_lock.ReadMachineKeys(*read->bytes)
                     : std::expected<Encoding::MachineKeys, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                 if (!keys)
                 {
                   End(false, "This machine stops asking to be added: the object store did not hand it its keys.");
                   return;
                 }
                 Finish(*keys);
               });
}

void Adopting::Finish(const Encoding::MachineKeys& _keys) noexcept
{
  if (!m_adoption)
  {
    return;
  }
  Adoption& adoption = *m_adoption;
  // The first working key, from the platform's generator (AGENTS.md R15), under a certificate that the keys this
  // machine was added with sign.
  Encoding::KeyGroup working;
  Encoding::DeviceKeys ownKeys{.sealing = _keys.sealing,
                               .identity = adoption.identity,
                               .device = adoption.device,
                               .certificate = {},
                               .deviceKeys = _keys.signingKeys,
                               .workingKeys = {},
                               .unwrappingKeys = _keys.unwrappingKeys};
  for (std::size_t index = 0; index != _keys.signingKeys.size(); ++index)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    if (_keys.signingKeys[index].algorithm != ED25519 || !m_port.FillRandom(seed))
    {
      End(false, "This machine was not made a device: it could make no working key.");
      return;
    }
    ownKeys.workingKeys.emplace_back(ED25519, seed);
    const Crypto::SigningKey key(seed);
    Crypto::SecureWipeObject(seed);
    const Crypto::PublicKeyView made = key.PublicKey();
    working.keys.push_back({.algorithm = ED25519, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  const std::uint64_t now = m_clock.NowNanoseconds();
  constexpr std::uint64_t LASTS = FIRST_CERTIFICATE_SECONDS * SECOND;
  auto item = Encoding::WriteWorkingKeyCertificate({.device = adoption.device,
                                                    .position = adoption.position,
                                                    .workingKeys = std::move(working),
                                                    .issuedAtNanoseconds = now,
                                                    .expiresAtNanoseconds = LASTS > UINT64_MAX - now ? UINT64_MAX : now + LASTS});
  Encoding::Credential credential{.kind = Encoding::CredentialKind::WorkingKeyCertificate,
                                  .item = std::move(item).value_or(std::vector<std::uint8_t>{}),
                                  .signatures = {}};
  ownKeys.certificate = Encoding::NameOf(credential);
  credential.signatures = m_signer.SignWorkingKeyCertificate(ownKeys.certificate);
  // Under the lock the machine's keys were under: the same secrets, and the working key beside them (ADR-144).
  auto keys = m_lock.Write(ownKeys);
  auto credentials =
    credential.item.empty() || credential.signatures.empty()
      ? std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
      : Encoding::WriteCredentials({.items = {std::move(credential)}});
  if (!keys || !credentials)
  {
    End(false, "This machine was not made a device: it could not write its keys or its certificate.");
    return;
  }
  // The rest of the events, the certificate, and its keys as a device's, in one commit: so that no start finds a device
  // without its log. A start before this one finds events and no keys, which is a machine that is no device yet.
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.reserve(adoption.events.size() * 2 + 3 + adoption.alsoKept.size());
  for (Encoding::SignedRecord& event : adoption.events)
  {
    commit->entries.emplace_back(Encoding::CommitKeyEvent{std::move(event.record)});
    commit->entries.emplace_back(Encoding::CommitSignatures{std::move(event.signatures)});
  }
  commit->entries.emplace_back(Encoding::CommitCredentials{std::move(*credentials)});
  commit->entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                         .value = {.name = Encoding::KEPT_DEVICE_KEYS, .bytes = std::move(*keys)}});
  commit->entries.emplace_back(Encoding::ForgetKeptValue{Encoding::KEPT_MACHINE_KEYS});
  for (Encoding::KeptValue& value : adoption.alsoKept)
  {
    commit->entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = std::move(value)});
  }
  auto record = Encoding::WriteBrokerToStore(request);
  for (Encoding::CommitEntry& entry : commit->entries)
  {
    if (auto* value = std::get_if<Encoding::CommitKeptValue>(&entry))
    {
      Crypto::SecureWipe(value->value.bytes.data(), value->value.bytes.size()); // AGENTS.md R15
    }
  }
  if (!record)
  {
    End(false, "This machine was not made a device: what it has to keep is more than one commit holds.");
    return;
  }
  m_store.Call(std::move(*record), 4096, Ipc::NO_DEADLINE,
               [this](CallResult&& _result)
               {
                 const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                         : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                             std::unexpected(Encoding::EncodingFault::Truncated));
                 static_cast<void>(m_port
                                     .WriteLine(answer && answer->outcome == Outcome::Done
                                                  ? "This machine is a device of yours now. The identity broker starts again as one."
                                                  : "The object store did not say that it keeps this machine as a device. The identity "
                                                    "broker starts again and reads what is there.")
                                     .has_value());
                 End(true, {});
               });
}

} // namespace Neuron::BrokerCore
