// Encoding/PeerMessages.cpp
#include "pch.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/BackupLayouts.h"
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

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingCommit>& _commit) noexcept
{
  _archive.U32(_commit.number);
  _archive.Require(_commit.number < PAIRING_NUMBER_END, EncodingFault::UnknownNumber);
  DescribeName(_archive, _commit.commitment);
}

template <class Archive> void DescribeRandom(Archive& _archive, typename Archive::template Field<PairingRandom>& _random) noexcept
{
  for (auto& octet : _random)
  {
    _archive.U8(octet);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingOpen>& _open) noexcept
{
  Describe(_archive, _open.signingKeys);
  Describe(_archive, _open.unwrappingKeys);
  DescribeRandom(_archive, _open.joinerRandom);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingFetch>& _fetch) noexcept
{
  _archive.U64(_fetch.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingChallenge>& _challenge) noexcept
{
  DescribeName(_archive, _challenge.identity);
  DescribeRandom(_archive, _challenge.approverRandom);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PairingOpened>& /*_opened*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PairingLog>& _log) noexcept
{
  _archive.Flag(_log.isAdded);
  _archive.List(_log.events, 0, PAIRING_EVENTS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
  _archive.Flag(_log.isLast);
  _archive.Require(_log.isAdded || (_log.events.empty() && !_log.isLast), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerKeyEvents>& _sent) noexcept
{
  _archive.List(_sent.events, 1, PAIRING_EVENTS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PeerKeyEventsTaken>& /*_taken*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerBackup>& _asked) noexcept
{
  _archive.Bytes(_asked.request, 1, PEER_BACKUP_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerBackupAnswer>& _answered) noexcept
{
  _archive.Bytes(_answered.answer, 1, PEER_BACKUP_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerAddresses>& _told) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_told.addresses, 1, PEER_ADDRESSES_MAX,
                [&_archive, &previous](auto& _one)
                {
                  DescribeName(_archive, _one.device);
                  _archive.Require(previous < _one.device, EncodingFault::NotInOrder);
                  previous = _one.device;
                  for (auto& octet : _one.address.ipv6)
                  {
                    _archive.U8(octet);
                  }
                  _archive.U16(_one.address.portNumber);
                  _archive.Require(_one.address.portNumber != 0, EncodingFault::Contradiction);
                });
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PeerAddressesTaken>& /*_taken*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerLocks>& _told) noexcept
{
  _archive.Bytes(_told.record, 1, PEER_LOCKS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PeerLocksTaken>& /*_taken*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PeerLocksNotTaken>& /*_taken*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerSuspension>& _told) noexcept
{
  Describe(_archive, _told.certificate);
  Describe(_archive, _told.suspension);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<PeerSuspensionTaken>& /*_taken*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntroductionCommit>& _commit) noexcept
{
  _archive.U32(_commit.number);
  _archive.Require(_commit.number < PAIRING_NUMBER_END, EncodingFault::UnknownNumber);
  DescribeName(_archive, _commit.commitment);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntroductionOpen>& _open) noexcept
{
  Describe(_archive, _open.signingKeys);
  DescribeName(_archive, _open.identity);
  _archive.Enumerated(_open.use);
  DescribeRandom(_archive, _open.deviceRandom);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntroductionChallenge>& _challenge) noexcept
{
  Describe(_archive, _challenge.nodeKeys);
  DescribeRandom(_archive, _challenge.nodeRandom);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<IntroductionOpened>& /*_opened*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideDo>& _asked) noexcept
{
  _archive.Bytes(_asked.question, 1, OUTSIDE_QUESTION_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideFind>& _asked) noexcept
{
  _archive.Bytes(_asked.question, 1, OUTSIDE_QUESTION_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideDone>& _answer) noexcept
{
  _archive.Bytes(_answer.statement, 1, OUTSIDE_STATEMENT_BYTES_MAX);
  _archive.Bytes(_answer.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideFound>& _answer) noexcept
{
  _archive.Bytes(_answer.statement, 1, OUTSIDE_STATEMENT_BYTES_MAX);
  _archive.Bytes(_answer.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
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
