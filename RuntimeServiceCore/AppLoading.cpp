// RuntimeServiceCore/AppLoading.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppLoading.h"
#include "Crypto/HashKind.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "PCode/ComponentFile.h"
#include "RuntimeServiceCore/AppLinks.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

AppLoading::AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _component, std::vector<PCode::InterfaceShape> _known,
                       EpochKeys& _keys, LoadUntil _until) noexcept
  : m_component(_component),
    m_known(std::move(_known)),
    m_until(_until),
    m_history(_app),
    m_chunks(_app, _keys)
{
}

AppLoading::AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _change, ChooseComponent _choose,
                       std::vector<PCode::InterfaceShape> _known, EpochKeys& _keys) noexcept
  : m_choose(std::move(_choose)),
    m_change(_change),
    m_known(std::move(_known)),
    m_until(LoadUntil::Everything),
    m_history(_app),
    m_chunks(_app, _keys)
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
  if (m_step == Step::History)
  {
    return m_history.Next();
  }
  const std::size_t chunk = m_step == Step::Publication ? 0 : m_wanted[m_loaded.files.size() - 1].firstChunk + m_nextPiece;
  return m_chunks.AskFor(m_history.Versions()[m_line.back()].chunks[chunk]);
}

void AppLoading::TakeEnd() noexcept
{
  m_isWaiting = false;
  Refuse(PCode::Outcome::Busy);
}

void AppLoading::Take(std::span<const std::uint8_t> _record) noexcept
{
  m_isWaiting = false;
  if (m_step == Step::History)
  {
    m_history.Take(_record);
    if (m_history.Refusal())
    {
      Refuse(m_history.Refusal()->outcome, m_history.Refusal()->detail);
    }
    else if (m_history.HasEnded())
    {
      m_line = VersionsInLine(m_history.Places());
      NextVersion();
    }
    return;
  }
  if (m_step == Step::Ended)
  {
    return;
  }
  const auto content = m_chunks.Take(_record);
  if (!content)
  {
    Refuse(content.error().outcome, content.error().detail);
  }
  else if (*content && m_step == Step::Publication)
  {
    TakePublication(**content);
  }
  else if (*content)
  {
    TakePiece(**content);
  }
}

void AppLoading::NextVersion() noexcept
{
  if (m_line.empty())
  {
    // Where one was passed over that this device can't judge yet, it may be the one.
    Refuse(m_history.IsUndecided() ? PCode::Outcome::NotAvailableOffline : PCode::Outcome::Rejected,
           m_history.IsUndecided() ? PCode::Detail::None : PCode::Detail::NotPublished);
    return;
  }
  const StoredAppVersion& version = m_history.Versions()[m_line.back()];
  if (m_choose && version.place.change != m_change)
  {
    Refuse(PCode::Outcome::Busy);
    return;
  }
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
  auto publication = AppPackage::ReadPublication(_content, m_history.Versions()[m_line.back()].chunks.size());
  if (!publication)
  {
    // The newest one that can't be read stops the app. Going back to an older one without a word would hide it.
    const bool isUnsupported = publication.error() == AppPackage::PublicationFault::UnsupportedVersion;
    Refuse(isUnsupported ? PCode::Outcome::UnsupportedVersion : PCode::Outcome::Rejected,
           isUnsupported ? PCode::Detail::None : PCode::Detail::NotPublished);
    return;
  }
  if (m_choose)
  {
    const auto chosen = m_choose(publication->manifest);
    if (!chosen || *chosen >= publication->manifest.components.size())
    {
      Refuse(PCode::Outcome::Rejected, PCode::Detail::WrongInterface);
      return;
    }
    m_component = publication->manifest.components[*chosen].builds.front().component;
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
