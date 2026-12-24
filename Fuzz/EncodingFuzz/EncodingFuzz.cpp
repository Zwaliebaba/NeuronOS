// Fuzz/EncodingFuzz/EncodingFuzz.cpp
//
// The fuzz target of every reader in Encoding (AGENTS.md §3; ADR-043). The first byte of an input says which record
// the rest is, so that one target covers them all, in the order of RECORDS in Build/EncodingSamples.py, which makes
// the seeds. One reader is in Crypto and not in Encoding, because a security key's signature is an algorithm's bytes and
// not a record (ADR-104).
//
// What a reader accepts must be written back as the bytes it was read from: a value has one spelling, or the same
// thing has two hashes (AGENTS.md R21). What it refuses must have a reason. Anything else stops the process, and
// libFuzzer keeps the input that did it.
#include "pch.h"
#include "Crypto/SecurityKeySignature.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/AppManifest.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Datagram.h"
#include "Encoding/Effect.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/DeviceScreen.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/KnownMachines.h"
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
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/SessionContent.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::EncodingFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

template <auto Read, auto Write> void CheckRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto record = Read(_bytes);
  if (!record)
  {
    Require(record.error() != Encoding::EncodingFault::None);
    return;
  }
  const auto written = Write(*record);
  Require(written.has_value() && std::ranges::equal(*written, _bytes));
}

void CheckCallRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  CheckRecord<Encoding::ReadCallRecord, Encoding::WriteCallRecord>(_bytes);
  // Every call that is read has a fingerprint.
  const auto call = Encoding::ReadCallRecord(_bytes);
  Require(!call || Encoding::FingerprintOf(*call).has_value());
}

void CheckSecurityKeySignature(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto parts = Crypto::ReadSecurityKeySignature(_bytes);
  if (parts)
  {
    const auto written = Crypto::WriteSecurityKeySignature(*parts);
    Require(written.has_value() && std::ranges::equal(*written, _bytes));
  }
  // No key of zeros has signed anything, whatever the bytes say, and then nothing is said about a touch.
  constexpr std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> NO_KEY{};
  Crypto::SecurityKeyUse use;
  Require(Crypto::VerifySecurityKeySignature({.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = NO_KEY}, {},
                                             {.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = _bytes},
                                             use) == Crypto::SignatureFault::Refused);
  Require(!use.isTouched && !use.isUserVerified && !use.isCopyable);
}

using Check = void (*)(std::span<const std::uint8_t>) noexcept;

