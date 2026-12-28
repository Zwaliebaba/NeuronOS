// Tests/EncodingTests/StoreRecordTests.cpp
#include "pch.h"
#include "Encoding/StoreRecord.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::ItemPiece;
using Bytes = std::vector<std::uint8_t>;

[[nodiscard]] ItemPiece SamplePiece()
{
  return {.kind = Encoding::ItemKind::Chunk, .itemBytes = 5, .offsetBytes = 0, .bytes = {'c', 'h', 'u', 'n', 'k'}};
}

/// The entries' records are other samples, so this one shows only how they are held.
[[nodiscard]] Encoding::StoreCommit SampleCommit()
{
  const auto write = BytesOf(SAMPLE_WRITE);
  const auto expected = Encoding::ReadStoreRecord(BytesOf(SAMPLE_COMMIT_OF_EACH_KIND));
  Assert::IsTrue(expected.has_value(), L"the sample could not be read");
  const auto* read = std::get_if<Encoding::StoreCommit>(&*expected);
  Assert::IsTrue(read != nullptr && read->entries.size() == 8);
  const auto* signatures = std::get_if<Encoding::SignatureEntry>(&read->entries[3]);
  Assert::IsTrue(signatures != nullptr);
  return {.entries = {
            Encoding::ChangeEntry{write}, Encoding::KeyEventEntry{BytesOf(SAMPLE_INCEPTION)},
            Encoding::CredentialEntry{Encoding::CredentialKind::Token, BytesOf(SAMPLE_TOKEN_FROM_DEVICE)}, *signatures,
            Encoding::ChainLinkEntry{.device = Name(0x11),
                                     .link = {.number = 9, .kind = Encoding::LinkKind::Call, .item = Name(0x42), .previous = Name(0x41)}},
            Encoding::ServedIntentEntry{{.intent = Name(0x72),
                                         .caller = {.kind = Encoding::PrincipalKind::ActiveObject, .name = Name(0x92)},
                                         .fingerprint = Name(0x75),
                                         .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
                                         .reply = {1, 2, 3}}},
            Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker, .name = Name(0x76), .value = Bytes{4}},
            Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime, .name = Name(0x77), .value = {}}}};
}

void RequireRefused(EncodingFault _fault, const Encoding::StoreRecord& _record)
{
  RequireFault(_fault, Encoding::WriteStoreRecord(_record));
}

} // namespace

