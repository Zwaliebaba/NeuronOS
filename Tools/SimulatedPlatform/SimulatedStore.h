// Tools/SimulatedPlatform/SimulatedStore.h
//
// One byte store of a simulated installation, as its records (ADR-045). It outlives the processes that open it. When
// whoever had it open is gone, what StoreDurable had counted is there, and of the rest any number of records from the
// first on: never one after a record that is missing. That this is what a file of framed records does, whatever part
// of it a crash took, is StoreLog's to show (ADR-035); here it is the starting point. So is that damage to a record that
// was durable is told from what a crash leaves (ADR-112), and that a crash leaves a store whole or gone while it is being
// removed (ADR-113). The two calls after which a crash decides that are one moment here.
#pragma once

#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Tools/SimulatedPlatform/Schedule.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::SimulatedPlatform
{

class SimulatedPort;

/// How long a store takes over things, and how often it fails.
/// R8: a public aggregate, so plain fields.
struct StoreSettings
{
  DelayRange read{1'000, 100'000};       // one record
  DelayRange write{5'000, 500'000};      // one record
  DelayRange flush{100'000, 20'000'000}; // whatever was written
  std::uint32_t failedPerMillion = 0;    // of flushes
};

/// What a store holds, whoever has it open.
/// R8: a public aggregate, so plain fields.
struct SimulatedStoreContents
{
  std::vector<std::vector<std::uint8_t>> records;
  std::uint64_t durableCount = 0;
  std::uint64_t tornBytes = 0;     // left behind the last whole record by a crash, for the next opening to cut off
  std::set<std::uint64_t> damaged; // the records that are not whole, by number
  bool open = false;
  std::optional<Platform::PortFault> nextFault; // what the next write, flush or opening fails with
};

/// A store as one process has it open, from OpenStore until it is closed or has failed.
class SimulatedStore : public std::enable_shared_from_this<SimulatedStore>
{
public:
  SimulatedStore(Schedule& _schedule, const StoreSettings& _settings, SimulatedStoreContents& _contents, SimulatedPort& _holder,
                 Platform::StoreId _id) noexcept;

  /// Starts removing the store instead: StoreRemoved follows, or its failure.
  void Remove() noexcept;

  /// Starts reading. Its records follow, or its failure: a store that is open already fails.
  void Open() noexcept;

  [[nodiscard]] std::expected<Platform::RecordPlace, Platform::PortFault> Append(std::span<const std::uint8_t> _bytes) noexcept;
  [[nodiscard]] std::expected<void, Platform::PortFault> ReadRecord(Platform::RecordPlace _place) noexcept;
  [[nodiscard]] std::expected<void, Platform::PortFault> Flush() noexcept;

  /// Ends it, by CloseStore or with its process: nothing more is heard of it, and what was not durable may be lost.
  void Close() noexcept;

private:
  enum class Phase : std::uint8_t
  {
    Reading,
    Removing,
    Open,
    Failed, // and StoreFailed is still to come
    Closed
  };

  void ReadNext(std::size_t _record) noexcept;
  void EndAtDamage(std::size_t _record) noexcept;
  [[nodiscard]] bool Take() noexcept;
  void FinishRemoval() noexcept;
  void FinishRead(std::uint64_t _record) noexcept;
  void FinishWrite(std::size_t _countedBytes) noexcept;
  void FinishFlush(std::uint64_t _recordCount) noexcept;
  void Fail(Platform::PortFault _fault) noexcept;
  [[nodiscard]] bool FailsNow() noexcept;
  void LetGo() noexcept;

  Schedule& m_schedule;
  StoreSettings m_settings;
  SimulatedStoreContents& m_contents;
  SimulatedPort& m_holder;
  Platform::StoreId m_id;
  Phase m_phase = Phase::Reading;
  bool m_owns = false; // the contents are open through this
  bool m_toldFull = false;
  std::size_t m_waitingBytes = 0;
  std::size_t m_readsLeft = 0;             // asked for and not yet delivered
  std::uint64_t m_lastWorkNanoseconds = 0; // writes and flushes happen in the order they were asked for
};

} // namespace Neuron::SimulatedPlatform
