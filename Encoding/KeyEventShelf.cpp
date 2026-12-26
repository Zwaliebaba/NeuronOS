// Encoding/KeyEventShelf.cpp
#include "pch.h"
#include "Encoding/KeyEventShelf.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEventShelf>& _shelf) noexcept
{
  _archive.List(_shelf.events, 0, KEY_EVENT_SHELF_EVENTS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
  Crypto::Hash256 previous{};
  _archive.List(_shelf.marks, 0, KEY_EVENT_SHELF_MARKS_MAX,
                [&_archive, &previous](auto& _mark)
                {
                  DescribeName(_archive, _mark.device);
                  _archive.Require(previous < _mark.device, EncodingFault::NotInOrder);
                  previous = _mark.device;
                  _archive.Flag(_mark.wasRemoved);
                  _archive.Flag(_mark.wasSuspended);
                  _archive.Require(_mark.wasRemoved || _mark.wasSuspended, EncodingFault::Contradiction);
                  DescribeNames(_archive, _mark.keys, 0, SHELF_MARK_KEYS_MAX);
                  _archive.Flag(_mark.hasMoreKeys);
                });
  _archive.Require(!_shelf.events.empty() || !_shelf.marks.empty(), EncodingFault::CountOutOfRange);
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
