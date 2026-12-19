// CoreLibrary/ByteReader.cpp
#include "pch.h"
#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/LittleEndian.h"
#include "CoreLibrary/Machine.h"

namespace Neuron::CoreLibrary
{

ByteReader::ByteReader(std::span<const std::uint8_t> _bytes) noexcept
  : m_bytes(_bytes)
{
}

std::size_t ByteReader::PositionBytes() const noexcept
{
  return m_positionBytes;
}

std::size_t ByteReader::RemainingBytes() const noexcept
{
  return m_bytes.size() - m_positionBytes;
}

bool ByteReader::ReadU8(std::uint8_t& _outValue) noexcept
{
  if (RemainingBytes() < 1)
  {
    return false;
  }
  _outValue = m_bytes[m_positionBytes];
  m_positionBytes += 1;
  return true;
}

bool ByteReader::ReadU16(std::uint16_t& _outValue) noexcept
{
  if (RemainingBytes() < 2)
  {
    return false;
  }
  _outValue = LoadLe16(m_bytes.data() + m_positionBytes);
  m_positionBytes += 2;
  return true;
}

bool ByteReader::ReadU32(std::uint32_t& _outValue) noexcept
{
  if (RemainingBytes() < 4)
  {
    return false;
  }
  _outValue = LoadLe32(m_bytes.data() + m_positionBytes);
  m_positionBytes += 4;
  return true;
}

bool ByteReader::ReadU64(std::uint64_t& _outValue) noexcept
{
  if (RemainingBytes() < 8)
  {
    return false;
  }
  _outValue = LoadLe64(m_bytes.data() + m_positionBytes);
  m_positionBytes += 8;
  return true;
}

bool ByteReader::ReadBytes(std::size_t _byteCount, std::span<const std::uint8_t>& _outBytes) noexcept
{
  if (RemainingBytes() < _byteCount)
  {
    return false;
  }
  _outBytes = m_bytes.subspan(m_positionBytes, _byteCount);
  m_positionBytes += _byteCount;
  return true;
}

bool ByteReader::SkipZeroPadding(std::size_t _multiple) noexcept
{
  if (_multiple == 0)
  {
    return false;
  }
  const std::size_t remainder = m_positionBytes % _multiple;
  if (remainder == 0)
  {
    return true;
  }
  const std::size_t paddingBytes = _multiple - remainder;
  if (RemainingBytes() < paddingBytes)
  {
    return false;
  }
  for (std::size_t index = 0; index < paddingBytes; ++index)
  {
    if (m_bytes[m_positionBytes + index] != 0)
    {
      return false;
    }
  }
  m_positionBytes += paddingBytes;
  return true;
}

} // namespace Neuron::CoreLibrary
