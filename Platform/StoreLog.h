// Platform/StoreLog.h
//
// A byte store as records in a file: the framing of ADR-025, and the order of writing, cutting and flushing that makes
// a record durable or absent (ADR-035). It is the same on every platform. A port runs it where waiting for a disk is
// allowed, which is on a thread of the port's own, and hands it the platform's file as a StoreFile.
//
// The file begins with four pages of STORE_PAGE_BYTES, zero where nothing is said here (ADR-112):
//   the first holds STORE_HEADER: "NCSTORE" and a zero, the version as a little-endian u32, and a zero u32;
//   the second and the third each hold a durable mark: where the durable records end, as a little-endian u64, how many
//     they are, as another, and the CRC-32C of those sixteen bytes, as a u32;
//   the fourth holds STORE_REMOVAL_MARK if the store is removed (ADR-113).
// Each record after them is its length as a little-endian u32, the CRC-32C of those four bytes and the record's bytes as
// a little-endian u32, and the record's bytes.
//
// A record that is not whole is damage if it begins before the end a durable mark gives, and the store is refused then.
// After that end it is what a crash leaves, and ends the store.
//
// It is a parser of bytes from storage, so Fuzz/StoreFuzz runs it on made-up files (AGENTS.md §3).
#pragma once

#include "Platform/PortFault.h"
#include "Platform/StoreFile.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Platform
{

inline constexpr std::size_t STORE_HEADER_BYTES = 16;
inline constexpr std::array<std::uint8_t, STORE_HEADER_BYTES> STORE_HEADER = {'N', 'C', 'S', 'T', 'O', 'R', 'E', 0, 2, 0, 0, 0, 0, 0, 0, 0};
/// Each mark has a page to itself, so that a write of one that a crash cut short harms nothing else.
inline constexpr std::size_t STORE_PAGE_BYTES = 4096;
inline constexpr std::array<std::size_t, 2> STORE_DURABLE_MARK_OFFSETS = {STORE_PAGE_BYTES, 2 * STORE_PAGE_BYTES};
inline constexpr std::size_t STORE_DURABLE_MARK_BYTES = 20;
inline constexpr std::size_t STORE_REMOVAL_MARK_OFFSET = 3 * STORE_PAGE_BYTES;
inline constexpr std::array<std::uint8_t, 16> STORE_REMOVAL_MARK = {'N', 'C', 'S', 'T', 'O', 'R', 'E', ' ',
                                                                    'r', 'e', 'm', 'o', 'v', 'e', 'd', '.'};
/// Where the first record begins.
inline constexpr std::size_t STORE_RECORDS_OFFSET = 4 * STORE_PAGE_BYTES;
/// What stands before each record's bytes: its length and its CRC.
inline constexpr std::size_t STORE_RECORD_HEADER_BYTES = 8;

/// Fills in what stands before a record: the first STORE_RECORD_HEADER_BYTES of _framed are written, over the
/// record's bytes that follow them, of which there are at most STORE_RECORD_BYTES_MAX.
void FrameRecord(std::span<std::uint8_t> _framed) noexcept;

/// A durable mark: the records up to _endBytes, _recordCount of them, are durable.
[[nodiscard]] std::array<std::uint8_t, STORE_DURABLE_MARK_BYTES> DurableMark(std::uint64_t _endBytes, std::uint64_t _recordCount) noexcept;

/// The file of a store with no records: its first STORE_RECORDS_OFFSET bytes.
[[nodiscard]] std::vector<std::uint8_t> EmptyStoreFile() noexcept;

/// Removes a store and frees the space of its records (ADR-113). A crash meanwhile leaves the store whole or gone, and
/// once this has succeeded it is gone. A file without the header is not a store this build can remove: Damaged, and
/// nothing in it is changed. The records themselves are not looked at, so a damaged store can be removed.
[[nodiscard]] std::expected<void, PortFault> RemoveStoreFile(StoreFile& _file) noexcept;

/// One store, from opening its file to the first failure. The calls come in this order: Begin; ReadRecord until it
/// has no more; FinishReading; then Append, Flush, MarkDurable and ReadBack. After a call but ReadBack has failed every
/// later one answers Closed and does nothing to the file: a flush that failed is never repeated, because the platform may
/// have dropped what it could not write and would then answer that all is well (Design/Objects.md, "Durability"). The
/// file is opened again instead.
class StoreLog
{
public:
  explicit StoreLog(StoreFile& _file) noexcept;

  /// Checks what the file begins with, or writes it if the file is new, a crash stopped it being made, or the store was
  /// removed. A file that begins with anything else is not one this build can read: Damaged, and nothing in it is
  /// changed.
  [[nodiscard]] std::expected<void, PortFault> Begin() noexcept;

  /// Adds the next record's bytes to the end of _bytes and returns how many there were, or nothing once no whole
  /// record is left. Damaged if a record that was durable is not whole, and then nothing in the file is changed. A read
  /// the platform failed is a failure and never the end: a disk that would not answer must not get its records cut off.
  [[nodiscard]] std::expected<std::optional<std::size_t>, PortFault> ReadRecord(std::vector<std::uint8_t>& _bytes) noexcept;

  /// Cuts off everything after the last whole record and makes what is left durable, and returns how much was cut.
  /// It flushes even when it cut nothing: a process that ended without flushing leaves records that can be read and
  /// that a loss of power would still take.
  [[nodiscard]] std::expected<std::uint64_t, PortFault> FinishReading() noexcept;

  /// Writes records already framed, one after another, at the end.
  [[nodiscard]] std::expected<void, PortFault> Append(std::span<const std::uint8_t> _framed, std::uint64_t _recordCount) noexcept;

  /// Makes every record appended so far durable.
  [[nodiscard]] std::expected<void, PortFault> Flush() noexcept;

  /// Notes in the file how far its records are durable, if it does not say so already. Until then a crash followed by
  /// damage to the last of them looks like the crash alone. Whoever waits for a flush need not wait for this too.
  [[nodiscard]] std::expected<void, PortFault> MarkDurable() noexcept;

  /// Adds the bytes of the record that begins at _offset, durable or not, to the end of _bytes. Invalid if no record can
  /// begin there, and Damaged if the one there is not whole. The store goes on after a failure.
  [[nodiscard]] std::expected<void, PortFault> ReadBack(std::uint64_t _offset, std::vector<std::uint8_t>& _bytes) noexcept;

  /// Where the last record read or appended ends, and the next one begins.
  [[nodiscard]] std::uint64_t EndBytes() const noexcept;

  /// The records read and appended, and how many of them are durable.
  [[nodiscard]] std::uint64_t RecordCount() const noexcept;
  [[nodiscard]] std::uint64_t DurableCount() const noexcept;

private:
  enum class Phase : std::uint8_t
  {
    New,
    Reading,
    Open,
    Failed
  };

  struct Mark
  {
    std::uint64_t endBytes;
    std::uint64_t recordCount;
  };

  [[nodiscard]] std::expected<void, PortFault> Make() noexcept;
  [[nodiscard]] std::expected<void, PortFault> MakeAgain() noexcept;
  [[nodiscard]] std::expected<void, PortFault> TakeMarks(std::span<const std::uint8_t> _start) noexcept;
  [[nodiscard]] std::expected<void, PortFault> ReadWhole(std::uint64_t _offset, std::uint64_t _limitBytes,
                                                         std::vector<std::uint8_t>& _bytes) noexcept;
  [[nodiscard]] std::unexpected<PortFault> Fail(PortFault _fault) noexcept;

  StoreFile& m_file;
  Phase m_phase = Phase::New;
  std::uint64_t m_sizeBytes = 0; // the file's, while it is read
  std::uint64_t m_endBytes = 0;  // where the last whole record ends, and the next is written
  std::uint64_t m_recordCount = 0;
  std::uint64_t m_durableCount = 0;
  std::uint64_t m_durableEndBytes = 0;
  Mark m_mark{};               // the one that reaches furthest
  std::size_t m_markIndex = 0; // which of the two it is; the next is written over the other
};

} // namespace Neuron::Platform
