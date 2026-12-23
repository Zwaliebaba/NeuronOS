// WorkspaceCore/Entries.cpp
#include "pch.h"
#include "WorkspaceCore/Entries.h"

#include <algorithm>
#include <utility>

namespace Neuron::WorkspaceCore
{

Merge::Value KeyOf(EntryKind _kind) noexcept
{
  return {std::to_underlying(_kind)};
}

Merge::Value KeyOf(EntryKind _kind, std::span<const std::uint8_t> _rest) noexcept
{
  Merge::Value key = KeyOf(_kind);
  key.insert(key.end(), _rest.begin(), _rest.end());
  return key;
}

std::optional<Crypto::Hash256> HashIn(std::span<const std::uint8_t> _bytes) noexcept
{
  Crypto::Hash256 hash{};
  if (_bytes.size() != hash.size())
  {
    return std::nullopt;
  }
  std::ranges::copy(_bytes, hash.begin());
  return hash == Crypto::Hash256{} ? std::nullopt : std::optional(hash);
}

std::vector<Crypto::Hash256> HashesOf(const MergeDocument& _document, EntryKind _kind) noexcept
{
  std::vector<Crypto::Hash256> hashes;
  for (const Merge::ValueView key : _document.KeysFrom(std::to_underlying(_kind)))
  {
    if (const auto hash = HashIn(key.subspan(1)))
    {
      hashes.push_back(*hash);
    }
  }
  return hashes;
}

std::vector<Crypto::Hash256> HashesAt(const MergeDocument& _document, Merge::ValueView _key) noexcept
{
  std::vector<Crypto::Hash256> hashes;
  for (const Merge::ValueView value : _document.ValuesAt(_key))
  {
    if (const auto hash = HashIn(value))
    {
      hashes.push_back(*hash);
    }
  }
  std::ranges::sort(hashes);
  const auto repeated = std::ranges::unique(hashes);
  hashes.erase(repeated.begin(), repeated.end());
  return hashes;
}

} // namespace Neuron::WorkspaceCore