TEST_CLASS(StoreRecordTests)
{
public:
  TEST_METHOD(APieceAndACommitOfEachKindOfEntry)
  {
    RequireSample(SAMPLE_ITEM_PIECE, Encoding::StoreRecord(SamplePiece()), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    RequireSample(SAMPLE_COMMIT_OF_EACH_KIND, Encoding::StoreRecord(SampleCommit()), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    const Encoding::StoreCommit drop{.entries = {Encoding::DropKeyEventsEntry{.names = {Name(0x42), Name(0x43)}}}};
    RequireSample(SAMPLE_COMMIT_OF_A_DROP, Encoding::StoreRecord(drop), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
  }

  TEST_METHOD(APieceCarriesExactlyWhatItsPlaceSays)
  {
    ItemPiece piece = SamplePiece();
    piece.itemBytes = 0;
    RequireRefused(EncodingFault::SizeOutOfRange, piece);
    piece = SamplePiece();
    piece.itemBytes = 6;
    RequireRefused(EncodingFault::Contradiction, piece);
    piece = SamplePiece();
    piece.offsetBytes = 1;
    RequireRefused(EncodingFault::Contradiction, piece);
    piece = SamplePiece();
    piece.offsetBytes = 5;
    RequireRefused(EncodingFault::Contradiction, piece);
    piece = SamplePiece();
    piece.itemBytes = static_cast<std::uint32_t>(Encoding::ITEM_BYTES_MAX) + 1;
    RequireRefused(EncodingFault::SizeOutOfRange, piece);
    piece = SamplePiece();
    piece.kind = static_cast<Encoding::ItemKind>(6);
    RequireRefused(EncodingFault::UnknownNumber, piece);
  }

  TEST_METHOD(AnItemIsCutInOneWay)
  {
    using Encoding::ITEM_PIECE_BYTES_MAX;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteItem(Encoding::ItemKind::Chunk, {}));
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteItem(Encoding::ItemKind::Chunk, Bytes(Encoding::ITEM_BYTES_MAX + 1)));

    for (const std::size_t size : {std::size_t{1}, ITEM_PIECE_BYTES_MAX, ITEM_PIECE_BYTES_MAX + 1, Encoding::ITEM_BYTES_MAX})
    {
      Bytes item(size);
      for (std::size_t index = 0; index < size; ++index)
      {
        item[index] = static_cast<std::uint8_t>(index * 31 + index / 251);
      }
      const auto records = Encoding::WriteItem(Encoding::ItemKind::Manifest, item);
      Assert::IsTrue(records.has_value());
      Assert::AreEqual((size + ITEM_PIECE_BYTES_MAX - 1) / ITEM_PIECE_BYTES_MAX, records->size());
      Bytes joined;
      for (const Bytes& record : *records)
      {
        Assert::IsTrue(record.size() <= Encoding::STORE_RECORD_SIZE_MAX);
        const auto read = Encoding::ReadStoreRecord(record);
        Assert::IsTrue(read.has_value());
        const auto* piece = std::get_if<ItemPiece>(&*read);
        Assert::IsTrue(piece != nullptr && piece->offsetBytes == joined.size() && piece->itemBytes == size);
        joined.insert(joined.end(), piece->bytes.begin(), piece->bytes.end());
      }
      Assert::IsTrue(joined == item, L"the pieces are not the item");
    }
  }

  TEST_METHOD(ACommitIsNeverEmptyAndHasACeiling)
  {
    RequireRefused(EncodingFault::CountOutOfRange, Encoding::StoreCommit{});
    const Encoding::KeptValueEntry kept{.service = Encoding::KeepingService::Broker, .name = Name(1), .value = Bytes{}};
    Encoding::StoreCommit commit{.entries = std::vector<Encoding::StoreEntry>(Encoding::STORE_ENTRIES_MAX, kept)};
    Assert::IsTrue(Encoding::WriteStoreRecord(commit).has_value());
    commit.entries.emplace_back(kept);
    RequireRefused(EncodingFault::CountOutOfRange, commit);
  }

  TEST_METHOD(ADropGoesAlone)
  {
    const Encoding::KeptValueEntry kept{.service = Encoding::KeepingService::Broker, .name = Name(0x76), .value = {}};
    const Encoding::DropKeyEventsEntry drop{.names = {Name(0x42)}};
    RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {kept, drop}});
    RequireRefused(EncodingFault::CountOutOfRange, Encoding::StoreCommit{.entries = {Encoding::DropKeyEventsEntry{}}});

    const Encoding::DropChunksEntry chunks{.names = {Name(0x42)}};
    RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {kept, chunks}});
    RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {Encoding::CacheStoreEntry{}, chunks}});
    RequireRefused(EncodingFault::CountOutOfRange, Encoding::StoreCommit{.entries = {Encoding::DropChunksEntry{}}});
  }

  TEST_METHOD(WhatACacheStoreWritesIsReadAgain)
  {
    for (const Encoding::StoreCommit& commit : {Encoding::StoreCommit{.entries = {Encoding::CacheStoreEntry{}}},
                                                Encoding::StoreCommit{.entries = {Encoding::DropChunksEntry{{Name(0x42), Name(0x43)}}}}})
    {
      const auto written = Encoding::WriteStoreRecord(commit);
      Assert::IsTrue(written.has_value());
      const auto read = Encoding::ReadStoreRecord(*written);
      Assert::IsTrue(read.has_value() && *read == Encoding::StoreRecord{commit});
    }
  }

  TEST_METHOD(WhatAStoreThatIsWrittenAnewWritesAndWhatForgetsIntents)
  {
    const auto alone = [](Encoding::StoreEntry _entry)
    { return Encoding::StoreRecord(Encoding::StoreCommit{.entries = {std::move(_entry)}}); };
    const Encoding::CopyBegunEntry begun{.generation = 3};
    const Encoding::CopyWholeEntry whole{.generation = 3, .recordCount = 4096};
    const Encoding::ChainSignaturesKeptEntry kept{.subjects = {Name(0x44), Name(0x45)}};
    const Encoding::ForgetIntentsEntry forget{
      .forgottenThroughSeconds = START_NANOSECONDS / 1'000'000'000, .intents = {Name(0x72), Name(0x73)}, .values = {Name(0x77)}};
    RequireSample(SAMPLE_COMMIT_OF_A_COPY_BEGUN, alone(begun), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    RequireSample(SAMPLE_COMMIT_OF_A_COPY_WHOLE, alone(whole), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    RequireSample(SAMPLE_COMMIT_OF_KEPT_SIGNATURES, alone(kept), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    RequireSample(SAMPLE_COMMIT_OF_FORGOTTEN_INTENTS, alone(forget), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);
    const Encoding::DayCountEntry days{.dayCount = 41,
                                       .partNanoseconds = 3 * HOUR_NANOSECONDS,
                                       .wallAtDayNanoseconds = START_NANOSECONDS,
                                       .wallHighestNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
    RequireSample(SAMPLE_COMMIT_OF_A_DAY_COUNT, alone(days), Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);

    // Each goes alone: none of them is part of what somebody commits.
    const Encoding::KeptValueEntry value{.service = Encoding::KeepingService::Broker, .name = Name(0x76), .value = {}};
    for (const Encoding::StoreEntry& entry : std::vector<Encoding::StoreEntry>{begun, whole, kept, forget, days})
    {
      RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {value, entry}});
      RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {entry, entry}});
    }
    // A copy has a number, and a whole one a record before its last. A store that was never written anew says neither.
    RequireRefused(EncodingFault::Contradiction, Encoding::StoreCommit{.entries = {Encoding::CopyBegunEntry{.generation = 0}}});
    RequireRefused(EncodingFault::Contradiction,
                   Encoding::StoreCommit{.entries = {Encoding::CopyWholeEntry{.generation = 0, .recordCount = 1}}});
    RequireRefused(EncodingFault::Contradiction,
                   Encoding::StoreCommit{.entries = {Encoding::CopyWholeEntry{.generation = 1, .recordCount = 0}}});
    RequireRefused(EncodingFault::CountOutOfRange, Encoding::StoreCommit{.entries = {Encoding::ChainSignaturesKeptEntry{}}});
    RequireRefused(EncodingFault::NotInOrder,
                   Encoding::StoreCommit{.entries = {Encoding::ChainSignaturesKeptEntry{.subjects = {Name(0x45), Name(0x44)}}}});
    RequireRefused(EncodingFault::NotInOrder,
                   Encoding::StoreCommit{.entries = {Encoding::ForgetIntentsEntry{
                                           .forgottenThroughSeconds = 1, .intents = {Name(0x73), Name(0x73)}, .values = {}}}});
    // What is counted of a day is less than a day.
    RequireRefused(
      EncodingFault::Contradiction,
      Encoding::StoreCommit{
        .entries = {Encoding::DayCountEntry{
          .dayCount = 1, .partNanoseconds = Encoding::DAY_PART_NANOSECONDS_END, .wallAtDayNanoseconds = 0, .wallHighestNanoseconds = 0}}});
    // A mark may come with nothing to forget.
    const auto markAlone =
      Encoding::WriteStoreRecord(alone(Encoding::ForgetIntentsEntry{.forgottenThroughSeconds = 7, .intents = {}, .values = {}}));
    Assert::IsTrue(markAlone.has_value() && Encoding::ReadStoreRecord(*markAlone).has_value());
  }

  TEST_METHOD(NotesOnVersionsGoAloneUnlessTheyOnlySayWhichChangesComeWithoutContent)
  {
    using Encoding::VersionNote;
    using Encoding::VersionNoteKind;
    const auto note = [](std::uint8_t _version, VersionNoteKind _kind, std::uint64_t _day = 0, std::optional<Crypto::Hash256> _device = {})
    { return VersionNote{.version = Name(_version), .kind = _kind, .day = _day, .device = _device}; };
    const Encoding::VersionNotesEntry notes{
      .notes = {note(0x51, VersionNoteKind::BecameHead, 12), note(0x51, VersionNoteKind::CountBegan, 40),
                note(0x52, VersionNoteKind::StoodLongByWord, 0, Name(0x61)), note(0x53, VersionNoteKind::GivenUp),
                note(0x53, VersionNoteKind::NotLongByWord, 0, Name(0x62)), note(0x54, VersionNoteKind::WrittenHere, 41)},
      .chunks = {Name(0x81), Name(0x82)},
      .identityTurn = Name(0x91)};
    RequireSample(SAMPLE_COMMIT_OF_VERSION_NOTES, Encoding::StoreRecord(Encoding::StoreCommit{.entries = {notes}}),
                  Encoding::WriteStoreRecord, Encoding::ReadStoreRecord);

    const auto entryOf = [](std::vector<VersionNote> _notes, std::vector<Crypto::Hash256> _chunks = {})
    { return Encoding::VersionNotesEntry{.notes = std::move(_notes), .chunks = std::move(_chunks), .identityTurn = {}}; };
    const auto commitOf = [](std::vector<Encoding::StoreEntry> _entries) { return Encoding::StoreCommit{.entries = std::move(_entries)}; };
    const Encoding::KeptValueEntry value{.service = Encoding::KeepingService::Broker, .name = Name(0x76), .value = {}};
    const Encoding::VersionNotesEntry without = entryOf({note(0x51, VersionNoteKind::WithoutContent)});

    // Notes that only say which changes come without content may stand first, before those changes.
    Assert::IsTrue(Encoding::WriteStoreRecord(Encoding::StoreRecord(commitOf({without, value}))).has_value());
    RequireRefused(EncodingFault::Contradiction, commitOf({value, without}));
    RequireRefused(EncodingFault::Contradiction, commitOf({notes, value}));
    RequireRefused(EncodingFault::Contradiction, commitOf({entryOf({note(0x51, VersionNoteKind::StoodLong)}), value}));
    Encoding::VersionNotesEntry withTurn = without;
    withTurn.identityTurn = Name(0x91);
    RequireRefused(EncodingFault::Contradiction, commitOf({withTurn, value}));

    // Each note once, in order. Two devices may speak for one version.
    RequireRefused(EncodingFault::NotInOrder,
                   commitOf({entryOf({note(0x52, VersionNoteKind::StoodLong), note(0x51, VersionNoteKind::StoodLong)})}));
    RequireRefused(EncodingFault::NotInOrder,
                   commitOf({entryOf({note(0x51, VersionNoteKind::StoodLong), note(0x51, VersionNoteKind::StoodLong)})}));
    Assert::IsTrue(
      Encoding::WriteStoreRecord(Encoding::StoreRecord(commitOf({entryOf({note(0x51, VersionNoteKind::StoodLongByWord, 0, Name(0x61)),
                                                                          note(0x51, VersionNoteKind::StoodLongByWord, 0, Name(0x62))})})))
        .has_value());
    // A day belongs to the three notes that have one, and a device to the three that are a device's word.
    RequireRefused(EncodingFault::Contradiction, commitOf({entryOf({note(0x51, VersionNoteKind::StoodLong, 3)})}));
    RequireRefused(EncodingFault::Contradiction, commitOf({entryOf({note(0x51, VersionNoteKind::NotLongByWord, 3, Name(0x61))})}));
    // Chunks go only with a version that is given up, and an entry says something.
    RequireRefused(EncodingFault::Contradiction, commitOf({entryOf({note(0x51, VersionNoteKind::StoodLong)}, {Name(0x81)})}));
    RequireRefused(EncodingFault::CountOutOfRange, commitOf({entryOf({})}));
    Assert::IsTrue(Encoding::WriteStoreRecord(
                     Encoding::StoreRecord(commitOf({Encoding::VersionNotesEntry{.notes = {}, .chunks = {}, .identityTurn = Name(0x91)}})))
                     .has_value());
  }

  TEST_METHOD(ACommitThatWouldNotFitInOneRecordIsRefused)
  {
    // Four values at their largest, each allowed by itself.
    const Encoding::KeptValueEntry kept{
      .service = Encoding::KeepingService::Runtime, .name = Name(1), .value = Bytes(Encoding::KEPT_BYTES_MAX)};
    Assert::IsTrue(Encoding::WriteStoreRecord(Encoding::StoreCommit{{kept, kept, kept}}).has_value());
    RequireRefused(EncodingFault::TooLarge, Encoding::StoreCommit{{kept, kept, kept, kept}});
  }

  TEST_METHOD(EachEntryKeepsItsRules)
  {
    RequireRefused(EncodingFault::SizeOutOfRange, Encoding::StoreCommit{{Encoding::ChangeEntry{}}});
    RequireRefused(EncodingFault::SizeOutOfRange, Encoding::StoreCommit{{Encoding::SignatureEntry{}}});
    RequireRefused(EncodingFault::NameMissing, Encoding::StoreCommit{{Encoding::KeptValueEntry{}}});
    Encoding::StoreCommit commit = SampleCommit();
    std::get<Encoding::ChainLinkEntry>(commit.entries[4]).device = {};
    RequireRefused(EncodingFault::NameMissing, commit);
    commit = SampleCommit();
    std::get<Encoding::ChainLinkEntry>(commit.entries[4]).link.number = 1;
    RequireRefused(EncodingFault::BadLink, commit);
    commit = SampleCommit();
    std::get<Encoding::ServedIntentEntry>(commit.entries[5]).served.endsAtNanoseconds = 0;
    RequireRefused(EncodingFault::TimeOutOfRange, commit);
    commit = SampleCommit();
    std::get<Encoding::ServedIntentEntry>(commit.entries[5]).served.reply.resize(Encoding::KEPT_BYTES_MAX + 1);
    RequireRefused(EncodingFault::SizeOutOfRange, commit);
  }
};

} // namespace Neuron::EncodingTests
