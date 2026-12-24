// BrokerCore/AddressBook.h
//
// Where this device looks for your other devices, and how often (ADR-140).
//
// An address is a hint and never a right. The session's handshake says who is there (ADR-074), so a wrong address costs
// a try and gives nobody anything. The book keeps, for each device:
//
//   - where a session of this device's own last proved it to be, or what the person typed for it;
//   - a few addresses that other devices passed on, each from another teller. They are tried after the first, and
//     never take its place: what a device says of another is worth less than what this device saw.
//
// And one address that names no device: the one the installation was started with. It is tried for each device after
// that device's own addresses, until a session of this run of the process proves an accepted device there. While that
// device stays accepted, the address is tried for nobody else. So a person who starts an installation with an address
// is heard also where older addresses are kept, whatever those say.
//
// Two devices may be kept at one address. A device that is seen where another was seen takes nothing from it: one
// answer from a device in other hands must not take away the only way to one of yours (review finding 48).
//
// Devices that are away cost next to nothing. A device that was tried and not found is tried again after a pause that
// doubles up to DIAL_PAUSE_LAST_NANOSECONDS, whatever asks for it, and all tries for devices that are not there share
// one allowance, so their number does not grow with the log. Only a session that proves the device ends its pause:
// an address that somebody passes on does not, or a device that was stolen could have the others dial without pause.
//
// Nothing here is authority, and nothing here is replicated: two devices may hold different books.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/PeerMessages.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The pause after the first try that found a device not there, and the longest pause. Neither was measured.
inline constexpr std::uint64_t DIAL_PAUSE_FIRST_NANOSECONDS = 2'000'000'000;
inline constexpr std::uint64_t DIAL_PAUSE_LAST_NANOSECONDS = 120'000'000'000;
/// How many tries for devices that are not there may begin at once, and how soon one more may.
inline constexpr std::uint32_t DIAL_ALLOWANCE_MAX = 4;
inline constexpr std::uint64_t DIAL_ALLOWANCE_NANOSECONDS = 5'000'000'000;

class AddressBook
{
public:
  /// What the store kept. Entries that don't fit the bounds are left out.
  void Load(const Encoding::DeviceAddresses& _kept) noexcept;
  /// The address the installation was started with, which names no device.
  void SetHint(const std::optional<Encoding::PeerAddress>& _address) noexcept;
  /// The address that names no device is tried again once the device that was found there is not accepted any more.
  void KeepHintOwnerAmong(std::span<const Crypto::Hash256> _accepted) noexcept;
  /// Forgets what any device passed on that is not among these: one that was suspended or removed is heard on nothing,
  /// and that goes for what it said before, too.
  void KeepHeardFrom(std::span<const Crypto::Hash256> _accepted) noexcept;
  /// Forgets every device for which this says no.
  void Retain(const std::function<bool(const Crypto::Hash256&)>& _isKept) noexcept;

  /// Whether a try could ever be made: an address of the device, or the one that names none.
  [[nodiscard]] bool HasAddressFor(const Crypto::Hash256& _device) const noexcept;
  /// Whether anything is known at all: the address that names no device, or an address of any device.
  [[nodiscard]] bool HasAny() const noexcept;
  /// Begins a try for a device that is not there: the address to try, or none while its pause lasts, while the
  /// allowance is used up, or when there is no address. A try that began ends with NoteFailed or NoteSeen.
  [[nodiscard]] std::optional<Encoding::PeerAddress> Dial(const Crypto::Hash256& _device, std::uint64_t _nowNanoseconds) noexcept;
  /// The address that would be tried first, with no try begun: for a device a connection is there to already, and for
  /// a device that is dialled by another rule of its own (BrokerCore/LiftCarrier.h).
  [[nodiscard]] std::optional<Encoding::PeerAddress> First(const Crypto::Hash256& _device) const noexcept;
  /// The try found nobody, or somebody else. The next one waits longer, and goes to the device's next address.
  void NoteFailed(const Crypto::Hash256& _device, std::uint64_t _nowNanoseconds) noexcept;
  /// A session proved the device at that address. Another that was last seen there keeps it as where it was last.
  void NoteSeen(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address) noexcept;
  /// The try found the device locked (ADR-144), or whoever has its standing key. It is no failure, and nothing is
  /// kept of the address. The next try comes as soon as after a first failure, and goes to the device's next address.
  void NoteLocked(const Crypto::Hash256& _device) noexcept;
  /// A try that NoteSeen ended was for a device that is there: it is not counted against the allowance.
  void GiveBack() noexcept;
  /// Another device passed it on. Its own word about itself is kept like any other's.
  void NoteHeard(const Crypto::Hash256& _teller, const Crypto::Hash256& _device, const Encoding::PeerAddress& _address) noexcept;

  /// What this device passes on: where its own sessions proved the others. Never what it only heard.
  [[nodiscard]] std::vector<Encoding::AddressOfDevice> Seen() const noexcept;
  /// Counts up whenever what Seen says has changed.
  [[nodiscard]] std::uint64_t SeenNumber() const noexcept;
  /// The record to keep, once after each change to it.
  [[nodiscard]] std::optional<Encoding::DeviceAddresses> TakeChanged() noexcept;
  [[nodiscard]] bool IsChanged() const noexcept;
  /// What was taken could not be kept: it is to be taken again.
  void MarkChanged() noexcept;

private:
  struct Known
  {
    std::optional<Encoding::PeerAddress> seen;
    std::vector<Encoding::HeardAddress> heard; // the newest first
    std::uint64_t nextDialNanoseconds = 0;
    std::uint32_t failedCount = 0;
    std::uint32_t turn = 0; // which of its addresses the next try goes to
  };

  [[nodiscard]] std::vector<Encoding::PeerAddress> Candidates(const Crypto::Hash256& _device, const Known* _known) const noexcept;
  [[nodiscard]] Known* Find(const Crypto::Hash256& _device) noexcept;
  [[nodiscard]] Known* FindOrAdd(const Crypto::Hash256& _device) noexcept;

  std::map<Crypto::Hash256, Known> m_devices; // at most ADDRESSED_DEVICES_MAX with an address, and those under a pause
  std::optional<Encoding::PeerAddress> m_hint;
  std::optional<Crypto::Hash256> m_hintOwner; // whom a session of this life of the process proved there
  std::uint32_t m_allowance = DIAL_ALLOWANCE_MAX;
  std::uint64_t m_allowanceAtNanoseconds = 0;
  std::uint64_t m_seenNumber = 0;
  bool m_isChanged = false;
};

} // namespace Neuron::BrokerCore
