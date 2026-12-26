// Tests/EncodingTests/RuntimeStoreCallsTests.cpp: the calls between the runtime and the object store.
#include "pch.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using PCode::Outcome;

using Answer = Encoding::RuntimeToStoreAnswer;

void RequireRequest(std::string_view _hex, const Encoding::RuntimeToStore& _request)
{
  RequireSample(_hex, _request, Encoding::WriteRuntimeToStore, Encoding::ReadRuntimeToStore);
}
void RequireAnswer(std::string_view _hex, const Answer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteRuntimeToStoreAnswer, Encoding::ReadRuntimeToStoreAnswer);
}

[[nodiscard]] Encoding::CommitKeptValues SampleCommit()
{
  return {.set = TwoKeptValues(), .forget = {Name(0x03), Name(0x04)}};
}

[[nodiscard]] Encoding::StatePinned SamplePinned()
{
  return {.tasks = {{.task = Name(0x71), .objects = {Name(0x61), Name(0x68)}}, {.task = Name(0x72), .objects = {}}},
          .pinnedBytesMax = std::uint64_t{1} << 30u,
          .recentBytesMax = std::uint64_t{1} << 28u};
}

[[nodiscard]] Encoding::OfflineStateRead SampleReady()
{
  return {.state = Encoding::OfflineState::Ready, .neededCount = 7, .readyCount = 7, .missingKeys = {}};
}

} // namespace

