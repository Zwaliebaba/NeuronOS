// Encoding/BackupDesk.cpp
#include "pch.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupLayouts.h"
#include "Encoding/BackupRecords.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskServeMachine>& _asked) noexcept
{
  Describe(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskStopServing>& _asked) noexcept
{
  DescribeName(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskServed>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<ServingChanged>& /*_changed*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedListed>& _listed) noexcept
{
  Describe(_archive, _listed.nodeKeys);
  Describe(_archive, _listed.served);
  _archive.List(_listed.usedBytes, 0, SERVED_MACHINES_MAX, [&_archive](auto& _bytes) { _archive.U64(_bytes); });
  _archive.Require(_listed.usedBytes.empty() || _listed.usedBytes.size() == _listed.served.machines.size(), EncodingFault::Contradiction);
}

template <> struct LastNumber<BackupStanding>
{
  static constexpr BackupStanding VALUE = BackupStanding::Failed;
};

template <> struct LastNumber<BackupTrouble>
{
  static constexpr BackupTrouble VALUE = BackupTrouble::NotYourNode;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskNameNode>& _asked) noexcept
{
  Describe(_archive, _asked.node);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskForgetNode>& _asked) noexcept
{
  DescribeName(_archive, _asked.node);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskBackupState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskBackUpNow>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<NodesChanged>& /*_changed*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<BackupBegun>& /*_begun*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupState>& _state) noexcept
{
  DescribeName(_archive, _state.identity);
  DescribeNamedNodes(_archive, _state.nodes);
  _archive.Enumerated(_state.standing);
  _archive.Enumerated(_state.trouble);
  _archive.U64(_state.doneGeneration);
  _archive.U64(_state.doneAtNanoseconds);
  _archive.Require((_state.doneGeneration == 0) == (_state.doneAtNanoseconds == 0), EncodingFault::Contradiction);
  _archive.U32(_state.lockedRootKeyCount);
  _archive.Require(_state.lockedRootKeyCount <= RECOVERY_KEY_LOCKS_MAX, EncodingFault::CountOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupBook>& _book) noexcept
{
  DescribeNamedNodes(_archive, _book.nodes);
  _archive.U64(_book.generation);
  _archive.Optional(_book.lastManifest, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.Require((_book.generation == 0) == !_book.lastManifest.has_value(), EncodingFault::Contradiction);
  _archive.U64(_book.doneGeneration);
  _archive.U64(_book.doneAtNanoseconds);
  _archive.Require(_book.doneGeneration <= _book.generation && (_book.doneGeneration == 0) == (_book.doneAtNanoseconds == 0),
                   EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupBook(const BackupBook& _book) noexcept
{
  return WriteRecord(_book, BACKUP_BOOK_VERSION, BACKUP_BOOK_BYTES_MAX);
}

std::expected<BackupBook, EncodingFault> ReadBackupBook(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupBook>(_bytes, BACKUP_BOOK_VERSION, BACKUP_BOOK_BYTES_MAX);
}

template <> struct LastNumber<BackupVerdict>
{
  static constexpr BackupVerdict VALUE = BackupVerdict::Unknown;
};

template <> struct LastNumber<RecoveryStage>
{
  static constexpr RecoveryStage VALUE = RecoveryStage::FindingNodes;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryNode>& _node) noexcept
{
  Describe(_archive, _node.node);
  Describe(_archive, _node.permit);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryNote>& _note) noexcept
{
  Describe(_archive, _note.backup);
  _archive.Optional(_note.checkpoint, [&_archive](auto& _node) { Describe(_archive, _node); });
  _archive.Require(_note.backup.node.role == NodeRole::Backup && (!_note.checkpoint || _note.checkpoint->node.role == NodeRole::Checkpoint),
                   EncodingFault::Contradiction);
  _archive.Enumerated(_note.verdict);
  _archive.Flag(_note.isReadOnly);
  // Only a backup that was verified, or the person, ends the reading alone; nothing is verified before it was read.
  _archive.Require(_note.verdict != BackupVerdict::NotYet || _note.isReadOnly, EncodingFault::Contradiction);
  Crypto::Hash256 previous{};
  std::uint64_t number = 0;
  std::size_t count = 0;
  _archive.List(_note.locks, 0, RESTORED_LOCK_RECORDS_MAX,
                [&_archive, &previous, &number, &count](auto& _locks)
                {
                  DescribeName(_archive, _locks.device);
                  _archive.U64(_locks.number);
                  _archive.Bytes(_locks.record, 1, RECOVERY_KEY_LOCKS_BYTES_MAX);
                  _archive.Require(_locks.number != 0 && !(_locks.device < previous), EncodingFault::NotInOrder);
                  const bool isSameDevice = _locks.device == previous;
                  count = isSameDevice ? count + 1 : 1;
                  _archive.Require(!isSameDevice || _locks.number == number, EncodingFault::Contradiction);
                  _archive.Require(count <= BACKUP_LOCK_RECORDS_MAX, EncodingFault::SizeOutOfRange);
                  previous = _locks.device;
                  number = _locks.number;
                });
  // Locks come with the verdict, and never before it.
  _archive.Require(_note.verdict != BackupVerdict::NotYet || (_note.locks.empty() && !_note.areLocksCut), EncodingFault::Contradiction);
  _archive.Flag(_note.areLocksCut);
  _archive.U32(_note.withoutContentCount);
  _archive.Require(_note.withoutContentCount <= RESTORED_WITHOUT_CONTENT_MAX, EncodingFault::SizeOutOfRange);
  _archive.Require(_note.verdict != BackupVerdict::NotYet || _note.withoutContentCount == 0, EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRecoveryNote(const RecoveryNote& _note) noexcept
{
  return WriteRecord(_note, RECOVERY_NOTE_VERSION, RECOVERY_NOTE_BYTES_MAX);
}

std::expected<RecoveryNote, EncodingFault> ReadRecoveryNote(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RecoveryNote>(_bytes, RECOVERY_NOTE_VERSION, RECOVERY_NOTE_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SoughtNode>& _node) noexcept
{
  for (auto& octet : _node.address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_node.address.portNumber);
  _archive.Require(_node.address.portNumber != 0, EncodingFault::Contradiction);
  for (auto& byte : _node.number.bytes)
  {
    _archive.U8(byte);
  }
  _archive.Require((_node.number.bytes.back() & 1U) == 0, EncodingFault::Contradiction); // it has 95 bits
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskBeginRecovery>& _asked) noexcept
{
  for (auto& byte : _asked.identity.bytes)
  {
    _archive.U8(byte);
  }
  Describe(_archive, _asked.backup);
  _archive.Optional(_asked.checkpoint, [&_archive](auto& _node) { Describe(_archive, _node); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskReadBackup>& _asked) noexcept
{
  _archive.List(_asked.permits, 1, RECOVERY_PERMITS_MAX, [&_archive](auto& _permit) { Describe(_archive, _permit); });
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskRecoveryState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskRecover>& _asked) noexcept
{
  Describe(_archive, _asked.addDevice);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskContinueFromBackup>& /*_asked*/) noexcept
{
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryBegun>& _begun) noexcept
{
  _archive.List(_begun.permits, 0, RECOVERY_PERMITS_MAX,
                [&_archive](auto& _permit) { DescribeRecordBytes(_archive, _permit, BACKUP_PERMIT_BYTES_MAX); });
  _archive.List(_begun.rootKeys, 0, RECOVERY_PERMITS_MAX * RECOVERY_ROOT_KEYS_MAX, [&_archive](auto& _key) { Describe(_archive, _key); });
  _archive.Require(!_begun.permits.empty() || _begun.rootKeys.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryState>& _state) noexcept
{
  _archive.Enumerated(_state.stage);
  _archive.Enumerated(_state.trouble);
  _archive.Enumerated(_state.verdict);
  _archive.Flag(_state.isReadOnly);
  _archive.Bytes(_state.addDevice, 0, KEY_EVENT_BYTES_MAX);
  _archive.Require(_state.addDevice.empty() == (_state.stage != RecoveryStage::AwaitingSignature), EncodingFault::Contradiction);
  Crypto::Hash256 previous{};
  _archive.List(_state.devices, 0, RECOVERY_DEVICES_MAX,
                [&_archive, &previous](auto& _device)
                {
                  DescribeName(_archive, _device.device);
                  _archive.U64(_device.generation);
                  _archive.U64(_device.takenAtNanoseconds);
                  _archive.Flag(_device.isProven);
                  _archive.U32(_device.lockRecordCount);
                  _archive.Require(_device.lockRecordCount <= BACKUP_LOCK_RECORDS_MAX, EncodingFault::SizeOutOfRange);
                  _archive.Require(previous < _device.device, EncodingFault::NotInOrder);
                  previous = _device.device;
                });
  DescribeNames(_archive, _state.toRemove, 0, RECOVERY_DEVICES_MAX);
  DescribeNames(_archive, _state.suspended, 0, RECOVERY_DEVICES_MAX);
  _archive.U32(_state.lockRecordCount);
  _archive.Require(_state.lockRecordCount <= RESTORED_LOCK_RECORDS_MAX, EncodingFault::SizeOutOfRange);
  _archive.Flag(_state.areLocksCut);
  _archive.U32(_state.withoutContentCount);
  _archive.Require(_state.withoutContentCount <= RESTORED_WITHOUT_CONTENT_MAX, EncodingFault::SizeOutOfRange);
  _archive.Optional(_state.troubleAt, [&_archive](auto& _role) { _archive.Enumerated(_role); });
  _archive.Require(!_state.troubleAt || _state.stage == RecoveryStage::Failed, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskRecoveryKeyState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskUnlockRecoveryKey>& _asked) noexcept
{
  DescribeName(_archive, _asked.rootKey);
  _archive.Enumerated(_asked.kind);
  _archive.Bytes(_asked.secret, LOCK_SECRET_BYTES, LOCK_SECRET_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskLockRecoveryKey>& _asked) noexcept
{
  DescribeName(_archive, _asked.rootKey);
  _archive.Enumerated(_asked.kind);
  DescribeName(_archive, _asked.salt);
  _archive.Bytes(_asked.secret, LOCK_SECRET_BYTES, LOCK_SECRET_BYTES);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskForgetRecoveryKey>& /*_asked*/) noexcept
{
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryKeyState>& _state) noexcept
{
  _archive.Flag(_state.isOpen);
  _archive.List(_state.locks, 0, SHOWN_LOCKS_MAX,
                [&_archive](auto& _lock)
                {
                  DescribeName(_archive, _lock.rootKey);
                  _archive.Enumerated(_lock.kind);
                  DescribeName(_archive, _lock.salt);
                  _archive.Flag(_lock.isOfRootKey);
                  _archive.Optional(_lock.ofDevice, [&_archive](auto& _device) { DescribeName(_archive, _device); });
                });
  _archive.Flag(_state.areEpochsCounted);
  _archive.Flag(_state.isLookingAtEpochs);
  _archive.U64(_state.epochsLeftCount);
  _archive.List(_state.epochsLeft, 0, EPOCHS_LEFT_SHOWN_MAX,
                [&_archive](auto& _left)
                {
                  DescribeName(_archive, _left.object);
                  DescribeName(_archive, _left.epoch);
                });
  _archive.Require(_state.epochsLeft.size() <= _state.epochsLeftCount && (_state.areEpochsCounted || _state.epochsLeftCount == 0),
                   EncodingFault::Contradiction);
}

template <> struct LastNumber<IntroductionVerdict>
{
  static constexpr IntroductionVerdict VALUE = IntroductionVerdict::Ended;
};

template <> struct LastNumber<HoldingWord>
{
  static constexpr HoldingWord VALUE = HoldingWord::DoesNotName;
};

template <> struct LastNumber<NodeAskStage>
{
  static constexpr NodeAskStage VALUE = NodeAskStage::Ended;
};

template <> struct LastNumber<NodeConfirmation>
{
  static constexpr NodeConfirmation VALUE = NodeConfirmation::Ended;
};

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskOpenIntroduction>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskTypeIntroductionCode>& _asked) noexcept
{
  _archive.U32(_asked.code);
  _archive.Require(_asked.code < INTRODUCTION_CODE_END, EncodingFault::UnknownNumber);
  _archive.Optional(_asked.roomBytes, [&_archive](auto& _room) { _archive.U64(_room); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskIntroduceNode>& _asked) noexcept
{
  for (auto& octet : _asked.address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_asked.address.portNumber);
  _archive.Require(_asked.address.portNumber != 0, EncodingFault::Contradiction);
  _archive.U32(_asked.number);
  _archive.Require(_asked.number < INTRODUCTION_NUMBER_END, EncodingFault::UnknownNumber);
  _archive.Enumerated(_asked.use);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskStopRecovery>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskConfirmNode>& _asked) noexcept
{
  _archive.U32(_asked.confirmation);
  _archive.Require(_asked.confirmation < INTRODUCTION_CODE_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntroductionIsOpen>& _open) noexcept
{
  _archive.U32(_open.number);
  _archive.Require(_open.number < INTRODUCTION_NUMBER_END, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntroductionCodeTyped>& _typed) noexcept
{
  _archive.Enumerated(_typed.verdict);
  _archive.Optional(_typed.asked,
                    [&_archive](auto& _device)
                    {
                      Describe(_archive, _device.keys);
                      DescribeName(_archive, _device.identity);
                      _archive.Enumerated(_device.use);
                      DescribeNames(_archive, _device.sameIdentity, 0, SERVED_MACHINES_MAX);
                      _archive.Enumerated(_device.logSays);
                    });
  _archive.Optional(_typed.confirmation,
                    [&_archive](auto& _number)
                    {
                      _archive.U32(_number);
                      _archive.Require(_number < INTRODUCTION_CODE_END, EncodingFault::UnknownNumber);
                    });
  _archive.Require((_typed.verdict == IntroductionVerdict::Matches) == _typed.asked.has_value(), EncodingFault::Contradiction);
  _archive.Require(_typed.asked.has_value() || !_typed.confirmation, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeAsked>& _asked) noexcept
{
  _archive.Enumerated(_asked.stage);
  _archive.U32(_asked.code);
  _archive.U32(_asked.detail);
  _archive.Require(_asked.code < INTRODUCTION_CODE_END, EncodingFault::UnknownNumber);
  _archive.Require(_asked.stage == NodeAskStage::CodeShown || _asked.code == 0, EncodingFault::Contradiction);
  _archive.Require((_asked.stage == NodeAskStage::Refused) == (_asked.detail != 0), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeConfirmed>& _confirmed) noexcept
{
  _archive.Enumerated(_confirmed.verdict);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept
{
  return WriteRecord(_request, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupRequest>(_bytes, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept
{
  return WriteRecord(_result, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupResult>(_bytes, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
