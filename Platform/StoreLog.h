// Platform/StoreLog.h
//
// A byte store as records in a file: the framing of ADR-025, and the order of writing, cutting and flushing that makes
// a record durable or absent (ADR-035). It is the same on every platform. A port runs it where waiting for a disk is
// allowed, which is on a thread of the port's own, and hands it the platform's file as a StoreFile.
//
// The file begins with STORE_HEADER: "NCSTORE" and a zero, the version as a little-endian u32, and a zero u32. Each
// record after it is its length as a little-endian u32, the CRC-32C of those four bytes and the record's bytes as a
// little-endian u32, and the record's bytes. The first record that is not whole ends the store.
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
inline constexpr std::array<std::uint8_t, STORE_HEADER_BYTES> STORE_HEADER = {'N', 'C', 'S', 'T', 'O', 'R', 'E', 0, 1, 0, 0, 0, 0, 0, 0, 0};
/// What stands before each record's bytes: its length and its CRC.
inline constexpr std::size_t STORE_RECORD_HEADER_BYTES = 8;

/// Fills in what stands before a record: the first STORE_RECORD_HEADER_BYTES of _framed are written, over the
/// record's bytes that follow them, of which there are at most STORE_RECORD_BYTES_MAX.
void FrameRecord(std::span<std::uint8_t> _framed) noexcept;

/// One store, from opening its file to the first failure. The calls come in this order: Begin; ReadRecord until it
/// has no more; FinishReading; then Append and Flush. After a call has failed every later one answers Closed and does
/// nothing to the file: a flush that failed is never repeated, because the platform may have dropped what it could not
/// write and would then answer that all is well (Design/Objects.md, "Durability"). The file is opened again instead.
class StoreLog
{
public:
  explicit StoreLog(StoreFile& _file) noexcept;

  /// Checks what the file begins with, or writes it if the file is new or a crash stopped it being made. A file that
  /// begins with anything else is not one this build can read: Failed, and nothing in it is changed.
  [[nodiscard]] std::expected<void, PortFault> Begin() noexcept;

  /// Adds the next record's bytes to the end of _bytes and returns how many there were, or nothing once no whole
  /// record is left. A read the platform failed is a failure and never the end: a disk that would not answer must not
  /// get its records cut off.
  [[nodiscard]] std::expected<std::optional<std::size_t>, PortFault> ReadRecord(std::vector<std::uint8_t>& _bytes) noexcept;

  /// Cuts off everything after the last whole record and makes what is left durable, and returns how much was cut.
  /// It flushes even when it cut nothing: a process that ended without flushing leaves records that can be read and
  /// that a loss of power would still take.
  [[nodiscard]] std::expected<std::uint64_t, PortFault> FinishReading() noexcept;

  /// Writes records already framed, one after another, at the end.
  [[nodiscard]] std::expected<void, PortFault> Append(std::span<const std::uint8_t> _framed, std::uint64_t _recordCount) noexcept;

  /// Makes every record appended so far durable.
  [[nodiscard]] std::expected<void, PortFault> Flush() noexcept;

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

  [[nodiscard]] std::unexpected<PortFault> Fail(PortFault _fault) noexcept;

  StoreFile& m_file;
  Phase m_phase = Phase::New;
  std::uint64_t m_sizeBytes = 0; // the file's, while it is read
  std::uint64_t m_endBytes = 0;  // where the last whole record ends, and the next is written
  std::uint64_t m_recordCount = 0;
  std::uint64_t m_durableCount = 0;
};

} // namespace Neuron::Platform