TEST_CLASS(RuntimeStoreCallsTests)
{
public:
  TEST_METHOD(TheRequestsAreTheKnownBytes)
  {
    RequireRequest(SAMPLE_READ_OBJECT, Encoding::ReadObject{.object = Name(0x68)});
    RequireRequest(SAMPLE_READ_CHANGES, Encoding::ReadChanges{.object = Name(0x68), .start = 3});
    RequireRequest(SAMPLE_READ_ITEM,
                   Encoding::ReadItem{.kind = Encoding::StoredItemKind::Manifest, .name = Name(0x69), .object = Name(0x68)});
    RequireRequest(SAMPLE_KEEP_CHUNK, Encoding::KeepChunk{.object = Name(0x68), .chunk = {0x41, 0x42}});
    RequireRequest(SAMPLE_COMMIT_KEPT_VALUES, SampleCommit());
    RequireRequest(SAMPLE_READ_SERVED_INTENT, Encoding::ReadServedIntent{.intent = Name(0x72)});
    RequireRequest(SAMPLE_RUNTIME_READS_KEPT_VALUE, Encoding::ReadKeptValue{.name = Name(0x01)});
    RequireRequest(SAMPLE_RUNTIME_LISTS_KEPT_VALUES, Encoding::ListKeptValues{.after = Name(0x01)});
    RequireRequest(SAMPLE_READ_SYNC_STATE, Encoding::ReadSyncState{.object = Name(0x68), .devices = {Name(0x14), Name(0x11)}});
    RequireRequest(SAMPLE_LIST_OBJECTS, Encoding::ListObjects{.objectType = 5, .after = {}});
    RequireRequest(SAMPLE_LIST_MORE_OBJECTS, Encoding::ListObjects{.objectType = 5, .after = Name(0x68)});
    RequireRequest(SAMPLE_STATE_PINNED, SamplePinned());
    RequireRequest(SAMPLE_READ_OFFLINE_STATE, Encoding::ReadOfflineState{.task = Name(0x71)});
    RequireRequest(SAMPLE_READ_FORGOTTEN_THROUGH, Encoding::ListServedIntents{});
    RequireRequest(SAMPLE_LIST_SERVED_INTENTS, Encoding::ListServedIntents{.endedBySeconds = 1'700'000'900, .after = Name(0x72)});
    RequireRequest(
      SAMPLE_FORGET_INTENTS,
      Encoding::ForgetIntents{.forgottenThroughSeconds = 1'700'000'900, .intents = {Name(0x72), Name(0x73)}, .values = {Name(0x03)}});
  }

  TEST_METHOD(TheAnswersAreTheKnownBytes)
  {
    RequireAnswer(SAMPLE_OBJECT_READ,
                  Done<Answer>(Encoding::ObjectRead{.creation = {0x31}, .heads = {Name(0x61), Name(0x62)}, .changeCount = 4}));
    RequireAnswer(SAMPLE_CHANGES_READ,
                  Done<Answer>(Encoding::ChangesRead{.versions = {{.change = {0x32}, .manifest = {0x33}}}, .isLast = true}));
    RequireAnswer(SAMPLE_ITEM_READ, Done<Answer>(Encoding::ItemRead{.bytes = {0x41, 0x42}}));
    RequireAnswer(SAMPLE_CHUNK_KEPT, Done<Answer>(Encoding::ChunkKept{.name = Name(0xA1)}));
    RequireAnswer(SAMPLE_KEPT_VALUES_COMMITTED, Done<Answer>(Encoding::KeptValuesCommitted{}));
    RequireAnswer(SAMPLE_SERVED_INTENT_READ, Done<Answer>(Encoding::ServedIntentRead{.served = Served()}));
    RequireAnswer(SAMPLE_NO_SERVED_INTENT_READ, Done<Answer>(Encoding::ServedIntentRead{}));
    RequireAnswer(SAMPLE_RUNTIME_KEPT_VALUE_READ, Done<Answer>(Encoding::KeptValueRead{.bytes = std::vector<std::uint8_t>{0x0a}}));
    RequireAnswer(SAMPLE_RUNTIME_KEPT_VALUES_LISTED,
                  Done<Answer>(Encoding::KeptValuesListed{.names = {Name(0x01), Name(0x02)}, .isLast = true}));
    RequireAnswer(SAMPLE_SYNC_STATE_READ, Done<Answer>(Encoding::SyncStateRead{.heldCount = 5, .missingCounts = {2, 0}}));
    RequireAnswer(SAMPLE_OBJECTS_LISTED, Done<Answer>(Encoding::ObjectsListed{.objects = {Name(0x68), Name(0x69)}, .isLast = true}));
    RequireAnswer(SAMPLE_PINNED_STATED, Done<Answer>(Encoding::PinnedStated{}));
    RequireAnswer(SAMPLE_READY_OFFLINE_READ, Done<Answer>(SampleReady()));
    Encoding::OfflineStateRead missing = SampleReady();
    missing.state = Encoding::OfflineState::KeyMissing;
    missing.missingKeys = {{.object = Name(0x68), .epoch = Name(0xA2)}};
    RequireAnswer(SAMPLE_KEY_MISSING_OFFLINE_READ, Done<Answer>(missing));
    RequireAnswer(SAMPLE_SERVED_INTENTS_LISTED,
                  Done<Answer>(Encoding::ServedIntentsListed{
                    .forgottenThroughSeconds = 1'700'000'000,
                    .intents = {{.intent = Name(0x72), .endsAtNanoseconds = std::uint64_t{1'700'000'900} * 1'000'000'000}},
                    .isLast = true}));
    RequireAnswer(SAMPLE_INTENTS_FORGOTTEN, Done<Answer>(Encoding::IntentsForgotten{.forgottenThroughSeconds = 1'700'000'900}));
  }

  TEST_METHOD(WhatTheStoreAsksIsTheKnownBytes)
  {
    RequireSample(SAMPLE_OBJECT_CHANGED, Encoding::StoreToRuntime{Encoding::ObjectChanged{.object = Name(0x68), .changeCount = 5}},
                  Encoding::WriteStoreToRuntime, Encoding::ReadStoreToRuntime);
    RequireSample(SAMPLE_OBJECT_CHANGE_TAKEN, Done<Encoding::StoreToRuntimeAnswer>(Encoding::ObjectChangeTaken{}),
                  Encoding::WriteStoreToRuntimeAnswer, Encoding::ReadStoreToRuntimeAnswer);
  }

  TEST_METHOD(TheChangeOfASyncStateIsTheKnownBytes)
  {
    RequireSample(SAMPLE_SYNC_STATE_CHANGED, Encoding::StoreToRuntime{Encoding::SyncStateChanged{.object = Name(0x68)}},
                  Encoding::WriteStoreToRuntime, Encoding::ReadStoreToRuntime);
    RequireSample(SAMPLE_SYNC_STATE_CHANGE_TAKEN, Done<Encoding::StoreToRuntimeAnswer>(Encoding::SyncStateChangeTaken{}),
                  Encoding::WriteStoreToRuntimeAnswer, Encoding::ReadStoreToRuntimeAnswer);
  }

  TEST_METHOD(TheChangeOfAnOfflineStateIsTheKnownBytes)
  {
    RequireSample(SAMPLE_OFFLINE_STATE_CHANGED, Encoding::StoreToRuntime{Encoding::OfflineStateChanged{.task = Name(0x71)}},
                  Encoding::WriteStoreToRuntime, Encoding::ReadStoreToRuntime);
    RequireSample(SAMPLE_OFFLINE_STATE_CHANGE_TAKEN, Done<Encoding::StoreToRuntimeAnswer>(Encoding::OfflineStateChangeTaken{}),
                  Encoding::WriteStoreToRuntimeAnswer, Encoding::ReadStoreToRuntimeAnswer);
  }

  TEST_METHOD(ReadyIsSaidOnlyOfATaskThatLacksNothing)
  {
    const auto refuse = [](const Encoding::OfflineStateRead& _read)
    { RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(_read))); };
    Encoding::OfflineStateRead read = SampleReady();
    read.readyCount = 6;
    refuse(read);
    read.readyCount = 8;
    refuse(read);
    read = SampleReady();
    read.missingKeys = {{.object = Name(0x68), .epoch = Name(0xA2)}};
    refuse(read);
    read.missingKeys.clear();
    read.state = Encoding::OfflineState::KeyMissing;
    refuse(read);
  }

  TEST_METHOD(ThePinnedObjectsOfATaskAreInOrder)
  {
    Encoding::StatePinned pinned = SamplePinned();
    std::swap(pinned.tasks[0].objects[0], pinned.tasks[0].objects[1]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteRuntimeToStore(pinned));
  }

  TEST_METHOD(ASyncStateIsOfSomeDeviceAndLacksNoMoreThanThereIs)
  {
    RequireFault(EncodingFault::CountOutOfRange,
                 Encoding::WriteRuntimeToStore(Encoding::ReadSyncState{.object = Name(0x68), .devices = {}}));
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(Encoding::SyncStateRead{.heldCount = 5, .missingCounts = {5, 6}})));
  }

  TEST_METHOD(AnObjectWithoutWritesHasItsCreationToSync)
  {
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(Encoding::SyncStateRead{.heldCount = 0, .missingCounts = {0}})));
    Assert::IsTrue(
      Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(Encoding::SyncStateRead{.heldCount = 1, .missingCounts = {1}})).has_value());
  }

  TEST_METHOD(NoValueIsSetAndForgottenAtOnce)
  {
    Encoding::CommitKeptValues commit = SampleCommit();
    commit.forget = {Name(0x02), Name(0x04)};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToStore(commit));
  }

  TEST_METHOD(AChunkHasBytesAndFitsInAnAnswer)
  {
    Encoding::KeepChunk keep{.object = Name(0x68), .chunk = {}};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToStore(keep));
    Encoding::ItemRead read;
    read.bytes.assign(Encoding::STORED_ITEM_BYTES_MAX, 0);
    Assert::IsTrue(Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(read)).has_value());
    read.bytes.push_back(0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToStoreAnswer(Done<Answer>(read)));
  }

  TEST_METHOD(AnObjectHasAHead)
  {
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToStoreAnswer(
                                                   Done<Answer>(Encoding::ObjectRead{.creation = {0x31}, .heads = {}, .changeCount = 0})));
  }

  TEST_METHOD(AnAnswerThatDoesNotFitInARecordIsRefused)
  {
    const Encoding::StoredVersion large{.change = {0x32}, .manifest = std::vector<std::uint8_t>(std::size_t{6} * 1024 * 1024, 0)};
    RequireFault(EncodingFault::TooLarge, Encoding::WriteRuntimeToStoreAnswer(
                                            Done<Answer>(Encoding::ChangesRead{.versions = {large, large, large}, .isLast = true})));
  }
};

} // namespace Neuron::EncodingTests
