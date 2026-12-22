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

void PutU64(std::span<std::uint8_t> _bytes, std::uint64_t _value) noexcept
{
  PutU32(_bytes, static_cast<std::uint32_t>(_value));
  PutU32(_bytes.subspan(4), static_cast<std::uint32_t>(_value >> 32u));
}

std::uint64_t GetU64(std::span<const std::uint8_t> _bytes) noexcept
{
  return GetU32(_bytes) | (static_cast<std::uint64_t>(GetU32(_bytes.subspan(4))) << 32u);
}

/// Reads into _bytes, a page at a time, and leaves a page the disk can no longer read as the zeros it was.
std::expected<void, PortFault> ReadPages(StoreFile& _file, std::span<std::uint8_t> _bytes) noexcept
{
  for (std::size_t offset = 0; offset < _bytes.size(); offset += STORE_PAGE_BYTES)
  {
    const auto page = _bytes.subspan(offset, std::min(STORE_PAGE_BYTES, _bytes.size() - offset));
    const auto read = _file.Read(offset, page);
    if (!read && read.error() != PortFault::Damaged)
      return read;
    if (!read)
      std::ranges::fill(page, std::uint8_t{0});
  }
  return {};
}

/// What a file begins with, up to where its records do.
std::expected<std::vector<std::uint8_t>, PortFault> ReadStart(StoreFile& _file, std::uint64_t _sizeBytes) noexcept
{
  std::vector<std::uint8_t> start(static_cast<std::size_t>(std::min<std::uint64_t>(_sizeBytes, STORE_RECORDS_OFFSET)));
  if (const auto read = ReadPages(_file, start); !read)
    return std::unexpected(read.error());
  return start;
}

bool HasHeader(std::span<const std::uint8_t> _start) noexcept
{
  return _start.size() >= STORE_HEADER_BYTES && std::ranges::equal(_start.first(STORE_HEADER_BYTES), STORE_HEADER);
}

bool IsRemoved(std::span<const std::uint8_t> _start) noexcept
{
  return _start.size() >= STORE_REMOVAL_MARK_OFFSET + STORE_REMOVAL_MARK.size() &&
         std::ranges::equal(_start.subspan(STORE_REMOVAL_MARK_OFFSET, STORE_REMOVAL_MARK.size()), STORE_REMOVAL_MARK);
}

