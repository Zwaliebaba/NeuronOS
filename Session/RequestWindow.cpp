// Session/RequestWindow.cpp
#include "pch.h"
#include "Session/RequestWindow.h"

namespace Neuron::Session
{

bool RequestWindow::IsOpen(std::uint64_t _number) const noexcept
{
  if (_number >= m_end)
  {
    // The highest number there is has no end above it. Nobody counts that far.
    return _number != UINT64_MAX;
  }
  return m_end - _number <= REQUEST_WINDOW && !m_isSettled[_number % REQUEST_WINDOW];
}

void RequestWindow::Settle(std::uint64_t _number) noexcept
{
  if (!IsOpen(_number))
  {
    return;
  }
  if (_number >= m_end)
  {
    // The places between the old end and the new one change hands. Beyond a whole window every place does.
    const std::uint64_t stepCount = _number - m_end >= REQUEST_WINDOW ? REQUEST_WINDOW : _number - m_end;
    for (std::uint64_t step = 0; step < stepCount; ++step)
    {
      m_isSettled[(_number - 1 - step) % REQUEST_WINDOW] = false;
    }
    m_end = _number + 1;
  }
  m_isSettled[_number % REQUEST_WINDOW] = true;
}

} // namespace Neuron::Session
