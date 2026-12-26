// Encoding/DeviceKeys.cpp
#include "pch.h"
#include "Encoding/DeviceKeys.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/Keys.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <> struct LastNumber<KeySealing>
{
  static constexpr KeySealing VALUE = KeySealing::Open;
};

SigningSecret::SigningSecret(std::uint32_t _algorithm, std::span<const std::uint8_t> _bytes) noexcept
  : algorithm(_algorithm),
    byteCount(static_cast<std::uint32_t>(std::min(_bytes.size(), SIGNING_SECRET_BYTES_MAX + 1)))
{
  std::ranges::copy(_bytes.first(std::min(_bytes.size(), bytes.size())), bytes.begin());
}

SigningSecret::~SigningSecret()
{
  Crypto::SecureWipe(bytes.data(), bytes.size());
}

std::span<const std::uint8_t> SigningSecret::Bytes() const noexcept
{
  return std::span(bytes).first(std::min<std::size_t>(byteCount, bytes.size()));
}

template <class Archive>
void DescribeSecrets(Archive& _archive, typename Archive::template Field<std::vector<SigningSecret>>& _secrets) noexcept
{
  std::uint32_t previous = 0;
  _archive.List(_secrets, 1, KEY_GROUP_KEYS_MAX,
                [&_archive, &previous](auto& _secret)
                {
                  DescribeAlgorithm(_archive, _secret.algorithm, previous);
                  _archive.U32(_secret.byteCount);
                  _archive.Require(_secret.byteCount >= 1 && _secret.byteCount <= SIGNING_SECRET_BYTES_MAX, EncodingFault::SizeOutOfRange);
                  // Straight into the secret's own bytes, which wipe themselves, and by way of no other buffer.
                  for (std::size_t index = 0; index < std::min<std::size_t>(_secret.byteCount, SIGNING_SECRET_BYTES_MAX); ++index)
                  {
                    _archive.U8(_secret.bytes[index]);
                  }
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DeviceKeys>& _keys) noexcept
{
  _archive.Enumerated(_keys.sealing);
  DescribeName(_archive, _keys.identity);
  DescribeName(_archive, _keys.device);
  DescribeName(_archive, _keys.certificate);
  DescribeSecrets(_archive, _keys.deviceKeys);
  DescribeSecrets(_archive, _keys.workingKeys);
  DescribeSecrets(_archive, _keys.unwrappingKeys);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MachineKeys>& _keys) noexcept
{
  _archive.Enumerated(_keys.sealing);
  DescribeSecrets(_archive, _keys.signingKeys);
  DescribeSecrets(_archive, _keys.unwrappingKeys);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StandingKeys>& _keys) noexcept
{
  _archive.Bytes(_keys.certificate, 1, STANDING_KEYS_PART_BYTES_MAX);
  _archive.Bytes(_keys.signatures, 1, STANDING_KEYS_PART_BYTES_MAX);
  DescribeSecrets(_archive, _keys.secrets);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NewsLockedFor>& _news) noexcept
{
  _archive.List(_news.events, 1, NEWS_LOCKED_FOR_MAX, [&_archive](auto& _event) { DescribeName(_archive, _event); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TimeFloor>& _floor) noexcept
{
  DescribeTime(_archive, _floor.timeNanoseconds);
  _archive.U64(_floor.loweredToNanoseconds);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceKeys(const DeviceKeys& _keys) noexcept
{
  return WriteRecord(_keys, DEVICE_KEYS_VERSION, DEVICE_KEYS_BYTES_MAX);
}

std::expected<DeviceKeys, EncodingFault> ReadDeviceKeys(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<DeviceKeys>(_bytes, DEVICE_KEYS_VERSION, DEVICE_KEYS_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteMachineKeys(const MachineKeys& _keys) noexcept
{
  return WriteRecord(_keys, MACHINE_KEYS_VERSION, DEVICE_KEYS_BYTES_MAX);
}

std::expected<MachineKeys, EncodingFault> ReadMachineKeys(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<MachineKeys>(_bytes, MACHINE_KEYS_VERSION, DEVICE_KEYS_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStandingKeys(const StandingKeys& _keys) noexcept
{
  return WriteRecord(_keys, STANDING_KEYS_VERSION, STANDING_KEYS_BYTES_MAX);
}

std::expected<StandingKeys, EncodingFault> ReadStandingKeys(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<StandingKeys>(_bytes, STANDING_KEYS_VERSION, STANDING_KEYS_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNewsLockedFor(const NewsLockedFor& _news) noexcept
{
  return WriteRecord(_news, NEWS_LOCKED_FOR_VERSION, NEWS_LOCKED_FOR_BYTES_MAX);
}

std::expected<NewsLockedFor, EncodingFault> ReadNewsLockedFor(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NewsLockedFor>(_bytes, NEWS_LOCKED_FOR_VERSION, NEWS_LOCKED_FOR_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTimeFloor(const TimeFloor& _floor) noexcept
{
  return WriteRecord(_floor, TIME_FLOOR_VERSION, TIME_FLOOR_BYTES_MAX);
}

std::expected<TimeFloor, EncodingFault> ReadTimeFloor(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<TimeFloor>(_bytes, TIME_FLOOR_VERSION, TIME_FLOOR_BYTES_MAX);
}

} // namespace Neuron::Encoding
