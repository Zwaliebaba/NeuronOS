// Encoding/DeviceScreen.cpp
#include "pch.h"
#include "Encoding/DeviceScreen.h"
#include "Encoding/SharedLayouts.h"

#include <bit>

namespace Neuron::Encoding
{
namespace
{

/// A signed coordinate, as the four bytes of its two's complement.
template <class Archive> void DescribePosition(Archive& _archive, typename Archive::template Field<std::int32_t>& _position) noexcept
{
  auto bits = std::bit_cast<std::uint32_t>(_position);
  _archive.U32(bits);
  if constexpr (Archive::IS_READER)
  {
    _position = std::bit_cast<std::int32_t>(bits);
  }
  _archive.Require(_position >= -VIEW_POSITION_MAX && _position <= VIEW_POSITION_MAX, EncodingFault::SizeOutOfRange);
}

template <class Archive> void DescribeSize(Archive& _archive, typename Archive::template Field<std::uint32_t>& _size) noexcept
{
  _archive.U32(_size);
  _archive.Require(_size >= 1 && _size <= VIEW_SIZE_MAX, EncodingFault::SizeOutOfRange);
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OpenView>& _view) noexcept
{
  DescribeName(_archive, _view.task);
  DescribeName(_archive, _view.app);
  DescribePosition(_archive, _view.place.left);
  DescribePosition(_archive, _view.place.top);
  DescribeSize(_archive, _view.place.width);
  DescribeSize(_archive, _view.place.height);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DeviceScreen>& _screen) noexcept
{
  _archive.List(_screen.views, 0, OPEN_VIEWS_MAX, [&_archive](auto& _view) { Describe(_archive, _view); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceScreen(const DeviceScreen& _screen) noexcept
{
  return WriteRecord(_screen, DEVICE_SCREEN_VERSION, DEVICE_SCREEN_BYTES_MAX);
}

std::expected<DeviceScreen, EncodingFault> ReadDeviceScreen(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<DeviceScreen>(_bytes, DEVICE_SCREEN_VERSION, DEVICE_SCREEN_BYTES_MAX);
}

} // namespace Neuron::Encoding
