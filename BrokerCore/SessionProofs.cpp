// BrokerCore/SessionProofs.cpp
#include "pch.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"
#include "Crypto/X25519.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Rules/KeyEventLog.h"

#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

/// The signature over `_name` in a record that holds that one and no other, by the keys of that name.
[[nodiscard]] std::optional<Encoding::GroupSignature> OnlySignature(std::span<const std::uint8_t> _record, const Crypto::Hash256& _name,
                                                                    const Crypto::Hash256& _keyGroup) noexcept
{
  auto record = Encoding::ReadSignatureRecord(_record);
  if (!record || record->subject != _name || record->groups.size() != 1 || record->groups[0].keyGroup != _keyGroup)
  {
    return std::nullopt;
  }
  return std::move(record->groups[0]);
}

} // namespace

SessionProofs::SessionProofs(Platform::Port& _port, const SessionSelf& _self) noexcept
  : m_port(_port),
    m_self(_self)
{
}

void SessionProofs::SetMachines(std::span<const Encoding::KeyGroup> _machines) noexcept
{
  m_machines.clear();
  for (const Encoding::KeyGroup& machine : _machines)
  {
    if (const auto name = Encoding::NameOf(machine))
    {
      m_machines.emplace(*name, machine);
    }
  }
}

std::vector<Crypto::Hash256> SessionProofs::Machines() const noexcept
{
  std::vector<Crypto::Hash256> names;
  for (const auto& [name, keys] : m_machines)
  {
    if (!IsOfTheLog(name))
    {
      names.push_back(name);
    }
  }
  return names;
}

void SessionProofs::SetOutside(std::span<const Encoding::KeyGroup> _machines) noexcept
{
  m_outside.clear();
  for (const Encoding::KeyGroup& machine : _machines)
  {
    if (const auto name = Encoding::NameOf(machine))
    {
      m_outside.emplace(*name, machine);
    }
  }
}

std::vector<Crypto::Hash256> SessionProofs::OutsideMachines() const noexcept
{
  std::vector<Crypto::Hash256> names;
  for (const auto& [name, keys] : m_outside)
  {
    if (IsOutside(name))
    {
      names.push_back(name);
    }
  }
  return names;
}

bool SessionProofs::IsWrittenDownAsOutside(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_outside.contains(_machineKeys);
}

bool SessionProofs::MayBeOutside(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_self.identity != nullptr && !m_machines.contains(_machineKeys) && !IsOfTheLog(_machineKeys);
}

bool SessionProofs::IsOutside(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_outside.contains(_machineKeys) && MayBeOutside(_machineKeys);
}

std::shared_ptr<const Session::OwnSessionKey> SessionProofs::OwnKey() noexcept
{
  // A day by either clock. The wall clock may stand still at the time floor. It may also have been wrong when the key was
  // drawn and be right now, and nobody takes a certificate with the wrong time.
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const std::uint64_t wallNow = m_self.clock->NowNanoseconds();
  if (m_key == nullptr || now - m_madeNanoseconds >= SESSION_KEY_NANOSECONDS || wallNow < m_issuedAtNanoseconds ||
      wallNow - m_issuedAtNanoseconds >= SESSION_KEY_NANOSECONDS)
  {
    m_key = MakeKey(wallNow);
    m_madeNanoseconds = now;
    m_issuedAtNanoseconds = wallNow;
  }
  return m_key;
}

