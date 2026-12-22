// ObjectStoreCore/Choice.h
//
// std::visit without the exception it throws for a variant that holds nothing, which no variant here can come to:
// nothing throws (ADR-002).
#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>
#include <variant>

namespace Neuron::ObjectStoreCore
{

/// Calls the handler with whichever alternative the choice holds, and returns what it returns.
template <std::size_t Index = 0, class Choice, class Handler> decltype(auto) WithChoice(Choice& _choice, Handler&& _handler) noexcept
{
  // One that is out of range is taken for the last, as a switch over an enumeration does.
  if constexpr (Index + 1 != std::variant_size_v<std::remove_const_t<Choice>>)
  {
    if (_choice.index() != Index)
    {
      return WithChoice<Index + 1>(_choice, std::forward<Handler>(_handler));
    }
  }
  return _handler(*std::get_if<Index>(&_choice));
}

} // namespace Neuron::ObjectStoreCore
