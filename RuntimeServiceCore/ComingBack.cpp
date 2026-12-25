// RuntimeServiceCore/ComingBack.cpp
#include "pch.h"
#include "RuntimeServiceCore/ComingBack.h"

#include "Encoding/Keys.h"
#include "Encoding/BackupMessages.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Encoding::RecoveryStage;

constexpr std::uint64_t AGAIN_NANOSECONDS = 1'000'000'000;

} // namespace

ComingBack::ComingBack(Host _host) noexcept
  : m_host(std::move(_host))
{
}

const std::optional<Views::ShownComingBack>& ComingBack::Shown() const noexcept
{
  return m_shown;
}

const std::vector<std::vector<std::uint8_t>>& ComingBack::Permits() const noexcept
{
  return m_permits;
}

const std::vector<Crypto::Hash256>& ComingBack::RootKeys() const noexcept
{
  return m_rootKeys;
}

const std::vector<std::uint8_t>& ComingBack::AddDevice() const noexcept
{
  return m_addDevice;
}

const Crypto::Hash256& ComingBack::SignedWith() const noexcept
{
  return m_signedWith;
}

const Crypto::Hash256& ComingBack::Identity() const noexcept
{
  return m_identity;
}

bool ComingBack::IsStill(std::uint32_t _count) const noexcept
{
  return _count == m_count && m_shown;
}

void ComingBack::AskAgainAfter(std::uint64_t _nanoseconds) noexcept
{
  m_atNanoseconds = m_host.nowNanoseconds() + _nanoseconds;
}

void ComingBack::Drop() noexcept
{
  ++m_count; // what is still answered is about nothing that is shown
  m_permits.clear();
  m_rootKeys.clear();
  m_addDevice.clear();
  m_signedWith = {};
  m_identity = {};
  m_isAsking = false;
  m_atNanoseconds = 0;
}

void ComingBack::Begin(const Encoding::AskBeginRecovery& _asked) noexcept
{
  Drop();
  m_shown.reset();
  m_asked = _asked;
  m_isBegun = true;
  m_host.ask(_asked,
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (count != m_count)
               {
                 return;
               }
               if (_result == nullptr || !std::holds_alternative<Encoding::RecoveryBegun>(*_result))
               {
                 m_isBegun = _answer.outcome == PCode::Outcome::TimedOut; // then nobody knows
                 m_host.sayRefused(_answer);
                 return;
               }
               m_shown = Views::ShownComingBack{
                 .stage = RecoveryStage::FindingNodes, .troubleAt = {}, .hasCheckpoint = m_asked.checkpoint.has_value()};
               AskAgainAfter(AGAIN_NANOSECONDS);
               m_host.onChanged();
             });
}

void ComingBack::Stop() noexcept
{
  Drop();
  if (std::exchange(m_shown, std::nullopt))
  {
    m_host.onChanged();
  }
  if (std::exchange(m_isBegun, false))
  {
    // Otherwise the broker would take this machine for one that is coming back, and let it do nothing else.
    m_host.ask(Encoding::AskStopRecovery{},
               [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
               {
                 if (_result == nullptr)
                 {
                   m_host.sayRefused(_answer);
                 }
               });
  }
}

void ComingBack::Forget() noexcept
{
  Drop();
  if (std::exchange(m_shown, std::nullopt))
  {
    m_host.onChanged();
  }
}

void ComingBack::AskHowItStands() noexcept
{
  m_atNanoseconds = 0;
  if (std::exchange(m_isAsking, true))
  {
    return;
  }
  m_host.ask(Encoding::AskRecoveryState{},
             [this, count = m_count](const Encoding::OwnerAnswer& /*answer*/, const Encoding::BackupResult* _result)
             {
               if (!IsStill(count))
               {
                 return;
               }
               m_isAsking = false;
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryState>(_result) : nullptr)
               {
                 Take(*state);
                 return;
               }
               AskAgainAfter(AGAIN_NANOSECONDS);
             });
}