constexpr std::array<Check, 82> CHECKS{CheckRecord<Encoding::ReadKeyEvent, Encoding::WriteKeyEvent>,
                                       CheckRecord<Encoding::ReadWorkingKeyCertificate, Encoding::WriteWorkingKeyCertificate>,
                                       CheckRecord<Encoding::ReadToken, Encoding::WriteToken>,
                                       CheckRecord<Encoding::ReadHostingDecision, Encoding::WriteHostingDecision>,
                                       CheckRecord<Encoding::ReadChange, Encoding::WriteChange>,
                                       CheckRecord<Encoding::ReadManifest, Encoding::WriteManifest>,
                                       CheckCallRecord,
                                       CheckRecord<Encoding::ReadAnswerRecord, Encoding::WriteAnswerRecord>,
                                       CheckRecord<Encoding::ReadCredentials, Encoding::WriteCredentials>,
                                       CheckRecord<Encoding::ReadSignatureRecord, Encoding::WriteSignatureRecord>,
                                       CheckRecord<Encoding::ReadStartedPrograms, Encoding::WriteStartedPrograms>,
                                       CheckRecord<Encoding::ReadEpochRecord, Encoding::WriteEpochRecord>,
                                       CheckRecord<Encoding::ReadKeyGrant, Encoding::WriteKeyGrant>,
                                       CheckRecord<Encoding::ReadChunk, Encoding::WriteChunk>,
                                       CheckRecord<Encoding::ReadServiceStart, Encoding::WriteServiceStart>,
                                       CheckRecord<Encoding::ReadLauncherCall, Encoding::WriteLauncherCall>,
                                       CheckRecord<Encoding::ReadLauncherAnswer, Encoding::WriteLauncherAnswer>,
                                       CheckRecord<Encoding::ReadServiceCall, Encoding::WriteServiceCall>,
                                       CheckRecord<Encoding::ReadStoreRecord, Encoding::WriteStoreRecord>,
                                       CheckRecord<Encoding::ReadDatagram, Encoding::WriteDatagram>,
                                       CheckRecord<Encoding::ReadSessionContent, Encoding::WriteSessionContent>,
                                       CheckRecord<Encoding::ReadSessionCertificate, Encoding::WriteSessionCertificate>,
                                       CheckRecord<Encoding::ReadSessionProof, Encoding::WriteSessionProof>,
                                       CheckRecord<Encoding::ReadSessionIntroduction, Encoding::WriteSessionIntroduction>,
                                       CheckRecord<Encoding::ReadDeviceKeys, Encoding::WriteDeviceKeys>,
                                       CheckRecord<Encoding::ReadTimeFloor, Encoding::WriteTimeFloor>,
                                       CheckRecord<Encoding::ReadPeerRequest, Encoding::WritePeerRequest>,
                                       CheckRecord<Encoding::ReadPeerAnswer, Encoding::WritePeerAnswer>,
                                       CheckRecord<Encoding::ReadAppManifest, Encoding::WriteAppManifest>,
                                       CheckRecord<Encoding::ReadAppPublication, Encoding::WriteAppPublication>,
                                       CheckSecurityKeySignature,
                                       CheckRecord<Encoding::ReadOwnerRequest, Encoding::WriteOwnerRequest>,
                                       CheckRecord<Encoding::ReadOwnerAnswer, Encoding::WriteOwnerAnswer>,
                                       CheckRecord<Encoding::ReadIdentityRequest, Encoding::WriteIdentityRequest>,
                                       CheckRecord<Encoding::ReadIdentityResult, Encoding::WriteIdentityResult>,
                                       CheckRecord<Encoding::ReadOwnerInbox, Encoding::WriteOwnerInbox>,
                                       CheckRecord<Encoding::ReadOwnerOutbox, Encoding::WriteOwnerOutbox>,
                                       CheckRecord<Encoding::ReadApproval, Encoding::WriteApproval>,
                                       CheckRecord<Encoding::ReadApprovalWithdrawal, Encoding::WriteApprovalWithdrawal>,
                                       CheckRecord<Encoding::ReadTaskRequest, Encoding::WriteTaskRequest>,
                                       CheckRecord<Encoding::ReadTaskAnswer, Encoding::WriteTaskAnswer>,
                                       CheckRecord<Encoding::ReadDeviceScreen, Encoding::WriteDeviceScreen>,
                                       CheckRecord<Encoding::ReadMachineSessionCertificate, Encoding::WriteMachineSessionCertificate>,
                                       CheckRecord<Encoding::ReadMachineKeys, Encoding::WriteMachineKeys>,
                                       CheckRecord<Encoding::ReadKnownMachines, Encoding::WriteKnownMachines>,
                                       CheckRecord<Encoding::ReadWithheldDevices, Encoding::WriteWithheldDevices>,
                                       CheckRecord<Encoding::ReadDeviceAddresses, Encoding::WriteDeviceAddresses>,
                                       CheckRecord<Encoding::ReadPairingRequest, Encoding::WritePairingRequest>,
                                       CheckRecord<Encoding::ReadPairingResult, Encoding::WritePairingResult>,
                                       CheckRecord<Encoding::ReadNodeRequest, Encoding::WriteNodeRequest>,
                                       CheckRecord<Encoding::ReadNodeAnswer, Encoding::WriteNodeAnswer>,
                                       CheckRecord<Encoding::ReadBackupPermit, Encoding::WriteBackupPermit>,
                                       CheckRecord<Encoding::ReadNodeStoreCall, Encoding::WriteNodeStoreCall>,
                                       CheckRecord<Encoding::ReadNodeStoreAnswer, Encoding::WriteNodeStoreAnswer>,
                                       CheckRecord<Encoding::ReadNodeRecord, Encoding::WriteNodeRecord>,
                                       CheckRecord<Encoding::ReadServedMachines, Encoding::WriteServedMachines>,
                                       CheckRecord<Encoding::ReadBackupRequest, Encoding::WriteBackupRequest>,
                                       CheckRecord<Encoding::ReadBackupResult, Encoding::WriteBackupResult>,
                                       CheckRecord<Encoding::ReadBackupRecord, Encoding::WriteBackupRecord>,
                                       CheckRecord<Encoding::ReadBackupHead, Encoding::WriteBackupHead>,
                                       CheckRecord<Encoding::ReadBackupQuestion, Encoding::WriteBackupQuestion>,
                                       CheckRecord<Encoding::ReadBackupAnswer, Encoding::WriteBackupAnswer>,
                                       CheckRecord<Encoding::ReadBackupBook, Encoding::WriteBackupBook>,
                                       CheckRecord<Encoding::ReadRecoveryNote, Encoding::WriteRecoveryNote>,
                                       CheckRecord<Encoding::ReadRecoveryKeyLocks, Encoding::WriteRecoveryKeyLocks>,
                                       CheckRecord<Encoding::ReadEffectOrder, Encoding::WriteEffectOrder>,
                                       CheckRecord<Encoding::ReadExportDecision, Encoding::WriteExportDecision>,
                                       CheckRecord<Encoding::ReadExportPermit, Encoding::WriteExportPermit>,
                                       CheckRecord<Encoding::ReadEffectApproval, Encoding::WriteEffectApproval>,
                                       CheckRecord<Encoding::ReadJournalEntry, Encoding::WriteJournalEntry>,
                                       CheckRecord<Encoding::ReadSpendingTotal, Encoding::WriteSpendingTotal>,
                                       CheckRecord<Encoding::ReadJournalStart, Encoding::WriteJournalStart>,
                                       CheckRecord<Encoding::ReadToldLocks, Encoding::WriteToldLocks>,
                                       CheckRecord<Encoding::ReadOutsideQuestion, Encoding::WriteOutsideQuestion>,
                                       CheckRecord<Encoding::ReadOutsideStatement, Encoding::WriteOutsideStatement>,
                                       CheckRecord<Encoding::ReadRunTerms, Encoding::WriteRunTerms>,
                                       CheckRecord<Encoding::ReadOutsideRequest, Encoding::WriteOutsideRequest>,
                                       CheckRecord<Encoding::ReadOutsideResult, Encoding::WriteOutsideResult>,
                                       CheckRecord<Encoding::ReadTaskRegions, Encoding::WriteTaskRegions>,
                                       CheckRecord<Encoding::ReadAgentDelegation, Encoding::WriteAgentDelegation>,
                                       CheckRecord<Encoding::ReadAuditBatch, Encoding::WriteAuditBatch>,
                                       CheckRecord<Encoding::ReadAuditMark, Encoding::WriteAuditMark>};

} // namespace
} // namespace Neuron::EncodingFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (!bytes.empty() && bytes[0] < Neuron::EncodingFuzz::CHECKS.size())
  {
    Neuron::EncodingFuzz::CHECKS[bytes[0]](bytes.subspan(1));
  }
  return 0;
}
