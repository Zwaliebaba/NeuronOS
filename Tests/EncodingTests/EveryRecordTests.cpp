// Tests/EncodingTests/EveryRecordTests.cpp
//
// What holds of every record, tried on every sample: a record that is cut short, runs on, or has another version is
// refused, and whatever is accepted is written back as the bytes it was read from.
#include "pch.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/AppManifest.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/LockDesk.h"
#include "Encoding/Effect.h"
#include "Encoding/KeyEventShelf.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Manifest.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/NodeRecord.h"
#include "Encoding/OutsideDesk.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RootKeyDesk.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/DeviceScreen.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Bytes = std::vector<std::uint8_t>;

/// A record read and written back, or why it was refused.
using RoundTrip = std::expected<Bytes, EncodingFault> (*)(std::span<const std::uint8_t>);

template <auto Read, auto Write> [[nodiscard]] std::expected<Bytes, EncodingFault> ReadAndWrite(std::span<const std::uint8_t> _bytes)
{
  const auto record = Read(_bytes);
  if (!record)
  {
    return std::unexpected(record.error());
  }
  return Write(*record);
}

struct Sample
{
  std::string_view hex;
  RoundTrip roundTrip;
};

constexpr RoundTrip KEY_EVENT = ReadAndWrite<Encoding::ReadKeyEvent, Encoding::WriteKeyEvent>;
constexpr RoundTrip CALL = ReadAndWrite<Encoding::ReadCallRecord, Encoding::WriteCallRecord>;
constexpr RoundTrip ANSWER = ReadAndWrite<Encoding::ReadAnswerRecord, Encoding::WriteAnswerRecord>;
constexpr RoundTrip CHANGE = ReadAndWrite<Encoding::ReadChange, Encoding::WriteChange>;
constexpr RoundTrip TOKEN = ReadAndWrite<Encoding::ReadToken, Encoding::WriteToken>;

constexpr RoundTrip APP = ReadAndWrite<Encoding::ReadAppManifest, Encoding::WriteAppManifest>;
constexpr RoundTrip PUBLICATION = ReadAndWrite<Encoding::ReadAppPublication, Encoding::WriteAppPublication>;
constexpr RoundTrip APPROVAL = ReadAndWrite<Encoding::ReadApproval, Encoding::WriteApproval>;
constexpr RoundTrip TASK_REQUEST = ReadAndWrite<Encoding::ReadTaskRequest, Encoding::WriteTaskRequest>;
constexpr RoundTrip TASK_ANSWER = ReadAndWrite<Encoding::ReadTaskAnswer, Encoding::WriteTaskAnswer>;
constexpr RoundTrip SERVICE_START = ReadAndWrite<Encoding::ReadServiceStart, Encoding::WriteServiceStart>;
constexpr RoundTrip LAUNCHER_CALL = ReadAndWrite<Encoding::ReadLauncherCall, Encoding::WriteLauncherCall>;
constexpr RoundTrip SERVICE_CALL = ReadAndWrite<Encoding::ReadServiceCall, Encoding::WriteServiceCall>;
constexpr RoundTrip STORED = ReadAndWrite<Encoding::ReadStoreRecord, Encoding::WriteStoreRecord>;
constexpr RoundTrip PEER_REQUEST = ReadAndWrite<Encoding::ReadPeerRequest, Encoding::WritePeerRequest>;
constexpr RoundTrip PEER_ANSWER = ReadAndWrite<Encoding::ReadPeerAnswer, Encoding::WritePeerAnswer>;

constexpr RoundTrip EFFECT_ORDER = ReadAndWrite<Encoding::ReadEffectOrder, Encoding::WriteEffectOrder>;
constexpr RoundTrip JOURNAL_ENTRY = ReadAndWrite<Encoding::ReadJournalEntry, Encoding::WriteJournalEntry>;

