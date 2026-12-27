// Crypto/HashKind.h
//
// The one way to the hash of a thing (AGENTS.md R28, ADR-008). What is hashed is never a thing's bare bytes: it is
// the thing's kind, from the one list below, followed by its bytes. So the hash of one kind of thing is never the
// hash of another, whatever its bytes are, and a signature made over one can't be passed off as a signature on
// another (Design/Objects.md, "What an object is").
#pragma once

#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

// A kind goes in front of the bytes as this many bytes, little-endian.
inline constexpr std::size_t HASH_KIND_BYTES = 4;

/// What a hash names. Numbers 1 to 8 are the owner's (2026-12-19), in the order Design/Objects.md lists the kinds, and
/// 9 to 16 came with the canonical encodings (ADR-043), 20 and 21 with the keys of an epoch (ADR-049), 22 with the
/// session (ADR-074), and 23 is an app's manifest, which its publisher signs (ADR-096). 24 and 25 came with pairing by
/// code (ADR-076): what a joining device commits to, and what its code is taken from. 28 and 29 are an approval by a root
/// key and what takes one back (ADR-041, ADR-086). 38 and 39 are what the deciding device decides so that something may leave
/// your devices or be done outside them, and 40 and 41 name what its broker keeps of an effect (ADR-088, ADR-089). None of
/// them ever changes: a kind
/// says what a thing is, and is not the version of its encoding. Zero is never a kind.
enum class HashKind : std::uint32_t
{
  Blob = 1,
  Chunk = 2,
  Change = 3,
  Manifest = 4,
  KeyEvent = 5,
  EpochRecord = 6,
  Component = 7,
  Interface = 8,
  KeyGroup = 9,
  WorkingKeyCertificate = 10,
  Token = 11,
  HostingDecision = 12,
  Call = 13,
  Intent = 14,
  Request = 15,
  ChainLink = 16,
  KeyGrant = 20,
  WrapContext = 21,
  SessionCertificate = 22,
  AppManifest = 23,
  PairingCommitment = 24,
  PairingCode = 25,
  PairingConfirmation = 26,
  Approval = 28,
  Withdrawal = 29,
  ExportDecision = 38,
  EffectApproval = 39,
  JournalEntry = 40,
  SpendingTotal = 41,
  MachineSessionCertificate = 42,
  BackupPermit = 46,     // what lets a machine that is no device read a backup (ADR-082)
  BackupRecord = 47,     // something a device signed, as a backup holds it
  BackupHead = 48,       // the head of a device's chain of backup manifests
  RecoveryKeyLocks = 49, // the locked private half of the recovery key, as a storage node names it (ADR-136)
  // A storage node and a device are introduced by a code (ADR-131): the exchange of a pairing, under kinds of its own.
  IntroductionCommitment = 50,
  IntroductionCode = 51,
  IntroductionConfirmation = 52,
  // What a person writes down for the day every device is lost, and what shows a node that a machine was given it.
  IdentityNumber = 53,  // over the name of an identity
  NodeNumber = 54,      // over the name of a storage node's keys
  RecoveryProof = 55,   // over the identity number, the name of the node's keys and the name of the asking machine's
  AgentDelegation = 56, // what an agent may do for a task (ADR-090)
  // What passes between a device and a machine that is not yours (ADR-092), and a task's limit to regions (ADR-093).
  OutsideQuestion = 59,
  OutsideStatement = 60,
  TaskRegions = 61,
  // How a locked device shows who it is (ADR-144). Nothing but a session accepts a signature over either.
  StandingCertificate = 62,      // what a working key signs for a standing key
  LockedSessionCertificate = 63, // what a standing key signs for a session key
  // The salt a root security key is asked with for the secret that opens a device's lock (ADR-144). It is no hash that
  // anything signs, and the security key gives its secret for the recovery key under another name and another salt.
  DeviceLockSecretSalt = 64,
  // The name of the place at which a new machine and the device that adds it meet on one network, over the pairing's
  // first number (ADR-153).
  PairingPlace = 65,
  // A name for the judged log of key events as it stands, which a store compares and nothing is looked up by (ADR-130).
  IdentityTurn = 66
};

/// The hash of `_bytes` as a thing of kind `_kind`: BLAKE2b with a 32-byte result (ADR-003) over the kind's four
/// bytes followed by `_bytes`. There is no default kind. The kind is what the caller knows the bytes to be, and is
/// never read from the bytes or from another machine.
[[nodiscard]] Hash256 HashOf(HashKind _kind, std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Crypto