std::shared_ptr<const Session::OwnSessionKey> SessionProofs::MakeKey(std::uint64_t _issuedAtNanoseconds) const noexcept
{
  auto key = std::make_shared<Session::OwnSessionKey>();
  if (!m_port.FillRandom(key->privateKey.Fill()))
  {
    return nullptr;
  }
  Crypto::SessionPublicKey sessionKey{};
  Crypto::X25519PublicKey(key->privateKey.View(), sessionKey);
  const std::uint64_t expiresAtNanoseconds = _issuedAtNanoseconds + SESSION_CERTIFICATE_NANOSECONDS;
  Encoding::SessionProof proof;

  if (m_self.identity == nullptr)
  {
    // A machine that is no device: its own keys sign, for this and for nothing else (ADR-125).
    const MachineSigner& machine = *m_self.machine;
    auto item = Encoding::WriteMachineSessionCertificate({.machine = machine.Name(),
                                                          .sessionKey = sessionKey,
                                                          .issuedAtNanoseconds = _issuedAtNanoseconds,
                                                          .expiresAtNanoseconds = expiresAtNanoseconds});
    if (!item)
    {
      return nullptr;
    }
    proof.machineKeys = machine.Group();
    proof.sessionSignatures = machine.SignSessionCertificate(Crypto::HashOf(Crypto::HashKind::MachineSessionCertificate, *item));
    proof.sessionCertificate = *std::move(item);
  }
  else if (m_self.standing != nullptr)
  {
    return MakeLockedKey(std::move(key), sessionKey, _issuedAtNanoseconds);
  }
  else
  {
    const Signer& signer = *m_self.identity->signer;
    // The certificate with its signatures, as it came from the store, and the keys that signed it, as the log has them.
    const auto held = m_self.identity->credentials.Collect(signer.Name().certificate, {});
    const Encoding::AddDevice* device = m_self.identity->log.FindDevice(signer.Name().device);
    auto item = Encoding::WriteSessionCertificate({.signer = signer.Name(),
                                                   .sessionKey = sessionKey,
                                                   .issuedAtNanoseconds = _issuedAtNanoseconds,
                                                   .expiresAtNanoseconds = expiresAtNanoseconds});
    if (!held || held->items.size() != 1 || device == nullptr || !item)
    {
      return nullptr;
    }
    proof.machineKeys = device->signingKeys;
    proof.workingKeyCertificate = held->items[0].item;
    proof.workingKeySignatures = held->items[0].signatures;
    proof.sessionSignatures = signer.Sign(Crypto::HashOf(Crypto::HashKind::SessionCertificate, *item));
    proof.sessionCertificate = *std::move(item);
  }

  auto written = Encoding::WriteSessionProof(proof);
  if (!written)
  {
    return nullptr;
  }
  key->proof = *std::move(written);
  return key;
}

std::shared_ptr<const Session::OwnSessionKey> SessionProofs::MakeLockedKey(std::shared_ptr<Session::OwnSessionKey>&& _key,
                                                                           const Crypto::SessionPublicKey& _sessionKey,
                                                                           std::uint64_t _issuedAtNanoseconds) const noexcept
{
  // The device is locked: its standing key signs, under a hash kind that nothing but a locked session's proof is
  // checked by (ADR-144). Every part of the proof but the last is as the store kept it.
  const Encoding::StandingKeys& kept = *m_self.standing;
  const auto standing = Encoding::ReadStandingCertificate(kept.certificate);
  const LocalIdentity& identity = *m_self.identity;
  const Encoding::AddDevice* device = standing ? identity.log.FindDevice(standing->signer.device) : nullptr;
  const auto held = identity.credentials.Collect(standing ? standing->signer.certificate : Crypto::Hash256{}, {});
  if (device == nullptr || !held || held->items.size() != 1 || standing->signer.device != identity.Self() ||
      standing->standingKeys.keys.size() != kept.secrets.size())
  {
    return nullptr;
  }
  auto item =
    Encoding::WriteLockedSessionCertificate({.device = identity.Self(),
                                             .standingCertificate = Crypto::HashOf(Crypto::HashKind::StandingCertificate, kept.certificate),
                                             .sessionKey = _sessionKey,
                                             .issuedAtNanoseconds = _issuedAtNanoseconds,
                                             .expiresAtNanoseconds = _issuedAtNanoseconds + SESSION_CERTIFICATE_NANOSECONDS});
  const auto group = Encoding::NameOf(standing->standingKeys);
  if (!item || !group)
  {
    return nullptr;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::LockedSessionCertificate, *item);
  Encoding::GroupSignature signatures{.keyGroup = *group, .signatures = {}};
  for (const Encoding::SigningSecret& secret : kept.secrets)
  {
    if (secret.algorithm != static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519) ||
        secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
    {
      return nullptr;
    }
    const Crypto::SigningKey signingKey(secret.Bytes().first<Crypto::ED25519_SEED_BYTES>());
    Encoding::Signature signature{.algorithm = secret.algorithm, .bytes = std::vector<std::uint8_t>(signingKey.SignatureBytes())};
    if (!signingKey.Sign(name, signature.bytes))
    {
      return nullptr;
    }
    signatures.signatures.push_back(std::move(signature));
  }
  auto sessionSignatures = Encoding::WriteSignatureRecord({.subject = name, .groups = {std::move(signatures)}});
  if (!sessionSignatures)
  {
    return nullptr;
  }
  auto written = Encoding::WriteLockedSessionProof({.machineKeys = device->signingKeys,
                                                    .workingKeyCertificate = held->items[0].item,
                                                    .workingKeySignatures = held->items[0].signatures,
                                                    .standingCertificate = kept.certificate,
                                                    .standingSignatures = kept.signatures,
                                                    .sessionCertificate = std::move(*item),
                                                    .sessionSignatures = std::move(*sessionSignatures)});
  if (!written)
  {
    return nullptr;
  }
  _key->proof = *std::move(written);
  return std::move(_key);
}

