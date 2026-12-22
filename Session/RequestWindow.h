// Session/RequestWindow.h
//
// Which of the other end's requests are settled, so that none is handed over twice (ADR-052): the newest
// REQUEST_WINDOW numbers one by one, and every older one as settled. The asking end never sends a request that is this
// far ahead of its oldest one still open, so nothing that is still wanted falls out.
#pragma once

#include <array>
#include <cstdint>

namespace Neuron::Session
{

inline constexpr std::uint64_t REQUEST_WINDOW = 1024;

class RequestWindow
{
public:
  [[nodiscard]] bool IsOpen(std::uint64_t _number) const noexcept;
  void Settle(std::uint64_t _number) noexcept;

private:
  std::array<bool, REQUEST_WINDOW> m_isSettled{};
  // One above the highest number settled, so that zero says that none was.
  std::uint64_t m_end = 0;
};

} // namespace Neuron::Session