constexpr RoundTrip OWNER_ANSWER = ReadAndWrite<Encoding::ReadOwnerAnswer, Encoding::WriteOwnerAnswer>;
constexpr RoundTrip IDENTITY_REQUEST = ReadAndWrite<Encoding::ReadIdentityRequest, Encoding::WriteIdentityRequest>;
constexpr RoundTrip IDENTITY_RESULT = ReadAndWrite<Encoding::ReadIdentityResult, Encoding::WriteIdentityResult>;
constexpr RoundTrip NODE_REQUEST = ReadAndWrite<Encoding::ReadNodeRequest, Encoding::WriteNodeRequest>;
constexpr RoundTrip NODE_ANSWER = ReadAndWrite<Encoding::ReadNodeAnswer, Encoding::WriteNodeAnswer>;
constexpr RoundTrip BACKUP_PERMIT = ReadAndWrite<Encoding::ReadBackupPermit, Encoding::WriteBackupPermit>;
constexpr RoundTrip NODE_STORE_CALL = ReadAndWrite<Encoding::ReadNodeStoreCall, Encoding::WriteNodeStoreCall>;
constexpr RoundTrip NODE_STORE_ANSWER = ReadAndWrite<Encoding::ReadNodeStoreAnswer, Encoding::WriteNodeStoreAnswer>;
constexpr RoundTrip NODE_RECORD = ReadAndWrite<Encoding::ReadNodeRecord, Encoding::WriteNodeRecord>;
constexpr RoundTrip SERVED_MACHINES = ReadAndWrite<Encoding::ReadServedMachines, Encoding::WriteServedMachines>;
constexpr RoundTrip BACKUP_REQUEST = ReadAndWrite<Encoding::ReadBackupRequest, Encoding::WriteBackupRequest>;
constexpr RoundTrip BACKUP_RESULT = ReadAndWrite<Encoding::ReadBackupResult, Encoding::WriteBackupResult>;
constexpr RoundTrip BACKUP_RECORD = ReadAndWrite<Encoding::ReadBackupRecord, Encoding::WriteBackupRecord>;
constexpr RoundTrip BACKUP_HEAD = ReadAndWrite<Encoding::ReadBackupHead, Encoding::WriteBackupHead>;
constexpr RoundTrip BACKUP_QUESTION = ReadAndWrite<Encoding::ReadBackupQuestion, Encoding::WriteBackupQuestion>;
constexpr RoundTrip BACKUP_ANSWER = ReadAndWrite<Encoding::ReadBackupAnswer, Encoding::WriteBackupAnswer>;
constexpr RoundTrip BACKUP_BOOK = ReadAndWrite<Encoding::ReadBackupBook, Encoding::WriteBackupBook>;
constexpr RoundTrip RECOVERY_NOTE = ReadAndWrite<Encoding::ReadRecoveryNote, Encoding::WriteRecoveryNote>;
constexpr RoundTrip RECOVERY_KEY_LOCKS = ReadAndWrite<Encoding::ReadRecoveryKeyLocks, Encoding::WriteRecoveryKeyLocks>;
constexpr RoundTrip TOLD_LOCKS = ReadAndWrite<Encoding::ReadToldLocks, Encoding::WriteToldLocks>;
constexpr RoundTrip ROOT_KEY_REQUEST = ReadAndWrite<Encoding::ReadRootKeyRequest, Encoding::WriteRootKeyRequest>;
constexpr RoundTrip ROOT_KEY_RESULT = ReadAndWrite<Encoding::ReadRootKeyResult, Encoding::WriteRootKeyResult>;
constexpr RoundTrip ROOT_KEY_BOOK = ReadAndWrite<Encoding::ReadRootKeyBook, Encoding::WriteRootKeyBook>;

