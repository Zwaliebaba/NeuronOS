// Fuzz/EncodingFuzz/EncodingFuzz.cpp
//
// The fuzz target of every reader in Encoding (AGENTS.md §3; ADR-043). The first byte of an input says which record
// the rest is, so that one target covers them all, in the order of RECORDS in Build/EncodingSamples.py, which makes
// the seeds. One entry is for Crypto and not for Encoding: a security key's signature is an algorithm's bytes and not a
// record (ADR-104). The readers of what a security key gives in forms of its own get the same bytes (ADR-146).
//
// What a reader accepts must be written back as the bytes it was read from: a value has one spelling, or the same
// thing has two hashes (AGENTS.md R21). What it refuses must have a reason. Anything else stops the process, and
// libFuzzer keeps the input that did it.
#include "pch.h"
#include "Crypto/SecurityKeyAnswer.h"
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

// The INTEGER in DER that stands for the 32 bytes of `_number`, written behind `_size` bytes of `_out`.
void WriteDerInteger(std::span<const std::uint8_t> _number, std::span<std::uint8_t> _out, std::size_t& _size) noexcept
{
  std::span<const std::uint8_t> value = _number;
  while (value.size() > 1 && value[0] == 0)
  {
    value = value.subspan(1);
  }
  const bool hasZero = (value[0] & 0x80u) != 0;
  _out[_size++] = 0x02;
  _out[_size++] = static_cast<std::uint8_t>(value.size() + (hasZero ? 1 : 0));
  if (hasZero)
  {
    _out[_size++] = 0;
  }
  std::ranges::copy(value, _out.subspan(_size).begin());
  _size += value.size();
}

void CheckEcdsaSignatureInDer(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto signature = Crypto::ReadEcdsaSignatureFromDer(_bytes);
  if (!signature)
  {
    return;
  }
  // Two tags and sizes, and 33 bytes for each number, behind the tag and size of the whole.
  std::array<std::uint8_t, 72> written{};
  std::size_t size = 2;
  WriteDerInteger(std::span(*signature).first(32), written, size);
  WriteDerInteger(std::span(*signature).last(32), written, size);
  written[0] = 0x30;
  written[1] = static_cast<std::uint8_t>(size - 2);
  Require(std::ranges::equal(std::span(written).first(size), _bytes));
}

void CheckNewCredential(std::span<const std::uint8_t> _bytes) noexcept
{
  Crypto::Hash256 nameHash{};
  if (_bytes.size() < nameHash.size())
  {
    Require(!Crypto::ReadNewCredential(_bytes, nameHash).has_value());
    return;
  }
  std::ranges::copy(_bytes.first(nameHash.size()), nameHash.begin());
  const auto credential = Crypto::ReadNewCredential(_bytes, nameHash);
  if (credential)
  {
    // The ID is what stands behind its size, and the key is the coordinates that stand behind the ID.
    constexpr std::size_t ID_OFFSET = 55;
    constexpr std::size_t X_OFFSET = 10;
    constexpr std::size_t Y_OFFSET = 45;
    constexpr std::size_t COSE_KEY_BYTES = 77;
    Require(credential->id.data() == _bytes.data() + ID_OFFSET && !credential->id.empty() &&
            credential->id.size() <= Crypto::CREDENTIAL_ID_BYTES_MAX);
    Require(_bytes.size() >= ID_OFFSET + credential->id.size() + COSE_KEY_BYTES && _bytes.size() <= Crypto::AUTHENTICATOR_DATA_BYTES_MAX);
    const std::span<const std::uint8_t> cose = _bytes.subspan(ID_OFFSET + credential->id.size(), COSE_KEY_BYTES);
    const std::span<const std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey = credential->publicKey;
    Require(publicKey[0] == 0x04 && std::ranges::equal(publicKey.subspan<1, 32>(), cose.subspan(X_OFFSET, 32)) &&
            std::ranges::equal(publicKey.subspan<33, 32>(), cose.subspan(Y_OFFSET, 32)));
    Require(std::ranges::equal(publicKey.last<Crypto::HASH256_BYTES>(), nameHash));
  }
}

void CheckSecurityKeySignature(std::span<const std::uint8_t> _bytes) noexcept
{
  CheckEcdsaSignatureInDer(_bytes);
  CheckNewCredential(_bytes);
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
