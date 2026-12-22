// RuntimeServiceCore/AppLoading.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppLoading.h"
#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "PCode/ComponentFile.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

template <class Results, class Answer>
[[nodiscard]] std::optional<Results> DoneResultsOf(std::expected<Answer, Encoding::EncodingFault> _answer) noexcept
{
  if (!_answer || _answer->outcome != PCode::Outcome::Done || !_answer->results)
  {
    return std::nullopt;
  }
  Results* const results = std::get_if<Results>(&*_answer->results);
  return results == nullptr ? std::nullopt : std::optional<Results>(std::move(*results));
}

} // namespace

AppLoading::AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _component, ShapeReader _readShape,
                       std::vector<Crypto::Hash256> _provided) noexcept
  : m_app(_app),
    m_component(_component),
    m_readShape(_readShape),
    m_provided(std::move(_provided))
{
}

const LoadedApp* AppLoading::Loaded() const noexcept
{
  return m_step == Step::Ended && !m_refusal ? &m_loaded : nullptr;
}

const std::optional<AppRefusal>& AppLoading::Refusal() const noexcept
{
  return m_refusal;
}

void AppLoading::Refuse(PCode::Outcome _outcome, PCode::Detail _detail) noexcept
{
  m_step = Step::Ended;
  m_refusal = AppRefusal{.outcome = _outcome, .detail = _detail};
}

std::optional<AppAsk> AppLoading::Next() noexcept
{
  if (m_isWaiting || m_step == Step::Ended)
  {
    return std::nullopt;
  }
  m_isWaiting = true;
  const auto readChunk = [this](std::size_t _index)
  {
    return AppAsk{Encoding::RuntimeToStore{Encoding::ReadItem{
      .kind = Encoding::StoredItemKind::Chunk, .name = m_versions[m_line.back()].chunks[_index].address, .object = m_app}}};
  };
  switch (m_step)
  {
  case Step::Creation:
    return AppAsk{Encoding::RuntimeToStore{Encoding::ReadObject{.object = m_app}}};
  case Step::Changes:
    return AppAsk{Encoding::RuntimeToStore{Encoding::ReadChanges{.object = m_app, .start = m_versions.size()}}};
  case Step::Verdicts:
    return AppAsk{Encoding::RuntimeToBroker{Encoding::JudgeChanges{.changes = m_toJudge}}};
  case Step::Publication:
    return readChunk(0);
  case Step::Builds:
    return readChunk(m_wanted[m_loaded.components.size() - 1].firstChunk + m_nextPiece);
  case Step::Ended:
    break;
  }
  return std::nullopt;
}

void AppLoading::TakeEnd() noexcept
{
  m_isWaiting = false;
  Refuse(PCode::Outcome::Busy);
}

void AppLoading::Take(std::span<const std::uint8_t> _record) noexcept
{
  m_isWaiting = false;
  switch (m_step)
  {
  case Step::Creation:
    TakeCreation(_record);
    return;
  case Step::Changes:
    TakeChanges(_record);
    return;
  case Step::Verdicts:
    TakeVerdicts(_record);
    return;
  case Step::Publication:
  case Step::Builds:
  {
    const auto item = DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
    const auto content = item != std::nullopt ? OpenContent(item->bytes) : std::nullopt;
    if (!content)
    {
      // The version is known here and its content is not, or not readable yet.
      Refuse(PCode::Outcome::NotAvailableOffline);
    }
    else if (m_step == Step::Publication)
    {
      TakePublication(*content);
    }
    else
    {
      TakePiece(*content);
    }
    return;
  }
  case Step::Ended:
    return;
  }
}

