// BrokerCore/StoredKeyEvents.cpp
#include "pch.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Encoding/BrokerStoreCalls.h"

#include <cstdint>
#include <expected>
#include <iterator>
#include <memory>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint64_t PART_NANOSECONDS = std::uint64_t{30} * 1'000'000'000;
constexpr std::uint32_t PART_BYTES_MAX = std::uint32_t{16} * 1024 * 1024;

struct Reading
{
  Platform::Port& port;
  Neighbor& store;
  std::size_t eventsMax;
  std::size_t bytesMax;
  OnStoredKeyEvents onRead;
  std::vector<Encoding::SignedRecord> events;
  std::size_t byteCount = 0;
  std::size_t readingsLeft = STORED_EVENTS_READINGS_MAX;
};

void ReadPart(std::shared_ptr<Reading> _reading) noexcept
{
  // From the last event that is held, so that the store shows whether it is still where it was.
  Reading& reading = *_reading;
  const std::uint64_t start = reading.events.empty() ? 0 : reading.events.size() - 1;
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeyEvents{start}});
  reading.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), PART_BYTES_MAX,
                     reading.port.MonotonicNanoseconds() + PART_NANOSECONDS,
                     [held = std::move(_reading)](CallResult&& _result) mutable
                     {
                       Reading& reading = *held;
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                       auto* read = answer && answer->outcome == PCode::Outcome::Done && answer->results
                                      ? std::get_if<Encoding::KeyEventsRead>(&*answer->results)
                                      : nullptr;
                       if (read == nullptr)
                       {
                         reading.onRead(std::nullopt);
                         return;
                       }
                       auto first = read->events.begin();
                       if (!reading.events.empty())
                       {
                         if (read->events.empty() || read->events.front() != reading.events.back())
                         {
                           // Something before this part was dropped, and what was read no longer says where to go on.
                           reading.events.clear();
                           reading.byteCount = 0;
                           --reading.readingsLeft;
                           if (reading.readingsLeft == 0)
                           {
                             reading.onRead(std::nullopt);
                             return;
                           }
                           ReadPart(std::move(held));
                           return;
                         }
                         ++first;
                       }
                       const bool isLast = read->isLast;
                       if (first == read->events.end() && !isLast)
                       {
                         reading.onRead(std::nullopt); // a store that hands nothing over and says there is more
                         return;
                       }
                       for (; first != read->events.end(); ++first)
                       {
                         reading.byteCount += first->record.size() + first->signatures.size();
                         if (reading.events.size() == reading.eventsMax || reading.byteCount > reading.bytesMax)
                         {
                           reading.onRead(std::nullopt);
                           return;
                         }
                         reading.events.push_back(std::move(*first));
                       }
                       if (!isLast)
                       {
                         ReadPart(std::move(held));
                         return;
                       }
                       reading.onRead(std::move(reading.events));
                     });
}

} // namespace

void ReadStoredKeyEvents(Platform::Port& _port, Neighbor& _store, std::size_t _eventsMax, std::size_t _bytesMax,
                         OnStoredKeyEvents&& _onRead) noexcept
{
  // R16: one reading, for as long as the store takes to answer its parts.
  ReadPart(std::make_shared<Reading>(Reading{.port = _port,
                                             .store = _store,
                                             .eventsMax = _eventsMax,
                                             .bytesMax = _bytesMax,
                                             .onRead = std::move(_onRead),
                                             .events = {},
                                             .byteCount = 0,
                                             .readingsLeft = STORED_EVENTS_READINGS_MAX}));
}

} // namespace Neuron::BrokerCore
