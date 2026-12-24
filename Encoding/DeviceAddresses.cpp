// Encoding/DeviceAddresses.cpp
#include "pch.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{
namespace
{

template <class Archive, class Address> void DescribeAddress(Archive& _archive, Address& _address) noexcept
{
  for (auto& octet : _address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_address.portNumber);
  _archive.Require(_address.portNumber != 0, EncodingFault::Contradiction);
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DeviceAddresses>& _addresses) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_addresses.devices, 0, ADDRESSED_DEVICES_MAX,
                [&_archive, &previous](auto& _device)
                {
                  DescribeName(_archive, _device.device);
                  _archive.Require(previous < _device.device, EncodingFault::NotInOrder);
                  previous = _device.device;
                  _archive.List(_device.seen, 0, 1, [&_archive](auto& _address) { DescribeAddress(_archive, _address); });
                  _archive.List(_device.heard, 0, HEARD_ADDRESSES_MAX,
                                [&_archive](auto& _heard)
                                {
                                  DescribeName(_archive, _heard.teller);
                                  DescribeAddress(_archive, _heard.address);
                                });
                  _archive.Require(!_device.seen.empty() || !_device.heard.empty(), EncodingFault::Contradiction);
                  _archive.Require(_device.heard.size() < 2 || _device.heard[0].teller != _device.heard[1].teller,
                                   EncodingFault::Contradiction);
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceAddresses(const DeviceAddresses& _addresses) noexcept
{
  return WriteRecord(_addresses, DEVICE_ADDRESSES_VERSION, DEVICE_ADDRESSES_BYTES_MAX);
}

std::expected<DeviceAddresses, EncodingFault> ReadDeviceAddresses(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<DeviceAddresses>(_bytes, DEVICE_ADDRESSES_VERSION, DEVICE_ADDRESSES_BYTES_MAX);
}

} // namespace Neuron::Encoding