void AppLoading::TakeCreation(std::span<const std::uint8_t> _record) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  const auto read = DoneResultsOf<Encoding::ObjectRead>(answer);
  if (read == std::nullopt)
  {
    Refuse(answer ? PCode::Outcome::NotAvailableOffline : PCode::Outcome::Busy);
    return;
  }
  const auto creation = Encoding::ReadChange(read->creation);
  const auto* created = creation ? std::get_if<Encoding::CreateObject>(&creation->body) : nullptr;
  if (created == nullptr || created->objectType != Encoding::APP_OBJECT_TYPE || created->binding || read->changeCount == 0 ||
      read->changeCount > APP_VERSIONS_MAX)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
    return;
  }
  m_changeCount = read->changeCount;
  m_step = Step::Changes;
}

void AppLoading::TakeChanges(std::span<const std::uint8_t> _record) noexcept
{
  const auto changes = DoneResultsOf<Encoding::ChangesRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
  if (changes == std::nullopt || changes->versions.empty())
  {
    Refuse(PCode::Outcome::Busy);
    return;
  }
  m_toJudge.clear();
  for (const Encoding::StoredVersion& stored : changes->versions)
  {
    if (m_versions.size() == m_changeCount)
    {
      break; // it came after this began, and is for the next activation
    }
    Version version;
    if (const auto change = Encoding::ReadChange(stored.change))
    {
      if (const auto* write = std::get_if<Encoding::WriteObject>(&change->body))
      {
        for (const Crypto::Hash256& followed : write->follows)
        {
          // One that is not among them is the creation.
          if (const auto place = m_places.find(followed); place != m_places.end())
          {
            version.follows.push_back(place->second);
          }
        }
      }
    }
    if (auto manifest = Encoding::ReadManifest(stored.manifest))
    {
      version.contentVersion = manifest->contentVersion;
      version.chunks = std::move(manifest->chunks);
    }
    m_places.emplace(Crypto::HashOf(Crypto::HashKind::Change, stored.change), m_versions.size());
    m_versions.push_back(std::move(version));
    m_toJudge.push_back(stored.change);
  }
  m_step = Step::Verdicts;
}

void AppLoading::TakeVerdicts(std::span<const std::uint8_t> _record) noexcept
{
  const auto judged = DoneResultsOf<Encoding::ChangesJudged>(Encoding::ReadRuntimeToBrokerAnswer(_record));
  if (judged == std::nullopt || judged->verdicts.size() != m_toJudge.size())
  {
    Refuse(PCode::Outcome::Busy);
    return;
  }
  const std::size_t first = m_versions.size() - m_toJudge.size();
  for (std::size_t index = 0; index < judged->verdicts.size(); ++index)
  {
    m_versions[first + index].isAdmitted = judged->verdicts[index] == Encoding::ChangeVerdict::Admitted;
    m_isUndecided = m_isUndecided || judged->verdicts[index] == Encoding::ChangeVerdict::NotYet;
  }
  m_toJudge.clear();
  if (m_versions.size() < m_changeCount)
  {
    m_step = Step::Changes;
    return;
  }
  ChooseVersions();
  NextVersion();
}

void AppLoading::ChooseVersions() noexcept
{
  // A version may run once it stands in one line with every other one you published: each of them came before it or after
  // it. Two that were published apart are in no line, and neither runs until one is published that follows both. This
  // goes by what follows what and not by the store's order or by the manifest's number, so every device chooses the same
  // one (ADR-096). What a version follows is followed through those that count for nothing.
  const std::size_t count = m_versions.size();
  constexpr std::size_t WORD_BITS = 64;
  const std::size_t wordCount = (count + WORD_BITS - 1) / WORD_BITS;
  // For each version, one bit for every one that came before it.
  std::vector<std::vector<std::uint64_t>> before(count, std::vector<std::uint64_t>(wordCount, 0));
  const auto isBefore = [&before](std::size_t _earlier, std::size_t _later)
  { return ((before[_later][_earlier / WORD_BITS] >> (_earlier % WORD_BITS)) & 1u) != 0; };
  std::vector<std::size_t> related(count, 0);
  std::size_t admittedCount = 0;
  for (std::size_t index = 0; index < count; ++index)
  {
    for (const std::size_t followed : m_versions[index].follows)
    {
      before[index][followed / WORD_BITS] |= std::uint64_t{1} << (followed % WORD_BITS);
      for (std::size_t word = 0; word < wordCount; ++word)
      {
        before[index][word] |= before[followed][word];
      }
    }
    if (!m_versions[index].isAdmitted)
    {
      continue;
    }
    ++admittedCount;
    for (std::size_t earlier = 0; earlier < index; ++earlier)
    {
      if (isBefore(earlier, index) && m_versions[earlier].isAdmitted)
      {
        ++related[index];
        ++related[earlier];
      }
    }
  }
  for (std::size_t index = 0; index < count; ++index)
  {
    if (m_versions[index].isAdmitted && related[index] == admittedCount - 1)
    {
      m_line.push_back(index);
    }
  }
}

