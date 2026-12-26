// Encoding/PairingRequest.cpp
#include "pch.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

/// The code is below this, as BrokerCore/Pairing.h makes it.
inline constexpr std::uint32_t TYPED_CODE_END = 1'000'000;

template <> struct LastNumber<CodeVerdict>
{
  static constexpr CodeVerdict VALUE = CodeVerdict::Ended;
};

template <> struct LastNumber<KeysStanding>
{
  static constexpr KeysStanding VALUE = KeysStanding::Removed;
};

template <> struct LastNumber<JoinStage>
{
  static constexpr JoinStage VALUE = JoinStage::EndedTwoAnswered;
};

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskJoinState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskNewKeys>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JoinState>& _state) noexcept
{
  _archive.Enumerated(_state.stage);
  _archive.U32(_state.code);
  _archive.Require(_state.code < TYPED_CODE_END, EncodingFault::UnknownNumber);
  _archive.Require(_state.stage == JoinStage::CodeShown || _state.code == 0, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskOpenPairing>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskTypeCode>& _asked) noexcept
{
  _archive.U32(_asked.code);
  _archive.Require(_asked.code < TYPED_CODE_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskJoinNear>& _asked) noexcept
{
  _archive.U32(_asked.number);
  _archive.Require(_asked.number < PAIRING_NUMBER_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskJoin>& _asked) noexcept
{
  for (auto& octet : _asked.address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_asked.address.portNumber);
  _archive.Require(_asked.address.portNumber != 0, EncodingFault::Contradiction);
  _archive.U32(_asked.number);
  _archive.Require(_asked.number < PAIRING_NUMBER_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskConfirmJoin>& _asked) noexcept
{
  _archive.U32(_asked.confirmation);
  _archive.Require(_asked.confirmation < TYPED_CODE_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingIsOpen>& _open) noexcept
{
  _archive.U32(_open.number);
  _archive.Require(_open.number < PAIRING_NUMBER_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AdmittedKeys>& _keys) noexcept
{
  Describe(_archive, _keys.signingKeys);
  Describe(_archive, _keys.unwrappingKeys);
  _archive.U32(_keys.confirmation);
  _archive.Require(_keys.confirmation < TYPED_CODE_END, EncodingFault::UnknownNumber);
  _archive.Optional(_keys.device, [&_archive](auto& _device) { DescribeName(_archive, _device); });
  _archive.Enumerated(_keys.standing);
  _archive.Require((_keys.standing == KeysStanding::New) == !_keys.device.has_value(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CodeTyped>& _typed) noexcept
{
  _archive.Enumerated(_typed.verdict);
  _archive.Optional(_typed.admitted, [&_archive](auto& _keys) { Describe(_archive, _keys); });
  _archive.Require((_typed.verdict == CodeVerdict::Matches) == _typed.admitted.has_value(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<JoinBegun>& /*_begun*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<NewKeysMade>& /*_made*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JoinConfirmed>& _confirmed) noexcept
{
  _archive.Flag(_confirmed.isRight);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WritePairingRequest(const PairingRequest& _request) noexcept
{
  return WriteRecord(_request, PAIRING_REQUEST_VERSION, PAIRING_REQUEST_BYTES_MAX);
}

std::expected<PairingRequest, EncodingFault> ReadPairingRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<PairingRequest>(_bytes, PAIRING_REQUEST_VERSION, PAIRING_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WritePairingResult(const PairingResult& _result) noexcept
{
  return WriteRecord(_result, PAIRING_RESULT_VERSION, PAIRING_RESULT_BYTES_MAX);
}

std::expected<PairingResult, EncodingFault> ReadPairingResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<PairingResult>(_bytes, PAIRING_RESULT_VERSION, PAIRING_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
