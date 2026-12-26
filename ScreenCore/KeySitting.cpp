// ScreenCore/KeySitting.cpp
#include "pch.h"
#include "ScreenCore/KeySitting.h"

#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <span>
#include <string_view>
#include <utility>

namespace Neuron::ScreenCore
{
namespace
{

using Encoding::FALLBACK_KEY_BYTES;
using Encoding::FALLBACK_LINE_BYTES;
using Encoding::FALLBACK_LINE_COUNT;
using Encoding::FALLBACK_LINE_SIGNS;
using Encoding::FallbackLineVerdict;

static_assert(FALLBACK_KEY_BYTES == Crypto::HASH_BASED_SECRET_BYTES);

/// A letter or a digit, which is all that a line is made of beside spaces and dashes.
[[nodiscard]] bool IsSign(char32_t _character) noexcept
{
  return (_character >= U'0' && _character <= U'9') || (_character >= U'A' && _character <= U'Z') ||
         (_character >= U'a' && _character <= U'z');
}

[[nodiscard]] std::span<const std::uint8_t, FALLBACK_LINE_BYTES> LineOf(std::span<const std::uint8_t, FALLBACK_KEY_BYTES> _key,
                                                                        std::size_t _line) noexcept
{
  return _key.subspan(_line * FALLBACK_LINE_BYTES).first<FALLBACK_LINE_BYTES>();
}

static_assert(SITTING_TYPED_SIGNS_MAX + SITTING_TYPED_SIGNS_MAX / 4 <= SITTING_LINE_TEXT_BYTES);
static_assert(SITTING_TYPED_SIGNS_MAX <= Encoding::FALLBACK_LINE_TYPED_BYTES_MAX);

} // namespace

KeySitting::KeySitting(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

KeySitting::~KeySitting()
{
  Forget();
}

bool KeySitting::IsUp() const noexcept
{
  return m_stage == SittingStage::TypingKey || m_stage == SittingStage::WritingNext || m_stage == SittingStage::TypingNext ||
         m_work != Task::None;
}

bool KeySitting::HoldsAnything() const noexcept
{
  return m_stage != SittingStage::None;
}

bool KeySitting::HasWork() const noexcept
{
  return m_work != Task::None;
}

std::optional<SittingEvent> KeySitting::NextEvent() noexcept
{
  if (m_events.empty())
  {
    return std::nullopt;
  }
  SittingEvent event = std::move(m_events.front());
  m_events.pop_front();
  return event;
}

void KeySitting::ClearTyped() noexcept
{
  m_typed = Secret{};
  m_linesTaken = 0;
  Crypto::SecureWipeObject(m_line);
  m_lineBytes = 0;
}

void KeySitting::Forget() noexcept
{
  ClearTyped();
  m_key.reset();
  m_next.reset();
  m_nextCommitment.reset();
  m_signedName.reset();
  m_signed.clear();
  m_stage = SittingStage::None;
  m_work = Task::None;
  m_said = SittingSaid::Nothing;
  m_otherLine = 0;
  m_commitments.clear();
  m_toSign = {};
}

void KeySitting::GiveUp() noexcept
{
  Forget();
  m_events.emplace_back(SittingGivenUp{});
}

void KeySitting::Open(std::span<const Crypto::Hash256> _commitments) noexcept
{
  ClearTyped();
  m_key.reset();
  m_next.reset();
  m_work = Task::None;
  m_said = SittingSaid::Nothing;
  m_commitments.assign(_commitments.begin(), _commitments.end());
  m_stage = SittingStage::TypingKey;
}

void KeySitting::MakeNext() noexcept
{
  if (!m_key || m_stage != SittingStage::Holding || m_work != Task::None)
  {
    GiveUp();
    return;
  }
  if (m_nextCommitment)
  {
    m_events.emplace_back(SittingNextMade{.commitment = *m_nextCommitment});
    return;
  }
  Secret next;
  if (!m_port.FillRandom(next.Fill()))
  {
    GiveUp(); // the platform gave no randomness
    return;
  }
  m_next.emplace(std::move(next));
  ClearTyped();
  m_said = SittingSaid::Nothing;
  m_stage = SittingStage::WritingNext;
}

void KeySitting::Sign(const Crypto::Hash256& _name) noexcept
{
  if (m_signedName && *m_signedName == _name)
  {
    m_events.emplace_back(SittingSigned{.record = m_signed});
    return;
  }
  if (!m_key || m_stage != SittingStage::Holding || m_work != Task::None)
  {
    m_events.emplace_back(SittingSigned{});
    return;
  }
  m_toSign = _name;
  m_work = Task::Sign;
}

void KeySitting::OnText(char32_t _character) noexcept
{
  if (m_work != Task::None || (m_stage != SittingStage::TypingKey && m_stage != SittingStage::TypingNext) ||
      m_linesTaken == FALLBACK_LINE_COUNT)
  {
    return;
  }
  if (_character == U' ' || _character == U'-')
  {
    return; // the page sets the groups apart
  }
  if (!IsSign(_character) || m_lineBytes == SITTING_TYPED_SIGNS_MAX)
  {
    return;
  }
  m_line[m_lineBytes++] = static_cast<char>(_character);
  if (m_lineBytes < FALLBACK_LINE_SIGNS)
  {
    m_said = SittingSaid::Nothing;
  }
  else
  {
    // With twelve signs it is a line or it is not. With more it is none, and may be a recovery number.
    TakeLine();
  }
}

void KeySitting::TakeLine() noexcept
{
  std::array<std::uint8_t, FALLBACK_LINE_BYTES> bytes{};
  const Encoding::FallbackLineRead read = Encoding::ReadFallbackKeyLine(std::string_view(m_line.data(), m_lineBytes), m_linesTaken, bytes);
  switch (read.verdict)
  {
  case FallbackLineVerdict::Good:
    break;
  case FallbackLineVerdict::OtherLine:
    m_said = SittingSaid::OtherLine;
    m_otherLine = read.line;
    return;
  case FallbackLineVerdict::RecoveryNumber:
    m_said = SittingSaid::RecoveryNumber;
    return;
  case FallbackLineVerdict::NotALine:
  case FallbackLineVerdict::Slip:
    m_said = SittingSaid::Slip;
    return;
  }
  if (m_stage == SittingStage::TypingNext && (!m_next || !std::ranges::equal(bytes, LineOf(m_next->View(), m_linesTaken))))
  {
    // Whether it differs is told at once, and it gives nothing away: the key is on the paper beside the person.
    Crypto::SecureWipeObject(bytes);
    m_said = SittingSaid::NotAsShown;
    return;
  }
  std::ranges::copy(bytes, m_typed.Fill().subspan(m_linesTaken * FALLBACK_LINE_BYTES).begin());
  Crypto::SecureWipeObject(bytes);
  Crypto::SecureWipeObject(m_line);
  m_lineBytes = 0;
  ++m_linesTaken;
  if (m_linesTaken == FALLBACK_LINE_COUNT)
  {
    m_work = m_stage == SittingStage::TypingKey ? Task::CheckKey : Task::CommitNext;
  }
}

void KeySitting::OnKey(SittingKey _key) noexcept
{
  if (m_work != Task::None || m_stage == SittingStage::None)
  {
    return;
  }
  switch (_key)
  {
  case SittingKey::Back:
    if (m_stage != SittingStage::TypingKey && m_stage != SittingStage::TypingNext)
    {
      return;
    }
    m_said = SittingSaid::Nothing;
    if (m_lineBytes != 0)
    {
      m_line[--m_lineBytes] = 0;
    }
    else if (m_linesTaken != 0)
    {
      --m_linesTaken;
      std::ranges::fill(m_typed.Fill().subspan(m_linesTaken * FALLBACK_LINE_BYTES, FALLBACK_LINE_BYTES), std::uint8_t{0});
    }
    return;
  case SittingKey::Enter:
    if (m_stage == SittingStage::WritingNext)
    {
      ClearTyped();
      m_said = SittingSaid::Nothing;
      m_stage = SittingStage::TypingNext;
    }
    return;
  case SittingKey::Escape:
    if (m_stage == SittingStage::TypingNext)
    {
      ClearTyped();
      m_said = SittingSaid::Nothing;
      m_stage = SittingStage::WritingNext;
      return;
    }
    GiveUp();
    return;
  }
}

void KeySitting::Work() noexcept
{
  const Task work = std::exchange(m_work, Task::None);
  switch (work)
  {
  case Task::None:
    return;
  case Task::CheckKey:
    CheckKey();
    return;
  case Task::CommitNext:
    CommitNext();
    return;
  case Task::Sign:
    SignNow();
    return;
  }
}

Encoding::KeyGroup KeySitting::GroupOf(const Crypto::HashBasedSigningKey& _key) noexcept
{
  const Crypto::PublicKeyView view = _key.PublicKey();
  Encoding::KeyGroup group;
  group.keys.push_back({.algorithm = static_cast<std::uint32_t>(_key.Algorithm()), .bytes = {view.bytes.begin(), view.bytes.end()}});
  return group;
}

void KeySitting::CheckKey() noexcept
{
  const Crypto::HashBasedSigningKey key(m_typed.View());
  const Encoding::KeyGroup group = GroupOf(key);
  const auto name = Encoding::NameOf(group);
  if (!name || !std::ranges::contains(m_commitments, *name))
  {
    ClearTyped();
    m_said = SittingSaid::NotThisKey;
    return;
  }
  m_key.emplace(std::move(m_typed));
  ClearTyped();
  m_said = SittingSaid::Nothing;
  m_stage = SittingStage::Holding;
  m_events.emplace_back(SittingOpened{.group = group});
}

void KeySitting::CommitNext() noexcept
{
  // Every line was held against the key as it was taken, so what was typed is the next key.
  const Crypto::HashBasedSigningKey key(m_typed.View());
  const Encoding::KeyGroup group = GroupOf(key);
  const auto name = Encoding::NameOf(group);
  ClearTyped();
  m_next.reset();
  if (!name)
  {
    GiveUp();
    return;
  }
  m_nextCommitment = *name;
  m_stage = SittingStage::Holding;
  m_events.emplace_back(SittingNextMade{.commitment = *name});
}

void KeySitting::SignNow() noexcept
{
  std::vector<std::uint8_t> record;
  if (m_key)
  {
    const Crypto::HashBasedSigningKey key(m_key->View());
    const auto name = Encoding::NameOf(GroupOf(key));
    std::vector<std::uint8_t> signature(key.SignatureBytes());
    if (name && key.Sign(m_toSign, signature))
    {
      auto written = Encoding::WriteSignatureRecord(
        {.subject = m_toSign,
         .groups = {{.keyGroup = *name,
                     .signatures = {{.algorithm = static_cast<std::uint32_t>(key.Algorithm()), .bytes = std::move(signature)}}}}});
      if (written)
      {
        record = std::move(*written);
      }
    }
  }
  // Signed or not, the key was used for what it is for. It is typed again for anything more.
  m_key.reset();
  if (!record.empty())
  {
    m_signedName = m_toSign;
    m_signed = record;
  }
  m_events.emplace_back(SittingSigned{.record = std::move(record)});
}

ShownSitting KeySitting::Shown() const noexcept
{
  ShownSitting shown{
    .stage = m_stage, .linesTaken = m_linesTaken, .said = m_said, .otherLine = m_otherLine, .isWorking = m_work != Task::None};
  if (m_stage == SittingStage::WritingNext && m_next)
  {
    for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
    {
      Encoding::WriteFallbackKeyLine(LineOf(m_next->View(), line), line,
                                     std::span(shown.lines[line]).first<Encoding::FALLBACK_LINE_TEXT_BYTES>());
      shown.lineBytes[line] = static_cast<std::uint8_t>(Encoding::FALLBACK_LINE_TEXT_BYTES);
    }
  }
  else if ((m_stage == SittingStage::TypingKey || m_stage == SittingStage::TypingNext) && m_linesTaken != FALLBACK_LINE_COUNT)
  {
    // As it is written on paper: a space after every four signs.
    std::size_t at = 0;
    for (std::size_t sign = 0; sign != m_lineBytes; ++sign)
    {
      if (sign != 0 && sign % 4 == 0)
      {
        shown.lines[m_linesTaken][at++] = ' ';
      }
      shown.lines[m_linesTaken][at++] = m_line[sign];
    }
    shown.lineBytes[m_linesTaken] = static_cast<std::uint8_t>(at);
  }
  return shown;
}

} // namespace Neuron::ScreenCore
