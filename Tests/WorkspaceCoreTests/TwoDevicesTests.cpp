// Tests/WorkspaceCoreTests/TwoDevicesTests.cpp
//
// The workspace on two devices of one owner, each with its own object store, with the real sync between them (ADR-062)
// on simulated machines. Each device edits while the other can't be reached. Once they meet, both show the same tasks
// and names. The document is read from what is durable in each store, as an app would after a restart.
#include "pch.h"
#include "Crypto/ContentCipher.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/Manifest.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"
#include "WorkspaceCore/MergeDocument.h"
#include "WorkspaceCore/Names.h"
#include "WorkspaceCore/Tasks.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using Crypto::Hash256;
using ObjectStoreCoreTests::MINUTE;
using ObjectStoreCoreTests::SyncWorld;
using WorkspaceCore::Edit;
using WorkspaceCore::MergeDocument;
using WorkspaceCore::NamedTargets;

[[nodiscard]] Hash256 Name(std::uint8_t _fill)
{
  Hash256 name{};
  name.fill(_fill);
  return name;
}

/// The object as this machine's durable store has it.
[[nodiscard]] MergeDocument Open(const SyncWorld& _world, std::size_t _node, const Hash256& _object)
{
  MergeDocument document(_object);
  const auto index = _world.Index(_node);
  const ObjectStoreCore::HeldObject* object = index->FindObject(_object);
  Assert::IsNotNull(object, L"the store does not hold the object");
  for (const Hash256& write : object->writes)
  {
    const ObjectStoreCore::HeldChange* held = index->FindChange(write);
    if (held == nullptr || !held->manifest)
    {
      Assert::Fail(L"the store lists a write it does not hold");
      return document;
    }
    const auto change = Encoding::ReadChange(held->bytes);
    const auto manifestBytes = _world.Item(_node, Encoding::ItemKind::Manifest, *held->manifest);
    Assert::IsTrue(change.has_value() && manifestBytes.has_value());
    const auto manifest = Encoding::ReadManifest(manifestBytes.value_or(std::vector<std::uint8_t>{}));
    Assert::IsTrue(manifest.has_value());
    std::vector<std::uint8_t> content;
    for (const auto& named : manifest->chunks)
    {
      const auto chunkBytes = _world.Item(_node, Encoding::ItemKind::Chunk, named.address);
      Assert::IsTrue(chunkBytes.has_value());
      const auto chunk = Encoding::ReadChunk(chunkBytes.value_or(std::vector<std::uint8_t>{}));
      Assert::IsTrue(chunk.has_value() && chunk->sealed.size() >= Crypto::CONTENT_TAG_BYTES);
      content.insert(content.end(), chunk->sealed.begin() + static_cast<std::ptrdiff_t>(Crypto::CONTENT_TAG_BYTES), chunk->sealed.end());
    }
    const auto& body = std::get<Encoding::WriteObject>(change->body);
    Assert::IsTrue(document.Take({.change = write, .follows = body.follows, .content = content}) == WorkspaceCore::TakeResult::Taken,
                   L"a version in the store was not taken");
  }
  return document;
}

void Change(SyncWorld& _world, std::size_t _node, const Hash256& _object, const Edit& _edit)
{
  const auto written = Open(_world, _node, _object).Write(_edit);
  Assert::IsTrue(written.has_value());
  Assert::IsTrue(_world.Write(_node, _object, written->follows, written->content), L"the version was not committed");
}

void Meet(SyncWorld& _world)
{
  Assert::IsTrue(_world.RunUntilSame(5 * MINUTE), _world.Difference().c_str());
}

[[nodiscard]] Edit Listing(std::uint8_t _task, std::string_view _name)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::ListTask(edit, Name(_task), Name(static_cast<std::uint8_t>(_task + 1))));
  Assert::IsTrue(WorkspaceCore::SetName(edit, _name, Name(_task)));
  return edit;
}

} // namespace

TEST_CLASS(TwoDevicesTests)
{
public:
  TEST_METHOD(EditsMadeApartShowTheSameTasksAndNamesOnBoth)
  {
    SyncWorld world(27, 2);
    world.StartAll();
    const Hash256 workspace = world.MustCreate(0);
    Change(world, 0, workspace, Listing(0x70, "Taxes"));
    Meet(world);

    world.Cut(0, 1);
    // Both add a task, and one of them gives the shared one another name.
    Change(world, 0, workspace, Listing(0x72, "Lisbon"));
    Edit renamed = Listing(0x74, "Garden");
    WorkspaceCore::ClearName(renamed, "Taxes");
    Assert::IsTrue(WorkspaceCore::SetName(renamed, "Taxes 2026", Name(0x70)));
    Change(world, 1, workspace, renamed);
    // Both give the name "Anna", each to another.
    for (const std::size_t node : {std::size_t{0}, std::size_t{1}})
    {
      Edit edit;
      Assert::IsTrue(WorkspaceCore::SetName(edit, "Anna", Name(node == 0 ? 0x41 : 0x40)));
      Change(world, node, workspace, edit);
    }
    Assert::AreEqual(std::size_t{2}, WorkspaceCore::TasksIn(Open(world, 0, workspace)).size());
    Assert::AreEqual(std::size_t{2}, WorkspaceCore::TasksIn(Open(world, 1, workspace)).size());

    world.Cut(0, 1, false);
    Meet(world);
    const std::vector names{NamedTargets{"Anna", {Name(0x40), Name(0x41)}}, NamedTargets{"Garden", {Name(0x74)}},
                            NamedTargets{"Lisbon", {Name(0x72)}}, NamedTargets{"Taxes 2026", {Name(0x70)}}};
    const std::vector tasks{WorkspaceCore::ListedTask{Name(0x70), {Name(0x71)}}, WorkspaceCore::ListedTask{Name(0x72), {Name(0x73)}},
                            WorkspaceCore::ListedTask{Name(0x74), {Name(0x75)}}};
    for (const std::size_t node : {std::size_t{0}, std::size_t{1}})
    {
      const MergeDocument document = Open(world, node, workspace);
      Assert::IsTrue(WorkspaceCore::NamesIn(document) == names);
      Assert::IsTrue(WorkspaceCore::TasksIn(document) == tasks);
    }

    // One who saw both settles the name, and both show what was settled.
    Edit settled;
    Assert::IsTrue(WorkspaceCore::SetName(settled, "Anna", Name(0x40)));
    Change(world, 1, workspace, settled);
    Meet(world);
    Assert::IsTrue(WorkspaceCore::TargetsOf(Open(world, 0, workspace), "Anna") == std::vector{Name(0x40)});
  }
};

} // namespace Neuron::WorkspaceCoreTests
