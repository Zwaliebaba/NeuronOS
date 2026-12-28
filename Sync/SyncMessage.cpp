// Sync/SyncMessage.cpp
#include "pch.h"
#include "Sync/SyncMessage.h"

#include "Encoding/Layout.h"
#include "Encoding/SharedLayouts.h"

#include <limits>

namespace Neuron::Encoding
{

// The lists these numbers are held against. They are stated where Encoding/Layout.h looks for them.
template <> struct LastNumber<Sync::RecordList>
{
  static constexpr Sync::RecordList VALUE = Sync::RecordList::Credentials;
};

template <> struct LastNumber<Sync::NeededKind>
{
  static constexpr Sync::NeededKind VALUE = Sync::NeededKind::Epoch;
};

template <> struct LastNumber<Sync::Stood>
{
  static constexpr Sync::Stood VALUE = Sync::Stood::NotLong;
};

template <> struct LastNumber<Sync::RecordKind>
{
  static constexpr Sync::RecordKind VALUE = Sync::RecordKind::AgentDelegation;
};

} // namespace Neuron::Encoding

namespace Neuron::Sync
{

using Encoding::DescribeName;
using Encoding::EncodingFault;

// The layouts are found by the type they describe (Encoding/Layout.h, DescribePart), so they stand in this namespace
// itself.

/// Names in an order that means something, so they are not held to the order of a set.
template <class Archive>
void DescribeNameList(Archive& _archive, typename Archive::template Field<std::vector<Crypto::Hash256>>& _names, std::size_t _minCount,
                      std::size_t _maxCount) noexcept
{
  _archive.List(_names, _minCount, _maxCount, [&_archive](auto& _name) { DescribeName(_archive, _name); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListRecords>& _list) noexcept
{
  _archive.Enumerated(_list.list);
  _archive.U64(_list.start);
  _archive.Implied(_list.before, _list.start != 0, [&_archive](auto& _before) { DescribeName(_archive, _before); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FetchRecords>& _fetch) noexcept
{
  _archive.Enumerated(_fetch.list);
  DescribeNameList(_archive, _fetch.names, 1, FETCHED_RECORDS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecordDigest>& _digest) noexcept
{
  _archive.U64(_digest.count);
  _archive.Hash(_digest.mix);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StatedPlace>& _place) noexcept
{
  _archive.U64(_place.number);
  DescribeName(_archive, _place.link);
  Describe(_archive, _place.items);
  _archive.Require(_place.number != 0 && _place.items.count <= _place.number, EncodingFault::BadLink);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainStatement>& _chain) noexcept
{
  DescribeName(_archive, _chain.device);
  Encoding::Describe(_archive, _chain.from);
  std::uint64_t above = std::numeric_limits<std::uint64_t>::max();
  bool isFirst = true;
  _archive.List(_chain.line, 1, STATED_PLACES_MAX,
                [&_archive, &above, &isFirst](auto& _place)
                {
                  Describe(_archive, _place);
                  _archive.Require(isFirst || _place.number < above, EncodingFault::NotInOrder);
                  above = _place.number;
                  isFirst = false;
                });
  Crypto::Hash256 previous{};
  _archive.List(_chain.tips, 0, STATED_TIPS_MAX,
                [&_archive, &previous](auto& _place)
                {
                  Describe(_archive, _place);
                  _archive.Require(previous < _place.link, EncodingFault::NotInOrder);
                  previous = _place.link;
                });
  std::uint64_t past = 0; // the last number of the span before
  bool isFirstSpan = true;
  _archive.List(_chain.withoutContent, 0, CONTENT_SPANS_MAX,
                [&_archive, &past, &isFirstSpan](auto& _span)
                {
                  _archive.U64(_span.first);
                  _archive.U64(_span.last);
                  _archive.Require(_span.first != 0 && _span.first <= _span.last, EncodingFault::BadLink);
                  // Two that touch are one.
                  _archive.Require(isFirstSpan || (_span.first > past && _span.first - past > 1), EncodingFault::NotInOrder);
                  past = _span.last;
                  isFirstSpan = false;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CompareChains>& _compare) noexcept
{
  Describe(_archive, _compare.keyEvents);
  Describe(_archive, _compare.credentials);
  Crypto::Hash256 previous{};
  _archive.List(_compare.chains, 0, STATED_CHAINS_MAX,
                [&_archive, &previous](auto& _chain)
                {
                  Describe(_archive, _chain);
                  _archive.Require(previous < _chain.device, EncodingFault::NotInOrder);
                  previous = _chain.device;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FetchChanges>& _fetch) noexcept
{
  DescribeNameList(_archive, _fetch.names, 1, FETCHED_CHANGES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WantedPiece>& _wanted) noexcept
{
  DescribeName(_archive, _wanted.change);
  _archive.Enumerated(_wanted.kind);
  DescribeName(_archive, _wanted.name);
  _archive.U32(_wanted.offsetBytes);
  _archive.Require(_wanted.offsetBytes < Encoding::ITEM_BYTES_MAX, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FetchItems>& _fetch) noexcept
{
  _archive.List(_fetch.wanted, 1, WANTED_PIECES_MAX, [&_archive](auto& _wanted) { Describe(_archive, _wanted); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskStood>& _ask) noexcept
{
  DescribeName(_archive, _ask.object);
  Crypto::Hash256 previous{};
  bool isFirst = true;
  _archive.List(_ask.versions, 1, ASKED_VERSIONS_MAX,
                [&_archive, &previous, &isFirst](auto& _name)
                {
                  DescribeName(_archive, _name);
                  _archive.Require(isFirst || previous < _name, EncodingFault::NotInOrder);
                  previous = _name;
                  isFirst = false;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecordsListed>& _listed) noexcept
{
  _archive.U64(_listed.start);
  DescribeNameList(_archive, _listed.names, 0, LISTED_NAMES_MAX);
  _archive.Flag(_listed.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FetchedRecord>& _record) noexcept
{
  _archive.Enumerated(_record.kind);
  _archive.Bytes(_record.record, 1, RECORD_BYTES_MAX);
  _archive.Bytes(_record.signatures, 0, Encoding::SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecordsFetched>& _fetched) noexcept
{
  _archive.List(_fetched.records, 0, FETCHED_RECORDS_MAX, [&_archive](auto& _record) { Describe(_archive, _record); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StretchItem>& _item) noexcept
{
  DescribeName(_archive, _item.name);
  _archive.Enumerated(_item.kind);
  _archive.Flag(_item.isGiven);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Stretch>& _stretch) noexcept
{
  DescribeName(_archive, _stretch.device);
  Encoding::Describe(_archive, _stretch.start);
  _archive.List(_stretch.items, 1, STRETCH_ITEMS_MAX, [&_archive](auto& _item) { Describe(_archive, _item); });
  _archive.Require(_stretch.items.size() <= std::numeric_limits<std::uint64_t>::max() - _stretch.start.number, EncodingFault::BadLink);
  _archive.Bytes(_stretch.signatures, 1, Encoding::SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainsCompared>& _compared) noexcept
{
  _archive.List(_compared.stretches, 0, STRETCHES_MAX, [&_archive](auto& _stretch) { Describe(_archive, _stretch); });
  _archive.Flag(_compared.isLast);
}

/// The versions an answer says one thing of: names in ascending order, each once.
template <class Archive, class Names> void DescribeVersions(Archive& _archive, Names& _names, std::size_t _countMax) noexcept
{
  Crypto::Hash256 previous{};
  bool isFirst = true;
  _archive.List(_names, 0, _countMax,
                [&_archive, &previous, &isFirst](auto& _name)
                {
                  DescribeName(_archive, _name);
                  _archive.Require(isFirst || previous < _name, EncodingFault::NotInOrder);
                  previous = _name;
                  isFirst = false;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChangesFetched>& _fetched) noexcept
{
  _archive.List(_fetched.changes, 0, FETCHED_CHANGES_MAX,
                [&_archive](auto& _change) { _archive.Bytes(_change, 1, Encoding::CHANGE_BYTES_MAX); });
  DescribeVersions(_archive, _fetched.stoodLong, FETCHED_CHANGES_MAX);
  _archive.Require(_fetched.stoodLong.size() <= _fetched.changes.size(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FetchedPiece>& _piece) noexcept
{
  DescribeName(_archive, _piece.change);
  _archive.Enumerated(_piece.kind);
  DescribeName(_archive, _piece.name);
  _archive.U32(_piece.itemBytes);
  _archive.U32(_piece.offsetBytes);
  _archive.Bytes(_piece.bytes, 1, PIECE_BYTES_MAX);
  _archive.Require(_piece.itemBytes <= Encoding::ITEM_BYTES_MAX && _piece.offsetBytes < _piece.itemBytes &&
                     _piece.bytes.size() <= _piece.itemBytes - _piece.offsetBytes,
                   EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ItemsFetched>& _fetched) noexcept
{
  _archive.List(_fetched.pieces, 0, WANTED_PIECES_MAX, [&_archive](auto& _piece) { Describe(_archive, _piece); });
  Crypto::Hash256 previous{};
  bool isFirst = true;
  _archive.List(_fetched.givenUp, 0, WANTED_PIECES_MAX,
                [&_archive, &previous, &isFirst](auto& _version)
                {
                  DescribeName(_archive, _version.change);
                  DescribeName(_archive, _version.standsFor);
                  _archive.Require(_version.change != _version.standsFor, EncodingFault::Contradiction);
                  _archive.Require(isFirst || previous < _version.change, EncodingFault::NotInOrder);
                  previous = _version.change;
                  isFirst = false;
                });
  DescribeVersions(_archive, _fetched.stoodLong, WANTED_PIECES_MAX);
  DescribeVersions(_archive, _fetched.notInBackup, WANTED_PIECES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoodAnswered>& _answered) noexcept
{
  _archive.List(_answered.answers, 1, ASKED_VERSIONS_MAX, [&_archive](auto& _answer) { _archive.Enumerated(_answer); });
}

namespace
{

template <class Message> [[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> Write(const Message& _message) noexcept
{
  Encoding::LayoutWriter writer(SYNC_MESSAGE_BYTES_MAX);
  Encoding::DescribeVersion(writer, SYNC_VERSION);
  Encoding::DescribeChoice(writer, _message);
  return writer.Finish();
}

template <class Message> [[nodiscard]] std::expected<Message, EncodingFault> Read(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > SYNC_MESSAGE_BYTES_MAX)
  {
    return std::unexpected(EncodingFault::TooLarge);
  }
  Encoding::LayoutReader reader(_bytes);
  Message message{};
  Encoding::DescribeVersion(reader, SYNC_VERSION);
  Encoding::DescribeChoice(reader, message);
  const EncodingFault fault = reader.Finish();
  if (fault != EncodingFault::None)
  {
    return std::unexpected(fault);
  }
  return message;
}

} // namespace

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSyncRequest(const SyncRequest& _request) noexcept
{
  return Write(_request);
}

std::expected<SyncRequest, EncodingFault> ReadSyncRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return Read<SyncRequest>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSyncAnswer(const SyncAnswer& _answer) noexcept
{
  return Write(_answer);
}

std::expected<SyncAnswer, EncodingFault> ReadSyncAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return Read<SyncAnswer>(_bytes);
}

std::vector<std::uint64_t> PlacesToState(std::uint64_t _lastNumber) noexcept
{
  std::vector<std::uint64_t> numbers;
  if (_lastNumber == 0)
  {
    return numbers;
  }
  numbers.push_back(_lastNumber);
  for (std::uint64_t back = 1; back < _lastNumber && numbers.size() < STATED_PLACES_MAX; back *= 2)
  {
    numbers.push_back(_lastNumber - back);
    if (back > std::numeric_limits<std::uint64_t>::max() / 2)
    {
      break;
    }
  }
  return numbers;
}

void AddToDigest(RecordDigest& _digest, const Crypto::Hash256& _name) noexcept
{
  ++_digest.count;
  for (std::size_t index = 0; index < _digest.mix.size(); ++index)
  {
    _digest.mix[index] = static_cast<std::uint8_t>(_digest.mix[index] ^ _name[index]);
  }
}

std::optional<std::vector<Encoding::ItemLink>> LinksOf(const Stretch& _stretch) noexcept
{
  if (_stretch.items.size() > std::numeric_limits<std::uint64_t>::max() - _stretch.start.number)
  {
    return std::nullopt;
  }
  std::vector<Encoding::ItemLink> links;
  links.reserve(_stretch.items.size());
  Encoding::ItemLink last = _stretch.start;
  for (const StretchItem& item : _stretch.items)
  {
    const Encoding::ChainPlace place{.number = last.number + 1, .previous = last.hash};
    last = {.number = place.number, .hash = Encoding::LinkOf(_stretch.device, place, item.kind, item.name)};
    links.push_back(last);
  }
  return links;
}

} // namespace Neuron::Sync
