// GateCore/Places.cpp
#include "pch.h"
#include "GateCore/Places.h"

#include <algorithm>
#include <limits>

namespace Neuron::GateCore
{
namespace
{

constexpr std::uint64_t NANOSECONDS_A_SECOND = 1'000'000'000;
constexpr std::uint64_t PLACE_NANOSECONDS_MAX = std::uint64_t{Encoding::GATE_PLACE_SECONDS_MAX} * NANOSECONDS_A_SECOND;
constexpr std::uint64_t NEVER = std::numeric_limits<std::uint64_t>::max();

// An answer goes to an address that nobody has shown to be real, so it is never longer than the question.
static_assert(Encoding::PLACE_DATAGRAM_BYTES == Encoding::DATAGRAM_HEAD_BYTES + Encoding::PLACE_NAME_BYTES);

[[nodiscard]] std::uint64_t EndOf(std::uint64_t _nowNanoseconds) noexcept
{
  return _nowNanoseconds > NEVER - PLACE_NANOSECONDS_MAX ? NEVER : _nowNanoseconds + PLACE_NANOSECONDS_MAX;
}

} // namespace

void Places::Wait(const Encoding::PlaceName& _place, std::uint64_t _nowNanoseconds) noexcept
{
  m_waiting = Waiting{.place = _place, .endsAtNanoseconds = EndOf(_nowNanoseconds), .secondStartsAtNanoseconds = _nowNanoseconds};
}

void Places::Ask(const Encoding::PlaceName& _place, std::uint16_t _portNumber, Encoding::ConnectionId _askingId,
                 std::uint64_t _nowNanoseconds) noexcept
{
  if (_portNumber == 0 || _askingId == 0)
  {
    m_asking.reset();
    return;
  }
  m_asking = Asking{.place = _place,
                    .portNumber = _portNumber,
                    .askingId = _askingId,
                    .endsAtNanoseconds = EndOf(_nowNanoseconds),
                    .nextQuestionAtNanoseconds = _nowNanoseconds,
                    .answered = {}};
}

void Places::Leave() noexcept
{
  m_waiting.reset();
  m_asking.reset();
}

std::optional<std::vector<std::uint8_t>> Places::OnSeek(const Encoding::SeekDatagram& _seek, std::uint64_t _nowNanoseconds) noexcept
{
  PassTime(_nowNanoseconds);
  if (!m_waiting)
  {
    return std::nullopt;
  }
  Waiting& waiting = *m_waiting;
  if (_nowNanoseconds - waiting.secondStartsAtNanoseconds >= NANOSECONDS_A_SECOND || _nowNanoseconds < waiting.secondStartsAtNanoseconds)
  {
    waiting.secondStartsAtNanoseconds = _nowNanoseconds;
    waiting.answersThisSecond = 0;
    waiting.otherNamesThisSecond = 0;
  }
  if (waiting.otherNamesThisSecond >= PLACE_OTHER_NAMES_A_SECOND_MAX)
  {
    return std::nullopt;
  }
  if (waiting.place != _seek.place)
  {
    ++waiting.otherNamesThisSecond;
    return std::nullopt;
  }
  if (waiting.answersThisSecond >= PLACE_ANSWERS_A_SECOND_MAX)
  {
    return std::nullopt;
  }
  auto answer = Encoding::WriteDatagram(Encoding::HereDatagram{.askingId = _seek.askingId, .place = _seek.place});
  if (!answer)
  {
    return std::nullopt;
  }
  ++waiting.answersThisSecond;
  return std::move(*answer);
}

bool Places::OnHere(const Encoding::HereDatagram& _here, const Encoding::PeerAddress& _from, std::uint64_t _nowNanoseconds) noexcept
{
  PassTime(_nowNanoseconds);
  if (!m_asking || m_asking->place != _here.place || m_asking->askingId != _here.askingId || _from.portNumber == 0)
  {
    return false;
  }
  std::vector<Encoding::PeerAddress>& answered = m_asking->answered;
  if (answered.size() >= Encoding::GATE_PLACE_ANSWERS_MAX || std::ranges::find(answered, _from) != answered.end())
  {
    return false;
  }
  answered.push_back(_from);
  return true;
}

std::optional<Places::Question> Places::NextQuestion(std::uint64_t _nowNanoseconds) noexcept
{
  PassTime(_nowNanoseconds);
  if (!m_asking || m_asking->nextQuestionAtNanoseconds > _nowNanoseconds)
  {
    return std::nullopt;
  }
  auto datagram = Encoding::WriteDatagram(Encoding::SeekDatagram{.askingId = m_asking->askingId, .place = m_asking->place});
  m_asking->nextQuestionAtNanoseconds = _nowNanoseconds + PLACE_QUESTION_NANOSECONDS;
  if (!datagram)
  {
    return std::nullopt;
  }
  return Question{.portNumber = m_asking->portNumber, .datagram = std::move(*datagram)};
}

void Places::PassTime(std::uint64_t _nowNanoseconds) noexcept
{
  if (m_waiting && m_waiting->endsAtNanoseconds <= _nowNanoseconds)
  {
    m_waiting.reset();
  }
  if (m_asking && m_asking->endsAtNanoseconds <= _nowNanoseconds)
  {
    m_asking.reset();
  }
}

std::uint64_t Places::NextDeadlineNanoseconds() const noexcept
{
  std::uint64_t next = NEVER;
  if (m_waiting)
  {
    next = std::min(next, m_waiting->endsAtNanoseconds);
  }
  if (m_asking)
  {
    next = std::min({next, m_asking->endsAtNanoseconds, m_asking->nextQuestionAtNanoseconds});
  }
  return next;
}

bool Places::IsWaiting() const noexcept
{
  return m_waiting.has_value();
}

bool Places::IsAsking() const noexcept
{
  return m_asking.has_value();
}

} // namespace Neuron::GateCore
