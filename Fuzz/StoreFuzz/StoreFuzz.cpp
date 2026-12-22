// Fuzz/StoreFuzz/StoreFuzz.cpp
//
// The fuzz target of the store reader (AGENTS.md §3; ADR-035): libFuzzer hands Platform::StoreLog a file it has made
// up, as a crash or a failing disk might leave one, and this checks what comes of opening it. A file that is refused is
// left as it was. One that is opened holds exactly the records that were read from it, framed as the port frames them,
// and nothing else: every byte is accounted for as a record's or as cut, and opening it again gives the same records
// and cuts nothing. Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Platform/Port.h"
#include "Platform/StoreFile.h"
#include "Platform/StoreLog.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::StoreFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

/// A file in memory, which requires of its user what StoreFile does.
class MemoryFile final : public Platform::StoreFile
{
public:
  explicit MemoryFile(std::vector<std::uint8_t> _bytes)
    : m_bytes(std::move(_bytes))
  {
  }

  [[nodiscard]] const std::vector<std::uint8_t>& Bytes() const noexcept
  {
    return m_bytes;
  }

  std::expected<std::uint64_t, Platform::PortFault> SizeBytes() noexcept override
  {
    return m_bytes.size();
  }

  std::expected<void, Platform::PortFault> Read(std::uint64_t _offset, std::span<std::uint8_t> _bytes) noexcept override
  {
    Require(_offset <= m_bytes.size() && _bytes.size() <= m_bytes.size() - _offset);
    std::ranges::copy(std::span(m_bytes).subspan(static_cast<std::size_t>(_offset), _bytes.size()), _bytes.begin());
    return {};
  }

  std::expected<void, Platform::PortFault> Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept override
  {
    Require(_offset <= m_bytes.size());
    m_bytes.resize(std::max(m_bytes.size(), static_cast<std::size_t>(_offset) + _bytes.size()));
    std::ranges::copy(_bytes, m_bytes.begin() + static_cast<std::ptrdiff_t>(_offset));
    return {};
  }

  std::expected<void, Platform::PortFault> Cut(std::uint64_t _sizeBytes) noexcept override
  {
    Require(_sizeBytes <= m_bytes.size());
    m_bytes.resize(static_cast<std::size_t>(_sizeBytes));
    return {};
  }

  std::expected<void, Platform::PortFault> Flush() noexcept override
  {
    return {};
  }

private:
  std::vector<std::uint8_t> m_bytes;
};

struct Opened
{
  std::vector<std::uint8_t> file; // the header and the records read, framed again
  std::uint64_t recordCount = 0;
  std::uint64_t cutBytes = 0;
};

/// Opens the file as a port does, or nothing if it is refused.
std::optional<Opened> Open(MemoryFile& _file)
{
  Platform::StoreLog log(_file);
  if (!log.Begin())
  {
    return std::nullopt;
  }
  Opened opened;
  opened.file.assign(Platform::STORE_HEADER.begin(), Platform::STORE_HEADER.end());
  for (;;)
  {
    std::vector<std::uint8_t> framed(Platform::STORE_RECORD_HEADER_BYTES);
    const auto read = log.ReadRecord(framed);
    Require(read.has_value());
    if (!read->has_value())
    {
      Require(framed.size() == Platform::STORE_RECORD_HEADER_BYTES);
      break;
    }
    Require(**read <= Platform::STORE_RECORD_BYTES_MAX && framed.size() == Platform::STORE_RECORD_HEADER_BYTES + **read);
    Platform::FrameRecord(framed);
    opened.file.insert(opened.file.end(), framed.begin(), framed.end());
  }
  const auto cut = log.FinishReading();
  Require(cut.has_value());
  opened.recordCount = log.RecordCount();
  opened.cutBytes = *cut;
  return opened;
}

} // namespace
} // namespace Neuron::StoreFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::StoreFuzz;
  namespace Platform = Neuron::Platform;

  const std::vector<std::uint8_t> input(_data, _data + _size);
  Fuzz::MemoryFile file(input);
  const auto opened = Fuzz::Open(file);
  if (!opened)
  {
    Fuzz::Require(file.Bytes() == input);
    return 0;
  }
  Fuzz::Require(file.Bytes() == opened->file);
  Fuzz::Require(opened->file.size() + opened->cutBytes == std::max(_size, Platform::STORE_HEADER_BYTES));

  const auto again = Fuzz::Open(file);
  Fuzz::Require(again.has_value() && again->cutBytes == 0 && again->recordCount == opened->recordCount && again->file == opened->file);
  return 0;
}
