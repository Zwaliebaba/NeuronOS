// CoreLibrary/ByteWriter.cpp
#include "pch.h"
#include "CoreLibrary/ByteWriter.h"
#include "CoreLibrary/LittleEndian.h"

#include <array>
#include <utility>

namespace Neuron::CoreLibrary
{

ByteWriter::ByteWriter(std::size_t _maxBytes) noexcept
  : m_maxBytes(_maxBytes)
{
}

bool ByteWriter::Reserve(std::size_t _byteCount) noexcept
{
  if (m_failed || _byteCount > m_maxBytes - m_bytes.size())
  {
    m_failed = true;
    return false;
  }
  return true;
}

void ByteWriter::WriteU8(std::uint8_t _value) noexcept
{
  if (Reserve(1))
  {
    m_bytes.push_back(_value);
  }
}

void ByteWriter::WriteU16(std::uint16_t _value) noexcept
{
  std::array<std::uint8_t, 2> bytes{};
  StoreLe16(bytes.data(), _value);
  WriteBytes(bytes);
}

void ByteWriter::WriteU32(std::uint32_t _value) noexcept
{
  std::array<std::uint8_t, 4> bytes{};
  StoreLe32(bytes.data(), _value);
  WriteBytes(bytes);
}

void ByteWriter::WriteU64(std::uint64_t _value) noexcept
{
  std::array<std::uint8_t, 8> bytes{};
  StoreLe64(bytes.data(), _value);
  WriteBytes(bytes);
}

void ByteWriter::WriteBytes(std::span<const std::uint8_t> _bytes) noexcept
{
  if (Reserve(_bytes.size()))
  {
    m_bytes.insert(m_bytes.end(), _bytes.begin(), _bytes.end());
  }
}

void ByteWriter::WriteZeros(std::size_t _byteCount) noexcept
{
  if (Reserve(_byteCount))
  {
    m_bytes.resize(m_bytes.size() + _byteCount, 0);
  }
}

void ByteWriter::PadWithZeros(std::size_t _multiple) noexcept
{
  if (_multiple == 0)
  {
    m_failed = true;
    return;
  }
  const std::size_t remainder = m_bytes.size() % _multiple;
  if (remainder != 0)
  {
    WriteZeros(_multiple - remainder);
  }
}

void ByteWriter::PatchU32(std::size_t _offsetBytes, std::uint32_t _value) noexcept
{
  if (m_failed || m_bytes.size() < 4 || _offsetBytes > m_bytes.size() - 4)
  {
    m_failed = true;
    return;
  }
  StoreLe32(m_bytes.data() + _offsetBytes, _value);
}

void ByteWriter::PatchU64(std::size_t _offsetBytes, std::uint64_t _value) noexcept
{
  if (m_failed || m_bytes.size() < 8 || _offsetBytes > m_bytes.size() - 8)
  {
    m_failed = true;
    return;
  }
  StoreLe64(m_bytes.data() + _offsetBytes, _value);
}

bool ByteWriter::Failed() const noexcept
{
  return m_failed;
}

std::size_t ByteWriter::SizeBytes() const noexcept
{
  return m_bytes.size();
}

std::span<const std::uint8_t> ByteWriter::Bytes() const noexcept
{
  return m_bytes;
}

std::vector<std::uint8_t> ByteWriter::TakeBytes() noexcept
{
  return std::exchange(m_bytes, {});
}

} // namespace Neuron::CoreLibrary
