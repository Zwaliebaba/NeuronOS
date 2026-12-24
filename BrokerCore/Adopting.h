// BrokerCore/Adopting.h
//
// How a machine keeps a log it has judged and becomes a device of it (ADR-125; ADR-083). It is what BrokerCore/Joiner.h
// does after a pairing, for a machine that comes back from a backup: the log in parts, as many events as one commit of
// the store holds, and with the last part the first certificate of a working key and the machine's keys as a device's.
// So no start finds a device without its log, and a start before the last part finds events and no keys, which is a
// machine that is no device yet.
//
// Whoever begins it has judged the log: that it is of the identity meant, and that an event which counts adds this
// machine's keys. Nothing here asks that again.
#pragma once

#include "BrokerCore/KeyLock.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long the first certificate of a working key is in force. The device renews it as any other.
inline constexpr std::uint64_t FIRST_CERTIFICATE_SECONDS = std::uint64_t{365} * 24 * 60 * 60;
/// How much of a log goes into one commit of the store, which holds 64 entries: an event and its signatures are two.
inline constexpr std::size_t COMMIT_PART_EVENTS_MAX = 30;
inline constexpr std::size_t COMMIT_PART_BYTES_MAX = std::size_t{2} * 1024 * 1024;

struct Adoption
{
  Crypto::Hash256 identity{};
  Crypto::Hash256 device{};                   // this machine, by the event that adds it
  Encoding::LogPosition position;             // the lifts that its first certificate names
  std::vector<Encoding::SignedRecord> events; // in an order in which each rests on those before it
  std::vector<Encoding::KeptValue> alsoKept;  // the broker's kept values that go with the last part
};

class Adopting
{
public:
  /// Once: whether the store was asked to keep the machine as a device, and if not, why. Kept or not, only the store
  /// knows then, and the broker starts again and reads what is there.
  using OnEnd = std::function<void(bool, std::string_view)>;

  /// All of them outlive this.
  Adopting(Platform::Port& _port, Neighbor& _store, const TrustedClock& _clock, const MachineSigner& _signer,
           const KeyLock& _lock) noexcept;

  Adopting(const Adopting&) = delete;
  Adopting& operator=(const Adopting&) = delete;

  void Begin(Adoption&& _adoption, OnEnd&& _onEnd) noexcept;

private:
  void CommitPart() noexcept;
  void ReadKeys() noexcept;
  void Finish(const Encoding::MachineKeys& _keys) noexcept;
  void End(bool _wasAsked, std::string_view _why) noexcept;

  Platform::Port& m_port;
  Neighbor& m_store;
  const TrustedClock& m_clock;
  const MachineSigner& m_signer;
  const KeyLock& m_lock; // what the machine's keys are kept under, and the device's will be
  std::optional<Adoption> m_adoption;
  OnEnd m_onEnd;
};

} // namespace Neuron::BrokerCore
