// RuntimeServiceCore/CallBook.cpp
#include "pch.h"
#include "RuntimeServiceCore/CallBook.h"

#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The store and the broker answer at once or fetch something from another device. Either way it is asked again later.
constexpr std::uint64_t CALL_NANOSECONDS = 30'000'000'000;

template <class Answer, class Fault> [[nodiscard]] std::optional<Answer> AnswerIn(std::expected<Answer, Fault>&& _read) noexcept
{
  return _read ? std::optional<Answer>(*std::move(_read)) : std::nullopt;
}

} // namespace

void CallBook::SetNow(const Moment& _now) noexcept
{
  m_now = _now;
}

const Moment& CallBook::Now() const noexcept
{
  return m_now;
}

void CallBook::AskStore(const Encoding::RuntimeToStore& _request, OnStoreAnswer _onAnswer) noexcept
{
  Ask(Neighbor::Store, Encoding::WriteRuntimeToStore(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
      { onAnswer(AnswerIn(Encoding::ReadRuntimeToStoreAnswer(_record))); });
}

void CallBook::AskBroker(const Encoding::RuntimeToBroker& _request, OnBrokerAnswer _onAnswer) noexcept
{
  Ask(Neighbor::Broker, Encoding::WriteRuntimeToBroker(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
      { onAnswer(AnswerIn(Encoding::ReadRuntimeToBrokerAnswer(_record))); });
}

void CallBook::AskBrokerFor(std::uint64_t _waitNanoseconds, const Encoding::RuntimeToBroker& _request, OnBrokerAnswer _onAnswer) noexcept
{
  Ask(
    Neighbor::Broker, Encoding::WriteRuntimeToBroker(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
    { onAnswer(AnswerIn(Encoding::ReadRuntimeToBrokerAnswer(_record))); }, 0, _waitNanoseconds);
}

void CallBook::AskScreen(const Encoding::RuntimeToScreen& _request, OnScreenAnswer _onAnswer) noexcept
{
  Ask(Neighbor::Screen, Encoding::WriteRuntimeToScreen(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
      { onAnswer(AnswerIn(Encoding::ReadRuntimeToScreenAnswer(_record))); });
}

void CallBook::AskLauncher(const Encoding::LauncherCall& _request, OnLauncherAnswer _onAnswer) noexcept
{
  Ask(Neighbor::Launcher, Encoding::WriteLauncherCall(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
      { onAnswer(AnswerIn(Encoding::ReadLauncherAnswer(_record))); });
}

void CallBook::StartInstance(std::uint64_t _instance, const Encoding::StartInstance& _request, OnInstanceAnswer _onAnswer) noexcept
{
  Ask(
    Neighbor::Instance, Encoding::WriteRuntimeToInstance(_request), [onAnswer = std::move(_onAnswer)](std::span<const std::uint8_t> _record)
    { onAnswer(AnswerIn(Encoding::ReadRuntimeToInstanceAnswer(_record))); }, _instance);
}

void CallBook::AskRaw(const AppAsk& _ask, OnRecord _onRecord) noexcept
{
  if (const auto* const store = std::get_if<Encoding::RuntimeToStore>(&_ask))
  {
    Ask(Neighbor::Store, Encoding::WriteRuntimeToStore(*store), std::move(_onRecord));
  }
  else if (const auto* const broker = std::get_if<Encoding::RuntimeToBroker>(&_ask))
  {
    Ask(Neighbor::Broker, Encoding::WriteRuntimeToBroker(*broker), std::move(_onRecord));
  }
}

void CallBook::DropInstance(std::uint64_t _instance) noexcept
{
  m_outputs.emplace_back(InstanceDropped{.instance = _instance});
}

void CallBook::Ask(Neighbor _to, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record, OnRecord _onRecord,
                   std::uint64_t _instance, std::uint64_t _waitNanoseconds) noexcept
{
  const std::uint64_t tag = ++m_lastTag;
  m_waiting.emplace(tag, std::move(_onRecord));
  if (!_record)
  {
    m_unsendable.push_back(tag); // answered in TakeOutputs, so that no caller hears of it before Ask returns
    return;
  }
  m_outputs.emplace_back(
    OutgoingCall{.to = _to,
                 .instance = _instance,
                 .tag = tag,
                 .record = *std::move(_record),
                 .deadlineNanoseconds = m_now.monotonicNanoseconds + (_waitNanoseconds != 0 ? _waitNanoseconds : CALL_NANOSECONDS)});
}

void CallBook::Answer(Neighbor _to, std::uint64_t _call, std::vector<std::uint8_t> _record) noexcept
{
  m_outputs.emplace_back(OutgoingAnswer{.to = _to, .instance = 0, .call = _call, .record = std::move(_record)});
}

void CallBook::End(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept
{
  const auto found = m_waiting.find(_tag);
  if (found == m_waiting.end())
  {
    return;
  }
  const OnRecord onRecord = std::move(found->second);
  m_waiting.erase(found);
  onRecord(_record);
}

void CallBook::OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept
{
  End(_tag, _record);
}

void CallBook::OnCallEnded(std::uint64_t _tag) noexcept
{
  End(_tag, {});
}

std::vector<Output> CallBook::TakeOutputs() noexcept
{
  while (!m_unsendable.empty())
  {
    const std::vector<std::uint64_t> unsendable = std::exchange(m_unsendable, {});
    for (const std::uint64_t tag : unsendable)
    {
      End(tag, {});
    }
  }
  return std::exchange(m_outputs, {});
}

} // namespace Neuron::RuntimeServiceCore