constexpr std::array EVERY_SAMPLE{
  Sample{SAMPLE_INCEPTION, KEY_EVENT},
  Sample{SAMPLE_ADD_HOME_DEVICE, KEY_EVENT},
  Sample{SAMPLE_ADD_RENTED_NODE, KEY_EVENT},
  Sample{SAMPLE_SUSPEND, KEY_EVENT},
  Sample{SAMPLE_LIFT_ACCEPTING_UP_TO, KEY_EVENT},
  Sample{SAMPLE_REMOVE_WITH_HEIR, KEY_EVENT},
  Sample{SAMPLE_NAME_HEIR, KEY_EVENT},
  Sample{SAMPLE_REPLACE_ROOT_KEY, KEY_EVENT},
  Sample{SAMPLE_SWITCH_ROOT_KEYS, KEY_EVENT},
  Sample{SAMPLE_LOWER_TIME_FLOOR, KEY_EVENT},
  Sample{SAMPLE_ACCEPT_HELD_WORK, KEY_EVENT},
  Sample{SAMPLE_SET_ALGORITHMS, KEY_EVENT},
  Sample{SAMPLE_ROTATE_RECOVERY_KEY, KEY_EVENT},
  Sample{SAMPLE_CERTIFICATE, ReadAndWrite<Encoding::ReadWorkingKeyCertificate, Encoding::WriteWorkingKeyCertificate>},
  Sample{SAMPLE_HOSTING, ReadAndWrite<Encoding::ReadHostingDecision, Encoding::WriteHostingDecision>},
  Sample{SAMPLE_TOKEN_FROM_DEVICE, TOKEN},
  Sample{SAMPLE_TOKEN_FROM_ACTIVE_OBJECT, TOKEN},
  Sample{SAMPLE_CREATE_COUNTER, CHANGE},
  Sample{SAMPLE_CREATE_ACTIVE_OBJECT, CHANGE},
  Sample{SAMPLE_CREATE_WHOLE_VALUE, CHANGE},
  Sample{SAMPLE_WRITE, CHANGE},
  Sample{SAMPLE_MANIFEST_OF_TWO_CHUNKS, ReadAndWrite<Encoding::ReadManifest, Encoding::WriteManifest>},
  Sample{SAMPLE_MACHINE_READ, CALL},
  Sample{SAMPLE_MACHINE_FIRST_SEND, CALL},
  Sample{SAMPLE_MACHINE_RETRY, CALL},
  Sample{SAMPLE_MACHINE_LOOK_UP, CALL},
  Sample{SAMPLE_ANSWER_DONE, ANSWER},
  Sample{SAMPLE_ANSWER_OWED, ANSWER},
  Sample{SAMPLE_CREDENTIALS_OF_EACH_KIND, ReadAndWrite<Encoding::ReadCredentials, Encoding::WriteCredentials>},
  Sample{SAMPLE_SIGNATURES, ReadAndWrite<Encoding::ReadSignatureRecord, Encoding::WriteSignatureRecord>},
  Sample{SAMPLE_SESSION_CERTIFICATE, ReadAndWrite<Encoding::ReadSessionCertificate, Encoding::WriteSessionCertificate>},
  Sample{SAMPLE_SESSION_PROOF, ReadAndWrite<Encoding::ReadSessionProof, Encoding::WriteSessionProof>},
  Sample{SAMPLE_INTRODUCTION, ReadAndWrite<Encoding::ReadSessionIntroduction, Encoding::WriteSessionIntroduction>},
  Sample{SAMPLE_STARTED_PROGRAM, ReadAndWrite<Encoding::ReadStartedPrograms, Encoding::WriteStartedPrograms>},
  Sample{SAMPLE_SCREEN, ReadAndWrite<Encoding::ReadDeviceScreen, Encoding::WriteDeviceScreen>},
  Sample{SAMPLE_EPOCH, ReadAndWrite<Encoding::ReadEpochRecord, Encoding::WriteEpochRecord>},
  Sample{SAMPLE_GRANT, ReadAndWrite<Encoding::ReadKeyGrant, Encoding::WriteKeyGrant>},
  Sample{SAMPLE_CHUNK, ReadAndWrite<Encoding::ReadChunk, Encoding::WriteChunk>},
  Sample{SAMPLE_START_GATE, SERVICE_START},
  Sample{SAMPLE_START_BROKER_WITH_PEER, SERVICE_START},
  Sample{SAMPLE_START_PLACEMENT, SERVICE_START},
  Sample{SAMPLE_LAUNCH_INSTANCE, LAUNCHER_CALL},
  Sample{SAMPLE_END_INSTANCE, LAUNCHER_CALL},
  Sample{SAMPLE_LAUNCH_INTAKE, LAUNCHER_CALL},
  Sample{SAMPLE_NUMBER_IN_USE, ReadAndWrite<Encoding::ReadLauncherAnswer, Encoding::WriteLauncherAnswer>},
  Sample{SAMPLE_STOP_SERVICE, SERVICE_CALL},
  Sample{SAMPLE_KEYS_OF_DEVICE, ReadAndWrite<Encoding::ReadDeviceKeys, Encoding::WriteDeviceKeys>},
  Sample{SAMPLE_LOCKED_KEYS_OF_DEVICE, ReadAndWrite<Encoding::ReadDeviceLockRecord, Encoding::WriteDeviceLockRecord>},
  Sample{SAMPLE_LOCKED_KEYS_OF_MACHINE, ReadAndWrite<Encoding::ReadDeviceLockRecord, Encoding::WriteDeviceLockRecord>},
  Sample{SAMPLE_ASK_HOW_THE_LOCK_STANDS, ReadAndWrite<Encoding::ReadLockRequest, Encoding::WriteLockRequest>},
  Sample{SAMPLE_ASK_TO_UNLOCK, ReadAndWrite<Encoding::ReadLockRequest, Encoding::WriteLockRequest>},
  Sample{SAMPLE_LOCK_IS_SHUT, ReadAndWrite<Encoding::ReadLockResult, Encoding::WriteLockResult>},
  Sample{SAMPLE_NO_LOCK_AT_ALL, ReadAndWrite<Encoding::ReadLockResult, Encoding::WriteLockResult>},
  Sample{SAMPLE_LOCK_OPENED, ReadAndWrite<Encoding::ReadLockResult, Encoding::WriteLockResult>},
  Sample{SAMPLE_STANDING_CERTIFICATE, ReadAndWrite<Encoding::ReadStandingCertificate, Encoding::WriteStandingCertificate>},
  Sample{SAMPLE_LOCKED_SESSION_CERTIFICATE, ReadAndWrite<Encoding::ReadLockedSessionCertificate, Encoding::WriteLockedSessionCertificate>},
  Sample{SAMPLE_LOCKED_PROOF, ReadAndWrite<Encoding::ReadLockedSessionProof, Encoding::WriteLockedSessionProof>},
  Sample{SAMPLE_KEYS_THAT_STAND, ReadAndWrite<Encoding::ReadStandingKeys, Encoding::WriteStandingKeys>},
  Sample{SAMPLE_NEWS_THAT_LOCKED, ReadAndWrite<Encoding::ReadNewsLockedFor, Encoding::WriteNewsLockedFor>},
  Sample{SAMPLE_LOCK_OF_A_SECURITY_KEY, ReadAndWrite<Encoding::ReadSecurityKeyLockDetail, Encoding::WriteSecurityKeyLockDetail>},
  Sample{SAMPLE_FLOOR, ReadAndWrite<Encoding::ReadTimeFloor, Encoding::WriteTimeFloor>},
  Sample{SAMPLE_MACHINE_SESSION_CERTIFICATE,
         ReadAndWrite<Encoding::ReadMachineSessionCertificate, Encoding::WriteMachineSessionCertificate>},
  Sample{SAMPLE_MACHINE_PROOF, ReadAndWrite<Encoding::ReadSessionProof, Encoding::WriteSessionProof>},
  Sample{SAMPLE_KEYS_OF_MACHINE, ReadAndWrite<Encoding::ReadMachineKeys, Encoding::WriteMachineKeys>},
  Sample{SAMPLE_MACHINES_KNOWN, ReadAndWrite<Encoding::ReadKnownMachines, Encoding::WriteKnownMachines>},
  Sample{SAMPLE_NO_MACHINE_KNOWN, ReadAndWrite<Encoding::ReadKnownMachines, Encoding::WriteKnownMachines>},
  Sample{SAMPLE_DEVICES_WITHHELD, ReadAndWrite<Encoding::ReadWithheldDevices, Encoding::WriteWithheldDevices>},
  Sample{SAMPLE_EVENTS_ON_THE_SHELF, ReadAndWrite<Encoding::ReadKeyEventShelf, Encoding::WriteKeyEventShelf>},
  Sample{SAMPLE_MARKS_ON_THE_SHELF, ReadAndWrite<Encoding::ReadKeyEventShelf, Encoding::WriteKeyEventShelf>},
  Sample{SAMPLE_ADDRESSES_OF_DEVICES, ReadAndWrite<Encoding::ReadDeviceAddresses, Encoding::WriteDeviceAddresses>},
  Sample{SAMPLE_NO_ADDRESS_KNOWN, ReadAndWrite<Encoding::ReadDeviceAddresses, Encoding::WriteDeviceAddresses>},
  Sample{SAMPLE_OWNER_ASKS_IDENTITY, ReadAndWrite<Encoding::ReadOwnerRequest, Encoding::WriteOwnerRequest>},
  Sample{SAMPLE_OWNER_ASKS_PAIRING, ReadAndWrite<Encoding::ReadOwnerRequest, Encoding::WriteOwnerRequest>},
  Sample{SAMPLE_OPEN_PAIRING, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_TYPE_CODE, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_JOIN_AT, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_PAIRING_IS_OPEN, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_CODE_MATCHES, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_CODE_MATCHES_A_DEVICE, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_CODE_MISMATCH, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_JOIN_BEGUN, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_CONFIRM_JOIN, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_JOIN_CONFIRMED, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_ASK_JOIN_STATE, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_JOIN_STATE_CODE_SHOWN, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_CODE_MATCHES_A_REMOVED_DEVICE, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_ASK_NEW_KEYS, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_NEW_KEYS_MADE, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_JOIN_NEAR, ReadAndWrite<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>},
  Sample{SAMPLE_JOIN_STATE_TWO_ANSWERED, ReadAndWrite<Encoding::ReadPairingResult, Encoding::WritePairingResult>},
  Sample{SAMPLE_PAIRING_COMMIT, PEER_REQUEST},
  Sample{SAMPLE_PAIRING_OPEN, PEER_REQUEST},
  Sample{SAMPLE_PAIRING_FETCH, PEER_REQUEST},
  Sample{SAMPLE_PEER_KEY_EVENTS, PEER_REQUEST},
  Sample{SAMPLE_PEER_KEY_EVENTS_TAKEN, PEER_ANSWER},
  Sample{SAMPLE_PAIRING_CHALLENGE, PEER_ANSWER},
  Sample{SAMPLE_PAIRING_OPENED, PEER_ANSWER},
  Sample{SAMPLE_PAIRING_LOG_NOT_YET, PEER_ANSWER},
  Sample{SAMPLE_PAIRING_LOG_PAGE, PEER_ANSWER},
  Sample{SAMPLE_OWNER_ANSWER_DONE, OWNER_ANSWER},
  Sample{SAMPLE_OWNER_ANSWER_REFUSED, OWNER_ANSWER},
  Sample{SAMPLE_PREPARE_ADDITION, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_LIFT, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_REMOVAL, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_HEIR, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_ACCEPTANCE, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_LOWER_FLOOR, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_REPLACED_ROOT_KEY, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_SWITCH, IDENTITY_REQUEST},
  Sample{SAMPLE_PREPARE_ALGORITHMS, IDENTITY_REQUEST},
  Sample{SAMPLE_SUBMIT_EVENT, IDENTITY_REQUEST},
  Sample{SAMPLE_SUSPEND_DEVICE, IDENTITY_REQUEST},
  Sample{SAMPLE_ASK_DEVICES, IDENTITY_REQUEST},
  Sample{SAMPLE_SUBMIT_SWITCH, IDENTITY_REQUEST},
  Sample{SAMPLE_SUBMIT_SWITCH_NOTHING_SHOWN, IDENTITY_REQUEST},
  Sample{SAMPLE_ASK_EVENTS, IDENTITY_REQUEST},
  Sample{SAMPLE_ASK_EVENTS_WITHOUT_A_KEY, IDENTITY_REQUEST},
  Sample{SAMPLE_EVENT_PREPARED, IDENTITY_RESULT},
  Sample{SAMPLE_EVENT_SUBMITTED, IDENTITY_RESULT},
  Sample{SAMPLE_DEVICE_SUSPENDED, IDENTITY_RESULT},
  Sample{SAMPLE_DEVICES_KNOWN, IDENTITY_RESULT},
  Sample{SAMPLE_SWITCH_PREPARED, IDENTITY_RESULT},
  Sample{SAMPLE_EVENTS_KNOWN, IDENTITY_RESULT},
  Sample{SAMPLE_EVENTS_KNOWN_WITH_ROOT_KEYS, IDENTITY_RESULT},
  Sample{SAMPLE_INBOX, ReadAndWrite<Encoding::ReadOwnerInbox, Encoding::WriteOwnerInbox>},
  Sample{SAMPLE_OUTBOX, ReadAndWrite<Encoding::ReadOwnerOutbox, Encoding::WriteOwnerOutbox>},
  Sample{SAMPLE_PEER_FIRST_SEND, PEER_REQUEST},
  Sample{SAMPLE_PEER_READ, PEER_REQUEST},
  Sample{SAMPLE_PEER_STORE_MESSAGE, PEER_REQUEST},
  Sample{SAMPLE_PEER_ANSWERED, PEER_ANSWER},
  Sample{SAMPLE_PEER_STORE_ANSWERED, PEER_ANSWER},
  Sample{SAMPLE_PEER_STORE_REFUSED, PEER_ANSWER},
  Sample{SAMPLE_INSTANCE_PROCESS_ENDED, SERVICE_CALL},
  Sample{SAMPLE_ITEM_PIECE, STORED},
  Sample{SAMPLE_COMMIT_OF_EACH_KIND, STORED},
  Sample{SAMPLE_COMMIT_OF_A_DROP, STORED},
  Sample{SAMPLE_COMMIT_OF_A_COPY_BEGUN, STORED},
  Sample{SAMPLE_COMMIT_OF_A_COPY_WHOLE, STORED},
  Sample{SAMPLE_COMMIT_OF_KEPT_SIGNATURES, STORED},
  Sample{SAMPLE_COMMIT_OF_FORGOTTEN_INTENTS, STORED},
  Sample{SAMPLE_COMMIT_OF_A_DAY_COUNT, STORED},
  Sample{SAMPLE_COMMIT_OF_VERSION_NOTES, STORED},
  Sample{SAMPLE_OWN_APP, APP},
  Sample{SAMPLE_FOREIGN_APP, APP},
  Sample{SAMPLE_OWN_PUBLICATION, PUBLICATION},
  Sample{SAMPLE_FOREIGN_PUBLICATION, PUBLICATION},
  Sample{SAMPLE_PEER_BACKUP, PEER_REQUEST},
  Sample{SAMPLE_PEER_BACKUP_ANSWER, PEER_ANSWER},
  Sample{SAMPLE_PEER_ADDRESSES, PEER_REQUEST},
  Sample{SAMPLE_PEER_ADDRESSES_TAKEN, PEER_ANSWER},
  Sample{SAMPLE_PEER_LOCKS, PEER_REQUEST},
  Sample{SAMPLE_PEER_LOCKS_TAKEN, PEER_ANSWER},
  Sample{SAMPLE_PEER_LOCKS_NOT_TAKEN, PEER_ANSWER},
  Sample{SAMPLE_INTRODUCTION_COMMIT, PEER_REQUEST},
  Sample{SAMPLE_INTRODUCTION_OPEN, PEER_REQUEST},
  Sample{SAMPLE_INTRODUCTION_CHALLENGE, PEER_ANSWER},
  Sample{SAMPLE_INTRODUCTION_OPENED, PEER_ANSWER},
  Sample{SAMPLE_PEER_SUSPENSION, PEER_REQUEST},
  Sample{SAMPLE_PEER_SUSPENSION_TAKEN, PEER_ANSWER},
  Sample{SAMPLE_BACKUP_PERMIT, BACKUP_PERMIT},
  Sample{SAMPLE_BACKUP_PERMIT_WITH_FALLBACK, BACKUP_PERMIT},
  Sample{SAMPLE_ASK_NODE_HAVE, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_PUT, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_GET, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_LIST, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_LOG_PUT, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_LOG_READ, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_SHOW_PERMIT, NODE_REQUEST},
  Sample{SAMPLE_ASK_NODE_SHOW_PROOF, NODE_REQUEST},
  Sample{SAMPLE_NODE_HAVE_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_PUT_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_GET_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_LIST_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_LOG_PUT_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_LOG_READ_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_PERMIT_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_PROOF_ANSWERED, NODE_ANSWER},
  Sample{SAMPLE_NODE_STORE_HAVE, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_PUT, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_GET, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_LIST, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_KEEP_LOG, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_READ_LOG, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_USED, NODE_STORE_CALL},
  Sample{SAMPLE_NODE_STORE_HAVE_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_PUT_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_GET_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_LIST_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_LOG_KEPT, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_LOG_READ_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_STORE_USED_ANSWERED, NODE_STORE_ANSWER},
  Sample{SAMPLE_NODE_KEPT_PIECE, NODE_RECORD},
  Sample{SAMPLE_NODE_KEPT_SENT, NODE_RECORD},
  Sample{SAMPLE_NODE_KEPT_LOG_EVENT, NODE_RECORD},
  Sample{SAMPLE_NODE_KEPT_LOG_DROP, NODE_RECORD},
  Sample{SAMPLE_MACHINES_SERVED, SERVED_MACHINES},
  Sample{SAMPLE_NO_MACHINE_SERVED, SERVED_MACHINES},
  Sample{SAMPLE_ASK_SERVE_MACHINE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_STOP_SERVING, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_SERVED, BACKUP_REQUEST},
  Sample{SAMPLE_SERVING_CHANGED, BACKUP_RESULT},
  Sample{SAMPLE_SERVED_LISTED, BACKUP_RESULT},
  Sample{SAMPLE_BACKED_CREDENTIAL, BACKUP_RECORD},
  Sample{SAMPLE_BACKED_CREDENTIAL_LIST, BACKUP_RECORD},
  Sample{SAMPLE_BACKED_CHAIN, BACKUP_RECORD},
  Sample{SAMPLE_BACKED_CHAIN_WITHOUT_CONTENT, BACKUP_RECORD},
  Sample{SAMPLE_BACKUP_MANIFEST, BACKUP_RECORD},
  Sample{SAMPLE_BACKED_SUSPENSIONS, BACKUP_RECORD},
  Sample{SAMPLE_BACKUP_HEAD_OF_A_DEVICE, BACKUP_HEAD},
  Sample{SAMPLE_ASK_BACKUP_PART, BACKUP_QUESTION},
  Sample{SAMPLE_ASK_BACKUP_ITEM, BACKUP_QUESTION},
  Sample{SAMPLE_BACKUP_PART_ANSWERED, BACKUP_ANSWER},
  Sample{SAMPLE_BACKUP_ITEM_ANSWERED, BACKUP_ANSWER},
  Sample{SAMPLE_BOOK_OF_TWO_NODES, BACKUP_BOOK},
  Sample{SAMPLE_EMPTY_BOOK, BACKUP_BOOK},
  Sample{SAMPLE_ASK_NAME_NODE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_FORGET_NODE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_BACKUP_STATE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_BACK_UP_NOW, BACKUP_REQUEST},
  Sample{SAMPLE_NODES_CHANGED, BACKUP_RESULT},
  Sample{SAMPLE_BACKUP_STATE_SHOWN, BACKUP_RESULT},
  Sample{SAMPLE_BACKUP_BEGUN, BACKUP_RESULT},
  Sample{SAMPLE_ASK_BACKUP_HELD, BACKUP_QUESTION},
  Sample{SAMPLE_BACKUP_HELD, BACKUP_ANSWER},
  Sample{SAMPLE_ASK_BEGIN_RECOVERY, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_READ_BACKUP, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_RECOVERY_STATE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_RECOVER, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_CONTINUE_FROM_BACKUP, BACKUP_REQUEST},
  Sample{SAMPLE_RECOVERY_BEGUN, BACKUP_RESULT},
  Sample{SAMPLE_RECOVERY_BEGUN_FINDING, BACKUP_RESULT},
  Sample{SAMPLE_RECOVERY_STATE_SHOWN, BACKUP_RESULT},
  Sample{SAMPLE_RECOVERY_STATE_FAILED_AT_A_NODE, BACKUP_RESULT},
  Sample{SAMPLE_NOTE_OF_A_RECOVERY, RECOVERY_NOTE},
  Sample{SAMPLE_NOTE_WITH_LOCKS, RECOVERY_NOTE},
  Sample{SAMPLE_LOCKS_OF_TWO_ROOT_KEYS, RECOVERY_KEY_LOCKS},
  Sample{SAMPLE_NO_LOCKS, RECOVERY_KEY_LOCKS},
  Sample{SAMPLE_LOCKS_OF_TWO_TELLERS, TOLD_LOCKS},
  Sample{SAMPLE_NO_TOLD_LOCKS, TOLD_LOCKS},
  Sample{SAMPLE_ASK_MAKE_ROOT_KEY, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ASK_SIGN_WITH_ROOT_KEY, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ASK_GO_ON_WITH_ROOT_KEY, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ASK_GIVE_UP_ROOT_KEY, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ASK_ROOT_KEY_PROGRESS, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ASK_ROOT_KEYS_HERE, ROOT_KEY_REQUEST},
  Sample{SAMPLE_ROOT_KEY_TOUCH, ROOT_KEY_RESULT},
  Sample{SAMPLE_ROOT_KEY_SWAP, ROOT_KEY_RESULT},
  Sample{SAMPLE_ROOT_KEY_MADE, ROOT_KEY_RESULT},
  Sample{SAMPLE_ROOT_KEY_SIGNED, ROOT_KEY_RESULT},
  Sample{SAMPLE_ROOT_KEY_NOT_MADE, ROOT_KEY_RESULT},
  Sample{SAMPLE_ROOT_KEYS_ARE_HERE, ROOT_KEY_RESULT},
  Sample{SAMPLE_BOOK_OF_TWO_ROOT_KEYS, ROOT_KEY_BOOK},
  Sample{SAMPLE_BOOK_OF_NO_ROOT_KEY, ROOT_KEY_BOOK},
  Sample{SAMPLE_ASK_RECOVERY_KEY_STATE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_UNLOCK_RECOVERY_KEY, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_LOCK_RECOVERY_KEY, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_FORGET_RECOVERY_KEY, BACKUP_REQUEST},
  Sample{SAMPLE_RECOVERY_KEY_STATE_SHOWN, BACKUP_RESULT},
  Sample{SAMPLE_ASK_OPEN_INTRODUCTION, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_TYPE_INTRODUCTION_CODE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_TYPE_INTRODUCTION_CODE_WITH_ROOM, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_INTRODUCE_NODE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_CONFIRM_NODE, BACKUP_REQUEST},
  Sample{SAMPLE_ASK_STOP_RECOVERY, BACKUP_REQUEST},
  Sample{SAMPLE_INTRODUCTION_IS_OPEN, BACKUP_RESULT},
  Sample{SAMPLE_INTRODUCTION_CODE_MATCHED, BACKUP_RESULT},
  Sample{SAMPLE_INTRODUCTION_KEPT, BACKUP_RESULT},
  Sample{SAMPLE_INTRODUCTION_CODE_WRONG, BACKUP_RESULT},
  Sample{SAMPLE_NODE_ASKED_SHOWS_CODE, BACKUP_RESULT},
  Sample{SAMPLE_NODE_ASKED_REFUSED, BACKUP_RESULT},
  Sample{SAMPLE_NODE_CONFIRMED_ADDED, BACKUP_RESULT},
  Sample{SAMPLE_HOSTING_ON_A_NODE, ReadAndWrite<Encoding::ReadHostingDecision, Encoding::WriteHostingDecision>},
  Sample{SAMPLE_ALLOW_HOSTING, APPROVAL},
  Sample{SAMPLE_MARK_NOT_SENSITIVE, APPROVAL},
  Sample{SAMPLE_ALLOW_SPENDING, APPROVAL},
  Sample{SAMPLE_TASK_IS_SENSITIVE, ReadAndWrite<Encoding::ReadApprovalWithdrawal, Encoding::WriteApprovalWithdrawal>},
  Sample{SAMPLE_OBJECT_IS_STOPPED, ReadAndWrite<Encoding::ReadApprovalWithdrawal, Encoding::WriteApprovalWithdrawal>},
  Sample{SAMPLE_DRAFT_HOSTING, TASK_REQUEST},
  Sample{SAMPLE_DRAFT_NOT_SENSITIVE, TASK_REQUEST},
  Sample{SAMPLE_GIVE_APPROVAL, TASK_REQUEST},
  Sample{SAMPLE_HOST_OBJECT, TASK_REQUEST},
  Sample{SAMPLE_STOP_HOSTING, TASK_REQUEST},
  Sample{SAMPLE_MARK_SENSITIVE, TASK_REQUEST},
  Sample{SAMPLE_APPROVAL_DRAFTED, TASK_ANSWER},
  Sample{SAMPLE_APPROVAL_GIVEN, TASK_ANSWER},
  Sample{SAMPLE_OBJECT_HOSTED, TASK_ANSWER},
  Sample{SAMPLE_HOSTING_STOPPED, TASK_ANSWER},
  Sample{SAMPLE_TASK_MARKED_SENSITIVE, TASK_ANSWER},
  Sample{SAMPLE_EFFECT_ORDER_DATA, EFFECT_ORDER},
  Sample{SAMPLE_EFFECT_ORDER_BOOKING, EFFECT_ORDER},
  Sample{SAMPLE_EXPORT_DECISION, ReadAndWrite<Encoding::ReadExportDecision, Encoding::WriteExportDecision>},
  Sample{SAMPLE_EXPORT_PERMIT, ReadAndWrite<Encoding::ReadExportPermit, Encoding::WriteExportPermit>},
  Sample{SAMPLE_EFFECT_APPROVAL, ReadAndWrite<Encoding::ReadEffectApproval, Encoding::WriteEffectApproval>},
  Sample{SAMPLE_JOURNAL_DISPATCHING, JOURNAL_ENTRY},
  Sample{SAMPLE_JOURNAL_ENDED, JOURNAL_ENTRY},
  Sample{SAMPLE_SPENDING_TOTAL, ReadAndWrite<Encoding::ReadSpendingTotal, Encoding::WriteSpendingTotal>},
  Sample{SAMPLE_JOURNAL_START, ReadAndWrite<Encoding::ReadJournalStart, Encoding::WriteJournalStart>},
  Sample{SAMPLE_AGENT_IS_STOPPED, ReadAndWrite<Encoding::ReadApprovalWithdrawal, Encoding::WriteApprovalWithdrawal>},
  Sample{SAMPLE_DELEGATE_TO_AGENT, TASK_REQUEST},
  Sample{SAMPLE_STOP_AGENT, TASK_REQUEST},
  Sample{SAMPLE_TASKS_KNOWN, TASK_ANSWER},
  Sample{SAMPLE_AGENT_DELEGATED, TASK_ANSWER},
  Sample{SAMPLE_AGENT_STOPPED, TASK_ANSWER},
  Sample{SAMPLE_WRITE_TRAIL, TASK_REQUEST},
  Sample{SAMPLE_TRAIL_WRITTEN, TASK_ANSWER},
  Sample{SAMPLE_AUDIT_BATCH, ReadAndWrite<Encoding::ReadAuditBatch, Encoding::WriteAuditBatch>},
  Sample{SAMPLE_AUDIT_BATCH_OF_A_GAP, ReadAndWrite<Encoding::ReadAuditBatch, Encoding::WriteAuditBatch>},
  Sample{SAMPLE_AUDIT_MARK_AT_FIRST, ReadAndWrite<Encoding::ReadAuditMark, Encoding::WriteAuditMark>},
  Sample{SAMPLE_AUDIT_MARK, ReadAndWrite<Encoding::ReadAuditMark, Encoding::WriteAuditMark>},
  Sample{SAMPLE_AGENT_DELEGATION, ReadAndWrite<Encoding::ReadAgentDelegation, Encoding::WriteAgentDelegation>},
  Sample{SAMPLE_QUESTION_OF_DATA, ReadAndWrite<Encoding::ReadOutsideQuestion, Encoding::WriteOutsideQuestion>},
  Sample{SAMPLE_QUESTION_OF_AN_EFFECT, ReadAndWrite<Encoding::ReadOutsideQuestion, Encoding::WriteOutsideQuestion>},
  Sample{SAMPLE_QUESTION_OF_A_LOOK_UP, ReadAndWrite<Encoding::ReadOutsideQuestion, Encoding::WriteOutsideQuestion>},
  Sample{SAMPLE_STATEMENT_OF_A_RUN, ReadAndWrite<Encoding::ReadOutsideStatement, Encoding::WriteOutsideStatement>},
  Sample{SAMPLE_STATEMENT_OF_AN_EFFECT, ReadAndWrite<Encoding::ReadOutsideStatement, Encoding::WriteOutsideStatement>},
  Sample{SAMPLE_RUN_TERMS, ReadAndWrite<Encoding::ReadRunTerms, Encoding::WriteRunTerms>},
  Sample{SAMPLE_KNOW_MACHINE, ReadAndWrite<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>},
  Sample{SAMPLE_FORGET_MACHINE, ReadAndWrite<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>},
  Sample{SAMPLE_ASK_MACHINES, ReadAndWrite<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>},
  Sample{SAMPLE_LIMIT_REGIONS, ReadAndWrite<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>},
  Sample{SAMPLE_ASK_TASK_REGIONS, ReadAndWrite<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>},
  Sample{SAMPLE_MACHINE_IS_KNOWN, ReadAndWrite<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>},
  Sample{SAMPLE_MACHINE_IS_FORGOTTEN, ReadAndWrite<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>},
  Sample{SAMPLE_MACHINES_ARE, ReadAndWrite<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>},
  Sample{SAMPLE_TASK_REGIONS_ARE, ReadAndWrite<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>},
  Sample{SAMPLE_TASK_GOES_NOWHERE, ReadAndWrite<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>},
  Sample{SAMPLE_TASK_REGIONS, ReadAndWrite<Encoding::ReadTaskRegions, Encoding::WriteTaskRegions>},
  Sample{SAMPLE_TASK_REGIONS_NO_MORE, ReadAndWrite<Encoding::ReadTaskRegions, Encoding::WriteTaskRegions>},
  Sample{SAMPLE_MACHINES_OUTSIDE, ReadAndWrite<Encoding::ReadKnownMachines, Encoding::WriteKnownMachines>},
  Sample{SAMPLE_OUTSIDE_DO, PEER_REQUEST},
  Sample{SAMPLE_OUTSIDE_FIND, PEER_REQUEST},
  Sample{SAMPLE_OUTSIDE_DONE, PEER_ANSWER},
  Sample{SAMPLE_OUTSIDE_FOUND, PEER_ANSWER},
};

} // namespace

