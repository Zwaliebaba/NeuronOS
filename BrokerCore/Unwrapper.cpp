// BrokerCore/Unwrapper.cpp
#include "pch.h"
#include "BrokerCore/Unwrapper.h"

#include "Crypto/Hkdf.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/Keys.h"

#include <algorithm>
#include <array>
#include <span>

namespace Neuron::BrokerCore
{

namespace
{

// What the keeping key is bound to beside the device (RFC 5869, the info). Another use of the seed takes another label.
constexpr std::string_view KEEPING_KEY_LABEL = "NeuronCore keeping key 1";
constexpr std::string_view HEDGING_KEY_LABEL = "NeuronCore hedging key 1";

} // namespace

Unwrapper::Unwrapper(std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept
  : m_key(_seed)
{
}

std::unique_ptr<Unwrapper> Unwrapper::Open(const Encoding::DeviceKeys& _keys, const KeyLog& _log, std::string_view& _outReason) noexcept
{
  const Encoding::AddDevice* device = _log.FindDevice(_keys.device);
  if (device == nullptr)
  {
    // A root key's event took this device's addition away, and it is kept (ADR-148). The broker starts as the device
    // it was, which is not a device of yours, so that a switch can be prepared here that brings it back.
    device = _log.FindShelvedDevice(_keys.device);
  }
  if (device == nullptr)
  {
    _outReason = "the key-event log does not name this device";
    return nullptr;
  }
  // One X-Wing key, and no group of several: a wrap is made for one key (Encoding/EpochKey.h).
  if (_keys.unwrappingKeys.size() != 1 || _keys.unwrappingKeys[0].algorithm != Crypto::WRAP_ALGORITHM_XWING ||
      _keys.unwrappingKeys[0].Bytes().size() != Crypto::XWING_SEED_BYTES)
  {
    _outReason = "the device has no unwrapping key this build knows; the fixture tool of this build makes one";
    return nullptr;
  }
  const auto seed = _keys.unwrappingKeys[0].Bytes().first<Crypto::XWING_SEED_BYTES>();
  // R16: what is made here is one object, for as long as the process runs.
  auto unwrapper = std::make_unique<Unwrapper>(seed);
  const Encoding::KeyGroup& named = device->unwrappingKeys;
  const auto group = Encoding::NameOf(named);
  if (!group || named.keys.size() != 1 || named.keys[0].algorithm != Crypto::WRAP_ALGORITHM_XWING ||
      !std::ranges::equal(named.keys[0].bytes, unwrapper->m_key.PublicKey()))
  {
    _outReason = "the unwrapping key is not the one the key-event log names";
    return nullptr;
  }
  unwrapper->m_group = *group;

  // The seed is 32 bytes that nobody can guess, which is what HkdfExpand asks of a key. X-Wing expands the same seed
  // with SHAKE-256, so the two uses share no function.
  std::array<std::uint8_t, KEEPING_KEY_LABEL.size() + Crypto::HASH256_BYTES> info{};
  std::ranges::copy(_keys.device, std::ranges::copy(KEEPING_KEY_LABEL, info.begin()).out);
  static_cast<void>(Crypto::HkdfExpand(seed, info, unwrapper->m_keepingKey.Fill())); // one block, which HKDF always gives
  // The broker's own key is another one, so that what the runtime is handed says nothing of what the broker mixes in.
  std::array<std::uint8_t, HEDGING_KEY_LABEL.size() + Crypto::HASH256_BYTES> hedgingInfo{};
  std::ranges::copy(_keys.device, std::ranges::copy(HEDGING_KEY_LABEL, hedgingInfo.begin()).out);
  static_cast<void>(Crypto::HkdfExpand(seed, hedgingInfo, unwrapper->m_hedgingKey.Fill()));
  return unwrapper;
}

const Crypto::Hash256& Unwrapper::Group() const noexcept
{
  return m_group;
}

const Crypto::XWingPrivateKey& Unwrapper::Key() const noexcept
{
  return m_key;
}

const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& Unwrapper::KeepingKey() const noexcept
{
  return m_keepingKey;
}

const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& Unwrapper::HedgingKey() const noexcept
{
  return m_hedgingKey;
}

} // namespace Neuron::BrokerCore
