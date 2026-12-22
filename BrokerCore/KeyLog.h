// BrokerCore/KeyLog.h
//
// The key-event log as this device holds it, with the certificates of the working keys (Design/Identity.md, ADR-050).
// It takes a record in only once its signature holds, and has Rules judge what it took. Whether an event counts is the
// rules' answer and may change with later events; that its signature holds never does.
//
// What is signed is checked before it is read. The signature names its key group, the group is one this log knows
// already, and the hash is taken over the bytes as they are. Two records can't be checked so: the inception, which its
// name authenticates, and a suspension, whose signature is over a link that only its own fields give.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The certificates held at once (AGENTS.md R16). A device renews its own, so a log of a few devices gathers them slowly.
inline constexpr std::size_t CERTIFICATES_MAX = 4096;

class KeyLog
{
public:
  /// The identity is the name of its inception event, and is where all trust begins.
  explicit KeyLog(const Crypto::Hash256& _identity) noexcept;

  // Rules::JudgedLog and the events point into this object.
  KeyLog(const KeyLog&) = delete;
  KeyLog& operator=(const KeyLog&) = delete;

  // ── Taking records in ──

  /// Checks an event and holds it. It has no effect until Judge is called.
  [[nodiscard]] Encoding::RecordVerdict TakeEvent(const Encoding::SignedRecord& _event) noexcept;
  void Judge() noexcept;

  /// Checks events and judges the log with them. One that its own past gives no authority is refused, since that never
  /// changes, and so is what cites it. So nobody fills the log with what never had an effect.
  [[nodiscard]] std::vector<Encoding::RecordVerdict> TakeEvents(std::span<const Encoding::SignedRecord> _events) noexcept;

  [[nodiscard]] Encoding::RecordVerdict TakeCertificate(std::span<const std::uint8_t> _item,
                                                        std::span<const std::uint8_t> _signatures) noexcept;

  // ── What it says ──

  [[nodiscard]] const Rules::JudgedLog& Judged() const noexcept;
  /// The newest events held, which is the position this device cites.
  [[nodiscard]] const Encoding::LogPosition& Position() const noexcept;

  /// The event that added a device, whether or not it counts.
  [[nodiscard]] const Encoding::AddDevice* FindDevice(const Crypto::Hash256& _device) const noexcept;
  /// The devices that are yours and not removed, in ascending order.
  [[nodiscard]] std::vector<Crypto::Hash256> Members() const noexcept;
  /// Yours, and neither removed nor suspended as far as is known here.
  [[nodiscard]] bool IsAccepted(const Crypto::Hash256& _device) const noexcept;

  enum class Membership : std::uint8_t
  {
    Member,
    NotAMember,
    NotHeld // the position names an event that is not here
  };
  /// Whether a device was one of yours at a position.
  [[nodiscard]] Membership MembershipAt(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept;

  /// Whether a certificate that cites this position was made after every lift that asks for a new working key. A lift that
  /// accepts everything asks for none: the device never left your hands. An event the position names and that is not here
  /// is passed over, because a lift that this device knows of is here.
  [[nodiscard]] bool IsCertifiedAfterLifts(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept;

  [[nodiscard]] const Encoding::WorkingKeyCertificate* FindCertificate(const Crypto::Hash256& _name) const noexcept;
  /// The working keys by the name of their group, as a signature names them.
  [[nodiscard]] const Encoding::KeyGroup* FindWorkingKeys(const Crypto::Hash256& _group) const noexcept;

  /// The signing keys of a device that was ever added, by the name of their group.
  [[nodiscard]] const Encoding::KeyGroup* FindDeviceKeys(const Crypto::Hash256& _group) const noexcept;

  /// The certificates that name this device and these working keys. A renewed one may keep the key.
  [[nodiscard]] std::vector<Crypto::Hash256> CertificatesOf(const Crypto::Hash256& _device,
                                                            const Encoding::KeyGroup& _workingKeys) const noexcept;

  /// The device that unwraps with a key group, by the group's name: one that an event added, whatever became of it.
  [[nodiscard]] const Crypto::Hash256* FindUnwrappingDevice(const Crypto::Hash256& _group) const noexcept;
  /// The recovery key every epoch's key is wrapped for now: the inception's, or the one of the last rotation that
  /// counts. Of rotations that did not know each other the one with the lowest name stands, on every device alike.
  /// None before the log was judged with its inception.
  [[nodiscard]] const Encoding::KeyGroup* RecoveryKey() const noexcept;
  /// Whether a signature made now may use this algorithm: every list that counts and that no later one replaced has it.
  [[nodiscard]] bool IsAlgorithmAccepted(std::uint32_t _algorithm) const noexcept;
  [[nodiscard]] bool AreAlgorithmsAccepted(const Encoding::KeyGroup& _group) const noexcept;
  /// The same for a way of wrapping a key, which the lists name apart from the ways of signing.
  [[nodiscard]] bool IsWrappingAccepted(std::uint32_t _algorithm) const noexcept;

private:
  struct HeldEvent
  {
    Encoding::KeyEvent event;
    Rules::KeyEvent rules; // its spans point into `event`
  };

  [[nodiscard]] Encoding::RecordVerdict TakeInception(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                      const Encoding::SignatureRecord& _signatures) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeRootSigned(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                       const Encoding::SignatureRecord& _signatures) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeSuspension(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                       const Encoding::SignatureRecord& _signatures) noexcept;
  [[nodiscard]] bool HoldsAll(std::span<const Crypto::Hash256> _events) const noexcept;
  void Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event) noexcept;
  /// Remembers the keys that an event names, which later signatures are checked with.
  void Learn(const Encoding::KeyEvent& _event) noexcept;
  void Know(const Encoding::KeyGroup& _rootKey) noexcept;
  void FindRecoveryKey() noexcept;

  Crypto::Hash256 m_identity;
  std::map<Crypto::Hash256, HeldEvent> m_events;
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_rootKeys;   // that were ever named, by name
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_deviceKeys; // the devices' signing keys, by name
  std::map<Crypto::Hash256, Encoding::WorkingKeyCertificate> m_certificates;
  std::map<Crypto::Hash256, Crypto::Hash256> m_unwrappingDevices; // by the name of the group a device unwraps with
  const Encoding::KeyGroup* m_recoveryKey = nullptr;              // in an event of m_events
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_workingKeys;    // by the name of the group
  std::vector<std::vector<std::uint32_t>> m_acceptedAlgorithms;   // each list in force
  std::vector<std::vector<std::uint32_t>> m_acceptedWrapping;     // and its ways of wrapping
  Rules::JudgedLog m_judged;
  Encoding::LogPosition m_position;
};

} // namespace Neuron::BrokerCore