TEST_CLASS(EveryRecordTests)
{
public:
  TEST_METHOD(ARecordCutShortIsRefusedAtEveryPlace)
  {
    for (const Sample& sample : EVERY_SAMPLE)
    {
      const Bytes bytes = BytesOf(sample.hex);
      for (std::size_t length = 0; length < bytes.size(); ++length)
      {
        // A copy, so that AddressSanitizer sees a read past the end.
        const Bytes cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
        RequireFault(EncodingFault::Truncated, sample.roundTrip(cut));
      }
    }
  }

  TEST_METHOD(ARecordThatRunsOnIsRefused)
  {
    for (const Sample& sample : EVERY_SAMPLE)
    {
      Bytes bytes = BytesOf(sample.hex);
      bytes.push_back(0);
      RequireFault(EncodingFault::TrailingBytes, sample.roundTrip(bytes));
    }
  }

  TEST_METHOD(AnotherVersionIsUnsupportedWhateverFollows)
  {
    for (const Sample& sample : EVERY_SAMPLE)
    {
      // The version before the record's own and the one after it. Most records are at their first.
      const std::uint8_t own = BytesOf(sample.hex)[0];
      for (const std::uint8_t version : {static_cast<std::uint8_t>(own - 1), static_cast<std::uint8_t>(own + 1)})
      {
        Bytes bytes = BytesOf(sample.hex);
        bytes[0] = version;
        RequireFault(EncodingFault::UnsupportedVersion, sample.roundTrip(bytes));
        RequireFault(EncodingFault::UnsupportedVersion, sample.roundTrip(Bytes{version, 0}));
      }
    }
  }

  TEST_METHOD(HowABackupHeldAnItemIsReadAsTheFlagThatWasThere)
  {
    // The first sample is from when there was a flag: its 1 is held and its 0 is not held.
    using enum Encoding::BackedAs;
    const auto held = [](const Bytes& _bytes)
    {
      const auto record = Encoding::ReadBackupRecord(_bytes);
      Assert::IsTrue(record.has_value());
      std::vector<Encoding::BackedAs> read;
      for (const Encoding::BackedLink& link : std::get<Encoding::BackedChain>(*record).items)
      {
        read.push_back(link.held);
      }
      return read;
    };
    Assert::IsTrue(held(BytesOf(SAMPLE_BACKED_CHAIN)) == std::vector{Held, Held, NotHeld});
    const Bytes without = BytesOf(SAMPLE_BACKED_CHAIN_WITHOUT_CONTENT);
    Assert::IsTrue(held(without) == std::vector{HeldWithoutContent});
    // The one item stands behind the version, the kind, the device, a link and a count: its name, its kind and the word.
    constexpr std::size_t KIND_AT = 2 + 1 + 32 + 8 + 32 + 4 + 32;
    Bytes changed = without;
    changed[KIND_AT + 1] = 3;
    RequireFault(EncodingFault::UnknownNumber, BACKUP_RECORD(changed));
    // Only a change has content that can go.
    changed = without;
    changed[KIND_AT] = std::to_underlying(Encoding::LinkKind::KeyEvent);
    RequireFault(EncodingFault::Contradiction, BACKUP_RECORD(changed));
  }

  TEST_METHOD(WhatIsAcceptedHasOneSpelling)
  {
    for (const Sample& sample : EVERY_SAMPLE)
    {
      const Bytes original = BytesOf(sample.hex);
      for (std::size_t index = 0; index < original.size(); ++index)
      {
        for (const std::uint8_t flipped : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
        {
          Bytes changed = original;
          changed[index] = static_cast<std::uint8_t>(changed[index] ^ flipped);
          const auto written = sample.roundTrip(changed);
          Assert::IsTrue(!written || *written == changed, L"a changed record was accepted and written back differently");
        }
      }
    }
  }
};

} // namespace Neuron::EncodingTests
