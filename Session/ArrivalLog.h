// Session/ArrivalLog.h
//
// Which datagrams of a connection have arrived: to refuse one that comes twice, and to tell the sender (ADR-052). It
// keeps the newest ranges of numbers. What lies below them counts as arrived, so a datagram that is so late is
// refused, and its sender sends what was in it again.
#pragma once

#include "Encoding/SessionContent.h"

#include <cstdint>
#include <vector>

namespace Neuron::Session
{

class ArrivalLog
{
public:
  [[nodiscard]] bool IsNew(std::uint64_t _number) const noexcept;
  /// Does nothing for a number that is not new.
  void Add(std::uint64_t _number) noexcept;

  /// In ascending order, and empty as long as nothing arrived.
  [[nodiscard]] const std::vector<Encoding::NumberRange>& Ranges() const noexcept;

private:
  std::vector<Encoding::NumberRange> m_ranges;
  // Every number below this one counts as arrived.
  std::uint64_t m_floor = 0;
};

} // namespace Neuron::Session
