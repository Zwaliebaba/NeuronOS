// ScreenCore/KeySitting.h
//
// One sitting with the fallback key (ADR-158, ADR-078): the screen's process takes the key that the person wrote down,
// makes the next one for them to write down and has it typed back, and makes the one signature. Nothing of either key
// leaves this object: what leaves is the group of the key that was typed, the commitment to the next key, and a signature.
//
// It draws nothing and sends nothing. The program hands it what the person types while a sitting is up, shows what it
// says is to be seen, and passes on what it has to say.
//
// Making a key and signing each take about a second, and many in a build that is not optimized. So they are not done
// where they are asked for: the program first shows that the screen is at work, and then calls Work.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/FallbackKeyText.h"
#include "Encoding/Keys.h"
#include "Platform/Port.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::ScreenCore
{

enum class SittingStage : std::uint8_t
{
  /// Nothing is asked and nothing is held.
  None = 0,
  /// The person types the key that the identity committed to.
  TypingKey = 1,
  /// That key is held, and the runtime has not asked for more.
  Holding = 2,
  /// The next key is shown to be written down.
  WritingNext = 3,
  /// The next key is typed back, and not shown.
  TypingNext = 4,
};

/// What the page says about what was last typed.
enum class SittingSaid : std::uint8_t
{
  Nothing = 0,
  /// A sign of the line is wrong, or two.
  Slip = 1,
  /// It is another of the eight lines: ShownSitting::otherLine.
  OtherLine = 2,
  /// It is a recovery number, which is no part of a fallback key.
  RecoveryNumber = 3,
  /// Eight good lines that are not the fallback key of this identity. All of them are taken away.
  NotThisKey = 4,
  /// A good line, but not the one that was shown: what is on paper is not the next key.
  NotAsShown = 5,
};

enum class SittingKey : std::uint8_t
{
  /// Takes the last sign away, or goes back to the line before, which is typed anew.
  Back = 1,
  /// "I wrote it down", while the next key is shown.
  Enter = 2,
  /// Gives the sitting up. While the next key is typed back, shows it again.
  Escape = 3,
};

/// A person who takes the wrong paper types on: a recovery number has up to 25 signs, and is told by its name only
/// when all of it is there.
inline constexpr std::size_t SITTING_TYPED_SIGNS_MAX = 25;
/// Those signs with a space after every four.
inline constexpr std::size_t SITTING_LINE_TEXT_BYTES = 32;

/// R8: a public aggregate, so plain fields.
struct ShownSitting
{
  SittingStage stage = SittingStage::None;
  /// The lines as they are to be seen: all eight while the next key is shown, and otherwise only the one that is being
  /// typed. A line that was taken is not shown again.
  std::array<std::array<char, SITTING_LINE_TEXT_BYTES>, Encoding::FALLBACK_LINE_COUNT> lines{};
  std::array<std::uint8_t, Encoding::FALLBACK_LINE_COUNT> lineBytes{}; // how much of each is text
  /// How many lines were taken, which is also the line that is being typed.
  std::size_t linesTaken = 0;
  SittingSaid said = SittingSaid::Nothing;
  std::size_t otherLine = 0;
  /// A key is being made or a signature: nothing is taken from the person until Work was called.
  bool isWorking = false;
};

/// The key that was typed is the one committed to, and this is its group.
struct SittingOpened
{
  Encoding::KeyGroup group;
};
/// The next key was written down and typed back, and this commits to it.
struct SittingNextMade
{
  Crypto::Hash256 commitment{};
};
/// The bytes of a SignatureRecord with the fallback key's signature alone. Empty: nothing was signed.
struct SittingSigned
{
  std::vector<std::uint8_t> record;
};
/// The person gave up, or the sitting could not go on. Everything is forgotten.
struct SittingGivenUp
{
};

using SittingEvent = std::variant<SittingOpened, SittingNextMade, SittingSigned, SittingGivenUp>;

class KeySitting
{
public:
  /// The port outlives the sitting. It is asked for randomness and for nothing else.
  explicit KeySitting(Platform::Port& _port) noexcept;
  ~KeySitting();

  KeySitting(const KeySitting&) = delete;
  KeySitting& operator=(const KeySitting&) = delete;

  // ── What the runtime asks ──

  /// Asks the person for a key that one of `_commitments` commits to. A key that was held is forgotten first. The next
  /// key of this sitting, once it was typed back, and the signature that was made stay as they are.
  void Open(std::span<const Crypto::Hash256> _commitments) noexcept;
  /// Has the next key made, written down and typed back. Asked again in the same sitting, it is the same key and the
  /// answer comes at once. Without an opened key it is given up.
  void MakeNext() noexcept;
  /// Signs `_name` with the opened key and forgets the key. Asked again for the same name, the same signature comes
  /// without a key. For another name, or without a key, nothing is signed.
  void Sign(const Crypto::Hash256& _name) noexcept;
  /// Forgets everything, and says nothing of it.
  void Forget() noexcept;

  // ── What the person does ──

  /// Whether the sitting has a page to show: the person types or writes, or the screen is at work. While a key is only
  /// held, the window is the runtime's again.
  [[nodiscard]] bool IsUp() const noexcept;
  /// Whether anything of a sitting is here at all.
  [[nodiscard]] bool HoldsAnything() const noexcept;
  void OnText(char32_t _character) noexcept;
  void OnKey(SittingKey _key) noexcept;

  // ── For the program ──

  [[nodiscard]] ShownSitting Shown() const noexcept;
  [[nodiscard]] bool HasWork() const noexcept;
  void Work() noexcept;
  [[nodiscard]] std::optional<SittingEvent> NextEvent() noexcept;

private:
  using Secret = Crypto::SecretBytes<Encoding::FALLBACK_KEY_BYTES>;
  using Line = std::array<char, Encoding::FALLBACK_LINE_TYPED_BYTES_MAX>;

  enum class Task : std::uint8_t
  {
    None = 0,
    CheckKey = 1,
    CommitNext = 2,
    Sign = 3
  };

  void TakeLine() noexcept;
  void ClearTyped() noexcept;
  void CheckKey() noexcept;
  void CommitNext() noexcept;
  void SignNow() noexcept;
  void GiveUp() noexcept;
  [[nodiscard]] static Encoding::KeyGroup GroupOf(const Crypto::HashBasedSigningKey& _key) noexcept;

  Platform::Port& m_port;
  SittingStage m_stage = SittingStage::None;
  Task m_work = Task::None;
  SittingSaid m_said = SittingSaid::Nothing;
  std::size_t m_otherLine = 0;
  std::vector<Crypto::Hash256> m_commitments;

  Secret m_typed; // the lines that were taken so far
  std::size_t m_linesTaken = 0;
  Line m_line{}; // the line that is being typed
  std::size_t m_lineBytes = 0;

  std::optional<Secret> m_key;                     // the fallback key, from when it was opened until it has signed
  std::optional<Secret> m_next;                    // the next key, until it was typed back
  std::optional<Crypto::Hash256> m_nextCommitment; // once it was typed back
  Crypto::Hash256 m_toSign{};
  std::optional<Crypto::Hash256> m_signedName;
  std::vector<std::uint8_t> m_signed; // the record over m_signedName
  std::deque<SittingEvent> m_events;
};

} // namespace Neuron::ScreenCore
