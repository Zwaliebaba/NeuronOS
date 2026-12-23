// Tests/WorkspaceCoreTests/Versions.h
//
// Versions of a merge object without a store: a device here edits its own copy, and its version gets a made-up hash.
// The copies are then handed each other's versions in whatever order the test chooses.
#pragma once

#include "CppUnitTest.h"

#include "Crypto/Hash256.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::WorkspaceCoreTests
{

using Crypto::Hash256;
using WorkspaceCore::Edit;
using WorkspaceCore::MergeDocument;
using WorkspaceCore::TakeResult;

/// A made-up hash: this byte first, and ones after it.
[[nodiscard]] constexpr Hash256 Name(std::uint8_t _first)
{
  Hash256 name{};
  name.fill(1);
  name[0] = _first;
  return name;
}

inline constexpr Hash256 OBJECT = Name(0xC0);

[[nodiscard]] inline std::vector<std::uint8_t> BytesOf(std::string_view _text)
{
  return {_text.begin(), _text.end()};
}

struct MadeVersion
{
  Hash256 change{};
  std::vector<Hash256> follows;
  std::vector<std::uint8_t> content;

  [[nodiscard]] WorkspaceCore::Version View() const
  {
    return {.change = change, .follows = follows, .content = content};
  }
};

/// Makes the edit on this copy, as the device that signed the version `_change` would.
[[nodiscard]] inline MadeVersion MakeVersion(MergeDocument& _copy, const Hash256& _change, const Edit& _edit)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  auto written = _copy.Write(_edit);
  Assert::IsTrue(written.has_value(), L"the edit can't be written");
  if (!written)
  {
    return {};
  }
  MadeVersion version{.change = _change, .follows = std::move(written->follows), .content = std::move(written->content)};
  Assert::IsTrue(_copy.Take(version.View()) == TakeResult::Taken, L"a copy did not take its own version");
  return version;
}

inline void TakeAll(MergeDocument& _copy, std::span<const MadeVersion> _versions)
{
  for (const MadeVersion& version : _versions)
  {
    (void)_copy.Take(version.View());
  }
}

} // namespace Neuron::WorkspaceCoreTests
