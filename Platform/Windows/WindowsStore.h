// Platform/Windows/WindowsStore.h
//
// One open byte store on Windows (ADR-035): a thread that runs a StoreLog on the store's file, and what passes between
// it and the process's own thread. The thread is where a disk is waited for. Everything done to the file is done
// there, one thing after another, so the order a crash can expose is the order of the code.
//
// What the thread has to tell, it keeps here and announces with a completion that names the store. The port then asks
// Next for the event, on the process's thread.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Platform/StoreLog.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::Platform
{

/// Where a store announces itself: the port's completion port, and the two keys its completions carry, each with the
/// store's number as the byte count.
struct StoreAnnouncement
{
  HANDLE completionPort;
  ULONG_PTR storeKey; // the store has an event, for Next
  ULONG_PTR endedKey; // a store that was closed has let go of its file, and can be destroyed without waiting
};

/// What a WindowsStore is for.
enum class StoreTask : std::uint8_t
{
  Open,
  Remove
};

class WindowsStore
{
public:
  /// Starts opening the store, or removing it. _before is a store on the same file that was closed and may still be writing: this one
  /// waits for it. Exhausted if there is no thread to be had.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsStore>, PortFault>
  Start(StoreId _id, StoreTask _task, std::wstring _path, const StoreAnnouncement& _announcement, const WindowsStore* _before) noexcept;

  WindowsStore(StoreId _id, StoreTask _task, std::wstring _path, const StoreAnnouncement& _announcement) noexcept;
  /// Closes the store if it was not, and waits until its thread has ended.
  ~WindowsStore();

  WindowsStore(const WindowsStore&) = delete;
  WindowsStore& operator=(const WindowsStore&) = delete;
  WindowsStore(WindowsStore&&) = delete;
  WindowsStore& operator=(WindowsStore&&) = delete;

  [[nodiscard]] StoreId Id() const noexcept;
  [[nodiscard]] const std::wstring& Path() const noexcept;

  [[nodiscard]] std::expected<RecordPlace, PortFault> Append(std::span<const std::uint8_t> _bytes) noexcept;
  [[nodiscard]] std::expected<void, PortFault> ReadRecord(RecordPlace _place) noexcept;
  [[nodiscard]] std::expected<void, PortFault> Flush() noexcept;

  /// Asks the thread to end, and returns at once. What Append accepted is still written, and not flushed.
  void Close() noexcept;

  /// The event a completion announced. The bytes of a RecordRead stay until Resume.
  [[nodiscard]] std::optional<Event> Next() noexcept;

  /// Says that the bytes of the last RecordRead are done with.
  void Resume() noexcept;

private:
  static DWORD WINAPI ThreadMain(void* _self) noexcept;
  void Run() noexcept;
  [[nodiscard]] std::expected<void, PortFault> Serve() noexcept;
  [[nodiscard]] std::expected<void, PortFault> Remove() const noexcept;
  [[nodiscard]] std::expected<bool, PortFault> ReadRecords(StoreLog& _log) noexcept;
  [[nodiscard]] std::expected<void, PortFault> ServeRecords(StoreLog& _log) noexcept;
  [[nodiscard]] std::expected<void, PortFault> WriteRecords(StoreLog& _log, std::vector<std::vector<std::uint8_t>>& _records) noexcept;
  [[nodiscard]] std::expected<void, PortFault> MakeDurable(StoreLog& _log) noexcept;
  void ReadBack(StoreLog& _log, RecordPlace _place) noexcept;
  void Announce(ULONG_PTR _key) const noexcept;

  const StoreId m_id;
  const StoreTask m_task;
  const std::wstring m_path;
  const StoreAnnouncement m_announcement;
  HANDLE m_before = nullptr; // the thread of the store before this one on the same file
  HANDLE m_thread = nullptr;

  // Touched by the process's thread alone.
  bool m_isOpen = false; // StoreOpened has been delivered
  std::uint64_t m_appendedCount = 0;
  std::uint64_t m_appendedEndBytes = 0; // where the next record will begin in the file
  std::size_t m_readsLeft = 0;          // asked for and not yet delivered

  // Everything below is shared by the two threads, and touched only under m_lock.
  SRWLOCK m_lock = SRWLOCK_INIT;
  CONDITION_VARIABLE m_wake = CONDITION_VARIABLE_INIT;
  bool m_closing = false;
  bool m_ended = false;

  // Records read and not yet delivered: their bytes one after another, and where each ends. The process's thread has
  // them from when they are announced until it has delivered the last and is done with it.
  std::vector<std::uint8_t> m_readBytes;
  std::vector<std::size_t> m_readEnds;
  std::size_t m_readNext = 0;
  std::uint64_t m_readOffset = 0; // where the first of them begins in the file

  // Records to be read back, and the one that was: its bytes or its fault. The process's thread has it, as it has those
  // above, and the next is read once it is done with it.
  struct ReadBackAnswer
  {
    RecordPlace place;
    std::optional<PortFault> fault;
    bool isDelivered;
  };
  std::deque<RecordPlace> m_wanted;
  std::optional<ReadBackAnswer> m_answer;
  std::vector<std::uint8_t> m_answerBytes;

  // Records accepted and not yet written, framed but for their first bytes, which the thread fills in.
  std::deque<std::vector<std::uint8_t>> m_waiting;
  std::size_t m_waitingBytes = 0; // includes the records being written now
  bool m_toldFull = false;
  std::uint64_t m_flushCount = 0; // the records that Flush asked to be made durable
  bool m_flushAsked = false;

  // What Next is to say, once each.
  std::optional<StoreOpened> m_opened;
  std::optional<StoreDurable> m_durable;
  std::uint64_t m_openedEndBytes = 0;
  bool m_writable = false;
  bool m_removed = false;
  std::optional<PortFault> m_fault;
};

} // namespace Neuron::Platform
