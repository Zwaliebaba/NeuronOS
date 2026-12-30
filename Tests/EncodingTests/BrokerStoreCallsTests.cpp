// Tests/EncodingTests/BrokerStoreCallsTests.cpp: the calls between the identity broker and the object store.
#include "pch.h"

#include "Encoding/BackupRecords.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using PCode::Outcome;

using Answer = Encoding::BrokerToStoreAnswer;
using Encoding::ServiceDetail;

void RequireRequest(std::string_view _hex, const Encoding::BrokerToStore& _request)
{
  RequireSample(_hex, _request, Encoding::WriteBrokerToStore, Encoding::ReadBrokerToStore);
}
void RequireAnswer(std::string_view _hex, const Answer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteBrokerToStoreAnswer, Encoding::ReadBrokerToStoreAnswer);
}
void RequireStoreRequest(std::string_view _hex, const Encoding::StoreToBroker& _request)
{
  RequireSample(_hex, _request, Encoding::WriteStoreToBroker, Encoding::ReadStoreToBroker);
}
void RequireStoreAnswer(std::string_view _hex, const Encoding::StoreToBrokerAnswer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteStoreToBrokerAnswer, Encoding::ReadStoreToBrokerAnswer);
}

[[nodiscard]] Answer RefusedCommit(ServiceDetail _detail, const Encoding::CommitRefusal& _refusal)
{
  Answer answer = NotDone<Answer>(Outcome::Rejected, DetailNumber(_detail));
  answer.results = Encoding::EntriesCommitted{.refusal = _refusal};
  return answer;
}

[[nodiscard]] Encoding::SyncScope SampleScope()
{
  using Encoding::ScopeReach;
  return Encoding::NamedObjects{.objects = {{.object = Name(0x68), .reach = ScopeReach::Content},
                                            {.object = Name(0x73), .reach = ScopeReach::Withheld},
                                            {.object = Name(0x74), .reach = ScopeReach::Described}}};
}

[[nodiscard]] Encoding::TakeChain SampleChain()
{
  return {.device = Name(0x14), .stretch = SomeStretch(), .signatures = {{0x23}, {0x25, 0x26}}};
}

} // namespace

