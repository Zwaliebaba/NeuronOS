// Tests/SyncTests/SyncMessageTests.cpp
//
// What object stores say to each other, as bytes (ADR-062). Each message is held against the bytes that
// Build/SyncSamples.py writes for the same values, which shares no code with Sync/, and each rule a reader has is
// shown to refuse what breaks it.
#include "pch.h"
#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"
#include "Sync/SyncMessage.h"
#include "Tests/SyncTests/SyncSamples.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SyncTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;
using Crypto::Hash256;
using Encoding::EncodingFault;

[[nodiscard]] Hash256 Name(std::uint8_t _byte)
{
  Hash256 name{};
  name.fill(_byte);
  return name;
}

[[nodiscard]] Bytes FromHex(std::string_view _text)
{
  const auto digit = [](char _one) { return static_cast<std::uint8_t>(_one <= '9' ? _one - '0' : _one - 'a' + 10); };
  Bytes bytes;
  for (std::size_t place = 0; place + 1 < _text.size(); place += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(digit(_text[place]) * 16 + digit(_text[place + 1])));
  }
  return bytes;
}

[[nodiscard]] Sync::RecordDigest Digest(std::uint64_t _count, std::uint8_t _mix)
{
  return {.count = _count, .mix = _count == 0 ? Hash256{} : Name(_mix)};
}

[[nodiscard]] Sync::StatedPlace Place(std::uint64_t _number, std::uint8_t _link, std::uint64_t _count, std::uint8_t _mix)
{
  return {.number = _number, .link = Name(_link), .items = Digest(_count, _mix)};
}

void RequireRequest(std::string_view _sample, const Sync::SyncRequest& _request)
{
  const Bytes sample = FromHex(_sample);
  const auto written = Sync::WriteSyncRequest(_request);
  Assert::IsTrue(written.has_value() && *written == sample, L"a question is not written as the second writer writes it");
  const auto read = Sync::ReadSyncRequest(sample);
  Assert::IsTrue(read.has_value() && *read == _request, L"a question is not read back as it was written");
}

void RequireAnswer(std::string_view _sample, const Sync::SyncAnswer& _answer)
{
  const Bytes sample = FromHex(_sample);
  const auto written = Sync::WriteSyncAnswer(_answer);
  Assert::IsTrue(written.has_value() && *written == sample, L"an answer is not written as the second writer writes it");
  const auto read = Sync::ReadSyncAnswer(sample);
  Assert::IsTrue(read.has_value() && *read == _answer, L"an answer is not read back as it was written");
}

void RequireRefused(const Sync::SyncRequest& _request, EncodingFault _fault)
{
  const auto written = Sync::WriteSyncRequest(_request);
  Assert::IsTrue(!written.has_value() && written.error() == _fault, L"a question that breaks a rule was written");
}

void RequireRefused(const Sync::SyncAnswer& _answer, EncodingFault _fault)
{
  const auto written = Sync::WriteSyncAnswer(_answer);
  Assert::IsTrue(!written.has_value() && written.error() == _fault, L"an answer that breaks a rule was written");
}

[[nodiscard]] Sync::ChainStatement SomeChain()
{
  return {.device = Name(0x11), .from = {}, .line = {Place(9, 0x49, 8, 0x58)}, .tips = {}, .withoutContent = {}};
}

[[nodiscard]] Sync::Stretch SomeStretch()
{
  return {.device = Name(0x14),
          .start = {},
          .items = {{.name = Name(0x62), .kind = Encoding::LinkKind::Change, .isGiven = true}},
          .signatures = {0x25}};
}

} // namespace

