// RuntimeServiceCore/AppLoading.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppLoading.h"
#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "PCode/ComponentFile.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "Crypto/SecureWipe.h"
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

AppLoading::AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _component, std::vector<PCode::InterfaceShape> _known,
                       EpochKeys& _keys, LoadUntil _until) noexcept
  : m_app(_app),
    m_component(_component),
    m_known(std::move(_known)),
    m_until(_until),
    m_keys(&_keys)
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
    m_asked = m_versions[m_line.back()].chunks[_index];
    m_isKeyAsked = m_keys->Find(m_asked.epoch) == nullptr;
    if (m_isKeyAsked)
    {
      return AppAsk{Encoding::RuntimeToBroker{Encoding::FindEpoch{.object = m_app, .epoch = m_asked.epoch}}};
    }
    return AppAsk{
      Encoding::RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = m_asked.address, .object = m_app}}};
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
    return readChunk(m_wanted[m_loaded.files.size() - 1].firstChunk + m_nextPiece);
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
    if (m_isKeyAsked)
    {
      auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
      auto* const epoch = answer && answer->outcome == PCode::Outcome::Done && answer->results
                            ? std::get_if<Encoding::EpochFound>(&*answer->results)
                            : nullptr;
      if (epoch != nullptr && epoch->epoch == m_asked.epoch)
      {
        m_keys->Keep(epoch->epoch, epoch->key);
      }
      else
      {
        // This device was not given the key, or nobody who has it can be reached now.
        Refuse(PCode::Outcome::NotAvailableOffline);
      }
      if (epoch != nullptr)
      {
        Crypto::SecureWipeObject(epoch->key);
      }
      return;
    }
    const auto item = DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
    if (item != std::nullopt && Crypto::HashOf(Crypto::HashKind::Chunk, item->bytes) != m_asked.address)
    {
      Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
      return;
    }
    const EpochKey* const key = m_keys->Find(m_asked.epoch);
    const auto content =
      item != std::nullopt && key != nullptr ? OpenContent(*key, m_asked.epoch, m_asked.writer, item->bytes) : std::nullopt;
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
  if (created == nullptr || Crypto::HashOf(Crypto::HashKind::Change, read->creation) != m_app ||
      created->objectType != Encoding::APP_OBJECT_TYPE || created->binding || read->changeCount == 0 ||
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
    version.place.change = Crypto::HashOf(Crypto::HashKind::Change, stored.change);
    if (const auto change = Encoding::ReadChange(stored.change))
    {
      if (const auto* write = std::get_if<Encoding::WriteObject>(&change->body); write != nullptr && write->object == m_app)
      {
        version.isOfThisApp = true;
        version.isAsSigned = Crypto::HashOf(Crypto::HashKind::Manifest, stored.manifest) == write->manifest;
        for (const Crypto::Hash256& followed : write->follows)
        {
          // One that is not among them is the creation.
          if (const auto place = m_places.find(followed); place != m_places.end())
          {
            version.place.follows.push_back(place->second);
          }
        }
      }
    }
    if (auto manifest = Encoding::ReadManifest(stored.manifest))
    {
      version.contentVersion = manifest->contentVersion;
      version.chunks = std::move(manifest->chunks);
    }
    m_places.emplace(version.place.change, m_versions.size());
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
    Version& version = m_versions[first + index];
    if (!version.isOfThisApp)
    {
      continue;
    }
    version.place.isAdmitted = judged->verdicts[index] == Encoding::ChangeVerdict::Admitted;
    m_isUndecided = m_isUndecided || judged->verdicts[index] == Encoding::ChangeVerdict::NotYet;
  }
  m_toJudge.clear();
  if (m_versions.size() < m_changeCount)
  {
    m_step = Step::Changes;
    return;
  }
  std::vector<AppVersion> places;
  places.reserve(m_versions.size());
  for (const Version& version : m_versions)
  {
    places.push_back(version.place);
  }
  m_line = VersionsInLine(places);
  NextVersion();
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
  if (!version.isAsSigned)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::NotPublished);
    return;
  }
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
  auto publication = AppPackage::ReadPublication(_content, m_versions[m_line.back()].chunks.size());
  if (!publication)
  {
    // The newest one that can't be read stops the app. Going back to an older one without a word would hide it.
    const bool isUnsupported = publication.error() == AppPackage::PublicationFault::UnsupportedVersion;
    Refuse(isUnsupported ? PCode::Outcome::UnsupportedVersion : PCode::Outcome::Rejected,
           isUnsupported ? PCode::Detail::None : PCode::Detail::NotPublished);
    return;
  }
  const auto entry =
    std::ranges::find(publication->builds, m_component, [](const AppPackage::BuildPlace& _place) { return _place.build.component; });
  if (entry == publication->builds.end())
  {
    // An object is bound to one component for good, so it goes on with the last publication that has it.
    m_line.pop_back();
    NextVersion();
    return;
  }
  if (m_until == LoadUntil::Manifest)
  {
    m_loaded.manifest = std::move(publication->manifest);
    m_step = Step::Ended;
    return;
  }
  if (CheckLinks(publication->manifest, m_known) != LinkFault::None)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::LinkMismatch);
    return;
  }
  m_loaded.members = FusedGroupOf(publication->manifest, entry->componentIndex);
  if (m_loaded.members.size() > Encoding::INSTANCE_MEMBERS_MAX)
  {
    Refuse(PCode::Outcome::Rejected, PCode::Detail::TooLarge);
    return;
  }
  for (const std::uint32_t member : m_loaded.members)
  {
    const auto place =
      std::ranges::find_if(publication->builds, [member](const AppPackage::BuildPlace& _place)
                           { return _place.componentIndex == member && _place.build.pcodeVersion == PCode::PCODE_VERSION; });
    if (place == publication->builds.end())
    {
      Refuse(PCode::Outcome::UnsupportedVersion);
      return;
    }
    m_wanted.push_back(*place);
  }
  m_loaded.manifest = std::move(publication->manifest);
  m_loaded.files.emplace_back();
  m_step = Step::Builds;
}

void AppLoading::TakePiece(std::span<const std::uint8_t> _content) noexcept
{
  const AppPackage::BuildPlace& place = m_wanted[m_loaded.files.size() - 1];
  std::vector<std::uint8_t>& file = m_loaded.files.back();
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
  m_nextPiece = 0;
  if (m_loaded.files.size() < m_wanted.size())
  {
    m_loaded.files.emplace_back();
    return;
  }
  m_step = Step::Ended;
}

} // namespace Neuron::RuntimeServiceCore
