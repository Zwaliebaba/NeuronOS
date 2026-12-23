// WorkspaceCore/Names.h
//
// Petnames (Design/Objects.md, "Names replace paths"): the names you give to things, in the workspace or in a folder.
// A name leads to an object, and never says what may be done with it.
//
// Two devices that gave one name to two things while apart leave the name with two targets. Both are shown, and
// nothing here picks one: whoever opens a name with several asks which was meant.
#pragma once

#include "Crypto/Hash256.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::WorkspaceCore
{

inline constexpr std::size_t NAME_BYTES_MAX = 256;

struct NamedTargets
{
  std::string name;
  std::vector<Crypto::Hash256> targets; // at least one, in ascending order

  bool operator==(const NamedTargets&) const = default;
};

/// Whether `_text` is well-formed UTF-8 without control characters (U+0000 to U+001F and U+007F to U+009F).
[[nodiscard]] bool IsPlainText(std::string_view _text) noexcept;

/// Plain text of 1 to `NAME_BYTES_MAX` bytes. Names are compared by their bytes: "Thesis" and "thesis" are two, and so
/// are two spellings of an accented letter.
[[nodiscard]] bool IsName(std::string_view _name) noexcept;

/// False, with nothing added to the edit, when the name is not one or the target is zeros.
[[nodiscard]] bool SetName(Edit& _edit, std::string_view _name, const Crypto::Hash256& _target) noexcept;
void ClearName(Edit& _edit, std::string_view _name) noexcept;

/// Every name in the document, in the order of its bytes.
[[nodiscard]] std::vector<NamedTargets> NamesIn(const MergeDocument& _document) noexcept;
/// What a name leads to: nothing, one target or several.
[[nodiscard]] std::vector<Crypto::Hash256> TargetsOf(const MergeDocument& _document, std::string_view _name) noexcept;

} // namespace Neuron::WorkspaceCore