TEST_CLASS(BrokerStoreCallsTests)
{
public:
  TEST_METHOD(TheRequestsAreTheKnownBytes)
  {
    const Encoding::CommitEntries everyKind{
      .entries = {Encoding::CommitChange{.change = {0x31}, .manifest = {0x33}, .inheritedHead = {}},
                  Encoding::CommitKeyEvent{.event = {0x21}}, Encoding::CommitCredentials{.credentials = {0x24}},
                  Encoding::CommitSignatures{.signatures = {0x23}}, Encoding::CommitLink{.device = Name(0x11), .entry = SomeChainEntry()},
                  Encoding::CommitServedIntent{.served = Served()},
                  Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Runtime, .value = TwoKeptValues()[0]},
                  Encoding::ForgetKeptValue{.name = Name(0x05)}}};
    RequireRequest(SAMPLE_COMMIT_ENTRIES, everyKind);
    RequireRequest(SAMPLE_COMMIT_CREATION,
                   Encoding::CommitEntries{.entries = {Encoding::CommitChange{.change = {0x31}, .manifest = {}, .inheritedHead = {}}}});
    RequireRequest(
      SAMPLE_COMMIT_AS_HEIR,
      Encoding::CommitEntries{.entries = {Encoding::CommitChange{.change = {0x31}, .manifest = {0x33}, .inheritedHead = Name(0x69)}}});
    RequireRequest(SAMPLE_COMMIT_DROP,
                   Encoding::CommitEntries{.entries = {Encoding::DropKeyEvents{.after = {Name(0x41)}, .names = {Name(0x42), Name(0x43)}}}});
    RequireRequest(SAMPLE_READ_KEY_EVENTS, Encoding::ReadKeyEvents{.start = 2});
    RequireRequest(SAMPLE_READ_STORED_CREDENTIALS, Encoding::ReadStoredCredentials{.start = 2});
    RequireRequest(SAMPLE_READ_CHAIN, Encoding::ReadChain{.device = Name(0x14), .after = 7});
    RequireRequest(SAMPLE_BROKER_READS_KEPT_VALUE, Encoding::ReadKeptValue{.name = Name(0x05)});
    RequireRequest(SAMPLE_BROKER_LISTS_KEPT_VALUES, Encoding::ListKeptValues{});
    RequireRequest(SAMPLE_SERVE_SYNC,
                   Encoding::ServeSync{.device = Name(0x14), .message = {0x51}, .scope = SampleScope(), .isBelieved = true});
    RequireRequest(SAMPLE_SERVE_SYNC_OF_EVERYTHING,
                   Encoding::ServeSync{.device = Name(0x14), .message = {0x51}, .scope = Encoding::EveryObject{}, .isBelieved = false});
    RequireRequest(SAMPLE_READ_CREATION, Encoding::ReadCreation{.object = Name(0x68)});
    using Encoding::KeyRecordKind;
    RequireRequest(SAMPLE_COMMIT_KEY_RECORD,
                   Encoding::CommitEntries{.entries = {Encoding::CommitKeyRecord{.kind = KeyRecordKind::Epoch, .record = {0x34}},
                                                       Encoding::CommitSignatures{.signatures = {0x23}}}});
    RequireRequest(SAMPLE_COMMIT_KEY_GRANT,
                   Encoding::CommitEntries{.entries = {Encoding::CommitKeyRecord{.kind = KeyRecordKind::Grant, .record = {0x35}},
                                                       Encoding::CommitSignatures{.signatures = {0x23}}}});
    RequireRequest(SAMPLE_KEEP_KEY_GRANT, Encoding::KeepKeyGrant{.grant = {0x35}});
    RequireRequest(SAMPLE_LIST_EPOCHS, Encoding::ListEpochs{.object = Name(0x68), .start = 3});
    RequireRequest(SAMPLE_READ_EPOCH, Encoding::ReadEpoch{.epoch = Name(0xA2), .keyGroup = Name(0xC0), .signedBy = Name(0x11)});
    RequireRequest(SAMPLE_READ_WRITES, Encoding::ReadWrites{.object = Name(0x68), .start = 4});
    RequireRequest(SAMPLE_READ_HELD_THROUGH, Encoding::ReadHeldThrough{.device = Name(0x14), .upTo = 9});
    RequireRequest(SAMPLE_STATE_ORDER_HEAD, Encoding::StateOrderHead{.object = Name(0x68), .head = Name(0x69)});
    RequireRequest(SAMPLE_SERVE_NODE, Encoding::ServeNode{.call = {0x61, 0x62}});
    RequireRequest(SAMPLE_KEEP_LOG_CHUNK, Encoding::KeepLogChunk{.chunk = {0x36}});
    RequireRequest(SAMPLE_READ_FOR_BACKUP, Encoding::ReadForBackup{.question = {0x64, 0x65}});
    RequireRequest(SAMPLE_LIST_EPOCHS_WITHOUT_GRANT,
                   Encoding::ListEpochsWithoutGrant{.keyGroup = Name(0xC0), .signedBy = Name(0x11), .after = Name(0xA1)});
    RequireRequest(SAMPLE_LIST_EPOCHS_WITHOUT_GRANT_FROM_THE_FIRST,
                   Encoding::ListEpochsWithoutGrant{.keyGroup = Name(0xC0), .signedBy = Name(0x11), .after = {}});
    RequireRequest(SAMPLE_STATE_NO_HEIRS, Encoding::StateHeirs{});
    RequireRequest(SAMPLE_STATE_HEIRS, Encoding::StateHeirs{.self = Name(0x11),
                                                            .heirs = {{.device = Name(0x14), .heir = Name(0x11), .start = 9},
                                                                      {.device = Name(0x12), .heir = Name(0x14), .start = 0}}});
  }

  TEST_METHOD(TheAnswersAreTheKnownBytes)
  {
    RequireAnswer(SAMPLE_ENTRIES_COMMITTED, Done<Answer>(Encoding::EntriesCommitted{}));
    RequireAnswer(SAMPLE_INTENT_ALREADY_KNOWN,
                  RefusedCommit(ServiceDetail::IntentKnown, {.heads = {}, .knownIntent = Served(), .chainEnd = {}}));
    RequireAnswer(SAMPLE_CHAIN_HAD_MOVED,
                  RefusedCommit(ServiceDetail::ChainMoved, {.heads = {}, .knownIntent = {}, .chainEnd = Link(9, 0x49)}));
    RequireAnswer(SAMPLE_KEY_EVENTS_READ, Done<Answer>(Encoding::KeyEventsRead{.events = {SignedEvent()}, .isLast = true}));
    RequireAnswer(SAMPLE_STORED_CREDENTIALS_READ,
                  Done<Answer>(Encoding::StoredCredentialsRead{.credentials = {0x24}, .next = 3, .isLast = false}));
    const Encoding::TakeChain chain = SampleChain();
    RequireAnswer(SAMPLE_CHAIN_READ,
                  Done<Answer>(Encoding::ChainRead{.stretch = chain.stretch, .signatures = chain.signatures, .isLast = true}));
    RequireAnswer(SAMPLE_NO_KEPT_VALUE_READ, Done<Answer>(Encoding::KeptValueRead{}));
    RequireAnswer(SAMPLE_BROKER_KEPT_VALUES_LISTED, Done<Answer>(Encoding::KeptValuesListed{.names = {}, .isLast = true}));
    RequireAnswer(SAMPLE_SYNC_SERVED,
                  Done<Answer>(Encoding::SyncServed{.objects = {Name(0x68), Name(0x73)}, .described = {Name(0x74)}, .message = {0x51}}));
    RequireAnswer(SAMPLE_CREATION_READ, Done<Answer>(Encoding::CreationRead{.change = {0x31}}));
    RequireAnswer(SAMPLE_NO_CREATION_READ, NotDone<Answer>(Outcome::Rejected, DetailNumber(ServiceDetail::NotHere)));
    RequireAnswer(SAMPLE_KEY_GRANT_KEPT, Done<Answer>(Encoding::KeyGrantKept{}));
    RequireAnswer(SAMPLE_EPOCHS_LISTED, Done<Answer>(Encoding::EpochsListed{.epochs = {Name(0xA2), Name(0xA4)}, .isLast = true}));
    RequireAnswer(SAMPLE_EPOCH_READ, Done<Answer>(Encoding::EpochRead{.record = {0x34}, .grant = {}}));
    RequireAnswer(SAMPLE_EPOCH_READ_WITH_ITS_GRANT, Done<Answer>(Encoding::EpochRead{.record = {0x34}, .grant = {0x35}}));
    RequireAnswer(SAMPLE_WRITES_READ, Done<Answer>(Encoding::WritesRead{.changes = {{0x31}, {0x32}}, .count = 6, .isLast = true}));
    RequireAnswer(SAMPLE_HELD_THROUGH_READ,
                  Done<Answer>(Encoding::HeldThroughRead{.through = Link(9, 0x49), .throughWithLater = Link(9, 0x49), .later = {}}));
    RequireAnswer(SAMPLE_HELD_THROUGH_WITH_LATER_VERSIONS,
                  Done<Answer>(Encoding::HeldThroughRead{.through = Link(4, 0x44),
                                                         .throughWithLater = Link(9, 0x49),
                                                         .later = {std::vector<std::uint8_t>{0x31}, std::vector<std::uint8_t>{0x32}}}));
    RequireAnswer(SAMPLE_NOTHING_HELD_THROUGH, Done<Answer>(Encoding::HeldThroughRead{.through = {}, .throughWithLater = {}, .later = {}}));
    RequireAnswer(SAMPLE_ORDER_HEAD_STATED, Done<Answer>(Encoding::OrderHeadStated{}));
    RequireAnswer(SAMPLE_HEIRS_STATED, Done<Answer>(Encoding::HeirsStated{}));
    RequireAnswer(SAMPLE_NODE_SERVED, Done<Answer>(Encoding::NodeServed{.answer = {0x63}}));
    RequireAnswer(SAMPLE_LOG_CHUNK_KEPT, Done<Answer>(Encoding::LogChunkKept{}));
    RequireAnswer(SAMPLE_BACKUP_READ, Done<Answer>(Encoding::BackupRead{.answer = {0x66}}));
    RequireAnswer(SAMPLE_EPOCHS_WITHOUT_GRANT_LISTED,
                  Done<Answer>(Encoding::EpochsWithoutGrantListed{
                    .epochs = {{.object = Name(0x68), .epoch = Name(0xA2)}, {.object = Name(0x69), .epoch = Name(0xA4)}},
                    .through = Name(0xA7),
                    .isLast = false}));
  }

  TEST_METHOD(WhatTheStoreAsksIsTheKnownBytes)
  {
    using StoreAnswer = Encoding::StoreToBrokerAnswer;
    using Encoding::RecordVerdict;
    RequireStoreRequest(SAMPLE_TAKE_KEY_EVENTS, Encoding::TakeKeyEvents{.events = {SignedEvent()}});
    RequireStoreRequest(SAMPLE_TAKE_CREDENTIALS, Encoding::TakeCredentials{.credentials = {0x24}});
    RequireStoreRequest(SAMPLE_TAKE_CHAIN, SampleChain());
    RequireStoreRequest(SAMPLE_CARRY_SYNC,
                        Encoding::CarrySync{.device = Name(0x14), .objects = {Name(0x68), Name(0x73)}, .message = {0x51}});
    RequireStoreRequest(SAMPLE_READ_SYNC_SCOPE, Encoding::ReadSyncScope{.device = Name(0x14), .hasReadLog = true});
    RequireStoreAnswer(SAMPLE_SYNC_SCOPE_READ, Done<StoreAnswer>(Encoding::SyncScopeRead{.scope = SampleScope()}));
    RequireStoreRequest(SAMPLE_JUDGE_VERSIONS, Encoding::JudgeVersions{.object = Name(0x68), .version = Name(0x81), .head = Name(0x85)});
    RequireStoreAnswer(SAMPLE_VERSIONS_JUDGED,
                       Done<StoreAnswer>(Encoding::VersionsJudged{
                         .verdict = Encoding::VersionsVerdict::Admitted, .view = 7, .value = Name(0x85), .identityTurn = Name(0x90)}));
    RequireStoreAnswer(SAMPLE_VERSIONS_NOT_YET_JUDGED,
                       Done<StoreAnswer>(Encoding::VersionsJudged{
                         .verdict = Encoding::VersionsVerdict::NotYet, .view = 7, .value = {}, .identityTurn = {}}));
    RequireStoreAnswer(SAMPLE_SCOPE_OF_EVERYTHING_READ, Done<StoreAnswer>(Encoding::SyncScopeRead{.scope = Encoding::EveryObject{}}));
    RequireStoreAnswer(SAMPLE_KEY_EVENTS_TAKEN,
                       Done<StoreAnswer>(Encoding::KeyEventsTaken{
                         .verdicts = {RecordVerdict::Taken, RecordVerdict::Refused, RecordVerdict::NotYet, RecordVerdict::Spent}}));
    RequireStoreAnswer(SAMPLE_CREDENTIALS_TAKEN, Done<StoreAnswer>(Encoding::CredentialsTaken{.verdicts = {RecordVerdict::NotYet}}));
    RequireStoreAnswer(SAMPLE_CHAIN_TAKEN, Done<StoreAnswer>(Encoding::ChainTaken{.signedUpTo = 8}));
    RequireStoreAnswer(SAMPLE_SYNC_CARRIED, Done<StoreAnswer>(Encoding::SyncCarried{.message = {0x51}, .isBelieved = true}));
  }

  TEST_METHOD(AScopeThatNobodyFilledInNamesNoObject)
  {
    // Forgetting to say what two devices share must never come out as everything.
    const Encoding::ServeSync serve{.device = Name(0x14), .message = {0x51}, .scope = {}};
    Assert::IsFalse(serve.isBelieved, L"a device that nobody vouched for is believed");
    Assert::IsTrue(std::holds_alternative<Encoding::NamedObjects>(serve.scope));
    Assert::IsTrue(std::get<Encoding::NamedObjects>(serve.scope).objects.empty());
  }

  TEST_METHOD(AScopeNamesEachObjectOnceInOrderAndAtMostFourThousand)
  {
    using Encoding::ScopeReach;
    const auto write = [](Encoding::NamedObjects _named)
    {
      return Encoding::WriteStoreToBrokerAnswer(Done<Encoding::StoreToBrokerAnswer>(Encoding::SyncScopeRead{.scope = std::move(_named)}));
    };
    RequireFault(EncodingFault::NotInOrder, write({.objects = {{.object = Name(0x73), .reach = ScopeReach::Content},
                                                               {.object = Name(0x68), .reach = ScopeReach::Content}}}));
    RequireFault(EncodingFault::NotInOrder, write({.objects = {{.object = Name(0x68), .reach = ScopeReach::Content},
                                                               {.object = Name(0x68), .reach = ScopeReach::Described}}}));
    RequireFault(EncodingFault::NameMissing, write({.objects = {{.object = {}, .reach = ScopeReach::Content}}}));
    RequireFault(EncodingFault::UnknownNumber, write({.objects = {{.object = Name(0x68), .reach = static_cast<ScopeReach>(4)}}}));
    Encoding::NamedObjects many;
    for (std::uint32_t number = 0; number != Encoding::SYNC_SCOPE_OBJECTS_MAX + 1; ++number)
    {
      Crypto::Hash256 object = Name(0x01);
      object[30] = static_cast<std::uint8_t>(number >> 8u);
      object[31] = static_cast<std::uint8_t>(number);
      many.objects.push_back({.object = object, .reach = ScopeReach::Content});
    }
    RequireFault(EncodingFault::CountOutOfRange, write(many));
    many.objects.pop_back();
    Assert::IsTrue(write(many).has_value());
  }

  TEST_METHOD(ACommitHasOneToSixtyFourEntries)
  {
    Encoding::CommitEntries commit;
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteBrokerToStore(commit));
    commit.entries.assign(Encoding::COMMIT_ENTRIES_MAX, Encoding::ForgetKeptValue{.name = Name(0x05)});
    Assert::IsTrue(Encoding::WriteBrokerToStore(commit).has_value());
    commit.entries.push_back(commit.entries[0]);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteBrokerToStore(commit));
  }

  TEST_METHOD(ADropHasACommitToItself)
  {
    const Encoding::DropKeyEvents drop{.after = {}, .names = {Name(0x42)}};
    Assert::IsTrue(Encoding::WriteBrokerToStore(Encoding::CommitEntries{.entries = {drop}}).has_value());
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteBrokerToStore(Encoding::CommitEntries{.entries = {drop, Encoding::ForgetKeptValue{.name = Name(0x05)}}}));
    RequireFault(EncodingFault::Contradiction, Encoding::WriteBrokerToStore(Encoding::CommitEntries{.entries = {drop, drop}}));
    const Encoding::DropKeyEvents turned{.after = {}, .names = {Name(0x43), Name(0x42)}};
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteBrokerToStore(Encoding::CommitEntries{.entries = {turned}}));
  }

  TEST_METHOD(ALinkSaysWhoseChainItIsOn)
  {
    const Encoding::CommitLink nobodys{.device = {}, .entry = SomeChainEntry()};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteBrokerToStore(Encoding::CommitEntries{.entries = {nobodys}}));
  }

  TEST_METHOD(OnlyTheFirstOfAChainFollowsNothing)
  {
    const auto writeEntry = [](const Encoding::ChainEntry& _entry)
    {
      return Encoding::WriteBrokerToStore(
        Encoding::CommitEntries{.entries = {Encoding::CommitLink{.device = Name(0x11), .entry = _entry}}});
    };
    Assert::IsTrue(writeEntry({.number = 1, .kind = Encoding::LinkKind::Call, .item = Name(0x41), .previous = {}}).has_value());
    RequireFault(EncodingFault::BadLink,
                 writeEntry({.number = 1, .kind = Encoding::LinkKind::Call, .item = Name(0x41), .previous = Name(0x40)}));
    RequireFault(EncodingFault::BadLink, writeEntry({.number = 2, .kind = Encoding::LinkKind::Call, .item = Name(0x42), .previous = {}}));
    RequireFault(EncodingFault::BadLink,
                 writeEntry({.number = 0, .kind = Encoding::LinkKind::Call, .item = Name(0x42), .previous = Name(0x41)}));
  }

  // P48: the kind of an item is in its link. A link that says none, or one this build has no meaning for, is no link.
  TEST_METHOD(ALinkSaysWhatKindOfItemItIs)
  {
    const auto writeEntry = [](Encoding::LinkKind _kind)
    {
      return Encoding::WriteBrokerToStore(
        Encoding::CommitEntries{.entries = {Encoding::CommitLink{
                                  .device = Name(0x11), .entry = {.number = 1, .kind = _kind, .item = Name(0x41), .previous = {}}}}});
    };
    for (std::uint8_t kind = 1; kind <= 6; ++kind)
    {
      Assert::IsTrue(writeEntry(static_cast<Encoding::LinkKind>(kind)).has_value());
    }
    RequireFault(EncodingFault::UnknownNumber, writeEntry(Encoding::LinkKind::None));
    RequireFault(EncodingFault::UnknownNumber, writeEntry(static_cast<Encoding::LinkKind>(7)));
    Encoding::TakeChain chain = SampleChain();
    chain.stretch.items[1].kind = Encoding::LinkKind::None;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteStoreToBroker(chain));
  }

  // What a backup's head names is a manifest, by what a head is. One that says its entry is something else is no head.
  TEST_METHOD(ABackupsHeadNamesAManifestAndNothingElse)
  {
    Encoding::BackupHead head{.device = Name(0x11),
                              .generation = 1,
                              .entry = {.number = 1, .kind = Encoding::LinkKind::BackupManifest, .item = Name(0x41), .previous = {}},
                              .signatures = {1}};
    Assert::IsTrue(Encoding::WriteBackupHead(head).has_value());
    head.entry.kind = Encoding::LinkKind::Change;
    RequireFault(EncodingFault::BadLink, Encoding::WriteBackupHead(head));
    head.entry.kind = Encoding::LinkKind::Call;
    RequireFault(EncodingFault::BadLink, Encoding::WriteBackupHead(head));
  }

  TEST_METHOD(AStretchStartsAtALinkAndNamesItsItems)
  {
    Encoding::TakeChain chain = SampleChain();
    chain.stretch.start = {};
    Assert::IsTrue(Encoding::WriteStoreToBroker(chain).has_value());
    chain.stretch.start = {.number = 0, .hash = Name(0x47)};
    RequireFault(EncodingFault::BadLink, Encoding::WriteStoreToBroker(chain));
    chain = SampleChain();
    chain.stretch.items[1].name = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteStoreToBroker(chain));
  }

  TEST_METHOD(AStretchDoesNotRunPastTheLastNumber)
  {
    Encoding::TakeChain chain = SampleChain();
    chain.stretch.start.number = std::numeric_limits<std::uint64_t>::max() - 2;
    Assert::IsTrue(Encoding::WriteStoreToBroker(chain).has_value());
    chain.stretch.start.number += 1;
    RequireFault(EncodingFault::BadLink, Encoding::WriteStoreToBroker(chain));
  }

  TEST_METHOD(ObjectsAreNamedInOrder)
  {
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteStoreToBroker(Encoding::CarrySync{
                                              .device = Name(0x14), .objects = {Name(0x73), Name(0x68)}, .message = {0x51}}));
  }
};

} // namespace Neuron::EncodingTests