bool SessionProofs::IsInForce(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const noexcept
{
  return !m_self.clock->IsTooFarAhead(_issuedAtNanoseconds) && !m_self.clock->HasPassed(_expiresAtNanoseconds);
}

bool SessionProofs::IsOfTheLog(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_self.identity != nullptr && m_self.identity->log.FindDeviceKeys(_machineKeys) != nullptr;
}

bool SessionProofs::ShowsKey(const Encoding::SessionProof& _proof, const Crypto::Hash256& _machineKeys,
                             const Crypto::SessionPublicKey& _sessionKey,
                             std::optional<Encoding::WorkingKeyCertificate>& _outCertificate) const noexcept
{
  // Each record is read once it is known who signed it, and not before.
  if (_proof.workingKeyCertificate.empty())
  {
    // The machine's keys signed for the session key themselves.
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::MachineSessionCertificate, _proof.sessionCertificate);
    const auto signature = OnlySignature(_proof.sessionSignatures, name, _machineKeys);
    if (!signature || CheckGroup(_proof.machineKeys, name, *signature) != SignatureVerdict::Holds)
    {
      return false;
    }
    const auto session = Encoding::ReadMachineSessionCertificate(_proof.sessionCertificate);
    return session && session->machine == _machineKeys && session->sessionKey == _sessionKey &&
           session->expiresAtNanoseconds - session->issuedAtNanoseconds <= SESSION_CERTIFICATE_NANOSECONDS &&
           IsInForce(session->issuedAtNanoseconds, session->expiresAtNanoseconds);
  }

  // First the working key's certificate, which the machine's keys have to have signed.
  const Crypto::Hash256 certificateName = Crypto::HashOf(Crypto::HashKind::WorkingKeyCertificate, _proof.workingKeyCertificate);
  const auto machineSignature = OnlySignature(_proof.workingKeySignatures, certificateName, _machineKeys);
  if (!machineSignature || CheckGroup(_proof.machineKeys, certificateName, *machineSignature) != SignatureVerdict::Holds)
  {
    return false;
  }
  auto certificate = Encoding::ReadWorkingKeyCertificate(_proof.workingKeyCertificate);
  if (!certificate || !IsInForce(certificate->issuedAtNanoseconds, certificate->expiresAtNanoseconds))
  {
    return false;
  }

  // Then the session's, which that working key has to have signed.
  const Crypto::Hash256 sessionName = Crypto::HashOf(Crypto::HashKind::SessionCertificate, _proof.sessionCertificate);
  const auto workingKeys = Encoding::NameOf(certificate->workingKeys);
  const auto workingSignature =
    workingKeys ? OnlySignature(_proof.sessionSignatures, sessionName, *workingKeys) : std::optional<Encoding::GroupSignature>();
  if (!workingSignature || CheckGroup(certificate->workingKeys, sessionName, *workingSignature) != SignatureVerdict::Holds)
  {
    return false;
  }
  const auto session = Encoding::ReadSessionCertificate(_proof.sessionCertificate);
  if (!session || session->sessionKey != _sessionKey ||
      session->signer != Encoding::SigningDevice{.device = certificate->device, .certificate = certificateName} ||
      session->expiresAtNanoseconds - session->issuedAtNanoseconds > SESSION_CERTIFICATE_NANOSECONDS ||
      !IsInForce(session->issuedAtNanoseconds, session->expiresAtNanoseconds))
  {
    return false;
  }
  _outCertificate = std::move(*certificate);
  return true;
}

bool SessionProofs::TakesLocked() const noexcept
{
  return m_self.identity != nullptr && m_self.standing == nullptr;
}

void SessionProofs::SetDeviceThere(std::function<bool(const Crypto::Hash256&)>&& _isThere) noexcept
{
  m_isDeviceThere = std::move(_isThere);
}

void SessionProofs::SetPairingOpen(bool _isOpen) noexcept
{
  m_isPairingOpen = _isOpen && m_self.identity != nullptr;
}

void SessionProofs::SetJoining(bool _isJoining) noexcept
{
  m_isJoining = _isJoining && m_self.identity == nullptr;
  m_approverKeys.reset(); // each asking holds on to its own answerer
}

const std::optional<Crypto::Hash256>& SessionProofs::ApproverKeys() const noexcept
{
  return m_approverKeys;
}

void SessionProofs::SetReadingOpen(bool _isOpen) noexcept
{
  m_isReadingOpen = _isOpen && m_self.identity == nullptr;
}