void AppLoading::NextVersion() noexcept
{
  if (m_line.empty())
  {
    // Where one was passed over that this device can't judge yet, it may be the one.
    Refuse(m_isUndecided ? PCode::Outcome::NotAvailableOffline : PCode::Outcome::Rejected,
           m_isUndecided ? PCode::Detail::None : PCode::Detail::NotPublished);
    return;
  }
  const Version& version = m_versions[m_line.back()];
  if (version.contentVersion != Encoding::APP_CONTENT_VERSION)
  {
    Refuse(PCode::Outcome::UnsupportedVersion);
    return;
  }
  if (version.chunks.empty())
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
    return;
  }
  m_step = Step::Publication;
}

void AppLoading::TakePublication(std::span<const std::uint8_t> _content) noexcept
{
  auto publication = ReadPublication(_content, m_versions[m_line.back()].chunks.size());
  if (!publication)
  {
    // The newest one that can't be read stops the app. Going back to an older one without a word would hide it.
    const bool isUnsupported = publication.error() == PublicationFault::UnsupportedVersion;
    Refuse(isUnsupported ? PCode::Outcome::UnsupportedVersion : PCode::Outcome::Rejected,
           isUnsupported ? PCode::Detail::None : PCode::Detail::NotPublished);
    return;
  }
  const auto entry = std::ranges::find(publication->builds, m_component, [](const BuildPlace& _place) { return _place.build.component; });
  if (entry == publication->builds.end())
  {
    // An object is bound to one component for good, so it goes on with the last publication that has it.
    m_line.pop_back();
    NextVersion();
    return;
  }
  m_loaded.entry = entry->componentIndex;
  for (const BuildPlace& place : publication->builds)
  {
    if (place.build.pcodeVersion == PCode::PCODE_VERSION)
    {
      m_wanted.push_back(place);
    }
  }
  if (m_wanted.size() != publication->manifest.components.size())
  {
    Refuse(PCode::Outcome::UnsupportedVersion);
    return;
  }
  m_loaded.manifest = std::move(publication->manifest);
  m_loaded.components.emplace_back();
  m_step = Step::Builds;
}

void AppLoading::TakePiece(std::span<const std::uint8_t> _content) noexcept
{
  const BuildPlace& place = m_wanted[m_loaded.components.size() - 1];
  std::vector<std::uint8_t>& file = m_loaded.components.back();
  if (_content.size() > place.byteCount - file.size())
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
    return;
  }
  file.insert(file.end(), _content.begin(), _content.end());
  if (++m_nextPiece < place.chunkCount)
  {
    return;
  }
  if (Crypto::HashOf(Crypto::HashKind::Component, file) != place.build.component)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
    return;
  }
  auto shape = m_readShape(file);
  if (!shape)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::WrongInterface);
    return;
  }
  m_loaded.shapes.push_back(std::move(*shape));
  m_nextPiece = 0;
  if (m_loaded.components.size() < m_wanted.size())
  {
    m_loaded.components.emplace_back();
    return;
  }
  Finish();
}

void AppLoading::Finish() noexcept
{
  if (CheckLinks(m_loaded.manifest, m_loaded.shapes, m_provided) != LinkFault::None)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::LinkMismatch);
    return;
  }
  m_step = Step::Ended;
}

} // namespace Neuron::RuntimeServiceCore
