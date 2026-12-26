// Encoding/RuntimeScreenCalls.h
//
// The calls between the runtime and the screen (ADR-106, ADR-111). The runtime says what is to be seen, as lists of
// Drawing/DrawList.h, and the screen draws them, shows them and says what the person did there.
//
// There are three layers, and the screen knows which is whose: the workspace, one app in the frame the workspace has for
// it, and a question of NeuronCore's own over everything. What tells them apart to the person is not in any list. The
// screen draws it itself, where no list reaches (ADR-107).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// As much as Drawing::LIST_BYTES_MAX, which this can't name.
inline constexpr std::size_t SHOWN_LIST_BYTES_MAX = std::size_t{1} << 20u;
inline constexpr std::size_t SHOWN_NAME_BYTES_MAX = 256;
/// What one key or one paste types at a time.
inline constexpr std::size_t TYPED_TEXT_BYTES_MAX = 4096;

// ── The runtime asks the screen ──

/// What an app shows, and where: inside the box of this item of the workspace's list, and nowhere else.
struct AppPicture
{
  std::vector<std::uint8_t> list;
  std::uint32_t frameItem = 0;
  std::vector<std::uint8_t> name; // in UTF-8, for the band: whose picture it is

  bool operator==(const AppPicture&) const = default;
};

/// A question of NeuronCore's own.
struct RequestPicture
{
  std::vector<std::uint8_t> list;
  /// Another number for another question. A picture that asks the same again, with another button in focus, keeps it. The
  /// screen starts to count from the first picture with a number how long the question has been there to read.
  std::uint64_t question = 0;

  bool operator==(const RequestPicture&) const = default;
};

/// Everything there is to see from now on. What was shown before and is not in here is gone.
struct ShowPicture
{
  std::uint64_t number = 0; // rising, and never zero
  std::vector<std::uint8_t> workspace;
  std::optional<AppPicture> app;
  std::optional<RequestPicture> request;

  bool operator==(const ShowPicture&) const = default;
};

// The fallback key (ADR-158). The person types it into the screen's process and nowhere else, so the runtime asks for
// what is done with it and never for the key. Each of these is taken at once, with SittingHeard, and what came of it is
// said later, by the screen, when the person has typed.

/// One for the inception and one for each switch, as Encoding::FALLBACK_COMMITMENTS_MAX.
inline constexpr std::size_t ASKED_COMMITMENTS_MAX = 16;

/// Asks the person for a fallback key that the identity committed to: one that one of these commits to. A sitting that
/// was up is given up first.
struct AskFallbackKey
{
  std::vector<Crypto::Hash256> commitments;

  bool operator==(const AskFallbackKey&) const = default;
};
/// Has the next fallback key made, written down and typed back. In one sitting it is always the same key.
struct AskNextFallbackKey
{
  bool operator==(const AskNextFallbackKey&) const = default;
};
/// Has the opened key sign this name, once. The same name again gives the same signature without a key.
struct AskFallbackSignature
{
  Crypto::Hash256 name{};

  bool operator==(const AskFallbackSignature&) const = default;
};
/// The sitting is over. Nothing is said of it.
struct ForgetFallbackKey
{
  bool operator==(const ForgetFallbackKey&) const = default;
};

using RuntimeToScreen = std::variant<ShowPicture, AskFallbackKey, AskNextFallbackKey, AskFallbackSignature, ForgetFallbackKey>;

/// The picture is the one that input is said of from now on. An app's list that breaks a rule is left out, and the rest is
/// shown. When it is NeuronCore's own that does, nothing changes and the call is *Rejected* with PictureRefused.
struct PictureShown
{
  bool isAppLeftOut = false;

  bool operator==(const PictureShown&) const = default;
};

/// What was asked about the fallback key was heard. It says nothing of what comes of it.
struct SittingHeard
{
  bool operator==(const SittingHeard&) const = default;
};

using RuntimeToScreenAnswer = ServiceAnswer<std::variant<PictureShown, SittingHeard>>;

// ── The screen asks the runtime ──

enum class ScreenLayer : std::uint8_t
{
  None = 1, // the band, or beside everything
  Workspace = 2,
  App = 3,
  Request = 4
};

/// What the pointer is on. While a question is up, only the question is ever there.
struct ScreenPlace
{
  ScreenLayer layer = ScreenLayer::None;
  std::uint32_t item = 0; // in the list of that layer; zero where the layer is None
  /// Where in the item's first text, in bytes, if it has one.
  std::optional<std::uint32_t> textOffset;

  bool operator==(const ScreenPlace&) const = default;
};

/// The room below the band, in steps of 1/64 of a 1/96 inch, whatever the display's resolution is.
struct SurfaceChanged
{
  std::uint32_t widthSteps = 0;
  std::uint32_t heightSteps = 0;
  bool isVisible = false;
  bool isFocused = false; // the person's keys go to this window

