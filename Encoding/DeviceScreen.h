// Encoding/DeviceScreen.h
//
// What is open on one device's screens (Design/Workspace.md, "The workspace"; ADR-087). It is the content of an object
// that the device decides alone and that belongs to no task, so arranging one device never rearranges another. Each
// version holds all of it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// An object of this type is a device's screen, as its creation states it.
inline constexpr std::uint32_t DEVICE_SCREEN_OBJECT_TYPE = 7;

inline constexpr std::uint16_t DEVICE_SCREEN_VERSION = 1;
inline constexpr std::size_t DEVICE_SCREEN_BYTES_MAX = std::size_t{256} * 1024;
inline constexpr std::size_t OPEN_VIEWS_MAX = 1024;
/// How far from the origin a view's corner may lie, in either direction, and how wide or high one may be.
inline constexpr std::int32_t VIEW_POSITION_MAX = 1'000'000;
inline constexpr std::uint32_t VIEW_SIZE_MAX = 65536;

/// A place on the desktop that the device's displays form together. Pixels at 96 to the inch; the origin is the first
/// display's top left corner. A display may be gone when this is read: the reader moves what would lie outside.
struct ViewPlace
{
  std::int32_t left = 0;
  std::int32_t top = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;

  bool operator==(const ViewPlace&) const = default;
};

struct OpenView
{
  Crypto::Hash256 task{};
  Crypto::Hash256 app{};
  ViewPlace place;

  bool operator==(const OpenView&) const = default;
};

struct DeviceScreen
{
  std::vector<OpenView> views; // from the front to the back

  bool operator==(const DeviceScreen&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceScreen(const DeviceScreen& _screen) noexcept;
[[nodiscard]] std::expected<DeviceScreen, EncodingFault> ReadDeviceScreen(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
