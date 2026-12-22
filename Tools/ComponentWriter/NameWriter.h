// Tools/ComponentWriter/NameWriter.h
//
// The writer of the object of names and source lines that stands beside a component (PCode/NameObject.h; ADR-098). As
// with the component, what is handed in is written as given: whether it is an object the reader takes is the reader's
// to say.
#pragma once

#include "Tools/ComponentWriter/WriteFault.h"
#include "PCode/NameObject.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <vector>

namespace Neuron::ComponentWriter
{

/// Writes the object. Nothing is written when a count does not fit its field or the object would be larger than
/// `_bytesMax`.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, WriteError> WriteNameObject(const PCode::NameObject& _names,
                                                                                   std::size_t _bytesMax) noexcept;

} // namespace Neuron::ComponentWriter
