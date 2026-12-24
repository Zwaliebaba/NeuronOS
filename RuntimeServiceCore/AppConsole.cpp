// RuntimeServiceCore/AppConsole.cpp
//
// What the runtime does for Apps/Nc/NcConsole.h: lines for the console the installation has.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/CallParts.h"

#include <cstdint>
#include <span>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The place of the operation in the interface, which is part of its hash.
constexpr std::uint32_t CONSOLE_WRITE = 0;

} // namespace

void RuntimeCore::ConsoleCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (request.operation != CONSOLE_WRITE)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  WriteConsole(_serving, request.values);
  AnswerCallOut(_serving, PCode::Outcome::Done, 0);
}

void RuntimeCore::WriteConsole(Serving& _serving, std::span<const std::uint8_t> _values) noexcept
{
  // The stream, the count and the bytes. Both streams go to the one console an installation has.
  if (_values.size() < 8 || U32At(_values, 4) != _values.size() - 8)
  {
    return;
  }
  for (const std::uint8_t byte : _values.subspan(8))
  {
    if (byte == '\n' || _serving.consoleLine.size() >= 4000)
    {
      FlushConsole(_serving);
    }
    if (byte != '\n')
    {
      // A line holds no control character (Platform/Port.h, WriteLine).
      _serving.consoleLine.push_back(byte < 0x20 || byte == 0x7f ? '?' : static_cast<char>(byte));
    }
  }
}

void RuntimeCore::FlushConsole(Serving& _serving) noexcept
{
  if (!_serving.consoleLine.empty())
  {
    m_outputs.emplace_back(ConsoleText{std::exchange(_serving.consoleLine, {})});
  }
}

} // namespace Neuron::RuntimeServiceCore
