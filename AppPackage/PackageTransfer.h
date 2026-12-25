// AppPackage/PackageTransfer.h
//
// How a package goes through a channel, from HandIn to Intake and from Intake to the runtime (ADR-142): one message with
// its size as a little-endian u64, and then its bytes in messages of exactly PACKAGE_PIECE_BYTES, the last one shorter.
//
// It is not the IPC between the services: whoever sends may be anybody, so there is as little as possible to read. Since
// every piece but the last has the one size, a package is never more than PACKAGE_PIECES_MAX messages.
#pragma once

#include "AppPackage/PackageFile.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::AppPackage
{

inline constexpr std::size_t PACKAGE_SIZE_BYTES = 8;
inline constexpr std::size_t PACKAGE_PIECE_BYTES = std::size_t{256} * 1024;
inline constexpr std::size_t PACKAGE_PIECES_MAX = PACKAGE_BYTES_MAX / PACKAGE_PIECE_BYTES;

enum class TransferState : std::uint8_t
{
  Under,    // more is to come, or to be sent once there is room
  Whole,    // all of it is here, or is sent
  TooLarge, // the size it was announced with is more than a package may have. Nothing of it was taken
  Broken    // a message that has no place here, or the other end is gone
};

/// Takes a package in. It allocates for what has arrived and never for what was announced.
class PackageReceiver
{
public:
  /// The next message. After any answer but Under there is no next one: what comes is Broken.
  [[nodiscard]] TransferState Take(std::span<const std::uint8_t> _message) noexcept;

  /// The bytes, once they are whole. They are the caller's then.
  [[nodiscard]] std::vector<std::uint8_t> TakeBytes() noexcept;

private:
  std::uint64_t m_sizeBytes = 0; // zero until it was said
  bool m_isOver = false;
  std::vector<std::uint8_t> m_bytes;
};

/// Sends a package, as fast as the channel takes it.
class PackageSender
{
public:
  explicit PackageSender(std::vector<std::uint8_t> _bytes) noexcept;

  /// Sends what the channel has room for. Under means to call it again after ChannelWritable.
  [[nodiscard]] TransferState Send(Platform::Port& _port, Platform::ChannelId _channel) noexcept;

private:
  std::vector<std::uint8_t> m_bytes;
  std::size_t m_sentBytes = 0;
  bool m_isSizeSent = false;
};

} // namespace Neuron::AppPackage
