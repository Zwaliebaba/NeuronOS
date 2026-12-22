// Encoding/SigningChain.cpp
#include "pch.h"
#include "Encoding/SigningChain.h"

#include <algorithm>

namespace Neuron::Encoding
{

void SortNames(std::vector<Crypto::Hash256>& _names) noexcept
{
  // Equal names are the same bytes, so the order std::sort leaves them in can't be seen (AGENTS.md R21).
  std::ranges::sort(_names);
  const auto repeated = std::ranges::unique(_names);
  _names.erase(repeated.begin(), repeated.end());
}

} // namespace Neuron::Encoding
