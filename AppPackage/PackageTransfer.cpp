// AppPackage/PackageTransfer.cpp
#include "pch.h"
#include "AppPackage/PackageTransfer.h"

#include "CoreLibrary/LittleEndian.h"
#include "Platform/PortFault.h"

#include <algorithm>
#include <array>
#include <utility>

namespace Neuron::AppPackage
{

static_assert(PACKAGE_PIECE_BYTES <= Platform::CHANNEL_MESSAGE_BYTES_MAX);
static_assert(PACKAGE_BYTES_MAX % PACKAGE_PIECE_BYTES == 0);

TransferState PackageReceiver::Take(std::span<const std::uint8_t> _message) noexcept
{
  if (m_isOver)
  {
    return TransferState::Broken;
  }
  if (m_sizeBytes == 0)
  {
    m_isOver = true;
    if (_message.size() != PACKAGE_SIZE_BYTES)
    {
      return TransferState::Broken;
    }
    m_sizeBytes = CoreLibrary::LoadLe64(_message.data());
    if (m_sizeBytes > PACKAGE_BYTES_MAX)
    {
      return TransferState::TooLarge;
    }
    m_isOver = m_sizeBytes == 0;
    return m_isOver ? TransferState::Broken : TransferState::Under;
  }
  const std::uint64_t leftBytes = m_sizeBytes - m_bytes.size();
  if (_message.size() != std::min<std::uint64_t>(leftBytes, PACKAGE_PIECE_BYTES))
  {
    m_isOver = true;
    return TransferState::Broken;
  }
  m_bytes.insert(m_bytes.end(), _message.begin(), _message.end());
  m_isOver = m_bytes.size() == m_sizeBytes;
  return m_isOver ? TransferState::Whole : TransferState::Under;
}

std::vector<std::uint8_t> PackageReceiver::TakeBytes() noexcept
{
  return std::exchange(m_bytes, {});
}

PackageSender::PackageSender(std::vector<std::uint8_t> _bytes) noexcept
  : m_bytes(std::move(_bytes))
{
}

TransferState PackageSender::Send(Platform::Port& _port, Platform::ChannelId _channel) noexcept
{
  while (!m_isSizeSent || m_sentBytes < m_bytes.size())
  {
    std::array<std::uint8_t, PACKAGE_SIZE_BYTES> size{};
    CoreLibrary::StoreLe64(size.data(), m_bytes.size());
    const std::span<const std::uint8_t> message =
      m_isSizeSent
        ? std::span<const std::uint8_t>(m_bytes).subspan(m_sentBytes, std::min(m_bytes.size() - m_sentBytes, PACKAGE_PIECE_BYTES))
        : std::span<const std::uint8_t>(size);
    if (const auto sent = _port.Send(_channel, message); !sent)
    {
      return sent.error() == Platform::PortFault::Full ? TransferState::Under : TransferState::Broken;
    }
    m_sentBytes += m_isSizeSent ? message.size() : 0;
    m_isSizeSent = true;
  }
  return TransferState::Whole;
}

} // namespace Neuron::AppPackage