void ComingBack::AskForPermits() noexcept
{
  m_isAsking = true;
  m_host.ask(m_asked, // the same again says how it stands, and has them by now
             [this, count = m_count](const Encoding::OwnerAnswer& /*answer*/, const Encoding::BackupResult* _result)
             {
               if (!IsStill(count))
               {
                 return;
               }
               m_isAsking = false;
               const auto* begun = _result != nullptr ? std::get_if<Encoding::RecoveryBegun>(_result) : nullptr;
               if (begun == nullptr || begun->permits.empty())
               {
                 AskAgainAfter(AGAIN_NANOSECONDS);
                 return;
               }
               m_permits = begun->permits;
               m_rootKeys.clear();
               for (const Encoding::KeyGroup& rootKey : begun->rootKeys)
               {
                 if (const auto name = Encoding::NameOf(rootKey); name && !std::ranges::contains(m_rootKeys, *name))
                 {
                   m_rootKeys.push_back(*name);
                 }
               }
               m_shown->stage = RecoveryStage::AwaitingPermits;
               m_host.onChanged();
             });
}

void ComingBack::Take(const Encoding::RecoveryState& _state) noexcept
{
  if (_state.stage == RecoveryStage::AwaitingPermits)
  {
    if (m_permits.empty())
    {
      AskForPermits(); // it is shown once there is something to sign
    }
    return;
  }
  // A broker that ended meanwhile, and is still nobody's, knows nothing of it.
  const bool isOver = _state.stage == RecoveryStage::None || _state.stage == RecoveryStage::Failed;
  const bool isWaitedFor = _state.stage != RecoveryStage::AwaitingSignature;
  if (isOver)
  {
    Drop();
    m_isBegun = false;
  }
  else if (isWaitedFor)
  {
    AskAgainAfter(AGAIN_NANOSECONDS);
  }
  if (_state.stage != RecoveryStage::FindingNodes)
  {
    m_permits.clear();
  }
  m_addDevice = _state.stage == RecoveryStage::AwaitingSignature ? _state.addDevice : std::vector<std::uint8_t>{};
  const Views::ShownComingBack shown{.stage = isOver ? RecoveryStage::Failed : _state.stage,
                                     .trouble = _state.trouble,
                                     .troubleAt = _state.troubleAt,
                                     .hasCheckpoint = m_asked.checkpoint.has_value()};
  if (m_shown != shown)
  {
    m_shown = shown;
    m_host.onChanged();
  }
}

std::optional<Crypto::Hash256> ComingBack::SignerIn(std::span<const std::uint8_t> _signatures) const noexcept
{
  const auto record = Encoding::ReadSignatureRecord(_signatures);
  if (!record)
  {
    return std::nullopt;
  }
  const auto signer = std::ranges::find_if(record->groups, [this](const Encoding::GroupSignature& _group)
                                           { return std::ranges::contains(m_rootKeys, _group.keyGroup); });
  return signer != record->groups.end() ? std::optional(signer->keyGroup) : std::nullopt;
}

void ComingBack::Read(std::vector<Encoding::NodeShowPermit> _permits) noexcept
{
  // The key was looked for while somebody may have stopped this, or begun it anew.
  if (!m_shown || !std::ranges::equal(_permits, m_permits, {}, &Encoding::NodeShowPermit::permit))
  {
    return;
  }
  m_signedWith = _permits.empty() ? Crypto::Hash256{} : SignerIn(_permits.front().signatures).value_or(Crypto::Hash256{});
  const auto permit = _permits.empty() ? std::unexpected(Encoding::EncodingFault{}) : Encoding::ReadBackupPermit(_permits.front().permit);
  m_identity = permit ? permit->identity : Crypto::Hash256{};
  m_host.ask(Encoding::AskReadBackup{.permits = std::move(_permits)},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (!IsStill(count))
               {
                 return;
               }
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryState>(_result) : nullptr)
               {
                 Take(*state);
                 return;
               }
               m_host.sayRefused(_answer);
               AskHowItStands();
             });
}

void ComingBack::Become(Encoding::SignedRecord _addDevice) noexcept
{
  if (!m_shown || m_addDevice.empty() || _addDevice.record != m_addDevice)
  {
    return;
  }
  m_host.ask(Encoding::AskRecover{.addDevice = std::move(_addDevice)},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (!IsStill(count))
               {
                 return;
               }
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryState>(_result) : nullptr)
               {
                 Take(*state);
                 return;
               }
               m_host.sayRefused(_answer);
               AskHowItStands();
             });
}

void ComingBack::OnTime() noexcept
{
  if (m_atNanoseconds != 0 && m_atNanoseconds <= m_host.nowNanoseconds())
  {
    AskHowItStands();
  }
}

std::uint64_t ComingBack::NextNanoseconds() const noexcept
{
  return m_atNanoseconds;
}

} // namespace Neuron::RuntimeServiceCore
