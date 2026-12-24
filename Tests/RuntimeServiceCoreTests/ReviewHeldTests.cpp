// Tests/RuntimeServiceCoreTests/ReviewHeldTests.cpp
//
// What becomes of your own edits when a change that they follow was held for review, and is not judged any more: a
// suspension was lifted, and nobody ever made the working key that the change names (finding 15 of the review of P57).
#include "pch.h"

#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Encoding/Manifest.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/ObjectReader.h"
#include "WorkspaceCore/MergeDocument.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;
using Crypto::Hash256;
using Encoding::ChangeVerdict;

constexpr std::uint8_t KEY_BYTE = 5;

/// The key that every test writes at.
[[nodiscard]] Bytes Title()
{
  return {1};
}

[[nodiscard]] Hash256 Filled(std::uint8_t _byte)
{
  Hash256 name{};
  name.fill(_byte);
  return name;
}

/// One merge object in a store, a broker with a verdict on each change, and the reader between them.
class Desk
{
public:
  Desk()
  {
    std::ranges::fill(m_key.Fill(), KEY_BYTE);
    m_creation = *Encoding::WriteChange(
      ChangeOf(Encoding::CreateObject{.mode = Encoding::MergeMode{}, .objectType = 7, .owningTask = {}, .binding = {}}));
    m_object = Crypto::HashOf(Crypto::HashKind::Change, m_creation);
    m_reader.Open(m_object, RuntimeServiceCore::ReadContent::Yes);
    Run();
  }

  /// A version that puts `_value` as the title, over all that the reader shows now.
  Hash256 Put(std::uint8_t _value)
  {
    WorkspaceCore::Edit edit;
    edit.Put(Title(), {_value});
    const auto written = m_reader.DocumentOf(m_object)->Write(edit);
    const auto sealed = RuntimeServiceCore::SealContent(m_key, Filled(3), Filled(1), written->content);
    if (!sealed)
    {
      Assert::Fail(L"the content was not sealed");
      return {};
    }
    const Bytes& chunk = *sealed;
    const Hash256 address = Crypto::HashOf(Crypto::HashKind::Chunk, chunk);
    m_chunks[address] = chunk;
    ++m_number;
    Bytes manifest = *Encoding::WriteManifest({.object = m_object,
                                               .device = Filled(1),
                                               .number = m_number,
                                               .objectType = 7,
                                               .contentVersion = 1,
                                               .chunks = {{.address = address, .epoch = Filled(3), .writer = Filled(1)}}});
    Bytes change = *Encoding::WriteChange(ChangeOf(Encoding::WriteObject{
      .object = m_object, .follows = written->follows, .manifest = Crypto::HashOf(Crypto::HashKind::Manifest, manifest)}));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, change);
    m_versions.push_back({.change = std::move(change), .manifest = std::move(manifest)});
    return name;
  }

  void Look()
  {
    m_reader.OnObjectChanged(m_object);
    m_reader.OnViewChanged();
    Run();
  }

  [[nodiscard]] std::vector<Bytes> Titles() const
  {
    std::vector<Bytes> titles;
    for (const Merge::ValueView value : m_reader.DocumentOf(m_object)->ValuesAt(Title()))
    {
      titles.emplace_back(value.begin(), value.end());
    }
    return titles;
  }

  std::map<Hash256, ChangeVerdict> verdicts;

