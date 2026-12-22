// Platform/Windows/WindowsStore.cpp
#include "pch.h"

#include "Platform/Windows/WindowsStore.h"

#include "Platform/Port.h"
#include "Platform/Windows/ExclusiveLock.h"
#include "Platform/Windows/WindowsStoreFile.h"

#include <cstdlib>
#include <utility>

namespace Neuron::Platform
{

namespace
{

// Records are read, and written, this many bytes at a time or one record if it is longer. Each write goes to the disk
// before the next, so many small records written as one cost what one does.
constexpr std::size_t BATCH_BYTES = std::size_t{1} << 20u;
// The records read in one batch, for when they are empty or nearly so.
constexpr std::size_t BATCH_RECORD_COUNT = std::size_t{16} << 10u;
// What a waiting record counts for besides its bytes, so that empty ones are bounded too (AGENTS.md R16).
constexpr std::size_t WAITING_RECORD_BYTES = 64;

static_assert(STORE_RECORD_BYTES_MAX + WAITING_RECORD_BYTES <= STORE_BYTES_IN_FLIGHT_MAX);

} // namespace

std::expected<std::unique_ptr<WindowsStore>, PortFault>
WindowsStore::Start(StoreId _id, std::wstring _path, const StoreAnnouncement& _announcement, const WindowsStore* _before) noexcept
{
  auto store = std::make_unique<WindowsStore>(_id, std::move(_path), _announcement);
  if (_before != nullptr &&
      DuplicateHandle(GetCurrentProcess(), _before->m_thread, GetCurrentProcess(), &store->m_before, SYNCHRONIZE, FALSE, 0) == FALSE)
    return std::unexpected(PortFault::Exhausted);
  store->m_thread = CreateThread(nullptr, 0, &WindowsStore::ThreadMain, store.get(), 0, nullptr);
  if (store->m_thread == nullptr)
    return std::unexpected(PortFault::Exhausted);
  return store;
}

WindowsStore::WindowsStore(StoreId _id, std::wstring _path, const StoreAnnouncement& _announcement) noexcept
  : m_id(_id),
    m_path(std::move(_path)),
    m_announcement(_announcement)
{
}

WindowsStore::~WindowsStore()
{
  if (m_thread != nullptr)
  {
    Close();
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
  }
  if (m_before != nullptr)
    CloseHandle(m_before);
}

StoreId WindowsStore::Id() const noexcept
{
  return m_id;
}

const std::wstring& WindowsStore::Path() const noexcept
{
  return m_path;
}

// ── The process's thread ──

std::expected<void, PortFault> WindowsStore::Append(std::span<const std::uint8_t> _bytes) noexcept
{
  if (!m_isOpen || _bytes.size() > STORE_RECORD_BYTES_MAX)
    return std::unexpected(PortFault::Invalid);
  {
    const ExclusiveLock lock(m_lock);
    if (m_fault)
      return std::unexpected(PortFault::Closed);
    if (m_waitingBytes + _bytes.size() + WAITING_RECORD_BYTES > STORE_BYTES_IN_FLIGHT_MAX)
    {
      m_toldFull = true;
      return std::unexpected(PortFault::Full);
    }
    m_waitingBytes += _bytes.size() + WAITING_RECORD_BYTES;
  }
  std::vector<std::uint8_t> framed;
  framed.reserve(STORE_RECORD_HEADER_BYTES + _bytes.size());
  framed.resize(STORE_RECORD_HEADER_BYTES);
  framed.insert(framed.end(), _bytes.begin(), _bytes.end());
  ++m_appendedCount;
  {
    const ExclusiveLock lock(m_lock);
    m_waiting.push_back(std::move(framed));
  }
  WakeConditionVariable(&m_wake);
  return {};
}

std::expected<void, PortFault> WindowsStore::Flush() noexcept
{
  if (!m_isOpen)
    return std::unexpected(PortFault::Invalid);
  {
    const ExclusiveLock lock(m_lock);
    if (m_fault)
      return std::unexpected(PortFault::Closed);
    m_flushAsked = true;
    m_flushCount = m_appendedCount;
  }
  WakeConditionVariable(&m_wake);
  return {};
}

void WindowsStore::Close() noexcept
{
  bool ended = false;
  {
    const ExclusiveLock lock(m_lock);
    if (m_closing)
      return;
    m_closing = true;
    ended = m_ended;
  }
  // A thread that had already ended, because the store failed, did not know there was anyone to tell.
  if (ended)
    Announce(m_announcement.endedKey);
  WakeConditionVariable(&m_wake);
}

std::optional<Event> WindowsStore::Next() noexcept
{
  const ExclusiveLock lock(m_lock);
  if (m_readNext < m_readEnds.size())
  {
    const std::size_t start = m_readNext == 0 ? 0 : m_readEnds[m_readNext - 1];
    const std::size_t end = m_readEnds[m_readNext];
    ++m_readNext;
    return RecordRead{m_id, std::span<const std::uint8_t>(m_readBytes).subspan(start, end - start)};
  }
  if (const auto opened = std::exchange(m_opened, std::nullopt))
  {
    m_isOpen = true;
    m_appendedCount = opened->recordCount;
    return *opened;
  }
  if (const auto durable = std::exchange(m_durable, std::nullopt))
    return *durable;
  if (std::exchange(m_writable, false))
    return StoreWritable{m_id};
  if (m_fault)
    return StoreFailed{m_id, *m_fault};
  return std::nullopt;
}

void WindowsStore::Resume() noexcept
{
  {
    const ExclusiveLock lock(m_lock);
    if (m_readNext == m_readEnds.size())
    {
      m_readEnds.clear();
      m_readBytes.clear();
      m_readNext = 0;
    }
  }
  if (m_readNext != 0)
    Announce(m_announcement.storeKey); // the next record is there already, and waits its turn among the other events
  else
    WakeConditionVariable(&m_wake);
}

// ── The store's thread ──

DWORD WINAPI WindowsStore::ThreadMain(void* _self) noexcept
{
  static_cast<WindowsStore*>(_self)->Run();
  return 0;
}

void WindowsStore::Run() noexcept
{
  if (m_before != nullptr)
    WaitForSingleObject(m_before, INFINITE);
  // The file is closed by the time Serve returns, so whoever hears that the store failed can open it again at once.
  const auto served = Serve();
  bool closing = false;
  {
    const ExclusiveLock lock(m_lock);
    if (!served)
    {
      m_fault = served.error();
      m_waiting.clear();
    }
    m_ended = true;
    closing = m_closing;
  }
  Announce(closing ? m_announcement.endedKey : m_announcement.storeKey);
}

std::expected<void, PortFault> WindowsStore::Serve() noexcept
{
  auto file = WindowsStoreFile::Open(m_path);
  if (!file)
    return std::unexpected(file.error());
  StoreLog log(**file);
  if (const auto begun = log.Begin(); !begun)
    return begun;
  const auto isRead = ReadRecords(log);
  if (!isRead)
    return std::unexpected(isRead.error());
  if (!*isRead)
    return {}; // closed before it was open: the file is left as it is
  const auto cut = log.FinishReading();
  if (!cut)
    return std::unexpected(cut.error());
  {
    const ExclusiveLock lock(m_lock);
    m_opened = StoreOpened{m_id, log.RecordCount(), *cut};
  }
  Announce(m_announcement.storeKey);
  return WriteRecords(log);
}

/// Reads the store to its end, a batch at a time, each when the last has been delivered. False if the store was closed
/// meanwhile.
std::expected<bool, PortFault> WindowsStore::ReadRecords(StoreLog& _log) noexcept
{
  std::vector<std::uint8_t> bytes;
  std::vector<std::size_t> ends;
  for (bool atEnd = false; !atEnd;)
  {
    bytes.clear();
    ends.clear();
    while (!atEnd && bytes.size() < BATCH_BYTES && ends.size() < BATCH_RECORD_COUNT)
    {
      const auto read = _log.ReadRecord(bytes);
      if (!read)
        return std::unexpected(read.error());
      if (read->has_value())
        ends.push_back(bytes.size());
      else
        atEnd = true;
    }

    const bool isEmpty = ends.empty();
    {
      const ExclusiveLock lock(m_lock);
      while (!m_closing && !m_readEnds.empty())
        SleepConditionVariableSRW(&m_wake, &m_lock, INFINITE, 0);
      if (m_closing)
        return false;
      // The buffers change places, so that each batch reads into what the one before last grew.
      m_readBytes.swap(bytes);
      m_readEnds.swap(ends);
    }
    if (!isEmpty)
      Announce(m_announcement.storeKey);
  }

  // The last batch is delivered before StoreOpened can be, and holds no memory after it.
  const ExclusiveLock lock(m_lock);
  while (!m_closing && !m_readEnds.empty())
    SleepConditionVariableSRW(&m_wake, &m_lock, INFINITE, 0);
  if (m_closing)
    return false;
  std::vector<std::uint8_t>().swap(m_readBytes);
  std::vector<std::size_t>().swap(m_readEnds);
  return true;
}

/// Writes what Append accepted and flushes when asked, until the store is closed and everything is written.
std::expected<void, PortFault> WindowsStore::WriteRecords(StoreLog& _log) noexcept
{
  std::vector<std::vector<std::uint8_t>> records;
  std::vector<std::uint8_t> batch;
  for (;;)
  {
    records.clear();
    batch.clear();
    {
      const ExclusiveLock lock(m_lock);
      while (m_waiting.empty() && !m_flushAsked && !m_closing)
        SleepConditionVariableSRW(&m_wake, &m_lock, INFINITE, 0);
      if (m_waiting.empty() && m_closing)
        return {};
      std::size_t takenBytes = 0;
      while (!m_waiting.empty() && (records.empty() || takenBytes + m_waiting.front().size() <= BATCH_BYTES))
      {
        takenBytes += m_waiting.front().size();
        records.push_back(std::move(m_waiting.front()));
        m_waiting.pop_front();
      }
    }

    std::size_t releasedBytes = 0;
    for (std::vector<std::uint8_t>& framed : records)
    {
      FrameRecord(framed);
      batch.insert(batch.end(), framed.begin(), framed.end());
      releasedBytes += framed.size() - STORE_RECORD_HEADER_BYTES + WAITING_RECORD_BYTES;
    }
    if (!records.empty())
    {
      if (const auto written = _log.Append(batch, records.size()); !written)
        return written;
    }
    bool isFlushDue = false;
    bool isWritable = false;
    {
      const ExclusiveLock lock(m_lock);
      m_waitingBytes -= releasedBytes;
      if (m_toldFull && m_waitingBytes + STORE_RECORD_BYTES_MAX + WAITING_RECORD_BYTES <= STORE_BYTES_IN_FLIGHT_MAX)
      {
        m_toldFull = false;
        m_writable = true;
        isWritable = true;
      }
      // Due once every record it was asked for is written, and before any more are.
      if (m_flushAsked && _log.RecordCount() >= m_flushCount && !m_closing)
      {
        m_flushAsked = false;
        isFlushDue = true;
      }
    }
    if (isWritable)
      Announce(m_announcement.storeKey);
    if (!isFlushDue)
      continue;
    if (_log.DurableCount() != _log.RecordCount())
    {
      if (const auto flushed = _log.Flush(); !flushed)
        return flushed;
    }
    bool isNew = false;
    {
      const ExclusiveLock lock(m_lock);
      isNew = !m_durable.has_value(); // one that was not yet heard is folded into this one
      m_durable = StoreDurable{m_id, _log.DurableCount()};
    }
    if (isNew)
      Announce(m_announcement.storeKey);
  }
}

void WindowsStore::Announce(ULONG_PTR _key) const noexcept
{
  if (PostQueuedCompletionStatus(m_announcement.completionPort, static_cast<DWORD>(m_id), _key, nullptr) == FALSE)
    std::abort(); // a store that cannot say what became of its records can keep none of its promises
}

} // namespace Neuron::Platform
