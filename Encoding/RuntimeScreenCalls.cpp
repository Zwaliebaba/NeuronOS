// Encoding/RuntimeScreenCalls.cpp
#include "pch.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<ScreenLayer>
{
  static constexpr ScreenLayer VALUE = ScreenLayer::Request;
};
template <> struct LastNumber<ScreenButton>
{
  static constexpr ScreenButton VALUE = ScreenButton::Middle;
};

namespace
{

/// As the number with the same bits (two's complement).
template <class Archive> void DescribeSigned(Archive& _archive, typename Archive::template Field<std::int32_t>& _value) noexcept
{
  auto number = static_cast<std::uint32_t>(_value);
  _archive.U32(number);
  if constexpr (Archive::IS_READER)
  {
    _value = static_cast<std::int32_t>(number);
  }
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AppPicture>& _app) noexcept
{
  DescribeRecordBytes(_archive, _app.list, SHOWN_LIST_BYTES_MAX);
  _archive.U32(_app.frameItem);
  _archive.Require(_app.frameItem != 0, EncodingFault::Contradiction);
  _archive.Bytes(_app.name, 1, SHOWN_NAME_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RequestPicture>& _request) noexcept
{
  DescribeRecordBytes(_archive, _request.list, SHOWN_LIST_BYTES_MAX);
  _archive.U64(_request.question);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ShowPicture>& _show) noexcept
{
  _archive.U64(_show.number);
  _archive.Require(_show.number != 0, EncodingFault::Contradiction);
  DescribeRecordBytes(_archive, _show.workspace, SHOWN_LIST_BYTES_MAX);
  _archive.Optional(_show.app, [&_archive](auto& _app) { Describe(_archive, _app); });
  _archive.Optional(_show.request, [&_archive](auto& _request) { Describe(_archive, _request); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PictureShown>& _shown) noexcept
{
  _archive.Flag(_shown.isAppLeftOut);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ScreenPlace>& _place) noexcept
{
  _archive.Enumerated(_place.layer);
  _archive.U32(_place.item);
  _archive.Optional(_place.textOffset, [&_archive](auto& _offset) { _archive.U32(_offset); });
  _archive.Require((_place.layer == ScreenLayer::None) == (_place.item == 0), EncodingFault::Contradiction);
  _archive.Require(_place.item != 0 || !_place.textOffset, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SurfaceChanged>& _surface) noexcept
{
  _archive.U32(_surface.widthSteps);
  _archive.U32(_surface.heightSteps);
  _archive.Flag(_surface.isVisible);
  _archive.Flag(_surface.isFocused);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyPressed>& _key) noexcept
{
  _archive.U8(_key.key);
  _archive.Require(_key.key != 0, EncodingFault::UnknownNumber);
  _archive.Flag(_key.hasShift);
  _archive.Flag(_key.hasControl);
  _archive.Flag(_key.hasAlternate);
  _archive.Flag(_key.isRepeated);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TextTyped>& _typed) noexcept
{
  _archive.Bytes(_typed.text, 1, TYPED_TEXT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PointerPressed>& _pressed) noexcept
{
  Describe(_archive, _pressed.place);
  _archive.Enumerated(_pressed.button);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PointerReleased>& _released) noexcept
{
  Describe(_archive, _released.place);
  _archive.Enumerated(_released.button);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PointerMoved>& _moved) noexcept
{
  Describe(_archive, _moved.place);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Scrolled>& _scrolled) noexcept
{
  Describe(_archive, _scrolled.place);
  DescribeSigned(_archive, _scrolled.rightSteps);
  DescribeSigned(_archive, _scrolled.downSteps);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TakeInput>& _input) noexcept
{
  _archive.U64(_input.picture);
  _archive.Flag(_input.isQuestionReadable);
  _archive.Require(_input.picture != 0 || !_input.isQuestionReadable, EncodingFault::Contradiction);
  DescribeChoice(_archive, _input.input);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskFallbackKey>& _ask) noexcept
{
  _archive.List(_ask.commitments, 1, ASKED_COMMITMENTS_MAX, [&_archive](auto& _commitment) { _archive.Hash(_commitment); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskFallbackSignature>& _ask) noexcept
{
  _archive.Hash(_ask.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FallbackKeyOpened>& _opened) noexcept
{
  _archive.U32(_opened.algorithm);
  _archive.Require(_opened.algorithm != 0, EncodingFault::UnknownNumber);
  _archive.Bytes(_opened.publicKey, 1, FALLBACK_PUBLIC_KEY_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NextFallbackKeyMade>& _made) noexcept
{
  _archive.Hash(_made.commitment);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FallbackKeySigned>& _signed) noexcept
{
  _archive.Bytes(_signed.record, 0, FALLBACK_SIGNED_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToScreen(const RuntimeToScreen& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<RuntimeToScreen, EncodingFault> ReadRuntimeToScreen(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<RuntimeToScreen>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToScreenAnswer(const RuntimeToScreenAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<RuntimeToScreenAnswer, EncodingFault> ReadRuntimeToScreenAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<RuntimeToScreenAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteScreenToRuntime(const ScreenToRuntime& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<ScreenToRuntime, EncodingFault> ReadScreenToRuntime(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<ScreenToRuntime>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteScreenToRuntimeAnswer(const ScreenToRuntimeAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<ScreenToRuntimeAnswer, EncodingFault> ReadScreenToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<ScreenToRuntimeAnswer>(_bytes);
}

} // namespace Neuron::Encoding
