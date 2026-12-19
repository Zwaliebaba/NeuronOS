// Crypto/ConstantTime.cpp
#include "pch.h"
#include "Crypto/ConstantTime.h"

#include <cstddef>

namespace Neuron::Crypto
{

bool ConstantTimeEqual(std::span<const std::uint8_t> _left, std::span<const std::uint8_t> _right) noexcept
{
  if (_left.size() != _right.size())
  {
    return false;
  }
  // Every pair of bytes is looked at, and the differences are gathered without a branch on any of them.
  std::uint32_t difference = 0;
  for (std::size_t index = 0; index < _left.size(); ++index)
  {
    difference |= static_cast<std::uint32_t>(_left[index] ^ _right[index]);
  }
  return difference == 0;
}

} // namespace Neuron::Crypto
