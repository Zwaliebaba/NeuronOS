// CoreLibrary/PlainText.h
//
// The one rule for text that a person is shown and that came from somewhere else.
#pragma once

#include <string_view>

namespace Neuron::CoreLibrary
{

/// Whether `_text` is well-formed UTF-8 without control characters (U+0000 to U+001F and U+007F to U+009F).
[[nodiscard]] bool IsPlainText(std::string_view _text) noexcept;

} // namespace Neuron::CoreLibrary
