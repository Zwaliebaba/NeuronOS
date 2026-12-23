// Encoding/PeerMessages.cpp
#include "pch.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerCall>& _call) noexcept
{
  _archive.Optional(_call.place, [&_archive](auto& _place) { Describe(_archive, _place); });
  _archive.Bytes(_call.call, 1, PEER_CALL_BYTES_MAX);
  _archive.Bytes(_call.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
  _archive.Bytes(_call.credentials, 1, CREDENTIALS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerSync>& _sync) noexcept
{
  _archive.U64(_sync.timeLeftNanoseconds);
  _archive.Require(_sync.timeLeftNanoseconds != 0, EncodingFault::TimeOutOfRange);
  _archive.Bytes(_sync.message, 1, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerCallAnswer>& _answer) noexcept
{
  _archive.Bytes(_answer.answer, 1, PEER_CALL_BYTES_MAX);
  _archive.Bytes(_answer.credentials, 1, CREDENTIALS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerSyncAnswer>& _answer) noexcept
{
  DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Bytes(_answer.message, 0, SYNC_BYTES_MAX);
  _archive.Require(_answer.outcome == PCode::Outcome::Done || _answer.message.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerKeyAsk>& _ask) noexcept
{
  DescribeName(_archive, _ask.object);
  DescribeName(_archive, _ask.epoch);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerKeyAnswer>& _answer) noexcept
{
  DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Bytes(_answer.grant, 0, KEY_GRANT_BYTES_MAX);
  _archive.Require((_answer.outcome == PCode::Outcome::Done) == !_answer.grant.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerAnswer>& _answer) noexcept
{
  DescribeChoice(_archive, _answer);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerRequest(const PeerRequest& _request) noexcept
{
  return WriteRecord(_request, PEER_MESSAGE_VERSION, PEER_MESSAGE_BYTES_MAX);
}

std::expected<PeerRequest, EncodingFault> ReadPeerRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<PeerRequest>(_bytes, PEER_MESSAGE_VERSION, PEER_MESSAGE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerAnswer(const PeerAnswer& _answer) noexcept
{
  return WriteRecord(_answer, PEER_MESSAGE_VERSION, PEER_MESSAGE_BYTES_MAX);
}

std::expected<PeerAnswer, EncodingFault> ReadPeerAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<PeerAnswer>(_bytes, PEER_MESSAGE_VERSION, PEER_MESSAGE_BYTES_MAX);
}

} // namespace Neuron::Encoding