/// Whether a file is a store whose making a crash cut short. It is no longer than an empty store, and each byte of it is
/// an empty store's or still zero. No record was ever durable in it, because all of an empty store is flushed before it
/// takes one.
bool IsUnfinished(std::uint64_t _sizeBytes, std::span<const std::uint8_t> _start) noexcept
{
  const std::vector<std::uint8_t> empty = EmptyStoreFile();
  return _sizeBytes <= empty.size() &&
         std::ranges::equal(_start, std::span(empty).first(_start.size()),
                            [](std::uint8_t _present, std::uint8_t _written) { return _present == _written || _present == 0; });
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

std::array<std::uint8_t, STORE_DURABLE_MARK_BYTES> DurableMark(std::uint64_t _endBytes, std::uint64_t _recordCount) noexcept
{
  std::array<std::uint8_t, STORE_DURABLE_MARK_BYTES> mark{};
  const std::span bytes(mark);
  PutU64(bytes, _endBytes);
  PutU64(bytes.subspan(8), _recordCount);
  PutU32(bytes.subspan(16), Crc32c(0, bytes.first(16)));
  return mark;
}

std::vector<std::uint8_t> EmptyStoreFile() noexcept
{
  std::vector<std::uint8_t> file(STORE_RECORDS_OFFSET);
  const std::span bytes(file);
  std::ranges::copy(STORE_HEADER, bytes.begin());
  for (const std::size_t offset : STORE_DURABLE_MARK_OFFSETS)
    std::ranges::copy(DurableMark(STORE_RECORDS_OFFSET, 0), bytes.subspan(offset).begin());
  return file;
}

std::expected<void, PortFault> RemoveStoreFile(StoreFile& _file) noexcept
{
  const auto size = _file.SizeBytes();
  if (!size)
    return std::unexpected(size.error());
  const auto start = ReadStart(_file, *size);
  if (!start)
    return std::unexpected(start.error());
  if (!HasHeader(*start))
  {
    // A store that was never made is gone already.
    if (IsUnfinished(*size, *start))
      return {};
    return std::unexpected(PortFault::Damaged);
  }
  // The mark decides, and is durable before anything else is touched. A file is not made shorter in one step that a
  // crash either did or did not take, and half of it would be a damaged store.
  // A damaged file can be too short to have a place for the mark, and is filled with zeros up to it.
  std::vector<std::uint8_t> mark(
    static_cast<std::size_t>(STORE_REMOVAL_MARK_OFFSET - std::min<std::uint64_t>(*size, STORE_REMOVAL_MARK_OFFSET)));
  const std::uint64_t offset = STORE_REMOVAL_MARK_OFFSET - mark.size();
  mark.insert(mark.end(), STORE_REMOVAL_MARK.begin(), STORE_REMOVAL_MARK.end());
  if (const auto written = _file.Write(offset, mark); !written)
    return written;
  if (const auto flushed = _file.Flush(); !flushed)
    return flushed;
  if (*size <= STORE_RECORDS_OFFSET)
    return {};
  if (const auto cut = _file.Cut(STORE_RECORDS_OFFSET); !cut)
    return cut;
  return _file.Flush();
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
  const auto start = ReadStart(m_file, *size);
  if (!start)
    return Fail(start.error());
  m_sizeBytes = *size;
  m_endBytes = STORE_RECORDS_OFFSET;
  m_mark = {.endBytes = STORE_RECORDS_OFFSET, .recordCount = 0};

  std::expected<void, PortFault> begun;
  if (HasHeader(*start) && IsRemoved(*start))
    begun = MakeAgain();
  else if (IsUnfinished(*size, *start))
    begun = Make();
  else
    begun = TakeMarks(*start);
  if (!begun)
    return Fail(begun.error());
  m_phase = Phase::Reading;
  return {};
}

/// Writes an empty store over a file that never held one.
std::expected<void, PortFault> StoreLog::Make() noexcept
{
  m_sizeBytes = STORE_RECORDS_OFFSET;
  return m_file.Write(0, EmptyStoreFile());
}

/// Makes an empty store of a removed one. It stays removed until all else is durable, so a crash leaves it removed or
/// empty.
std::expected<void, PortFault> StoreLog::MakeAgain() noexcept
{
  if (m_sizeBytes > STORE_RECORDS_OFFSET)
  {
    if (const auto cut = m_file.Cut(STORE_RECORDS_OFFSET); !cut)
      return cut;
  }
  m_sizeBytes = STORE_RECORDS_OFFSET;
  const std::vector<std::uint8_t> empty = EmptyStoreFile();
  const std::span bytes(empty);
  if (const auto marked = m_file.Write(0, bytes.first(STORE_REMOVAL_MARK_OFFSET)); !marked)
    return marked;
  if (const auto flushed = m_file.Flush(); !flushed)
    return flushed;
  return m_file.Write(STORE_REMOVAL_MARK_OFFSET, bytes.subspan(STORE_REMOVAL_MARK_OFFSET));
}

/// Learns from the durable marks how far the file must hold whole records. Only one is written between two flushes, so a
/// crash harms at most one of them.
std::expected<void, PortFault> StoreLog::TakeMarks(std::span<const std::uint8_t> _start) noexcept
{
  if (!HasHeader(_start) || _start.size() < STORE_RECORDS_OFFSET)
    return std::unexpected(PortFault::Damaged);
  bool isMarked = false;
  for (std::size_t index = 0; index < STORE_DURABLE_MARK_OFFSETS.size(); ++index)
  {
    const auto bytes = _start.subspan(STORE_DURABLE_MARK_OFFSETS[index], STORE_DURABLE_MARK_BYTES);
    const Mark mark{.endBytes = GetU64(bytes), .recordCount = GetU64(bytes.subspan(8))};
    const bool isWhole = std::ranges::equal(bytes, DurableMark(mark.endBytes, mark.recordCount));
    if (!isWhole || mark.endBytes < STORE_RECORDS_OFFSET || (isMarked && mark.endBytes <= m_mark.endBytes))
      continue;
    m_mark = mark;
    m_markIndex = index;
    isMarked = true;
  }
  if (!isMarked || m_mark.endBytes > m_sizeBytes)
    return std::unexpected(PortFault::Damaged);
  return {};
}

std::expected<std::optional<std::size_t>, PortFault> StoreLog::ReadRecord(std::vector<std::uint8_t>& _bytes) noexcept
{
  if (m_phase != Phase::Reading)
    return Fail(PortFault::Closed);
  const std::size_t before = _bytes.size();
  const auto read = ReadWhole(m_endBytes, m_sizeBytes, _bytes);
  if (!read)
  {
    if (read.error() != PortFault::Damaged || m_endBytes < m_mark.endBytes)
      return Fail(read.error());
    return std::nullopt; // not known to have been durable: what a crash leaves
  }
  const std::size_t lengthBytes = _bytes.size() - before;
  const std::uint64_t endBytes = m_endBytes + STORE_RECORD_HEADER_BYTES + lengthBytes;
  // The durable records end where one of them does, and are as many as was said.
  if (m_endBytes < m_mark.endBytes &&
      (endBytes > m_mark.endBytes || (endBytes == m_mark.endBytes) != (m_recordCount + 1 == m_mark.recordCount)))
  {
    _bytes.resize(before);
    return Fail(PortFault::Damaged);
  }
  m_endBytes = endBytes;
  ++m_recordCount;
  return lengthBytes;
}

/// Adds the bytes of the record at _offset, which is at most _limitBytes, to _bytes. Damaged if no whole record is there
/// before _limitBytes, and then _bytes is as it was.
std::expected<void, PortFault> StoreLog::ReadWhole(std::uint64_t _offset, std::uint64_t _limitBytes,
                                                   std::vector<std::uint8_t>& _bytes) noexcept
{
  const std::uint64_t leftBytes = _limitBytes - _offset;
  if (leftBytes < STORE_RECORD_HEADER_BYTES)
    return std::unexpected(PortFault::Damaged);
  std::array<std::uint8_t, STORE_RECORD_HEADER_BYTES> header{};
  if (const auto read = m_file.Read(_offset, header); !read)
    return read;
  const std::span<const std::uint8_t> headerBytes(header);
  const std::uint32_t lengthBytes = GetU32(headerBytes);
  // Checked before anything is allocated for it (AGENTS.md R16).
  if (lengthBytes > STORE_RECORD_BYTES_MAX || lengthBytes > leftBytes - STORE_RECORD_HEADER_BYTES)
    return std::unexpected(PortFault::Damaged);

  const std::size_t before = _bytes.size();
  _bytes.resize(before + lengthBytes);
  const auto record = std::span(_bytes).subspan(before);
  std::expected<void, PortFault> read;
  if (lengthBytes != 0)
    read = m_file.Read(_offset + STORE_RECORD_HEADER_BYTES, record);
  if (read && RecordCrc(headerBytes.first(4), record) != GetU32(headerBytes.subspan(4)))
    read = std::unexpected(PortFault::Damaged);
  if (!read)
    _bytes.resize(before);
  return read;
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
  m_durableEndBytes = m_endBytes;
  m_phase = Phase::Open;
  if (const auto marked = MarkDurable(); !marked)
    return std::unexpected(marked.error());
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
  m_durableEndBytes = m_endBytes;
  return {};
}

std::expected<void, PortFault> StoreLog::MarkDurable() noexcept
{
  if (m_phase != Phase::Open)
    return Fail(PortFault::Closed);
  if (m_mark.endBytes == m_durableEndBytes)
    return {};
  // Over the mark that reaches less far. The other is durable: a flush came after it was written, or it would reach as
  // far as this one.
  const std::size_t index = 1 - m_markIndex;
  if (const auto written = m_file.Write(STORE_DURABLE_MARK_OFFSETS[index], DurableMark(m_durableEndBytes, m_durableCount)); !written)
    return Fail(written.error());
  m_mark = {.endBytes = m_durableEndBytes, .recordCount = m_durableCount};
  m_markIndex = index;
  return {};
}

std::expected<void, PortFault> StoreLog::ReadBack(std::uint64_t _offset, std::vector<std::uint8_t>& _bytes) noexcept
{
  if (m_phase != Phase::Open)
    return std::unexpected(PortFault::Closed);
  if (_offset < STORE_RECORDS_OFFSET || _offset >= m_endBytes)
    return std::unexpected(PortFault::Invalid);
  return ReadWhole(_offset, m_endBytes, _bytes);
}

std::uint64_t StoreLog::EndBytes() const noexcept
{
  return m_endBytes;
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
