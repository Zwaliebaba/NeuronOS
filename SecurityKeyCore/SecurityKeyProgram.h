// SecurityKeyCore/SecurityKeyProgram.h
//
// The process that asks a security key (ADR-146). It has one channel, the broker's, and one life: it reads one ask, has
// the platform put it to the person, sends one answer and ends.
//
// It isn't confined, because Windows lets no confined process do this. So it reads one record of one size, reads nothing
// that the security key said, and keeps nothing.
#pragma once

#include "Encoding/SecurityKeyRecords.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::SecurityKeyCore
{

/// From its start until it gives up on the broker, the person and the key alike.
inline constexpr std::uint64_t LIFE_NANOSECONDS = 120'000'000'000;
/// Then until it ends without the platform's word, and, once it has answered, until it ends without the broker's.
inline constexpr std::uint64_t LAST_WAIT_NANOSECONDS = 1'000'000'000;

class SecurityKeyProgram final : public Platform::Program
{
public:
  /// The port outlives the program.
  explicit SecurityKeyProgram(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  enum class Stage : std::uint8_t
  {
    AwaitingAsk,
    AwaitingKey,
    GivingUp,       // the platform was asked to end the question
    AwaitingBroker, // the answer is sent, and the broker closes the channel when it has it
  };

  [[nodiscard]] Platform::NextTurn OnAsk(std::span<const std::uint8_t> _record) noexcept;
  [[nodiscard]] bool Ask(const Encoding::SecurityKeyAsk& _ask) noexcept;
  [[nodiscard]] Platform::NextTurn OnAnswer(const Platform::SecurityKeyAnswered& _answered) noexcept;
  [[nodiscard]] Platform::NextTurn GiveUp() noexcept;
  [[nodiscard]] Platform::NextTurn Send(const Encoding::SecurityKeyAnswer& _answer) noexcept;
  [[nodiscard]] Platform::NextTurn Turn() const noexcept;

  Platform::Port& m_port;
  std::optional<Platform::ChannelId> m_broker; // gone once the broker's end is
  Stage m_stage = Stage::AwaitingAsk;
  std::uint64_t m_deadlineNanoseconds = 0;
  std::uint32_t m_exitStatus = Encoding::STATUS_SECURITY_KEY_NOT_ANSWERED;
};

} // namespace Neuron::SecurityKeyCore