  bool operator==(const SurfaceChanged&) const = default;
};

struct KeyPressed
{
  std::uint8_t key = 0; // a Platform::Key
  bool hasShift = false;
  bool hasControl = false;
  bool hasAlternate = false;
  bool isRepeated = false; // it is held down, and was not pressed anew

  bool operator==(const KeyPressed&) const = default;
};

struct TextTyped
{
  std::vector<std::uint8_t> text; // in UTF-8, as the port gave it

  bool operator==(const TextTyped&) const = default;
};

enum class ScreenButton : std::uint8_t
{
  Primary = 1,
  Secondary = 2,
  Middle = 3
};

struct PointerPressed
{
  ScreenPlace place;
  ScreenButton button = ScreenButton::Primary;

  bool operator==(const PointerPressed&) const = default;
};
struct PointerReleased
{
  ScreenPlace place;
  ScreenButton button = ScreenButton::Primary;

  bool operator==(const PointerReleased&) const = default;
};
/// Said when the pointer comes to another place, and not for each pixel.
struct PointerMoved
{
  ScreenPlace place;

  bool operator==(const PointerMoved&) const = default;
};

/// How far a wheel or a finger moves what is seen, in the steps of SurfaceChanged: down and to the right are positive.
struct Scrolled
{
  ScreenPlace place;
  std::int32_t rightSteps = 0;
  std::int32_t downSteps = 0;

  bool operator==(const Scrolled&) const = default;
};

/// What was held down does not count and is not released: the window lost the person's attention, or input was lost.
struct PressesLost
{
  bool operator==(const PressesLost&) const = default;
};

using ScreenInput =
  std::variant<SurfaceChanged, KeyPressed, TextTyped, PointerPressed, PointerReleased, PointerMoved, Scrolled, PressesLost>;

/// One thing the person did, in the order they did it.
struct TakeInput
{
  std::uint64_t picture = 0; // that they had before them; zero before the first
  /// Whether that picture has a question, all of it can be read, nothing of it is cut off or outside the window, and it
  /// has been so for QUESTION_NANOSECONDS_MIN. An answer that is given while this is false counts for nothing.
  bool isQuestionReadable = false;
  ScreenInput input;

  bool operator==(const TakeInput&) const = default;
};

/// How long a question is on the screen before it can be answered, so that a press that was meant for what was there
/// before does not answer it.
inline constexpr std::uint64_t QUESTION_NANOSECONDS_MIN = 700'000'000;

inline constexpr std::size_t FALLBACK_PUBLIC_KEY_BYTES_MAX = 64;
/// A record with one signature of the fallback key's scheme, which has 7,856 bytes.
inline constexpr std::size_t FALLBACK_SIGNED_BYTES_MAX = 16384;

/// The key that the person typed is the one that was asked for, and this is its public half.
struct FallbackKeyOpened
{
  std::uint32_t algorithm = 0;
  std::vector<std::uint8_t> publicKey;

  bool operator==(const FallbackKeyOpened&) const = default;
};
/// The next key was written down and typed back, and this commits to it.
struct NextFallbackKeyMade
{
  Crypto::Hash256 commitment{};

  bool operator==(const NextFallbackKeyMade&) const = default;
};
/// The bytes of a SignatureRecord with the fallback key's signature alone. Empty: nothing was signed.
struct FallbackKeySigned
{
  std::vector<std::uint8_t> record;

  bool operator==(const FallbackKeySigned&) const = default;
};
/// The person gave the sitting up, or it could not go on. The screen has forgotten everything.
struct FallbackKeyGivenUp
{
  bool operator==(const FallbackKeyGivenUp&) const = default;
};

using ScreenToRuntime = std::variant<TakeInput, FallbackKeyOpened, NextFallbackKeyMade, FallbackKeySigned, FallbackKeyGivenUp>;

struct InputTaken
{
  bool operator==(const InputTaken&) const = default;
};

using ScreenToRuntimeAnswer = ServiceAnswer<std::variant<InputTaken>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToScreen(const RuntimeToScreen& _request) noexcept;
[[nodiscard]] std::expected<RuntimeToScreen, EncodingFault> ReadRuntimeToScreen(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteRuntimeToScreenAnswer(const RuntimeToScreenAnswer& _answer) noexcept;
[[nodiscard]] std::expected<RuntimeToScreenAnswer, EncodingFault> ReadRuntimeToScreenAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteScreenToRuntime(const ScreenToRuntime& _request) noexcept;
[[nodiscard]] std::expected<ScreenToRuntime, EncodingFault> ReadScreenToRuntime(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteScreenToRuntimeAnswer(const ScreenToRuntimeAnswer& _answer) noexcept;
[[nodiscard]] std::expected<ScreenToRuntimeAnswer, EncodingFault> ReadScreenToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