void SessionProofs::SetIntroducing(bool _isIntroducing) noexcept
{
  m_isIntroducing = _isIntroducing && m_self.identity != nullptr;
  m_introducedKeys.reset(); // each asking holds on to its own answerer
  m_nodeRefusal = NodeRefusal::None;
}

const std::optional<Crypto::Hash256>& SessionProofs::IntroducedKeys() const noexcept
{
  return m_introducedKeys;
}

SessionProofs::NodeRefusal SessionProofs::IntroductionRefusal() const noexcept
{
  return m_nodeRefusal;
}

void SessionProofs::SetSeeking(const std::optional<Encoding::NodeNumber>& _number) noexcept
{
  m_seeking = m_self.identity == nullptr ? _number : std::nullopt;
  m_soughtKeys.reset(); // each search holds on to its own answerer
  m_soughtName = {};
  m_wasAnotherSought = false;
}

const std::optional<Encoding::KeyGroup>& SessionProofs::SoughtKeys() const noexcept
{
  return m_soughtKeys;
}

bool SessionProofs::WasAnotherSought() const noexcept
{
  return m_wasAnotherSought;
}

std::optional<Session::PeerName> SessionProofs::AnswererOf(const Session::PeerName& _dialled, const Crypto::SessionPublicKey& _sessionKey,
                                                           std::span<const std::uint8_t> _proof) noexcept
{
  if (_dialled.kind != Session::PeerKind::Introduced)
  {
    // Whoever answers a dial for a device, a node in the book or a lifted device is judged as ever, and can't come
    // out as the introduced peer: that this device is asking somebody to store for it changes nothing for them.
    return OwnerOf(Session::HandshakeRole::Starter, _sessionKey, _proof);
  }
  const auto proof = Encoding::ReadSessionProof(_proof);
  const auto machineKeys = proof ? Encoding::NameOf(proof->machineKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  if ((!m_isIntroducing && !m_seeking) || _dialled.name != Crypto::Hash256{} || !machineKeys)
  {
    return std::nullopt;
  }
  // It has to hold the keys it shows, whatever comes of it: nothing is said of keys that anybody could have copied.
  std::optional<Encoding::WorkingKeyCertificate> certificate;
  if (!ShowsKey(*proof, *machineKeys, _sessionKey, certificate))
  {
    return std::nullopt;
  }
  if (m_seeking)
  {
    // A machine without an identity that looks for the person's node. The number on the person's paper is of the
    // node's keys, so whoever holds other keys is somebody else at that address, and no session with it begins:
    // it is sent nothing (ADR-131). A storage node has no working key, and one that shows one is none.
    if (certificate || Encoding::NodeNumberOf(*machineKeys) != *m_seeking || *machineKeys == m_self.machine->Name() ||
        (m_soughtKeys && m_soughtName != *machineKeys))
    {
      m_wasAnotherSought = true;
      return std::nullopt;
    }
    m_soughtKeys = proof->machineKeys;
    m_soughtName = *machineKeys;
    return Session::PeerName{.kind = Session::PeerKind::Introduced, .name = {}};
  }
  // The code that the person compares is of the keys that answered first. Anyone who answers later with other keys, at
  // the same address, is not the machine the person sat at, and the asking is over (ADR-131).
  if (m_introducedKeys && *m_introducedKeys != *machineKeys)
  {
    m_nodeRefusal = NodeRefusal::Another;
    return std::nullopt;
  }
  // One of your own devices at that address is no storage node. It is in the book of none, and its session as a device
  // is another dial's.
  if (IsOfTheLog(*machineKeys))
  {
    m_nodeRefusal = NodeRefusal::OfTheLog;
    return std::nullopt;
  }
  // Nor is a machine that you wrote down as not yours, until you cross it out there (ADR-093).
  if (IsWrittenDownAsOutside(*machineKeys))
  {
    m_nodeRefusal = NodeRefusal::Outside;
    return std::nullopt;
  }
  // Keys of an algorithm the log does not accept would go into the book, and every later session with them would fail.
  const KeyLog& log = m_self.identity->log;
  if (!log.AreAlgorithmsAccepted(proof->machineKeys) || (certificate && !log.AreAlgorithmsAccepted(certificate->workingKeys)))
  {
    m_nodeRefusal = NodeRefusal::Algorithms;
    return std::nullopt;
  }
  m_introducedKeys = *machineKeys;
  return Session::PeerName{.kind = Session::PeerKind::Introduced, .name = {}};
}

std::optional<Session::PeerName> SessionProofs::LockedOwnerOf(Session::HandshakeRole _role, const Crypto::SessionPublicKey& _sessionKey,
                                                              std::span<const std::uint8_t> _proof) const noexcept
{
  const auto proof = Encoding::ReadLockedSessionProof(_proof);
  const auto machineKeys = proof ? Encoding::NameOf(proof->machineKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  // Only the log says what a locked device is. A machine without one, and a machine that was only told these keys,
  // takes no such peer.
  if (!machineKeys || !IsOfTheLog(*machineKeys))
  {
    return std::nullopt;
  }
  const KeyLog& log = m_self.identity->log;
  const Encoding::KeyGroup* deviceKeys = log.FindDeviceKeys(*machineKeys);
  if (*deviceKeys != proof->machineKeys)
  {
    return std::nullopt;
  }

  // The working key's certificate, exactly as a device's is checked: the machine's keys signed it, it is in force,
  // and the log lets the device speak under it. A device that is suspended or removed, or that was not certified anew
  // since a lift, is no peer of this kind either.
  const Crypto::Hash256 certificateName = Crypto::HashOf(Crypto::HashKind::WorkingKeyCertificate, proof->workingKeyCertificate);
  const auto machineSignature = OnlySignature(proof->workingKeySignatures, certificateName, *machineKeys);
  if (!machineSignature || CheckGroup(proof->machineKeys, certificateName, *machineSignature) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  const auto certificate = Encoding::ReadWorkingKeyCertificate(proof->workingKeyCertificate);
  if (!certificate || !IsInForce(certificate->issuedAtNanoseconds, certificate->expiresAtNanoseconds))
  {
    return std::nullopt;
  }
  const Encoding::AddDevice* device = log.FindDevice(certificate->device);
  if (device == nullptr || device->signingKeys != *deviceKeys ||
      certificate->device == m_self.identity->Self()) // whoever copied this device's own standing key is not this device
  {
    return std::nullopt;
  }
  // A device that is suspended or removed and comes here is told so, and is a peer for that alone (ADR-144). Every
  // other device that the log does not let speak under this certificate is no peer.
  const bool isTold = !IsKeyAccepted(*certificate);
  if (isTold && (_role != Session::HandshakeRole::Answerer || !IsToBeTold(*certificate)))
  {
    return std::nullopt;
  }
  // While the device is here as itself, whoever comes as the same device locked holds a copy of its standing key.
  if (!isTold && m_isDeviceThere && m_isDeviceThere(certificate->device))
  {
    return std::nullopt;
  }

  // The standing key's, which that working key has to have signed, for 30 days at most.
  const Crypto::Hash256 standingName = Crypto::HashOf(Crypto::HashKind::StandingCertificate, proof->standingCertificate);
  const auto workingKeys = Encoding::NameOf(certificate->workingKeys);
  const auto workingSignature =
    workingKeys ? OnlySignature(proof->standingSignatures, standingName, *workingKeys) : std::optional<Encoding::GroupSignature>();
  if (!workingSignature || CheckGroup(certificate->workingKeys, standingName, *workingSignature) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  const auto standing = Encoding::ReadStandingCertificate(proof->standingCertificate);
  if (!standing || standing->signer != Encoding::SigningDevice{.device = certificate->device, .certificate = certificateName} ||
      standing->expiresAtNanoseconds - standing->issuedAtNanoseconds > STANDING_CERTIFICATE_NANOSECONDS ||
      !IsInForce(standing->issuedAtNanoseconds, standing->expiresAtNanoseconds) || !log.AreAlgorithmsAccepted(standing->standingKeys))
  {
    return std::nullopt;
  }
  // A standing key is a key of its own. Were it the working key or the machine's, the key that signs changes would
  // lie in reach of whoever has the machine, without a PIN (the code review's finding 20).
  if (standing->standingKeys == certificate->workingKeys || standing->standingKeys == proof->machineKeys)
  {
    return std::nullopt;
  }

  // And the session's, which the standing key has to have signed, under the kind that is a locked session's alone.
  const Crypto::Hash256 sessionName = Crypto::HashOf(Crypto::HashKind::LockedSessionCertificate, proof->sessionCertificate);
  const auto standingKeys = Encoding::NameOf(standing->standingKeys);
  const auto standingSignature =
    standingKeys ? OnlySignature(proof->sessionSignatures, sessionName, *standingKeys) : std::optional<Encoding::GroupSignature>();
  if (!standingSignature || CheckGroup(standing->standingKeys, sessionName, *standingSignature) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  const auto session = Encoding::ReadLockedSessionCertificate(proof->sessionCertificate);
  if (!session || session->device != certificate->device || session->standingCertificate != standingName ||
      session->sessionKey != _sessionKey ||
      session->expiresAtNanoseconds - session->issuedAtNanoseconds > SESSION_CERTIFICATE_NANOSECONDS ||
      !IsInForce(session->issuedAtNanoseconds, session->expiresAtNanoseconds))
  {
    return std::nullopt;
  }
  return Session::PeerName{.kind = isTold ? Session::PeerKind::Told : Session::PeerKind::Locked, .name = certificate->device};
}

std::optional<Session::PeerName> SessionProofs::OwnerOf(Session::HandshakeRole _role, const Crypto::SessionPublicKey& _sessionKey,
                                                        std::span<const std::uint8_t> _proof) noexcept
{
  if (Encoding::IsLockedSessionProof(_proof))
  {
    // A locked device of yours, whichever end began. It is in no pairing, no node's reader and nobody's stranger: what
    // is open for those is not open for it.
    return LockedOwnerOf(_role, _sessionKey, _proof);
  }
  const auto proof = Encoding::ReadSessionProof(_proof);
  const auto machineKeys = proof ? Encoding::NameOf(proof->machineKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!machineKeys)
  {
    return std::nullopt;
  }

  std::optional<Encoding::WorkingKeyCertificate> certificate;
  const auto known = m_machines.find(*machineKeys);
  const bool isKnown = known != m_machines.end() && !IsOfTheLog(*machineKeys);

  // A machine that is not yours comes first, so that it is nothing else beside that: not a stranger in a pairing either.
  // It is a peer only where this device dialled, and has no way in (ADR-093).
  if (IsOutside(*machineKeys))
  {
    const KeyLog& log = m_self.identity->log;
    if (_role != Session::HandshakeRole::Starter || m_outside.at(*machineKeys) != proof->machineKeys ||
        !log.AreAlgorithmsAccepted(proof->machineKeys) || !ShowsKey(*proof, *machineKeys, _sessionKey, certificate) ||
        (certificate && !log.AreAlgorithmsAccepted(certificate->workingKeys)))
    {
      return std::nullopt;
    }
    return Session::PeerName{.kind = Session::PeerKind::Outside, .name = *machineKeys};
  }

  // In a pairing a stranger is a peer, and only there. At the device that approves it is whoever dialed and shows keys
  // that sign for the session themselves: a machine that is no device, or one that was just added and does not hold
  // its log yet. At the machine that asks it is whoever answered where it dialed.
  if (!isKnown && m_isPairingOpen && _role == Session::HandshakeRole::Answerer && proof->workingKeyCertificate.empty())
  {
    if (!m_self.identity->log.AreAlgorithmsAccepted(proof->machineKeys) || !ShowsKey(*proof, *machineKeys, _sessionKey, certificate))
    {
      return std::nullopt;
    }
    return Session::PeerName{.kind = Session::PeerKind::Pairing, .name = *machineKeys};
  }
  if (!isKnown && m_isJoining && _role == Session::HandshakeRole::Starter)
  {
    // The code that the person compares is of the keys that answered first. Anyone who answers later with other keys,
    // at the same address, is not the device the person sat at.
    if (!ShowsKey(*proof, *machineKeys, _sessionKey, certificate) || (m_approverKeys && *m_approverKeys != *machineKeys))
    {
      return std::nullopt;
    }
    m_approverKeys = *machineKeys;
    return Session::PeerName{.kind = Session::PeerKind::Pairing, .name = {}};
  }

  // At a storage node a stranger that dials is a reader, which has shown its keys and nothing else yet (ADR-082). It
  // is a machine without an identity, whose keys sign for the session themselves, or the device that machine became,
  // which reads on under a working key that the same keys certify (ADR-083). Either way it is named by those keys,
  // which are what a permission names, and is told nothing until it shows one.
  if (!isKnown && m_isReadingOpen && _role == Session::HandshakeRole::Answerer)
  {
    if (!ShowsKey(*proof, *machineKeys, _sessionKey, certificate))
    {
      return std::nullopt;
    }
    return Session::PeerName{.kind = Session::PeerKind::Reader, .name = *machineKeys};
  }

  // The keys say which of the two this can be. Keys the log names are a device's, and never a machine's beside it:
  // otherwise a device that was removed would come back as the machine somebody was told the key of.
  if (IsOfTheLog(*machineKeys))
  {
    const KeyLog& log = m_self.identity->log;
    const Encoding::KeyGroup* deviceKeys = log.FindDeviceKeys(*machineKeys);
    if (*deviceKeys != proof->machineKeys || !ShowsKey(*proof, *machineKeys, _sessionKey, certificate) || !certificate)
    {
      return std::nullopt; // a device speaks with a working key, and with no other
    }
    const Encoding::AddDevice* device = log.FindDevice(certificate->device);
    if (device == nullptr || device->signingKeys != *deviceKeys)
    {
      return std::nullopt;
    }
    if (IsKeyAccepted(*certificate))
    {
      return Session::PeerName{.kind = Session::PeerKind::Device, .name = certificate->device};
    }
    // A device whose suspension was lifted, under the working key it had before: it has not heard of the lift. This end
    // may dial it to say so, and that is all. It can't dial here, so whoever holds the device has no way in.
    if (_role == Session::HandshakeRole::Starter && IsLifted(certificate->device) && log.AreAlgorithmsAccepted(certificate->workingKeys))
    {
      return Session::PeerName{.kind = Session::PeerKind::Lifted, .name = certificate->device};
    }
    // A device that is suspended or removed, under the working key it has: it has not heard. When it comes here it is
    // told, nothing is taken from it, and the session ends (ADR-144). This end does not dial it.
    if (_role == Session::HandshakeRole::Answerer && certificate->device != m_self.identity->Self() && IsToBeTold(*certificate))
    {
      return Session::PeerName{.kind = Session::PeerKind::Told, .name = certificate->device};
    }
    return std::nullopt;
  }

  // This device is void, and so is the device that dials: an event of a root key took both additions away, and this
  // broker kept them (ADR-148). It is let in to hand over the switch that brings them back, and for nothing else. It
  // shows the device key that its addition names and a working key under it, as a device does. That says who it was,
  // and gives what it sends no weight: a key event counts by its own signatures.
  if (const std::optional<Crypto::Hash256> switched =
        _role == Session::HandshakeRole::Answerer ? FindSwitched(*proof, *machineKeys) : std::nullopt)
  {
    if (!ShowsKey(*proof, *machineKeys, _sessionKey, certificate) || !certificate || certificate->device != *switched ||
        !m_self.identity->log.AreAlgorithmsAccepted(certificate->workingKeys))
    {
      return std::nullopt;
    }
    return Session::PeerName{.kind = Session::PeerKind::Switched, .name = *switched};
  }

  // No log here names them. Then they are a peer's only if this machine was told them, and all they show is that the
  // other end holds them: whether its owner still counts it as a device is not known here, and not asked.
  if (known == m_machines.end() || known->second != proof->machineKeys ||
      (m_self.identity != nullptr && !m_self.identity->log.AreAlgorithmsAccepted(proof->machineKeys)) ||
      !ShowsKey(*proof, *machineKeys, _sessionKey, certificate))
  {
    return std::nullopt;
  }
  if (certificate && m_self.identity != nullptr && !m_self.identity->log.AreAlgorithmsAccepted(certificate->workingKeys))
  {
    return std::nullopt;
  }
  return Session::PeerName{.kind = Session::PeerKind::Machine, .name = *machineKeys};
}

bool SessionProofs::StillStands(const Session::PeerName& _peer, std::span<const std::uint8_t> _proof) noexcept
{
  if (_peer.kind == Session::PeerKind::Told)
  {
    // For as long as the device is suspended or removed, under either proof. It lasts a few messages.
    const auto locked = Encoding::ReadLockedSessionProof(_proof);
    const auto shown = Encoding::ReadSessionProof(_proof);
    const std::span<const std::uint8_t> item = locked  ? std::span<const std::uint8_t>(locked->workingKeyCertificate)
                                               : shown ? std::span<const std::uint8_t>(shown->workingKeyCertificate)
                                                       : std::span<const std::uint8_t>();
    const auto certificate = Encoding::ReadWorkingKeyCertificate(item);
    return certificate && certificate->device == _peer.name && !IsKeyAccepted(*certificate) && IsToBeTold(*certificate);
  }
  if (_peer.kind == Session::PeerKind::Locked)
  {
    // By the log, as a device's: it falls with a suspension, a removal and a lift. That its standing key has run out
    // since is no reason, as with any certificate: a session ends by its own clock.
    const auto locked = Encoding::ReadLockedSessionProof(_proof);
    const auto keys = locked ? Encoding::NameOf(locked->machineKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
    const auto certificate =
      locked ? Encoding::ReadWorkingKeyCertificate(locked->workingKeyCertificate) : std::unexpected(Encoding::EncodingFault::Truncated);
    return keys && IsOfTheLog(*keys) && certificate && certificate->device == _peer.name && IsKeyAccepted(*certificate);
  }
  const auto proof = Encoding::ReadSessionProof(_proof);
  const auto machineKeys = proof ? Encoding::NameOf(proof->machineKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!machineKeys)
  {
    return false;
  }
  switch (_peer.kind)
  {
  case Session::PeerKind::Device:
  {
    const auto certificate = Encoding::ReadWorkingKeyCertificate(proof->workingKeyCertificate);
    return IsOfTheLog(*machineKeys) && certificate && certificate->device == _peer.name && IsKeyAccepted(*certificate);
  }
  case Session::PeerKind::Machine:
    // Also when the log has come to name its keys since: then it is a device, and has to show that it is one.
    return *machineKeys == _peer.name && m_machines.contains(*machineKeys) && !IsOfTheLog(*machineKeys);
  case Session::PeerKind::Outside:
    return *machineKeys == _peer.name && IsOutside(*machineKeys);
  case Session::PeerKind::Lifted:
  {
    const auto certificate = Encoding::ReadWorkingKeyCertificate(proof->workingKeyCertificate);
    return IsOfTheLog(*machineKeys) && certificate && certificate->device == _peer.name && IsLifted(_peer.name) &&
           !IsKeyAccepted(*certificate);
  }
  case Session::PeerKind::Switched:
    // For as long as this device is void and keeps that addition. Once the switch has brought both back it is a device.
    return FindSwitched(*proof, *machineKeys) == std::optional(_peer.name);
  case Session::PeerKind::Reader:
    // For as long as the node lets strangers show a permission. Whether this one's permission still counts is asked
    // with every request it makes.
    return m_isReadingOpen && *machineKeys == _peer.name && !m_machines.contains(*machineKeys);
  case Session::PeerKind::Introduced:
    // For as long as this device asks, and only the one that answered first. A device of yours it never was, and if the
    // log has come to name its keys since, it is none now.
    // At a machine that looks for a node: for as long as it looks, and only the one whose keys gave the number.
    if (m_seeking)
    {
      return _peer.name == Crypto::Hash256{} && m_soughtKeys && m_soughtName == *machineKeys;
    }
    return m_isIntroducing && _peer.name == Crypto::Hash256{} && m_introducedKeys == *machineKeys && !IsOfTheLog(*machineKeys);
  case Session::PeerKind::Locked:
  case Session::PeerKind::Told:
    return false; // judged above, by a proof of its own
  case Session::PeerKind::Pairing:
    // For as long as the pairing lasts. Whoever ends it says so here, and then every such session ends.
    return m_isJoining ? _peer.name == Crypto::Hash256{} && m_approverKeys == *machineKeys : m_isPairingOpen && *machineKeys == _peer.name;
  }
  return false;
}

std::optional<Crypto::Hash256> SessionProofs::FindSwitched(const Encoding::SessionProof& _proof,
                                                           const Crypto::Hash256& _machineKeys) const noexcept
{
  if (m_self.identity == nullptr || m_self.identity->signer == nullptr)
  {
    return std::nullopt;
  }
  const KeyLog& log = m_self.identity->log;
  if (Rules::StandingOf(log.Judged(), m_self.identity->Self()).isYours || log.FindDeviceKeys(_machineKeys) != nullptr)
  {
    return std::nullopt; // a device of yours speaks with devices, and keys that the log names are a device's
  }
  const Crypto::Hash256* device = log.FindShelvedDeviceOf(_machineKeys);
  const Encoding::AddDevice* added = device == nullptr ? nullptr : log.FindShelvedDevice(*device);
  if (added == nullptr || added->signingKeys != _proof.machineKeys || *device == m_self.identity->Self())
  {
    return std::nullopt;
  }
  return *device;
}

bool SessionProofs::IsLifted(const Crypto::Hash256& _device) const noexcept
{
  // Yours, neither removed nor suspended as the log stands, and a lift asks it for a new working key.
  const KeyLog& log = m_self.identity->log;
  return log.IsAccepted(_device) && !log.LiftsToCite(_device).empty();
}

bool SessionProofs::IsToBeTold(const Encoding::WorkingKeyCertificate& _certificate) const noexcept
{
  // Yours, or yours until it was removed, and removed or suspended as the log stands. Not one that is only left out
  // until a first sync (ADR-125): this end holds nothing to tell it.
  const KeyLog& log = m_self.identity->log;
  const Rules::DeviceStanding standing = Rules::StandingOf(log.Judged(), _certificate.device);
  return log.AreAlgorithmsAccepted(_certificate.workingKeys) && standing.isYours && (standing.isRemoved || standing.isSuspended);
}

bool SessionProofs::IsKeyAccepted(const Encoding::WorkingKeyCertificate& _certificate) const noexcept
{
  const KeyLog& log = m_self.identity->log;
  return log.AreAlgorithmsAccepted(_certificate.workingKeys) && log.IsAccepted(_certificate.device) &&
         log.IsCertifiedAfterLifts(_certificate.device, _certificate.position);
}

} // namespace Neuron::BrokerCore
