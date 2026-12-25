// WorkspaceCore/Names.cpp
#include "pch.h"
#include "WorkspaceCore/Names.h"

#include "CoreLibrary/PlainText.h"
#include "WorkspaceCore/Entries.h"

#include <cstdint>
#include <utility>

namespace Neuron::WorkspaceCore
{
namespace
{

[[nodiscard]] Merge::Value KeyOfName(std::string_view _name) noexcept
{
  Merge::Value key = KeyOf(EntryKind::Name);
  key.insert(key.end(), _name.begin(), _name.end());
  return key;
}

} // namespace

bool IsName(std::string_view _name) noexcept
{
  return !_name.empty() && _name.size() <= NAME_BYTES_MAX && CoreLibrary::IsPlainText(_name);
}

bool SetName(Edit& _edit, std::string_view _name, const Crypto::Hash256& _target) noexcept
{
  if (!IsName(_name) || _target == Crypto::Hash256{})
  {
    return false;
  }
  _edit.Put(KeyOfName(_name), Merge::Value(_target.begin(), _target.end()));
  return true;
}

void ClearName(Edit& _edit, std::string_view _name) noexcept
{
  _edit.Remove(KeyOfName(_name));
}

std::vector<NamedTargets> NamesIn(const MergeDocument& _document) noexcept
{
  std::vector<NamedTargets> names;
  for (const Merge::ValueView key : _document.KeysFrom(std::to_underlying(EntryKind::Name)))
  {
    std::string name(key.begin() + 1, key.end());
    std::vector<Crypto::Hash256> targets = HashesAt(_document, key);
    if (IsName(name) && !targets.empty())
    {
      names.push_back({.name = std::move(name), .targets = std::move(targets)});
    }
  }
  return names;
}

std::vector<Crypto::Hash256> TargetsOf(const MergeDocument& _document, std::string_view _name) noexcept
{
  return IsName(_name) ? HashesAt(_document, KeyOfName(_name)) : std::vector<Crypto::Hash256>{};
}

} // namespace Neuron::WorkspaceCore
