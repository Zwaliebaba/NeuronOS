// Tests/FixtureCoreTests/FixtureWorld.h
//
// A fixture built from two small components, and its records read back the way whoever opens a store reads them.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/FixtureCore/FixtureState.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::FixtureCoreTests
{

using Bytes = std::vector<std::uint8_t>;

inline constexpr std::uint64_t ISSUED_AT_SECONDS = 1'800'000'000;

/// A component that exports one interface of its own, whose one operation is named `_operation`, and, as an object
/// that keeps writes does, one that the runtime calls.
inline Bytes ComponentExporting(std::string_view _operation)
{
  const std::string text = ".version 1\n.interface Object splittable export\n  .operation " + std::string(_operation) +
                           " write\n    .export Run\n.end\n.interface NcKept fused export\n  .operation Resolved write\n"
                           "    .export Run\n.end\n.function Run returns params 1 slots 1\n ret s0\n.end\n";
  const auto component = Assembler::Assemble(text);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(component.has_value(), L"the test's component must assemble");
  return component ? *component : Bytes{};
}

/// A program as the caller is: it watches, calls the object by the interface ComponentExporting("Add") gives it, and
/// writes to the console.
inline Bytes CallerComponent()
{
  const auto component = Assembler::Assemble(".version 1\n"
                                             ".interface NcWatch splittable import\n  .operation Next read\n.end\n"
                                             ".interface Object splittable import\n  .operation Add write\n.end\n"
                                             ".interface NcConsole fused import\n  .operation NcConsoleWrite write\n"
                                             "    .param value u32\n    .param array 1 { u8*1 @0 }\n.end\n");
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(component.has_value(), L"the test's caller must assemble");
  return component ? *component : Bytes{};
}

/// R8: a public aggregate, so plain fields.
struct World
{
  Bytes merge = ComponentExporting("Add");
  Bytes central = ComponentExporting("Append");
  Bytes caller = CallerComponent();

  [[nodiscard]] FixtureCore::FixtureState Build(FixtureCore::FixtureSeed _seed = 1) const
  {
    const auto state = FixtureCore::BuildFixture({.seed = _seed,
                                                  .issuedAtSeconds = ISSUED_AT_SECONDS,
                                                  .mergeComponent = merge,
                                                  .centralComponent = central,
                                                  .callerComponent = caller,
                                                  .helperComponents = {}});
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(state.has_value(), L"the fixture must build");
    return state ? *state : FixtureCore::FixtureState{};
  }
};

/// The entries of every commit among the records, in order.
inline std::vector<Encoding::StoreEntry> EntriesOf(const std::vector<Bytes>& _records)
{
  std::vector<Encoding::StoreEntry> entries;
  for (const Bytes& bytes : _records)
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(record.has_value(), L"every record must read");
    if (record)
    {
      if (const auto* commit = std::get_if<Encoding::StoreCommit>(&*record))
      {
        entries.insert(entries.end(), commit->entries.begin(), commit->entries.end());
      }
    }
  }
  return entries;
}

} // namespace Neuron::FixtureCoreTests
