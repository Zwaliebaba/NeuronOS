// Fuzz/StoreFuzz/StoreFuzz.cpp
//
// The fuzz target of the store reader (AGENTS.md §3; ADR-035): libFuzzer hands Platform::StoreLog a file it has made
// up, as a crash or a failing disk might leave one, and this checks what comes of opening it. A file that is refused is
// left as it was. One that is opened holds exactly the records that were read from it, framed as the port frames them,
// and nothing after them: opening it again gives the same records and cuts nothing, each can be read back by where it
// begins, and once the store says so in the file, harming the last one gets it refused (ADR-112). Then it is removed, and
// opens empty (ADR-113). Anything else stops the process, and libFuzzer keeps the input that did it.
//
// The first pages of a store hold little, so an input leaves them out: its first byte says which parts of them are as the
// port writes them, and gives a mark for the records there really are, and the bytes after it are laid over the rest.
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
  std::vector<std::uint8_t> records; // each as it was read, framed again
  std::vector<std::uint64_t> offsets;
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
  for (;;)
  {
    const std::uint64_t offset = log.EndBytes();
    std::vector<std::uint8_t> framed(Platform::STORE_RECORD_HEADER_BYTES);
    const auto read = log.ReadRecord(framed);
    if (!read)
    {
      Require(read.error() == Platform::PortFault::Damaged && !log.FinishReading());
      return std::nullopt;
    }
    if (!read->has_value())
    {
      Require(framed.size() == Platform::STORE_RECORD_HEADER_BYTES);
      break;
    }
    Require(**read <= Platform::STORE_RECORD_BYTES_MAX && framed.size() == Platform::STORE_RECORD_HEADER_BYTES + **read);
    Platform::FrameRecord(framed);
    opened.records.insert(opened.records.end(), framed.begin(), framed.end());
    opened.offsets.push_back(offset);
  }
  const auto cut = log.FinishReading();
  Require(cut.has_value() && log.RecordCount() == opened.offsets.size());
  opened.cutBytes = *cut;

  // Every record is where it was said to be, and as it was read.
  std::vector<std::uint8_t> again;
  for (const std::uint64_t offset : opened.offsets)
  {
    std::vector<std::uint8_t> framed(Platform::STORE_RECORD_HEADER_BYTES);
    Require(log.ReadBack(offset, framed).has_value());
    Platform::FrameRecord(framed);
    again.insert(again.end(), framed.begin(), framed.end());
  }
  Require(again == opened.records);
  return opened;
}

/// The records of a file and nothing else of it.
std::span<const std::uint8_t> RecordsOf(const MemoryFile& _file)
{
  Require(_file.Bytes().size() >= Platform::STORE_RECORDS_OFFSET);
  return std::span(_file.Bytes()).subspan(Platform::STORE_RECORDS_OFFSET);
}

// What the first byte of an input asks for. Without any of these the input is the file as it is.
constexpr std::uint8_t WITH_FIRST_PAGES = 1;     // an empty store's first pages, and the rest of the input after them
constexpr std::uint8_t WITH_MARK_FROM_INPUT = 2; // the next bytes are laid over the second mark
constexpr std::uint8_t WITH_TRUE_MARK = 4;       // the second mark says that the first record is durable
constexpr std::uint8_t WITH_REMOVAL_MARK = 8;

std::vector<std::uint8_t> FileFrom(std::span<const std::uint8_t> _input)
{
  const std::uint8_t asked = _input.empty() ? std::uint8_t{0} : _input.front();
  auto rest = _input.empty() ? _input : _input.subspan(1);
  if ((asked & WITH_FIRST_PAGES) == 0)
  {
    return {rest.begin(), rest.end()};
  }
  std::vector<std::uint8_t> file = Platform::EmptyStoreFile();
  const auto mark = std::span(file).subspan(Platform::STORE_DURABLE_MARK_OFFSETS[1], Platform::STORE_DURABLE_MARK_BYTES);
  if ((asked & WITH_MARK_FROM_INPUT) != 0)
  {
    const auto bytes = rest.first(std::min(rest.size(), mark.size()));
    std::ranges::copy(bytes, mark.begin());
    rest = rest.subspan(bytes.size());
  }
  if ((asked & WITH_TRUE_MARK) != 0 && !rest.empty())
  {
    // The length as the record gives it, whole or not: a record that is not has to be refused then.
    std::uint64_t endBytes = Platform::STORE_RECORDS_OFFSET + Platform::STORE_RECORD_HEADER_BYTES;
    for (std::size_t index = 0; index < std::min<std::size_t>(4, rest.size()); ++index)
    {
      endBytes += static_cast<std::uint64_t>(rest[index]) << (8u * index);
    }
    std::ranges::copy(Platform::DurableMark(endBytes, 1), mark.begin());
  }
  if ((asked & WITH_REMOVAL_MARK) != 0)
  {
    std::ranges::copy(Platform::STORE_REMOVAL_MARK, file.begin() + static_cast<std::ptrdiff_t>(Platform::STORE_REMOVAL_MARK_OFFSET));
  }
  file.insert(file.end(), rest.begin(), rest.end());
  return file;
}

} // namespace
} // namespace Neuron::StoreFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::StoreFuzz;
  namespace Platform = Neuron::Platform;

  const std::vector<std::uint8_t> input = Fuzz::FileFrom({_data, _size});
  Fuzz::MemoryFile file(input);
  const auto opened = Fuzz::Open(file);
  if (!opened)
  {
    Fuzz::Require(file.Bytes() == input);
  }
  else
  {
    Fuzz::Require(std::ranges::equal(Fuzz::RecordsOf(file), opened->records));
    Fuzz::Require(opened->records.empty() || file.Bytes().size() + opened->cutBytes == input.size());
    const std::vector<std::uint8_t> left = file.Bytes();
    const auto again = Fuzz::Open(file);
    Fuzz::Require(again.has_value() && again->cutBytes == 0 && again->offsets == opened->offsets && again->records == opened->records);
    // An empty store with a harmed mark looks like one still being made, and is made again.
    Fuzz::Require(left == file.Bytes() || (opened->offsets.empty() && file.Bytes() == Platform::EmptyStoreFile()));
    if (!opened->offsets.empty())
    {
      std::vector<std::uint8_t> harmed = left;
      harmed.back() ^= 1u;
      Fuzz::MemoryFile damaged(harmed);
      Fuzz::Require(!Fuzz::Open(damaged).has_value() && damaged.Bytes() == harmed);
    }
  }

  const bool isRemoved = Platform::RemoveStoreFile(file).has_value();
  Fuzz::Require(isRemoved || !opened);
  if (isRemoved)
  {
    const auto empty = Fuzz::Open(file);
    Fuzz::Require(empty.has_value() && empty->offsets.empty() && file.Bytes() == Platform::EmptyStoreFile());
  }
  return 0;
}
