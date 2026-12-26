// Encoding/KeyEventShelf.cpp
#include "pch.h"
#include "Encoding/KeyEventShelf.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEventShelf>& _shelf) noexcept
{
  _archive.List(_shelf.events, 1, KEY_EVENT_SHELF_EVENTS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEventShelf(const KeyEventShelf& _shelf) noexcept
{
  return WriteRecord(_shelf, KEY_EVENT_SHELF_VERSION, KEY_EVENT_SHELF_BYTES_MAX);
}

std::expected<KeyEventShelf, EncodingFault> ReadKeyEventShelf(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<KeyEventShelf>(_bytes, KEY_EVENT_SHELF_VERSION, KEY_EVENT_SHELF_BYTES_MAX);
}

} // namespace Neuron::Encoding
