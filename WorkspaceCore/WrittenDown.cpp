// WorkspaceCore/WrittenDown.cpp
#include "pch.h"
#include "WorkspaceCore/WrittenDown.h"

#include "WorkspaceCore/Entries.h"

namespace Neuron::WorkspaceCore
{

bool MarkWrittenDown(Edit& _edit, const Crypto::Hash256& _thing) noexcept
{
  if (_thing == Crypto::Hash256{})
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::WrittenDown, _thing), {1});
  return true;
}

std::vector<Crypto::Hash256> WrittenDownIn(const MergeDocument& _workspace) noexcept
{
  return HashesOf(_workspace, EntryKind::WrittenDown);
}

} // namespace Neuron::WorkspaceCore
