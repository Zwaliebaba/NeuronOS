// Session/ArrivalLog.cpp
#include "pch.h"
#include "Session/ArrivalLog.h"

#include <algorithm>

namespace Neuron::Session
{

bool ArrivalLog::IsNew(std::uint64_t _number) const noexcept
{
  return _number >= m_floor && std::ranges::none_of(m_ranges, [_number](const Encoding::NumberRange& _range)
                                                    { return _range.first <= _number && _number <= _range.last; });
}

void ArrivalLog::Add(std::uint64_t _number) noexcept
{
  if (!IsNew(_number))
  {
    return;
  }
  // The first range that lies wholly above the number.
  auto next = std::ranges::find_if(m_ranges, [_number](const Encoding::NumberRange& _range) { return _range.first > _number; });
  const bool joinsNext = next != m_ranges.end() && next->first - _number == 1;
  const bool joinsPrevious = next != m_ranges.begin() && _number - (next - 1)->last == 1;
  if (joinsPrevious && joinsNext)
  {
    (next - 1)->last = next->last;
    m_ranges.erase(next);
  }
  else if (joinsPrevious)
  {
    (next - 1)->last = _number;
  }
  else if (joinsNext)
  {
    next->first = _number;
  }
  else
  {
    m_ranges.insert(next, {.first = _number, .last = _number});
  }
  if (m_ranges.size() > Encoding::ARRIVED_RANGES_MAX)
  {
    m_ranges.erase(m_ranges.begin());
    m_floor = m_ranges.front().first;
  }
}

const std::vector<Encoding::NumberRange>& ArrivalLog::Ranges() const noexcept
{
  return m_ranges;
}

} // namespace Neuron::Session
