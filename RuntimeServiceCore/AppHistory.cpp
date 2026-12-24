// RuntimeServiceCore/AppHistory.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppHistory.h"

#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"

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

AppHistory::AppHistory(const Crypto::Hash256& _app) noexcept
  : m_app(_app)
{
}

bool AppHistory::HasEnded() const noexcept
{
  return m_step == Step::Ended;
}

const std::optional<AppRefusal>& AppHistory::Refusal() const noexcept
{
  return m_refusal;
}

bool AppHistory::IsWithoutVersion() const noexcept
{
  return m_isWithoutVersion;
}

std::span<const StoredAppVersion> AppHistory::Versions() const noexcept
{
  return m_versions;
}

std::vector<AppVersion> AppHistory::Places() const noexcept
{
  std::vector<AppVersion> places;
  places.reserve(m_versions.size());
  for (const StoredAppVersion& version : m_versions)
  {
    places.push_back(version.place);
  }
  return places;
}

bool AppHistory::IsUndecided() const noexcept
{
  return m_isUndecided;
}

bool AppHistory::RestsOnUndecided() const noexcept
{
  std::vector<bool> isAfterOne(m_versions.size(), false);
  for (std::size_t index = 0; index < m_versions.size(); ++index)
  {
    const StoredAppVersion& version = m_versions[index];
    isAfterOne[index] = std::ranges::any_of(version.place.follows, [&](std::size_t _followed)
                                            { return isAfterOne[_followed] || m_versions[_followed].isUndecided; });
    if (isAfterOne[index] && version.place.isAdmitted)
    {
      return true;
    }
  }
  return false;
}

void AppHistory::Refuse(PCode::Outcome _outcome, PCode::Detail _detail) noexcept
{
  m_step = Step::Ended;
  m_refusal = AppRefusal{.outcome = _outcome, .detail = _detail};
}

std::optional<AppAsk> AppHistory::Next() noexcept
{
  if (m_isWaiting || m_step == Step::Ended)
  {
    return std::nullopt;
  }
  m_isWaiting = true;
  switch (m_step)
  {
  case Step::Creation:
    return AppAsk{Encoding::RuntimeToStore{Encoding::ReadObject{.object = m_app}}};
  case Step::Changes:
    return AppAsk{Encoding::RuntimeToStore{Encoding::ReadChanges{.object = m_app, .start = m_versions.size()}}};
  case Step::Verdicts:
    return AppAsk{Encoding::RuntimeToBroker{Encoding::JudgeChanges{.changes = m_toJudge}}};
  case Step::Ended:
    break;
  }
  return std::nullopt;
}

void AppHistory::TakeEnd() noexcept
{
  m_isWaiting = false;
  Refuse(PCode::Outcome::Busy);
}

void AppHistory::Take(std::span<const std::uint8_t> _record) noexcept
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
  case Step::Ended:
    return;
  }
}

void AppHistory::TakeCreation(std::span<const std::uint8_t> _record) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  const auto read = DoneResultsOf<Encoding::ObjectRead>(answer);
  if (read == std::nullopt)
  {
    Refuse(answer ? PCode::Outcome::NotAvailableOffline : PCode::Outcome::Busy);
    return;
  }
  m_isWithoutVersion = read->changeCount == 0;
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

void AppHistory::TakeChanges(std::span<const std::uint8_t> _record) noexcept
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
    StoredAppVersion version;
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

void AppHistory::TakeVerdicts(std::span<const std::uint8_t> _record) noexcept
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
    StoredAppVersion& version = m_versions[first + index];
    if (!version.isOfThisApp)
    {
      continue;
    }
    version.place.isAdmitted = judged->verdicts[index] == Encoding::ChangeVerdict::Admitted;
    version.isUndecided = judged->verdicts[index] == Encoding::ChangeVerdict::NotYet;
    m_isUndecided = m_isUndecided || version.isUndecided;
  }
  m_toJudge.clear();
  if (m_versions.size() < m_changeCount)
  {
    m_step = Step::Changes;
    return;
  }
  m_step = Step::Ended;
}

AppChunkReader::AppChunkReader(const Crypto::Hash256& _app, EpochKeys& _keys) noexcept
  : m_app(_app),
    m_keys(&_keys)
{
}

AppAsk AppChunkReader::AskFor(const Encoding::ManifestChunk& _chunk) noexcept
{
  m_asked = _chunk;
  m_isKeyAsked = m_keys->Find(m_asked.epoch) == nullptr;
  if (m_isKeyAsked)
  {
    return Encoding::RuntimeToBroker{Encoding::FindEpoch{.object = m_app, .epoch = m_asked.epoch}};
  }
  return Encoding::RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = m_asked.address, .object = m_app}};
}

std::expected<std::optional<std::vector<std::uint8_t>>, AppRefusal> AppChunkReader::Take(std::span<const std::uint8_t> _record) noexcept
{
  if (m_isKeyAsked)
  {
    auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    auto* const epoch =
      answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Encoding::EpochFound>(&*answer->results) : nullptr;
    const bool isIt = epoch != nullptr && epoch->epoch == m_asked.epoch;
    if (isIt)
    {
      m_keys->Keep(epoch->epoch, epoch->key);
    }
    if (epoch != nullptr)
    {
      Crypto::SecureWipeObject(epoch->key);
    }
    if (!isIt)
    {
      // This device was not given the key, or nobody who has it can be reached now.
      return std::unexpected(AppRefusal{.outcome = PCode::Outcome::NotAvailableOffline});
    }
    return std::nullopt;
  }
  const auto item = DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
  if (item != std::nullopt && Crypto::HashOf(Crypto::HashKind::Chunk, item->bytes) != m_asked.address)
  {
    return std::unexpected(AppRefusal{.outcome = PCode::Outcome::Rejected, .detail = PCode::Detail::NotPublished});
  }
  const EpochKey* const key = m_keys->Find(m_asked.epoch);
  auto content = item != std::nullopt && key != nullptr ? OpenContent(*key, m_asked.epoch, m_asked.writer, item->bytes) : std::nullopt;
  if (!content)
  {
    // The version is known here and its content is not, or not readable yet.
    return std::unexpected(AppRefusal{.outcome = PCode::Outcome::NotAvailableOffline});
  }
  return content;
}

} // namespace Neuron::RuntimeServiceCore
