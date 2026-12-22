// Tools/SimulatedPlatform/SimulatedStore.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedStore.h"

#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/StoreLog.h"
#include "Tools/SimulatedPlatform/SimulatedPort.h"

#include <utility>

namespace Neuron::SimulatedPlatform
{

SimulatedStore::SimulatedStore(Schedule& _schedule, const StoreSettings& _settings, SimulatedStoreContents& _contents,
                               SimulatedPort& _holder, Platform::StoreId _id) noexcept
  : m_schedule(_schedule),
    m_settings(_settings),
    m_contents(_contents),
    m_holder(_holder),
    m_id(_id)
{
}

void SimulatedStore::Open() noexcept
{
  if (m_contents.open)
  {
    // Another process has it. The platform finds that out while it opens the file, so it is an event and no answer.
    Fail(Platform::PortFault::Failed);
    return;
  }
  m_contents.open = true;
  m_owns = true;
  ReadNext(0);
}

void SimulatedStore::ReadNext(std::size_t _record) noexcept
{
  const bool last = _record == m_contents.records.size();
  // The end is reported once what was read is durable, which takes a flush.
  m_schedule.At(m_schedule.Later(last ? m_settings.flush : m_settings.read),
                [store = weak_from_this().lock(), _record, last]() noexcept
                {
                  SimulatedStore& self = *store;
                  if (self.m_phase != Phase::Reading || (last && self.FailsNow()))
                    return;
                  if (last)
                  {
                    self.m_contents.durableCount = self.m_contents.records.size();
                    const std::uint64_t cutBytes = std::exchange(self.m_contents.tornBytes, 0);
                    self.m_phase = Phase::Open;
                    self.m_holder.Arrive(
                      [store, count = self.m_contents.durableCount, cutBytes]() noexcept -> std::optional<Platform::Event>
                      {
                        if (store->m_phase == Phase::Closed)
                          return std::nullopt;
                        return Platform::StoreOpened{store->m_id, count, cutBytes};
                      });
                    return;
                  }
                  self.m_holder.Arrive(
                    [store, _record]() noexcept -> std::optional<Platform::Event>
                    {
                      if (store->m_phase != Phase::Reading)
                        return std::nullopt;
                      store->ReadNext(_record + 1);
                      return Platform::RecordRead{store->m_id,
                                                  store->m_holder.Hold(std::vector<std::uint8_t>(store->m_contents.records[_record]))};
                    });
                });
}

std::expected<void, Platform::PortFault> SimulatedStore::Append(std::span<const std::uint8_t> _bytes) noexcept
{
  if (m_phase == Phase::Failed)
    return std::unexpected(Platform::PortFault::Closed);
  if (m_phase != Phase::Open || _bytes.size() > Platform::STORE_RECORD_BYTES_MAX)
    return std::unexpected(Platform::PortFault::Invalid);
  const std::size_t countedBytes = _bytes.size() + Platform::STORE_RECORD_HEADER_BYTES;
  if (m_waitingBytes + countedBytes > Platform::STORE_BYTES_IN_FLIGHT_MAX)
  {
    m_toldFull = true;
    return std::unexpected(Platform::PortFault::Full);
  }
  m_contents.records.emplace_back(_bytes.begin(), _bytes.end());
  m_waitingBytes += countedBytes;
  m_lastWorkNanoseconds = m_schedule.Later(m_settings.write, m_lastWorkNanoseconds);
  m_schedule.At(m_lastWorkNanoseconds, [store = weak_from_this().lock(), countedBytes]() noexcept { store->FinishWrite(countedBytes); });
  return {};
}

void SimulatedStore::FinishWrite(std::size_t _countedBytes) noexcept
{
  if (m_phase != Phase::Open || FailsNow())
    return;
  m_waitingBytes -= _countedBytes;
  if (!m_toldFull ||
      m_waitingBytes + Platform::STORE_RECORD_BYTES_MAX + Platform::STORE_RECORD_HEADER_BYTES > Platform::STORE_BYTES_IN_FLIGHT_MAX)
    return;
  m_toldFull = false;
  m_holder.Arrive(
    [store = weak_from_this().lock()]() noexcept -> std::optional<Platform::Event>
    {
      if (store->m_phase != Phase::Open)
        return std::nullopt;
      return Platform::StoreWritable{store->m_id};
    });
}

std::expected<void, Platform::PortFault> SimulatedStore::Flush() noexcept
{
  if (m_phase == Phase::Failed)
    return std::unexpected(Platform::PortFault::Closed);
  if (m_phase != Phase::Open)
    return std::unexpected(Platform::PortFault::Invalid);
  m_lastWorkNanoseconds = m_schedule.Later(m_settings.flush, m_lastWorkNanoseconds);
  m_schedule.At(m_lastWorkNanoseconds,
                [store = weak_from_this().lock(), count = m_contents.records.size()]() noexcept { store->FinishFlush(count); });
  return {};
}

void SimulatedStore::FinishFlush(std::uint64_t _recordCount) noexcept
{
  if (m_phase != Phase::Open || FailsNow())
    return;
  if (m_schedule.Decisions().Happens(m_settings.failedPerMillion))
  {
    Fail(Platform::PortFault::Failed);
    return;
  }
  m_contents.durableCount = _recordCount;
  m_holder.Arrive(
    [store = weak_from_this().lock(), _recordCount]() noexcept -> std::optional<Platform::Event>
    {
      // It is durable whatever happened since, so it is said even if the store has failed after it.
      if (store->m_phase == Phase::Closed)
        return std::nullopt;
      return Platform::StoreDurable{store->m_id, _recordCount};
    });
}

bool SimulatedStore::FailsNow() noexcept
{
  if (!m_contents.nextFault)
    return false;
  const Platform::PortFault fault = *m_contents.nextFault;
  m_contents.nextFault.reset();
  Fail(fault);
  return true;
}

void SimulatedStore::Fail(Platform::PortFault _fault) noexcept
{
  LetGo();
  m_phase = Phase::Failed;
  m_holder.Arrive(
    [store = weak_from_this().lock(), _fault]() noexcept -> std::optional<Platform::Event>
    {
      if (store->m_phase == Phase::Closed)
        return std::nullopt;
      store->m_phase = Phase::Closed;
      store->m_holder.ForgetStore(store->m_id);
      return Platform::StoreFailed{store->m_id, _fault};
    });
}

void SimulatedStore::Close() noexcept
{
  LetGo();
  m_phase = Phase::Closed;
}

void SimulatedStore::LetGo() noexcept
{
  if (!m_owns)
    return;
  m_owns = false;
  m_contents.open = false;
  std::vector<std::vector<std::uint8_t>>& records = m_contents.records;
  const std::uint64_t keptCount = m_contents.durableCount + m_schedule.Decisions().Pick(records.size() - m_contents.durableCount + 1);
  std::uint64_t lostBytes = 0;
  while (records.size() > keptCount)
  {
    lostBytes += records.back().size() + Platform::STORE_RECORD_HEADER_BYTES;
    records.pop_back();
  }
  // What is lost may leave something behind that is no whole record: one byte fewer than all of it at most.
  if (lostBytes != 0)
    m_contents.tornBytes = m_schedule.Decisions().Between(0, lostBytes - 1);
}

} // namespace Neuron::SimulatedPlatform
