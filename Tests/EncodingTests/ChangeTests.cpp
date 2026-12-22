// Tests/EncodingTests/ChangeTests.cpp: changes, and the manifests they name.
#include "pch.h"
#include "Encoding/Change.h"
#include "Encoding/Manifest.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::Change;
using Encoding::EncodingFault;

[[nodiscard]] Change ChangeWith(std::variant<Encoding::CreateObject, Encoding::WriteObject> _body)
{
  return {.signer = Signer(),
          .place = {.number = 8, .previous = Name(0x61)},
          .position = Position(),
          .delegation = {},
          .intent = {},
          .body = std::move(_body)};
}

[[nodiscard]] Change SampleWrite()
{
  Change change = ChangeWith(Encoding::WriteObject{.object = Name(0x68), .follows = {Name(0x69), Name(0x6A)}, .manifest = Name(0x6B)});
  change.delegation = Encoding::Delegation{.token = Name(0x65), .hostingDecision = Name(0x66)};
  change.intent = Name(0x67);
  return change;
}

[[nodiscard]] Encoding::Manifest SampleManifest()
{
  return {.object = Name(0x68),
          .device = Name(0x11),
          .number = 8,
          .objectType = 1,
          .contentVersion = 1,
          .chunks = {{.address = Name(0xA1), .epoch = Name(0xA2), .writer = Name(0x11)},
                     {.address = Name(0xA3), .epoch = Name(0xA2), .writer = Name(0x13)}}};
}

void RequireChange(std::string_view _hex, std::string_view _nameHex, const Change& _change)
{
  RequireSample(_hex, _nameHex, Crypto::HashKind::Change, _change, Encoding::WriteChange, Encoding::ReadChange);
}

void RequireRefused(EncodingFault _fault, const Change& _change)
{
  RequireFault(_fault, Encoding::WriteChange(_change));
}

} // namespace

TEST_CLASS(ChangeTests)
{
public:
  TEST_METHOD(TheChangesThatCreateAnObject)
  {
    Change change = ChangeWith(Encoding::CreateObject{.mode = Encoding::MergeMode{}, .objectType = 1, .owningTask = {}, .binding = {}});
    change.place = {.number = 1, .previous = {}};
    change.position.clear();
    RequireChange(SAMPLE_CREATE_COUNTER, SAMPLE_CREATE_COUNTER_HASH, change);
    RequireChange(
      SAMPLE_CREATE_ACTIVE_OBJECT, SAMPLE_CREATE_ACTIVE_OBJECT_HASH,
      ChangeWith(Encoding::CreateObject{.mode = Encoding::DecidedByOneDevice{.device = Name(0x11)},
                                        .objectType = 2,
                                        .owningTask = Name(0x62),
                                        .binding = Encoding::ActiveBinding{.component = Name(0x63), .exportedInterface = Name(0x64)}}));
    RequireChange(SAMPLE_CREATE_SINGLE_WRITER, SAMPLE_CREATE_SINGLE_WRITER_HASH,
                  ChangeWith(Encoding::CreateObject{
                    .mode = Encoding::SingleWriter{.device = Name(0x11)}, .objectType = 3, .owningTask = Name(0x62), .binding = {}}));
  }

  TEST_METHOD(AWrite)
  {
    RequireChange(SAMPLE_WRITE, SAMPLE_WRITE_HASH, SampleWrite());
  }

  TEST_METHOD(AWriteFollowsSomethingInOneOrder)
  {
    Change change = SampleWrite();
    auto& write = std::get<Encoding::WriteObject>(change.body);
    write.follows = {Name(0x6A), Name(0x69)};
    RequireRefused(EncodingFault::NotInOrder, change);
    write.follows.clear();
    RequireRefused(EncodingFault::CountOutOfRange, change);
    write.follows = {Name(0x69)};
    write.manifest = {};
    RequireRefused(EncodingFault::NameMissing, change);
  }

  TEST_METHOD(AChangeSaysWhoSignedItAndWhereItStands)
  {
    Change change = SampleWrite();
    change.signer.certificate = {};
    RequireRefused(EncodingFault::NameMissing, change);
    change = SampleWrite();
    change.place.previous = {};
    RequireRefused(EncodingFault::BadLink, change);
    change = SampleWrite();
    change.position.assign(Encoding::LOG_POSITION_EVENTS_MAX + 1, Name(1));
    RequireRefused(EncodingFault::CountOutOfRange, change);
  }

  TEST_METHOD(AnObjectHasATypeAndItsDecidingDeviceAName)
  {
    RequireRefused(EncodingFault::UnknownNumber,
                   ChangeWith(Encoding::CreateObject{.mode = Encoding::MergeMode{}, .objectType = 0, .owningTask = {}, .binding = {}}));
    RequireRefused(EncodingFault::NameMissing,
                   ChangeWith(Encoding::CreateObject{
                     .mode = Encoding::DecidedByOneDevice{.device = {}}, .objectType = 1, .owningTask = {}, .binding = {}}));
  }

  TEST_METHOD(Manifests)
  {
    RequireSample(SAMPLE_MANIFEST_OF_TWO_CHUNKS, SAMPLE_MANIFEST_OF_TWO_CHUNKS_HASH, Crypto::HashKind::Manifest, SampleManifest(),
                  Encoding::WriteManifest, Encoding::ReadManifest);
    Encoding::Manifest empty = SampleManifest();
    empty.chunks.clear();
    RequireSample(SAMPLE_MANIFEST_OF_NOTHING, SAMPLE_MANIFEST_OF_NOTHING_HASH, Crypto::HashKind::Manifest, empty, Encoding::WriteManifest,
                  Encoding::ReadManifest);
  }

  TEST_METHOD(AManifestOfTheMostChunksFits)
  {
    Encoding::Manifest manifest = SampleManifest();
    // The same chunk twice is a content that repeats itself.
    manifest.chunks.assign(Encoding::MANIFEST_CHUNKS_MAX, {.address = Name(1), .epoch = Name(2), .writer = Name(3)});
    Assert::IsTrue(Encoding::WriteManifest(manifest).has_value());
    manifest.chunks.push_back(manifest.chunks.front());
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteManifest(manifest));
  }

  TEST_METHOD(AManifestLeavesNothingUnsaid)
  {
    Encoding::Manifest manifest = SampleManifest();
    manifest.number = 0;
    RequireFault(EncodingFault::BadLink, Encoding::WriteManifest(manifest));
    manifest = SampleManifest();
    manifest.objectType = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteManifest(manifest));
    manifest = SampleManifest();
    manifest.contentVersion = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteManifest(manifest));
    manifest = SampleManifest();
    manifest.chunks[1].epoch = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteManifest(manifest));
  }
};

} // namespace Neuron::EncodingTests
