// Platform/StoreLog.cpp
#include "pch.h"

#include "Platform/StoreLog.h"

#include "Platform/Crc32c.h"
#include "Platform/Port.h"

#include <algorithm>

namespace Neuron::Platform
{

namespace
{

void PutU32(std::span<std::uint8_t> _bytes, std::uint32_t _value) noexcept
{
  for (std::size_t index = 0; index < 4; ++index)
    _bytes[index] = static_cast<std::uint8_t>(_value >> (8u * index));
}

std::uint32_t GetU32(std::span<const std::uint8_t> _bytes) noexcept
{
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < 4; ++index)
    value |= static_cast<std::uint32_t>(_bytes[index]) << (8u * index);
  return value;
}

/// The CRC of a record: of the four bytes that hold its length, and of its bytes.
std::uint32_t RecordCrc(std::span<const std::uint8_t> _length, std::span<const std::uint8_t> _bytes) noexcept
{
  return Crc32c(Crc32c(0, _length), _bytes);
}

} // namespace

void FrameRecord(std::span<std::uint8_t> _framed) noexcept
{
  const auto bytes = _framed.subspan(STORE_RECORD_HEADER_BYTES);
  PutU32(_framed, static_cast<std::uint32_t>(bytes.size()));
  PutU32(_framed.subspan(4), RecordCrc(_framed.first(4), bytes));
}

StoreLog::StoreLog(StoreFile& _file) noexcept
  : m_file(_file)
{
}

std::expected<void, PortFault> StoreLog::Begin() noexcept
{
  if (m_phase != Phase::New)
    return Fail(PortFault::Closed);
  const auto size = m_file.SizeBytes();
  if (!size)
    return Fail(size.error());
  std::array<std::uint8_t, STORE_HEADER_BYTES> header{};
  const auto present = std::span(header).first(static_cast<std::size_t>(std::min<std::uint64_t>(*size, STORE_HEADER_BYTES)));
  if (!present.empty())
  {
    if (const auto read = m_file.Read(0, present); !read)
      return Fail(read.error());
  }
  m_sizeBytes = std::max<std::uint64_t>(*size, STORE_HEADER_BYTES);
  m_endBytes = STORE_HEADER_BYTES;
  if (*size < STORE_HEADER_BYTES || header != STORE_HEADER)
  {
    // A crash while the file was being made leaves it no longer than its header, with each byte of it written or
    // still zero. No record was ever durable in it, because the header is flushed before the store takes one. Anything
    // else is another version's, or was not made here.
    const auto written = std::span(STORE_HEADER).first(present.size());
    const bool isUnfinished =
      *size <= STORE_HEADER_BYTES && std::ranges::equal(present, written, [](std::uint8_t _present, std::uint8_t _written)
                                                        { return _present == _written || _present == 0; });
    if (!isUnfinished)
      return Fail(PortFault::Failed);
    if (const auto made = m_file.Write(0, STORE_HEADER); !made)
      return Fail(made.error());
  }
  m_phase = Phase::Reading;
  return {};
}

std::expected<std::optional<std::size_t>, PortFault> StoreLog::ReadRecord(std::vector<std::uint8_t>& _bytes) noexcept
{
  if (m_phase != Phase::Reading)
    return Fail(PortFault::Closed);
  const std::uint64_t leftBytes = m_sizeBytes - m_endBytes;
  if (leftBytes < STORE_RECORD_HEADER_BYTES)
    return std::nullopt;
  std::array<std::uint8_t, STORE_RECORD_HEADER_BYTES> header{};
  if (const auto read = m_file.Read(m_endBytes, header); !read)
    return Fail(read.error());
  const std::span<const std::uint8_t> headerBytes(header);
  const std::uint32_t lengthBytes = GetU32(headerBytes);
  // Checked before anything is allocated for it (AGENTS.md R16).
  if (lengthBytes > STORE_RECORD_BYTES_MAX || lengthBytes > leftBytes - STORE_RECORD_HEADER_BYTES)
    return std::nullopt;

  const std::size_t before = _bytes.size();
  _bytes.resize(before + lengthBytes);
  const auto record = std::span(_bytes).subspan(before);
  if (lengthBytes != 0)
  {
    if (const auto read = m_file.Read(m_endBytes + STORE_RECORD_HEADER_BYTES, record); !read)
      return Fail(read.error());
  }
  if (RecordCrc(headerBytes.first(4), record) != GetU32(headerBytes.subspan(4)))
  {
    _bytes.resize(before);
    return std::nullopt;
  }
  m_endBytes += STORE_RECORD_HEADER_BYTES + lengthBytes;
  ++m_recordCount;
  return lengthBytes;
}

std::expected<std::uint64_t, PortFault> StoreLog::FinishReading() noexcept
{
  if (m_phase != Phase::Reading)
    return Fail(PortFault::Closed);
  const std::uint64_t cutBytes = m_sizeBytes - m_endBytes;
  if (cutBytes != 0)
  {
    if (const auto cut = m_file.Cut(m_endBytes); !cut)
      return Fail(cut.error());
  }
  // Durable before the first append. If the cut could still be undone by a crash, a new record written over the torn
  // one could end exactly where an old one begins, and that old one would come back.
  if (const auto flushed = m_file.Flush(); !flushed)
    return Fail(flushed.error());
  m_durableCount = m_recordCount;
  m_phase = Phase::Open;
  return cutBytes;
}

std::expected<void, PortFault> StoreLog::Append(std::span<const std::uint8_t> _framed, std::uint64_t _recordCount) noexcept
{
  if (m_phase != Phase::Open)
    return Fail(PortFault::Closed);
  if (const auto written = m_file.Write(m_endBytes, _framed); !written)
    return Fail(written.error());
  m_endBytes += _framed.size();
  m_recordCount += _recordCount;
  return {};
}

std::expected<void, PortFault> StoreLog::Flush() noexcept
{
  if (m_phase != Phase::Open)
    return Fail(PortFault::Closed);
  if (const auto flushed = m_file.Flush(); !flushed)
    return Fail(flushed.error());
  m_durableCount = m_recordCount;
  return {};
}

std::uint64_t StoreLog::RecordCount() const noexcept
{
  return m_recordCount;
}

std::uint64_t StoreLog::DurableCount() const noexcept
{
  return m_durableCount;
}

std::unexpected<PortFault> StoreLog::Fail(PortFault _fault) noexcept
{
  m_phase = Phase::Failed;
  return std::unexpected(_fault);
}

} // namespace Neuron::Platform