TEST_CLASS(SyncMessageTests)
{
public:
  TEST_METHOD(QuestionsAreTheBytesTheSecondWriterWrites)
  {
    RequireRequest(SAMPLE_LIST_FROM_THE_START, Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}});
    RequireRequest(SAMPLE_LIST_FURTHER, Sync::ListRecords{.list = Sync::RecordList::Credentials, .start = 40, .before = Name(0x28)});
    RequireRequest(SAMPLE_FETCH_RECORDS, Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {Name(0x22), Name(0x21)}});
    RequireRequest(SAMPLE_COMPARE_NOTHING, Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {}});
    RequireRequest(SAMPLE_COMPARE_CHAINS,
                   Sync::CompareChains{.keyEvents = Digest(3, 0x33),
                                       .credentials = Digest(2, 0x32),
                                       .chains = {{.device = Name(0x11),
                                                   .from = {},
                                                   .line = {Place(9, 0x49, 8, 0x58), Place(8, 0x48, 7, 0x57), Place(7, 0x47, 7, 0x57),
                                                            Place(5, 0x45, 5, 0x55), Place(1, 0x41, 1, 0x51)},
                                                   .tips = {},
                                                   .withoutContent = {{.first = 2, .last = 3}, {.first = 5, .last = 5}}},
                                                  {.device = Name(0x14),
                                                   .from = {.number = 6, .hash = Name(0x66)},
                                                   .line = {Place(6, 0x66, 6, 0x56)},
                                                   .tips = {Place(4, 0x64, 0, 0), Place(7, 0x67, 2, 0x52)},
                                                   .withoutContent = {}}}});
    RequireRequest(SAMPLE_FETCH_CHANGES, Sync::FetchChanges{.names = {Name(0x62), Name(0x61)}});
    RequireRequest(
      SAMPLE_FETCH_ITEMS,
      Sync::FetchItems{.wanted = {{.change = Name(0x61), .kind = Sync::NeededKind::Manifest, .name = Name(0x71), .offsetBytes = 0},
                                  {.change = Name(0x61), .kind = Sync::NeededKind::Chunk, .name = Name(0x81), .offsetBytes = 4096},
                                  {.change = Name(0x63), .kind = Sync::NeededKind::Component, .name = Name(0x91), .offsetBytes = 0},
                                  {.change = Name(0x61), .kind = Sync::NeededKind::Epoch, .name = Name(0xA2), .offsetBytes = 0}}});
    RequireRequest(SAMPLE_ASK_STOOD, Sync::AskStood{.object = Name(0x15), .versions = {Name(0x61), Name(0x62), Name(0x64)}});
    Assert::AreEqual(std::size_t{8}, REQUEST_SAMPLES.size(), L"a sample of a question has no test");
  }

  TEST_METHOD(AnswersAreTheBytesTheSecondWriterWrites)
  {
    RequireAnswer(SAMPLE_RECORDS_LISTED, Sync::RecordsListed{.start = 40, .names = {Name(0x29), Name(0x2a)}, .isLast = false});
    RequireAnswer(SAMPLE_NO_RECORDS_LISTED, Sync::RecordsListed{.start = 0, .names = {}, .isLast = true});
    RequireAnswer(SAMPLE_RECORDS_FETCHED,
                  Sync::RecordsFetched{.records = {{.kind = Sync::RecordKind::KeyEvent, .record = {0x31, 0x32}, .signatures = {0x23}},
                                                   {.kind = Sync::RecordKind::WorkingKeyCertificate, .record = {0x33}, .signatures = {}},
                                                   {.kind = Sync::RecordKind::Token, .record = {0x34}, .signatures = {0x24}},
                                                   {.kind = Sync::RecordKind::HostingDecision, .record = {0x35}, .signatures = {0x26}}}});
    RequireAnswer(SAMPLE_CHAINS_COMPARED,
                  Sync::ChainsCompared{.stretches = {{.device = Name(0x11),
                                                      .start = {.number = 7, .hash = Name(0x47)},
                                                      .items = {{.name = Name(0x61), .kind = Encoding::LinkKind::Change, .isGiven = true},
                                                                {.name = Name(0x21), .kind = Encoding::LinkKind::KeyEvent, .isGiven = true},
                                                                {.name = Name(0x99), .kind = Encoding::LinkKind::Call, .isGiven = false}},
                                                      .signatures = {0x23, 0x24}},
                                                     SomeStretch()},
                                       .isLast = false});
    RequireAnswer(SAMPLE_NOTHING_COMPARED, Sync::ChainsCompared{.stretches = {}, .isLast = true});
    RequireAnswer(SAMPLE_CHANGES_FETCHED, Sync::ChangesFetched{.changes = {{0x41, 0x42}, {0x43}}, .stoodLong = {}});
    RequireAnswer(SAMPLE_CHANGES_THAT_ENDED_LONG_VERSIONS,
                  Sync::ChangesFetched{.changes = {{0x41, 0x42}, {0x43}}, .stoodLong = {Name(0x65)}});
    RequireAnswer(SAMPLE_ITEMS_FETCHED, Sync::ItemsFetched{.pieces = {{.change = Name(0x61),
                                                                       .kind = Sync::NeededKind::Manifest,
                                                                       .name = Name(0x71),
                                                                       .itemBytes = 3,
                                                                       .offsetBytes = 0,
                                                                       .bytes = {0x51, 0x52, 0x53}},
                                                                      {.change = Name(0x61),
                                                                       .kind = Sync::NeededKind::Chunk,
                                                                       .name = Name(0x81),
                                                                       .itemBytes = 8192,
                                                                       .offsetBytes = 4096,
                                                                       .bytes = {0x54, 0x55}}},
                                                           .givenUp = {},
                                                           .stoodLong = {},
                                                           .notInBackup = {}});
    RequireAnswer(SAMPLE_ITEMS_GIVEN_UP, Sync::ItemsFetched{.pieces = {},
                                                            .givenUp = {{.change = Name(0x63), .standsFor = Name(0x69)},
                                                                        {.change = Name(0x64), .standsFor = Name(0x69)}},
                                                            .stoodLong = {},
                                                            .notInBackup = {}});
    RequireAnswer(SAMPLE_ITEMS_OF_LONG_VERSIONS,
                  Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {Name(0x61), Name(0x62)}, .notInBackup = {}});
    RequireAnswer(SAMPLE_ITEMS_NOT_IN_THE_BACKUP,
                  Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {}, .notInBackup = {Name(0x63), Name(0x65)}});
    RequireAnswer(SAMPLE_NO_ITEMS_FETCHED, Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
    RequireAnswer(SAMPLE_STOOD_ANSWERED, Sync::StoodAnswered{.answers = {Sync::Stood::NotLong, Sync::Stood::Long, Sync::Stood::NotKnown}});
    Assert::AreEqual(std::size_t{13}, ANSWER_SAMPLES.size(), L"a sample of an answer has no test");
  }

  TEST_METHOD(EveryEndOfASampleCutShortIsRefused)
  {
    // No message is a beginning of another, and none has room for bytes after it.
    for (const std::string_view sample : REQUEST_SAMPLES)
    {
      Bytes bytes = FromHex(sample);
      bytes.push_back(0);
      Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::TrailingBytes);
      bytes.pop_back();
      for (std::size_t size = 0; size != bytes.size(); ++size)
      {
        Assert::IsFalse(Sync::ReadSyncRequest({bytes.data(), size}).has_value(), L"a question cut short was read");
      }
    }
    for (const std::string_view sample : ANSWER_SAMPLES)
    {
      Bytes bytes = FromHex(sample);
      bytes.push_back(0);
      Assert::IsTrue(Sync::ReadSyncAnswer(bytes).error() == EncodingFault::TrailingBytes);
      bytes.pop_back();
      for (std::size_t size = 0; size != bytes.size(); ++size)
      {
        Assert::IsFalse(Sync::ReadSyncAnswer({bytes.data(), size}).has_value(), L"an answer cut short was read");
      }
    }
  }

  TEST_METHOD(AnotherVersionOrKindIsRefusedByName)
  {
    Bytes bytes = FromHex(SAMPLE_LIST_FROM_THE_START);
    // The versions before this one, which no device ran beside it, and one that is yet to come.
    for (const std::uint8_t version : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}, std::uint8_t{4}, std::uint8_t{6}})
    {
      bytes[0] = version;
      Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::UnsupportedVersion);
      Assert::IsTrue(Sync::ReadSyncAnswer(bytes).error() == EncodingFault::UnsupportedVersion);
    }
    bytes[0] = 5;
    bytes[2] = 7;
    Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::UnknownNumber);
    bytes[2] = 0;
    Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::UnknownNumber);
    bytes[2] = 1;
    bytes[3] = 3; // a list there is none of
    Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::UnknownNumber);
  }

  TEST_METHOD(AQuestionThatBreaksARuleIsNotWritten)
  {
    // A list is read on from a place with the name before it, and from the beginning without one.
    RequireRefused(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {}}, EncodingFault::CountOutOfRange);
    RequireRefused(
      Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = std::vector<Hash256>(Sync::FETCHED_RECORDS_MAX + 1, Name(1))},
      EncodingFault::CountOutOfRange);
    RequireRefused(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {Hash256{}}}, EncodingFault::NameMissing);
    RequireRefused(Sync::FetchChanges{.names = {}}, EncodingFault::CountOutOfRange);
    RequireRefused(Sync::FetchChanges{.names = std::vector<Hash256>(Sync::FETCHED_CHANGES_MAX + 1, Name(1))},
                   EncodingFault::CountOutOfRange);
    RequireRefused(Sync::FetchItems{.wanted = {}}, EncodingFault::CountOutOfRange);
    RequireRefused(Sync::FetchItems{.wanted = std::vector<Sync::WantedPiece>(
                                      Sync::WANTED_PIECES_MAX + 1,
                                      {.change = Name(1), .kind = Sync::NeededKind::Chunk, .name = Name(2), .offsetBytes = 0})},
                   EncodingFault::CountOutOfRange);
    RequireRefused(Sync::FetchItems{.wanted = {{.change = Name(1),
                                                .kind = Sync::NeededKind::Chunk,
                                                .name = Name(2),
                                                .offsetBytes = static_cast<std::uint32_t>(Encoding::ITEM_BYTES_MAX)}}},
                   EncodingFault::SizeOutOfRange);

    // Chains in the order of their devices, each once.
    Sync::ChainStatement second = SomeChain();
    second.device = Name(0x10);
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {SomeChain(), second}}, EncodingFault::NotInOrder);
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {SomeChain(), SomeChain()}},
                   EncodingFault::NotInOrder);

    // A chain is stated with at least its end, from the end back, and no place holds more items than it has numbers.
    Sync::ChainStatement chain = SomeChain();
    chain.line.clear();
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::CountOutOfRange);
    chain = SomeChain();
    chain.line.push_back(Place(9, 0x48, 8, 0x58));
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::NotInOrder);
    chain = SomeChain();
    chain.line.front().items.count = 10;
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::BadLink);
    chain = SomeChain();
    chain.line.front().number = 0;
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::BadLink);
    chain = SomeChain();
    chain.line.assign(Sync::STATED_PLACES_MAX + 1, Place(9, 0x49, 8, 0x58));
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::CountOutOfRange);
    chain = SomeChain();
    chain.tips.assign(Sync::STATED_TIPS_MAX + 1, Place(9, 0x49, 8, 0x58));
    Assert::IsFalse(Sync::WriteSyncRequest(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}).has_value());
    chain = SomeChain();
    chain.from = {.number = 3, .hash = {}};
    RequireRefused(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {chain}}, EncodingFault::BadLink);

    // Where no content is vouched for: numbers of the chain, each span from a first to a last, in order, and two that
    // touch are one. At most sixteen, which is what makes whoever has more join them.
    const auto withSpans = [](std::vector<Sync::NumberSpan> _spans)
    {
      Sync::ChainStatement stated = SomeChain();
      stated.withoutContent = std::move(_spans);
      return Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {stated}};
    };
    Assert::IsTrue(Sync::WriteSyncRequest(withSpans({{.first = 1, .last = 1}, {.first = 3, .last = 9}})).has_value());
    RequireRefused(withSpans({{.first = 0, .last = 1}}), EncodingFault::BadLink);
    RequireRefused(withSpans({{.first = 4, .last = 3}}), EncodingFault::BadLink);
    RequireRefused(withSpans({{.first = 3, .last = 4}, {.first = 1, .last = 1}}), EncodingFault::NotInOrder);
    RequireRefused(withSpans({{.first = 1, .last = 4}, {.first = 4, .last = 6}}), EncodingFault::NotInOrder);
    RequireRefused(withSpans({{.first = 1, .last = 4}, {.first = 5, .last = 6}}), EncodingFault::NotInOrder);
    std::vector<Sync::NumberSpan> many;
    for (std::uint64_t number = 1; many.size() != Sync::CONTENT_SPANS_MAX + 1; number += 2)
    {
      many.push_back({.first = number, .last = number});
    }
    RequireRefused(withSpans(many), EncodingFault::CountOutOfRange);
    many.pop_back();
    Assert::IsTrue(Sync::WriteSyncRequest(withSpans(many)).has_value());

    // A question to a deciding device names at least one version and at most as many as an entry has notes, in
    // order, each once.
    RequireRefused(Sync::AskStood{.object = Name(1), .versions = {}}, EncodingFault::CountOutOfRange);
    RequireRefused(Sync::AskStood{.object = Name(1), .versions = {Name(4), Name(3)}}, EncodingFault::NotInOrder);
    RequireRefused(Sync::AskStood{.object = Name(1), .versions = {Name(3), Name(3)}}, EncodingFault::NotInOrder);
    std::vector<Hash256> versions;
    for (std::uint32_t number = 1; versions.size() != Sync::ASKED_VERSIONS_MAX + 1; ++number)
    {
      Hash256 version{};
      version[0] = static_cast<std::uint8_t>(number >> 8u);
      version[1] = static_cast<std::uint8_t>(number);
      versions.push_back(version);
    }
    RequireRefused(Sync::AskStood{.object = Name(1), .versions = versions}, EncodingFault::CountOutOfRange);
    versions.pop_back();
    Assert::IsTrue(Sync::WriteSyncRequest(Sync::AskStood{.object = Name(1), .versions = versions}).has_value());
  }

  TEST_METHOD(AnAnswerThatBreaksARuleIsNotWritten)
  {
    RequireRefused(Sync::RecordsListed{.start = 0, .names = std::vector<Hash256>(Sync::LISTED_NAMES_MAX + 1, Name(1)), .isLast = false},
                   EncodingFault::CountOutOfRange);
    RequireRefused(Sync::RecordsFetched{.records = {{.kind = Sync::RecordKind::KeyEvent, .record = {}, .signatures = {}}}},
                   EncodingFault::SizeOutOfRange);
    RequireRefused(
      Sync::RecordsFetched{
        .records = {{.kind = Sync::RecordKind::KeyEvent, .record = Bytes(Sync::RECORD_BYTES_MAX + 1, 1), .signatures = {}}}},
      EncodingFault::SizeOutOfRange);
    RequireRefused(Sync::ChangesFetched{.changes = {{}}, .stoodLong = {}}, EncodingFault::SizeOutOfRange);
    RequireRefused(Sync::ChangesFetched{.changes = {Bytes(Encoding::CHANGE_BYTES_MAX + 1, 1)}, .stoodLong = {}},
                   EncodingFault::SizeOutOfRange);

    // A stretch has at least one item and the signatures over its last link, and starts at a link or at the beginning.
    Sync::Stretch stretch = SomeStretch();
    stretch.items.clear();
    RequireRefused(Sync::ChainsCompared{.stretches = {stretch}, .isLast = true}, EncodingFault::CountOutOfRange);
    stretch = SomeStretch();
    stretch.items.assign(Sync::STRETCH_ITEMS_MAX + 1, {.name = Name(1), .kind = Encoding::LinkKind::Call, .isGiven = false});
    RequireRefused(Sync::ChainsCompared{.stretches = {stretch}, .isLast = true}, EncodingFault::CountOutOfRange);
    stretch = SomeStretch();
    stretch.signatures.clear();
    RequireRefused(Sync::ChainsCompared{.stretches = {stretch}, .isLast = true}, EncodingFault::SizeOutOfRange);
    stretch = SomeStretch();
    stretch.start = {.number = 0, .hash = Name(3)};
    RequireRefused(Sync::ChainsCompared{.stretches = {stretch}, .isLast = true}, EncodingFault::BadLink);

    // A piece is inside its item, and is not empty.
    Sync::FetchedPiece piece{
      .change = Name(1), .kind = Sync::NeededKind::Chunk, .name = Name(2), .itemBytes = 4, .offsetBytes = 2, .bytes = {1, 2, 3}};
    RequireRefused(Sync::ItemsFetched{.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}}, EncodingFault::SizeOutOfRange);
    piece.bytes = {};
    RequireRefused(Sync::ItemsFetched{.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}}, EncodingFault::SizeOutOfRange);
    piece.bytes = {1};
    piece.offsetBytes = 4;
    RequireRefused(Sync::ItemsFetched{.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}}, EncodingFault::SizeOutOfRange);
    piece.offsetBytes = 0;
    piece.itemBytes = static_cast<std::uint32_t>(Encoding::ITEM_BYTES_MAX + 1);
    RequireRefused(Sync::ItemsFetched{.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}}, EncodingFault::SizeOutOfRange);

    // A version that is given up is named once, in order, with another version that stands for it.
    // The versions that stood long: in order, each once, and with changes no more than those.
    RequireRefused(Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {Name(4), Name(3)}, .notInBackup = {}},
                   EncodingFault::NotInOrder);
    RequireRefused(Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {Name(3), Name(3)}, .notInBackup = {}},
                   EncodingFault::NotInOrder);
    RequireRefused(
      Sync::ItemsFetched{
        .pieces = {}, .givenUp = {}, .stoodLong = std::vector<Hash256>(Sync::WANTED_PIECES_MAX + 1, Name(3)), .notInBackup = {}},
      EncodingFault::CountOutOfRange);
    RequireRefused(Sync::ChangesFetched{.changes = {{0x41}, {0x42}}, .stoodLong = {Name(4), Name(3)}}, EncodingFault::NotInOrder);
    RequireRefused(Sync::ChangesFetched{.changes = {{0x41}}, .stoodLong = {Name(3), Name(4)}}, EncodingFault::Contradiction);
    // What a deciding device says: at least one answer, no more than can be asked, and each one of the three.
    RequireRefused(Sync::StoodAnswered{.answers = {}}, EncodingFault::CountOutOfRange);
    RequireRefused(Sync::StoodAnswered{.answers = std::vector(Sync::ASKED_VERSIONS_MAX + 1, Sync::Stood::NotKnown)},
                   EncodingFault::CountOutOfRange);
    RequireRefused(Sync::StoodAnswered{.answers = {static_cast<Sync::Stood>(4)}}, EncodingFault::UnknownNumber);
    RequireRefused(Sync::StoodAnswered{.answers = {static_cast<Sync::Stood>(0)}}, EncodingFault::UnknownNumber);
    const auto notInBackup = [](std::vector<Hash256> _versions)
    { return Sync::ItemsFetched{.pieces = {}, .givenUp = {}, .stoodLong = {}, .notInBackup = std::move(_versions)}; };
    RequireRefused(notInBackup({Name(4), Name(3)}), EncodingFault::NotInOrder);
    RequireRefused(notInBackup({Name(3), Name(3)}), EncodingFault::NotInOrder);
    RequireRefused(notInBackup(std::vector<Hash256>(Sync::WANTED_PIECES_MAX + 1, Name(3))), EncodingFault::CountOutOfRange);
    const auto givenUp = [](std::vector<Sync::GivenUpVersion> _versions)
    { return Sync::ItemsFetched{.pieces = {}, .givenUp = std::move(_versions), .stoodLong = {}, .notInBackup = {}}; };
    RequireRefused(givenUp({{.change = Name(3), .standsFor = Name(3)}}), EncodingFault::Contradiction);
    RequireRefused(givenUp({{.change = Name(4), .standsFor = Name(9)}, {.change = Name(3), .standsFor = Name(9)}}),
                   EncodingFault::NotInOrder);
    RequireRefused(givenUp({{.change = Name(3), .standsFor = Name(9)}, {.change = Name(3), .standsFor = Name(8)}}),
                   EncodingFault::NotInOrder);
    RequireRefused(givenUp(std::vector<Sync::GivenUpVersion>(Sync::WANTED_PIECES_MAX + 1, {.change = Name(3), .standsFor = Name(9)})),
                   EncodingFault::CountOutOfRange);
  }

  TEST_METHOD(AReaderRefusesWhatAWriterWouldNotWrite)
  {
    // The same rules hold of bytes that were not written here. A line that is not in descending order:
    Bytes bytes = FromHex(SAMPLE_COMPARE_CHAINS);
    const Bytes eight = {8, 0, 0, 0, 0, 0, 0, 0};
    // The first eight is how many items the place at nine has, and the second is the number of the place after it.
    const auto count = std::ranges::search(bytes, eight).begin();
    Assert::IsTrue(count != bytes.end());
    const auto second = std::ranges::search(std::ranges::subrange(count + 1, bytes.end()), eight).begin();
    Assert::IsTrue(second != bytes.end());
    *second = 9; // not below the place before it
    Assert::IsTrue(Sync::ReadSyncRequest(bytes).error() == EncodingFault::NotInOrder);
    // A list that says it has more names than a message may carry, and no bytes for them:
    bytes = FromHex(SAMPLE_NO_RECORDS_LISTED);
    bytes[11] = 0xff;
    bytes[12] = 0xff;
    bytes[13] = 0xff;
    bytes[14] = 0xff;
    Assert::IsTrue(Sync::ReadSyncAnswer(bytes).error() == EncodingFault::CountOutOfRange);
    // A message past the size any has:
    Assert::IsTrue(Sync::ReadSyncAnswer(Bytes(Sync::SYNC_MESSAGE_BYTES_MAX + 1, 1)).error() == EncodingFault::TooLarge);
  }

  TEST_METHOD(ThePlacesStatedThinOutTowardsTheBeginning)
  {
    Assert::IsTrue(Sync::PlacesToState(0).empty());
    Assert::IsTrue(Sync::PlacesToState(1) == std::vector<std::uint64_t>{1});
    Assert::IsTrue(Sync::PlacesToState(2) == std::vector<std::uint64_t>{2, 1});
    Assert::IsTrue(Sync::PlacesToState(100) == std::vector<std::uint64_t>{100, 99, 98, 96, 92, 84, 68, 36});
    const std::vector<std::uint64_t> distant = Sync::PlacesToState(~std::uint64_t{0});
    Assert::IsTrue(distant.size() <= Sync::STATED_PLACES_MAX && distant.front() == ~std::uint64_t{0} && distant.back() != 0);
  }

  TEST_METHOD(ADigestIsTheSameInAnyOrderAndDiffersByOneName)
  {
    Sync::RecordDigest one;
    Sync::RecordDigest other;
    for (const std::uint8_t name : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}})
    {
      Sync::AddToDigest(one, Name(name));
    }
    for (const std::uint8_t name : {std::uint8_t{3}, std::uint8_t{1}, std::uint8_t{2}})
    {
      Sync::AddToDigest(other, Name(name));
    }
    Assert::IsTrue(one == other && one.count == 3);
    Sync::RecordDigest swapped;
    for (const std::uint8_t name : {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{4}})
    {
      Sync::AddToDigest(swapped, Name(name));
    }
    Assert::IsTrue(swapped.count == one.count && !(swapped == one), L"two different sets of as many names state the same");
  }

  TEST_METHOD(TheLinksOfAStretchAreThoseOfTheChain)
  {
    const Sync::Stretch stretch{.device = Name(0x11),
                                .start = {.number = 7, .hash = Name(0x47)},
                                .items = {{.name = Name(0x61), .kind = Encoding::LinkKind::Change, .isGiven = true},
                                          {.name = Name(0x62), .kind = Encoding::LinkKind::Call, .isGiven = false}},
                                .signatures = {1}};
    const auto links = Sync::LinksOf(stretch);
    const std::vector<Encoding::LinkedItem> items{{.kind = Encoding::LinkKind::Change, .name = Name(0x61)},
                                                  {.kind = Encoding::LinkKind::Call, .name = Name(0x62)}};
    const auto end = Encoding::FollowChain(stretch.device, stretch.start, items);
    if (!links || links->size() != 2 || !end)
    {
      Assert::Fail(L"a stretch of two items has two links");
      return;
    }
    Assert::IsTrue(links->back() == *end);
    Assert::IsTrue((*links)[0] == Encoding::ItemLink{.number = 8,
                                                     .hash = Encoding::LinkOf(Name(0x11), {.number = 8, .previous = Name(0x47)},
                                                                              Encoding::LinkKind::Change, Name(0x61))});
    // Past the last number there is, a stretch has no links.
    Sync::Stretch last = stretch;
    last.start.number = ~std::uint64_t{0} - 1;
    Assert::IsFalse(Sync::LinksOf(last).has_value());
  }
};

} // namespace Neuron::SyncTests
