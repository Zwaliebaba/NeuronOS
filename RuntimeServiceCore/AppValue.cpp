// RuntimeServiceCore/AppValue.cpp
//
// What the runtime does for Apps/Nc/NcValue.h, the state of an object that one device decides.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/CallParts.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The places of the operations in the interface, which are part of its hash.
constexpr std::uint32_t VALUE_READ = 0;
constexpr std::uint32_t VALUE_WRITE = 1;
/// The largest value an object one device decides holds through NcValue.
constexpr std::size_t VALUE_BYTES_MAX = std::size_t{512} * 1024;

} // namespace

void RuntimeCore::ValueCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (_serving.isContentChanged)
  {
    // What was written in parts is no value, and one activation has one new content.
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
    return;
  }
  if (request.operation == VALUE_WRITE)
  {
    if (!_serving.intent)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
      return;
    }
    if (request.values.size() < 4 || U32At(request.values, 0) != request.values.size() - 4)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
      return;
    }
    if (request.values.size() - 4 > VALUE_BYTES_MAX)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
      return;
    }
    _serving.stagedValue = std::vector<std::uint8_t>(request.values.begin() + 4, request.values.end());
    AnswerCallOut(_serving, PCode::Outcome::Done, 0);
    return;
  }
  if (request.operation != VALUE_READ || request.values.size() != 4)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (!_serving.stagedValue && !_serving.base)
  {
    ReadBase(_serving);
    return;
  }
  if (!_serving.stagedValue && _serving.base->isLarge)
  {
    // NcContent wrote it, and it may be too large to be a value.
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::WrongInterface));
    return;
  }
  const std::vector<std::uint8_t>& value = _serving.stagedValue ? *_serving.stagedValue : _serving.base->value;
  if (value.size() > U32At(request.values, 0))
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::ResultTooLarge));
    return;
  }
  std::vector<std::uint8_t> values;
  AppendU32(values, static_cast<std::uint32_t>(value.size()));
  values.insert(values.end(), value.begin(), value.end());
  AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
}

} // namespace Neuron::RuntimeServiceCore