private:
  [[nodiscard]] Encoding::Change ChangeOf(decltype(Encoding::Change::body) _body) const
  {
    return {.signer = {.device = Filled(1), .certificate = Filled(2)},
            .place = {.number = m_number + 1, .previous = m_number == 0 ? Hash256{} : Filled(4)},
            .position = {},
            .delegation = {},
            .intent = {},
            .body = std::move(_body)};
  }

  void Run()
  {
    for (auto outputs = m_calls.TakeOutputs(); !outputs.empty(); outputs = m_calls.TakeOutputs())
    {
      for (const RuntimeServiceCore::Output& output : outputs)
      {
        const auto& call = std::get<RuntimeServiceCore::OutgoingCall>(output);
        m_calls.OnAnswer(call.tag, call.to == RuntimeServiceCore::Neighbor::Store ? FromStore(call.record) : FromBroker(call.record));
      }
    }
  }

  [[nodiscard]] Bytes FromStore(const Bytes& _record) const
  {
    const auto request = Encoding::ReadRuntimeToStore(_record);
    Encoding::RuntimeToStoreAnswer answer{.outcome = PCode::Outcome::Done, .detail = 0, .results = {}};
    if (const auto* read = std::get_if<Encoding::ReadChanges>(&*request))
    {
      answer.results = Encoding::ChangesRead{.versions = {m_versions.begin() + static_cast<std::ptrdiff_t>(read->start), m_versions.end()},
                                             .isLast = true};
    }
    else if (const auto* item = std::get_if<Encoding::ReadItem>(&*request))
    {
      answer.results = Encoding::ItemRead{m_chunks.at(item->name)};
    }
    else
    {
      answer.results = Encoding::ObjectRead{.creation = m_creation, .heads = {m_object}, .changeCount = m_versions.size()};
    }
    return *Encoding::WriteRuntimeToStoreAnswer(answer);
  }

  [[nodiscard]] Bytes FromBroker(const Bytes& _record) const
  {
    const auto request = Encoding::ReadRuntimeToBroker(_record);
    Encoding::RuntimeToBrokerAnswer answer{.outcome = PCode::Outcome::Done, .detail = 0, .results = {}};
    if (const auto* judge = std::get_if<Encoding::JudgeChanges>(&*request))
    {
      Encoding::ChangesJudged judged{.view = 1, .verdicts = {}};
      for (const Bytes& change : judge->changes)
      {
        const auto found = verdicts.find(Crypto::HashOf(Crypto::HashKind::Change, change));
        judged.verdicts.push_back(found == verdicts.end() ? ChangeVerdict::Admitted : found->second);
      }
      answer.results = std::move(judged);
    }
    else
    {
      Encoding::EpochFound found{.epoch = Filled(3), .writer = Filled(1), .key = {}};
      std::ranges::fill(found.key, KEY_BYTE);
      answer.results = found;
    }
    return *Encoding::WriteRuntimeToBrokerAnswer(answer);
  }

  RuntimeServiceCore::CallBook m_calls;
  RuntimeServiceCore::ObjectReader m_reader{m_calls, [](const Hash256&) {}};
  RuntimeServiceCore::EpochKey m_key;
  Bytes m_creation;
  Hash256 m_object{};
  std::uint64_t m_number = 0;
  std::vector<Encoding::StoredVersion> m_versions;
  std::map<Hash256, Bytes> m_chunks;
};

} // namespace

TEST_CLASS(ReviewHeldTests)
{
public:
  TEST_METHOD(ReviewYourEditStaysWhenTheHeldChangeItFollowsIsNotJudgedAnyMore)
  {
    Desk desk;
    desk.verdicts[desk.Put(11)] = ChangeVerdict::Held;
    desk.Look();
    Assert::IsTrue(desk.Titles().empty());
    // You go on working. Your edit follows the held change, because it is one of the document's heads.
    desk.Put(22);
    desk.Look();
    Assert::IsTrue(desk.Titles() == std::vector<Bytes>{{22}});
    // The suspension is lifted. The broker can't judge the held change any more, and may never.
    desk.verdicts.begin()->second = ChangeVerdict::NotYet;
    desk.Look();
    Assert::IsTrue(desk.Titles() == std::vector<Bytes>{{22}});
  }

  TEST_METHOD(ReviewYourEditStaysWhenTheHeldChangeItFollowsIsRefused)
  {
    Desk desk;
    desk.verdicts[desk.Put(11)] = ChangeVerdict::Held;
    desk.Look();
    desk.Put(22);
    // The certificate that it names arrives, and is another device's.
    desk.verdicts.begin()->second = ChangeVerdict::Refused;
    desk.Look();
    Assert::IsTrue(desk.Titles() == std::vector<Bytes>{{22}});
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
