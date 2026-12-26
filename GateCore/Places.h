// GateCore/Places.h
//
// The place at which this machine waits for another on the local network, and the place it asks for (ADR-152, "The
// local network"; ADR-153). A place is a name of 16 bytes that the broker made from what a person carried between two
// machines. Here it is only bytes: the gate holds no key, and nothing it does with a place gives anybody a right.
//
//   waiting   a question for that name is answered to the address it came from, with a datagram as long as the question,
//             unless too many asked in this second, for that name or for others
//   asking    the question goes to every machine on the local network, once a second, and each address that answers
//             is told to the broker once
//
// Both end by themselves after GATE_PLACE_SECONDS_MAX. It touches no port and reads no clock, so that every ordering can
// be tried in a test and the whole of it can be fuzzed with the filter (GateCore/DatagramFilter.h).
#pragma once

#include "Encoding/BrokerGateCalls.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::GateCore
{

/// How long after one question the next goes.
inline constexpr std::uint64_t PLACE_QUESTION_NANOSECONDS = 1'000'000'000;
/// How many questions are answered in one second. Whoever asks may have made up the address it asks from, and the answer
/// goes there.
inline constexpr std::uint32_t PLACE_ANSWERS_A_SECOND_MAX = 8;
/// How many questions for another place are taken in one second while this machine waits at one. After that many
/// nothing is answered for the rest of that second, the right name included, so that asking for many places says
/// little about the one this machine waits at.
inline constexpr std::uint32_t PLACE_OTHER_NAMES_A_SECOND_MAX = 16;

class Places
{
public:
  /// A question that is due.
  struct Question
  {
    std::uint16_t portNumber = 0;
    std::vector<std::uint8_t> datagram;
  };

  void Wait(const Encoding::PlaceName& _place, std::uint64_t _nowNanoseconds) noexcept;
  /// `_askingId` is drawn for this asking, and is not zero.
  void Ask(const Encoding::PlaceName& _place, std::uint16_t _portNumber, Encoding::ConnectionId _askingId,
           std::uint64_t _nowNanoseconds) noexcept;
  void Leave() noexcept;

  /// The answer to a question, where this machine waits at that place, has answers left for this second, and was not
  /// asked for too many other places in it.
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> OnSeek(const Encoding::SeekDatagram& _seek,
                                                                std::uint64_t _nowNanoseconds) noexcept;
  /// Whether the broker is to be told that this address answered: it answers the asking that is under way, and was not
  /// told before.
  [[nodiscard]] bool OnHere(const Encoding::HereDatagram& _here, const Encoding::PeerAddress& _from,
                            std::uint64_t _nowNanoseconds) noexcept;

  /// The question to send now, if one is due. The next is due PLACE_QUESTION_NANOSECONDS later.
  [[nodiscard]] std::optional<Question> NextQuestion(std::uint64_t _nowNanoseconds) noexcept;

  /// Leaves what has lasted long enough.
  void PassTime(std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  [[nodiscard]] bool IsWaiting() const noexcept;
  [[nodiscard]] bool IsAsking() const noexcept;

private:
  struct Waiting
  {
    Encoding::PlaceName place{};
    std::uint64_t endsAtNanoseconds = 0;
    std::uint64_t secondStartsAtNanoseconds = 0; // of the second whose answers are counted
    std::uint32_t answersThisSecond = 0;
    std::uint32_t otherNamesThisSecond = 0;
  };
  struct Asking
  {
    Encoding::PlaceName place{};
    std::uint16_t portNumber = 0;
    Encoding::ConnectionId askingId = 0;
    std::uint64_t endsAtNanoseconds = 0;
    std::uint64_t nextQuestionAtNanoseconds = 0;
    std::vector<Encoding::PeerAddress> answered; // at most GATE_PLACE_ANSWERS_MAX
  };

  std::optional<Waiting> m_waiting;
  std::optional<Asking> m_asking;
};

} // namespace Neuron::GateCore
