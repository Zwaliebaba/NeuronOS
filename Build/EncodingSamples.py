#!/usr/bin/env python3
"""Build/EncodingSamples.py: a second writer of the canonical encodings, from the tables in ADR-043.

It shares no code with Encoding/, and has two uses:

  the known answers   Tests/EncodingTests/Samples.h holds one or more samples of every record as this script writes
                      them, and the hash of each from hashlib. EncodingTests builds the same values in C++ and must get
                      the same bytes and the same names.
  the fuzzer's seeds  RunFuzz.py gives every sample to EncodingFuzz, so no seed is committed (ADR-022).

A change to an encoding is made in Encoding/, in ADR-043 and here, and the header is written again:

  python Build/EncodingSamples.py            writes Tests/EncodingTests/Samples.h
  python Build/EncodingSamples.py --check    fails when the committed header is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import hashlib
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "Tests" / "EncodingTests" / "Samples.h"

# The kinds of a hash (Design/Objects.md, "What an object is").
KIND_CHANGE, KIND_MANIFEST, KIND_KEY_EVENT = 3, 4, 5
KIND_KEY_GROUP, KIND_CERTIFICATE, KIND_TOKEN, KIND_HOSTING, KIND_CALL, KIND_INTENT, KIND_REQUEST, \
  KIND_CHAIN_LINK = range(9, 17)
KIND_CHUNK, KIND_EPOCH, KIND_KEY_GRANT, KIND_WRAP_CONTEXT, KIND_SESSION = 2, 6, 20, 21, 22
KIND_APP_MANIFEST = 23
KIND_MACHINE_SESSION = 42
KIND_STANDING, KIND_LOCKED_SESSION = 62, 63
KIND_BACKUP_PERMIT = 46
KIND_AGENT_DELEGATION = 56
KIND_APPROVAL, KIND_WITHDRAWAL = 28, 29
KIND_OUTSIDE_QUESTION, KIND_OUTSIDE_STATEMENT, KIND_TASK_REGIONS = 59, 60, 61
KIND_INTERFACE, KIND_EXPORT_DECISION, KIND_EFFECT_APPROVAL, KIND_JOURNAL_ENTRY, KIND_SPENDING_TOTAL = 8, 38, 39, 40, 41

# Which record a fuzzed input is: its first byte (Fuzz/EncodingFuzz/EncodingFuzz.cpp).
RECORDS = ["KeyEvent", "WorkingKeyCertificate", "Token", "HostingDecision", "Change", "Manifest", "CallRecord",
           "AnswerRecord", "Credentials", "SignatureRecord", "StartedPrograms", "EpochRecord", "KeyGrant", "Chunk",
           "ServiceStart", "LauncherCall", "LauncherAnswer", "ServiceCall", "StoreRecord",
           "Datagram", "SessionContent", "SessionCertificate", "SessionProof", "SessionIntroduction",
           "DeviceKeys", "TimeFloor", "PeerRequest", "PeerAnswer",
           "AppManifest", "AppPublication", "SecurityKeySignature",
           "OwnerRequest", "OwnerAnswer", "IdentityRequest", "IdentityResult", "OwnerInbox", "OwnerOutbox",
           "Approval", "ApprovalWithdrawal", "TaskRequest", "TaskAnswer",
           "DeviceScreen",
           "MachineSessionCertificate", "MachineKeys", "KnownMachines", "WithheldDevices", "KeyEventShelf", "DeviceAddresses",
           "PairingRequest", "PairingResult",
           "NodeRequest", "NodeAnswer", "BackupPermit", "NodeStoreCall", "NodeStoreAnswer", "NodeRecord",
           "ServedMachines", "BackupRequest", "BackupResult",
           "BackupRecord", "BackupHead", "BackupQuestion", "BackupAnswer", "BackupBook", "RecoveryNote",
           "RecoveryKeyLocks",
           "EffectOrder", "ExportDecision", "ExportPermit", "EffectApproval", "JournalEntry", "SpendingTotal", "JournalStart",
           "ToldLocks", "SecurityKeyAsk", "SecurityKeyAnswer",
           "OutsideQuestion", "OutsideStatement", "RunTerms", "OutsideRequest", "OutsideResult", "TaskRegions",
           "AgentDelegation", "AuditBatch", "AuditMark",
           "RootKeyRequest", "RootKeyResult", "RootKeyBook",
           "DeviceLockRecord", "LockRequest", "LockResult",
           "StandingCertificate", "LockedSessionCertificate", "LockedSessionProof", "StandingKeys", "NewsLockedFor",
           "SecurityKeyLockDetail"]


def u8(value):
  return value.to_bytes(1, "little")


def u16(value):
  return value.to_bytes(2, "little")


def u32(value):
  return value.to_bytes(4, "little")


def u64(value):
  return value.to_bytes(8, "little")


def hash_of(kind, data):
  return hashlib.blake2b(u32(kind) + data, digest_size=32).digest()


def name(fill):
  """A made-up hash: 32 times one byte."""
  return bytes([fill]) * 32


ZEROS = bytes(32)
REJECTED = 10  # PCode/Outcome.h
VERSION = u16(1)
START = 1_800_000_000_000_000_000  # nanoseconds since 1970, in 2027
HOUR = 3_600_000_000_000


def sized(data):
  return u32(len(data)) + data


def listed(elements):
  return u32(len(elements)) + b"".join(elements)


def optional(data):
  return u8(0) if data is None else u8(1) + data


def group(*keys):
  """A key group: (algorithm, byte, count) for each key, whose bytes are all that byte."""
  return listed([u32(algorithm) + sized(bytes([fill]) * count) for algorithm, fill, count in keys])


def group_name(key_group):
  return hash_of(KIND_KEY_GROUP, key_group)


def by_name(*groups):
  return listed(sorted(groups, key=group_name))


def algorithms(signing, wrapping):
  return listed([u32(number) for number in signing]) + listed([u32(number) for number in wrapping])


def link(number, fill):
  return u64(number) + (name(fill) if number else ZEROS)


SIGNER = name(0x11) + name(0x12)  # device, certificate
POSITION = listed([name(0x21), name(0x22)])
LIFETIME = u64(START) + u64(START + HOUR)
ROOT_ONE = group((1, 0x31, 32))
ROOT_TWO = group((1, 0x32, 32))
PAIR = group((1, 0x33, 32), (7, 0x34, 48))
FALLBACK = group((2, 0x35, 32))


def key_event(kind, body, rests_on=(0x21,), had_seen=()):
  """An event that a root key signs. An inception and a suspension have neither list."""
  return VERSION + u8(kind) + listed([name(fill) for fill in rests_on]) + listed([name(fill) for fill in had_seen]) + body


def reaches(*signers):
  return listed([name(fill) + u64(number) for fill, number in signers])


def key_events():
  inception = by_name(ROOT_ONE, ROOT_TWO) + group_name(FALLBACK) + PAIR + algorithms([1, 2], [7])
  return {
    "Inception": VERSION + u8(1) + inception,
    "AddHomeDevice": key_event(2, u8(1) + u8(1) + PAIR + ROOT_ONE),
    "AddRentedNode": key_event(2, u8(3) + u8(2) + u8(0) + ROOT_ONE + PAIR, (0x21, 0x22), (0x23, 0x24)),
    "Suspend": VERSION + u8(3) + SIGNER + link(7, 0x41) + name(0x42) + link(5, 0x43),
    "LiftAcceptingNothing": key_event(4, name(0x42) + u8(1) + reaches((0x11, 7))),
    "LiftAcceptingEverything": key_event(4, name(0x42) + u8(2) + reaches((0x11, 7), (0x13, 2))),
    "LiftAcceptingUpTo": key_event(4, name(0x42) + u8(3) + link(6, 0x44) + reaches((0x11, 7))),
    "RemoveWithoutHeir": key_event(5, name(0x42) + link(0, 0) + u8(0) + listed([])),
    "RemoveWithHeir": key_event(5, name(0x42) + link(5, 0x43) + u8(1) + name(0x45) + link(4, 0x46)
                                + listed([name(0x49), name(0x4A)])),
    "NameHeir": key_event(6, name(0x42) + name(0x45) + link(4, 0x46)),
    "ReplaceRootKey": key_event(7, group_name(ROOT_ONE) + ROOT_TWO),
    "SwitchRootKeys": key_event(8, FALLBACK + by_name(ROOT_TWO, PAIR) + name(0x47)),
    "LowerTimeFloor": key_event(9, u64(START)),
    "AcceptHeldWork": key_event(10, name(0x42) + link(9, 0x48) + reaches((0x11, 7))),
    "SetAlgorithms": key_event(11, algorithms([2], [])),
    "RotateRecoveryKey": key_event(12, PAIR),
  }


def tokens():
  device = u8(1) + name(0x11)
  invoke = u8(1) + name(0x51) + u32(4)
  caveats = [u8(1) + name(0x52), u8(1) + name(0x53), u8(2) + u64(250_000), u8(3)]
  return {
    "TokenFromDevice": VERSION + device + SIGNER + u8(0) + u8(2) + name(0x54) + invoke + listed([]) + LIFETIME,
    "TokenFromActiveObject": VERSION + u8(3) + name(0x55) + SIGNER + u8(1) + name(0x56) + optional(name(0x57))
                             + u8(3) + name(0x58) + u8(2) + name(0x59) + u32(7) + listed(caveats) + LIFETIME,
  }


def changes():
  head = VERSION + SIGNER
  first, later = link_place(1, None), link_place(8, 0x61)
  return {
    "CreateCounter": head + first + listed([]) + u8(0) + u8(0) + u8(1) + u8(1) + u32(1) + u8(0) + u8(0),
    "CreateActiveObject": head + later + POSITION + u8(0) + u8(0) + u8(1) + u8(2) + name(0x11) + u32(2) + optional(name(0x62))
                          + optional(name(0x6C) + name(0x63) + name(0x64)),
    # Mode 4: decided by one device, and each version is the whole value (ADR-130).
    "CreateWholeValue": head + later + POSITION + u8(0) + u8(0) + u8(1) + u8(4) + name(0x11) + u32(2) + optional(name(0x62))
                        + optional(name(0x6C) + name(0x63) + name(0x64)),
    "CreateSingleWriter": head + later + POSITION + u8(0) + u8(0) + u8(1) + u8(3) + name(0x11) + u32(3) + optional(name(0x62))
                          + u8(0),
    "Write": head + later + POSITION + optional(name(0x65) + optional(name(0x66))) + optional(name(0x67)) + u8(2) + name(0x68)
             + listed([name(0x69), name(0x6A)]) + name(0x6B),
  }


# The kind of a chain link's item, which is in the link's hash (ADR-129).
LINK_KIND_CHANGE, LINK_KIND_KEY_EVENT, LINK_KIND_CALL, LINK_KIND_BACKUP_MANIFEST = 1, 2, 5, 6


def link_place(number, previous):
  return u64(number) + (ZEROS if previous is None else name(previous))


def calls():
  interface, values = name(0x71), sized(b"\x05\x00\x00\x00")
  intent = name(0x72) + u64(START + HOUR)
  plain = name(0x73) + u8(0)
  delegated = name(0x74) + optional(name(0x75) + optional(name(0x76)))
  remote = name(0x77) + u64(START) + u64(5_000_000_000) + u32(65536)
  return {
    "MachineRead": VERSION + interface + u32(3) + u8(1) + u8(1) + SIGNER + remote + plain + listed([]) + values,
    "MachineFirstSend": VERSION + interface + u32(3) + u8(2) + intent + u8(1) + SIGNER + link_place(8, 0x61) + remote
                        + delegated + listed([plain]) + values,
    "MachineRetry": VERSION + interface + u32(3) + u8(3) + intent + name(0x77) + u8(1) + SIGNER + remote + delegated
                    + listed([plain]) + values,
    "MachineLookUp": VERSION + interface + u32(3) + u8(4) + intent + name(0x77) + u8(1) + SIGNER + remote + delegated
                     + listed([plain]) + values,
  }


def answers():
  return {
    "AnswerDone": VERSION + u8(1) + u8(2) + u32(0) + u8(0) + listed([name(0x73) + u8(0)]) + sized(b"\x01\x02\x03"),
    "AnswerOwed": VERSION + u8(1) + u8(2) + u32(256) + u8(1) + listed([name(0x73) + u8(0)]) + sized(b""),
    "AnswerRejected": VERSION + u8(10) + u8(1) + u32(4) + u8(0) + listed([]) + sized(b""),
    "AnswerNeedsChecking": VERSION + u8(14) + u8(3) + u32(0) + u8(0) + listed([]) + sized(b""),
  }


def wrapped(fill, algorithm, byte, count):
  return name(fill) + u32(algorithm) + sized(bytes([byte]) * count)


def epoch_head():
  hosting = listed([name(0xB1), name(0xB2)])
  return VERSION + name(0x68) + SIGNER + link_place(8, 0x61) + POSITION + hosting + name(0xB3)


def grant_head():
  return VERSION + name(0xA2) + SIGNER + link_place(9, 0x61) + POSITION + optional(name(0xB1))


def signature_record(subject):
  sign = lambda key_group, *signatures: group_name(key_group) + listed(
    [u32(algorithm) + sized(bytes([fill]) * count) for algorithm, fill, count in signatures])
  groups = sorted([sign(ROOT_ONE, (1, 0x81, 64)), sign(PAIR, (1, 0x82, 64), (7, 0x83, 100))])
  return VERSION + subject + listed(groups)


def approvals():
  """What a root key approved, and what takes it back, from ADR-086."""
  head = VERSION + name(0x93) + group_name(ROOT_ONE) + SIGNER + POSITION + u64(START)
  after = listed([name(0x95), name(0x96)])
  return {"AllowHosting": head + listed([]) + u8(1) + allow_hosting(), "MarkNotSensitive": head + after + u8(2),
          "AllowSpending": head + listed([]) + u8(3) + allow_spending()}


def allow_hosting():
  return name(0x92) + listed([name(0x91), name(0x94)]) + u64(START + HOUR)


def allow_spending():
  agent = u8(2) + name(0x98)
  return agent + u8(4) + name(0x99) + u64(5_000_000) + u64(START + HOUR)


def withdrawals():
  head = VERSION + SIGNER + name(0x98)
  return {"TaskIsSensitive": head + u8(1) + name(0x93) + listed([name(0x95), name(0x96)]),
          "ObjectIsStopped": head + u8(2) + name(0x91) + name(0x92) + listed([]),
          "AgentIsStopped": head + u8(3) + name(0x98) + listed([])}


def agent_scope():
  """What an agent may do, from ADR-090: on two devices, to read one object and to do all with another."""
  grants = [name(0x91) + u32(1), name(0x94) + u32(7)]
  return listed([name(0x11), name(0x92)]) + listed(grants) + u64(5_000_000) + u64(100) + u64(START + HOUR)


def agent_delegation():
  return VERSION + name(0x98) + name(0x93) + agent_scope() + SIGNER + POSITION + LIFETIME + listed([name(0x95)])


def task_records():
  """What is asked of the broker about a task, and its answers, from ADR-087."""
  root_key = group_name(ROOT_ONE)
  return [
    ("DraftHosting", "TaskRequest", VERSION + u8(1) + name(0x93) + root_key + u8(1) + allow_hosting()),
    ("DraftNotSensitive", "TaskRequest", VERSION + u8(1) + name(0x93) + root_key + u8(2)),
    ("GiveApproval", "TaskRequest", VERSION + u8(2) + sized(b"\x01\x02\x03") + sized(b"\x04\x05")),
    ("HostObject", "TaskRequest", VERSION + u8(3) + name(0x91) + name(0x92) + LIFETIME),
    ("StopHosting", "TaskRequest", VERSION + u8(4) + name(0x91) + name(0x92)),
    ("MarkSensitive", "TaskRequest", VERSION + u8(5) + name(0x93)),
    ("AskTasks", "TaskRequest", VERSION + u8(6) + listed([name(0x93), name(0x98)])),
    ("DelegateToAgent", "TaskRequest", VERSION + u8(7) + name(0x98) + agent_scope()),
    ("StopAgent", "TaskRequest", VERSION + u8(8) + name(0x98)),
    ("WriteTrail", "TaskRequest", VERSION + u8(9)),
    ("AskWhatRestsOnAKey", "TaskRequest", VERSION + u8(10) + optional(root_key)),
    ("AskWhatRestsOnNone", "TaskRequest", VERSION + u8(10) + u8(0)),
    ("ApprovalDrafted", "TaskAnswer", VERSION + u8(1) + sized(b"\x01\x02\x03")),
    ("ApprovalGiven", "TaskAnswer", VERSION + u8(2) + name(0x95)),
    ("ObjectHosted", "TaskAnswer", VERSION + u8(3) + name(0x97)),
    ("HostingStopped", "TaskAnswer", VERSION + u8(4) + listed([name(0x91), name(0x94)])),
    ("TaskMarkedSensitive", "TaskAnswer", VERSION + u8(5)),
    ("TasksKnown", "TaskAnswer", VERSION + u8(6) + listed([name(0x93) + u8(0) + u8(1), name(0x98) + u8(1) + u8(0)])
     + listed([name(0x97) + name(0x93) + name(0x91) + name(0x92) + optional(name(0x95)) + u64(START + HOUR),
               name(0x99) + name(0x98) + name(0x94) + name(0x11) + u8(0) + u64(START + HOUR)])
     + listed([name(0x98) + name(0x93) + u8(2) + u64(START + HOUR) + agent_scope()])),
    ("AgentDelegated", "TaskAnswer", VERSION + u8(7) + name(0x97)),
    ("AgentStopped", "TaskAnswer", VERSION + u8(8)),
    ("TrailWritten", "TaskAnswer", VERSION + u8(9)),
    ("WhatRestsOn", "TaskAnswer", VERSION + u8(10)
     + listed([name(0x95) + name(0x93) + u8(1) + allow_hosting(), name(0x96) + name(0x98) + u8(2),
               name(0x97) + name(0x98) + u8(3) + allow_spending()]) + u32(5)
     + listed([name(0x97) + name(0x93) + name(0x91) + name(0x92) + optional(name(0x95)) + u64(START + HOUR)]) + u32(1)),
  ]


def store_records():
  """What the object store appends (ADR-054): a piece of an item, a commit with each kind of entry that
  goes with others, a drop, which goes alone, and the entries of a store that is written anew (ADR-114) and of
  forgetting intents (ADR-115), which go alone as well, and the store's count of days (ADR-130)."""
  write = changes()["Write"]
  signatures = signature_record(hash_of(KIND_CHANGE, write))
  caller = u8(3) + name(0x92)
  entries = [
    u8(1) + sized(write),
    u8(2) + sized(key_events()["Inception"]),
    u8(3) + u8(2) + sized(tokens()["TokenFromDevice"]),
    u8(4) + sized(signatures),
    u8(5) + name(0x11) + u64(9) + u8(LINK_KIND_CALL) + name(0x42) + name(0x41),
    u8(6) + name(0x72) + caller + name(0x75) + u64(START + HOUR) + sized(b"\x01\x02\x03"),
    u8(7) + u8(1) + name(0x76) + optional(sized(b"\x04")),
    u8(7) + u8(2) + name(0x77) + optional(None),
  ]
  return {
    "ItemPiece": VERSION + u8(1) + u8(1) + u32(5) + u32(0) + sized(b"chunk"),
    "CommitOfEachKind": VERSION + u8(2) + listed(entries),
    "CommitOfADrop": VERSION + u8(2) + listed([u8(8) + listed([name(0x42), name(0x43)])]),
    "CommitOfACopyBegun": VERSION + u8(2) + listed([u8(11) + u64(3)]),
    "CommitOfACopyWhole": VERSION + u8(2) + listed([u8(12) + u64(3) + u64(4096)]),
    "CommitOfKeptSignatures": VERSION + u8(2) + listed([u8(13) + listed([name(0x44), name(0x45)])]),
    "CommitOfForgottenIntents":
      VERSION + u8(2) + listed([u8(14) + u64(START // 1_000_000_000) + listed([name(0x72), name(0x73)]) + listed([name(0x77)])]),
    "CommitOfADayCount": VERSION + u8(2) + listed([u8(15) + u64(41) + u64(3 * HOUR) + u64(START) + u64(START + HOUR)]),
    "CommitOfVersionNotes":
      VERSION + u8(2) + listed([
        u8(16) + listed([
          name(0x51) + u8(1) + u64(12),
          name(0x51) + u8(2) + u64(40),
          name(0x52) + u8(5) + u64(0) + name(0x61),
          name(0x53) + u8(7) + u64(0),
          name(0x53) + u8(10) + u64(0) + name(0x62),
          name(0x54) + u8(11) + u64(41),
        ]) + listed([name(0x81), name(0x82)]) + optional(name(0x91))]),
  }


def launcher_records():
  """What the launcher and the services tell each other (ADR-056)."""
  ipv4 = bytes(10) + b"\xff\xff" + bytes([192, 0, 2, 1]) + u16(4100)
  ipv6 = bytes([0x20, 0x01, 0x0D, 0xB8]) + bytes(11) + b"\x01" + u16(4200)
  return [
    ("StartGate", "ServiceStart", VERSION + u8(2) + listed([u8(1), u8(3)]) + ipv4 + u8(0)),
    ("StartBrokerWithPeer", "ServiceStart", VERSION + u8(3) + listed([u8(1), u8(2), u8(4), u8(5)]) + optional(ipv6)),
    ("StartPlacement", "ServiceStart", VERSION + u8(6) + listed([u8(1), u8(5)]) + u8(0)),
    ("StartScreen", "ServiceStart", VERSION + u8(7) + listed([u8(1), u8(5)]) + u8(0)),
    ("LaunchInstance", "LauncherCall", VERSION + u8(1) + u64(1)),
    ("EndInstance", "LauncherCall", VERSION + u8(2) + u64(2**63 - 1)),
    ("LaunchIntake", "LauncherCall", VERSION + u8(3) + u64(9)),
    ("AskSecurityKeyProcess", "LauncherCall", VERSION + u8(4) + u64(9)),
    ("NumberInUse", "LauncherAnswer", VERSION + u8(2)),
    ("StopService", "ServiceCall", VERSION + u8(1)),
    ("InstanceProcessEnded", "ServiceCall", VERSION + u8(2) + u64(7) + u32(0xC0000005)),
  ]


def broker_records():
  """What the identity broker keeps (ADR-050), and what two brokers say to each other (ADR-110)."""
  secret = lambda algorithm, fill, count: u32(algorithm) + sized(bytes([fill]) * count)
  keys = u16(2) + u8(1) + name(0xC1) + name(0x11) + name(0x12) + listed([secret(1, 0xC2, 32)])
  chain = u8(1) + link_place(8, 0x61)
  return [
    ("KeysOfDevice", "DeviceKeys", keys + listed([secret(1, 0xC3, 32), secret(2, 0xC4, 128)]) + listed([secret(257, 0xC5, 32)])),
    # A machine's secrets under a lock (ADR-144): whose they are, the machine's signing keys, what a locked broker reads
    # of the device, the ways in (1 PIN and chip, 2 a security key, 4 a stand-in, each with a salt, what it says and the sealed record key), and
    # the sealed keys. The sealed bytes here are no cipher's: the layout is what these samples hold.
    ("LockedKeysOfDevice", "DeviceLockRecord",
     u16(3) + u8(2) + name(0xD0) + name(0xC1) + name(0x11) + name(0x12)
     + listed([u8(1) + name(0x31) + sized(b"") + sized(bytes(range(64))),
               u8(2) + name(0x30) + sized(b"\x01\x02\x03") + sized(bytes(range(64, 128)))])
     + sized(bytes(range(48)))),
    ("LockedKeysOfMachine", "DeviceLockRecord",
     u16(3) + u8(1) + name(0xD0) + bytes(96) + listed([u8(4) + name(0x30) + sized(b"") + sized(bytes(range(64)))])
     + sized(bytes(range(33)))),
    # The desk where a device is unlocked (ADR-144): how the lock stands, and opening it by a way in of a kind, with
    # what was typed for it or nothing. A standing is 1 no lock, 2 unlocked, 3 locked, and comes with the kinds of the ways in.
    ("AskHowTheLockStands", "LockRequest", VERSION + u8(1)),
    ("AskToUnlock", "LockRequest", VERSION + u8(2) + u8(4) + sized(b"482913")),
    ("AskToUnlockWithNothingTyped", "LockRequest", VERSION + u8(2) + u8(2) + sized(b"")),
    ("LockIsShut", "LockResult", VERSION + u8(1) + u8(3) + listed([u8(1), u8(2)])),
    ("NoLockAtAll", "LockResult", VERSION + u8(1) + u8(1) + listed([])),
    ("LockOpened", "LockResult", VERSION + u8(2)),
    ("Floor", "TimeFloor", VERSION + u64(START + HOUR) + u64(START)),
    ("KeysOfMachine", "MachineKeys", VERSION + u8(1) + listed([secret(1, 0xC6, 32)]) + listed([secret(257, 0xC7, 32)])),
    ("MachinesKnown", "KnownMachines", VERSION + listed(sorted(
      [ROOT_ONE + bytes(15) + u8(1) + u16(4000), PAIR + bytes(10) + b"\xff\xff\x0a\x00\x00\x02" + u16(4001)],
      key=lambda machine: group_name(machine[:-18]))) + listed([])),
    ("MachinesOutside", "KnownMachines", VERSION + listed([]) + listed(outside_machines())),
    ("NoMachineKnown", "KnownMachines", VERSION + listed([]) + listed([])),
    ("DevicesWithheld", "WithheldDevices", VERSION + name(0x20) + listed([name(0x21), name(0x22)])),
    ("EventsOnTheShelf", "KeyEventShelf", VERSION + listed([signed_record(b"\x01\x02\x03", b"\x04\x05"),
                                                            signed_record(b"\x06", b"\x07")]) +
     listed([name(0x42) + u8(1) + u8(0) + listed([name(0x31)]) + u8(0),
             name(0x43) + u8(1) + u8(1) + listed([name(0x31), name(0x32)]) + u8(1)])),
    ("MarksOnTheShelf", "KeyEventShelf", VERSION + listed([]) + listed([name(0x42) + u8(0) + u8(1) + listed([]) + u8(1)])),
    ("AddressesOfDevices", "DeviceAddresses", VERSION + listed([
      name(0x21) + listed([bytes(10) + b"\xff\xff\x0a\x00\x00\x02" + u16(4100)]) + listed([]),
      name(0x22) + listed([]) + listed([name(0x21) + bytes(15) + u8(1) + u16(4200), name(0x22) + bytes(15) + u8(2) + u16(4201)])])),
    ("NoAddressKnown", "DeviceAddresses", VERSION + listed([])),
    ("PeerFirstSend", "PeerRequest", VERSION + u8(1) + chain + sized(b"\x01\x02") + sized(b"\x03") + sized(b"\x04\x05\x06")),
    ("PeerRead", "PeerRequest", VERSION + u8(1) + u8(0) + sized(b"\x01\x02") + sized(b"\x03") + sized(b"\x04\x05\x06")),
    ("PeerStoreMessage", "PeerRequest", VERSION + u8(2) + u64(5_000_000_000) + sized(b"\x07\x08")),
    ("PeerKeyAsk", "PeerRequest", VERSION + u8(3) + name(0x68) + name(0xA2)),
    ("PairingCommit", "PeerRequest", VERSION + u8(4) + u32(12_345_678) + name(0x71)),
    ("PairingOpen", "PeerRequest", VERSION + u8(5) + PAIR + PAIR + name(0x72)),
    ("PairingFetch", "PeerRequest", VERSION + u8(6) + u64(64)),
    ("PairingChallenge", "PeerAnswer", VERSION + u8(4) + name(0x73) + name(0x74)),
    ("PairingOpened", "PeerAnswer", VERSION + u8(5)),
    ("PeerKeyEvents", "PeerRequest", VERSION + u8(7) + listed([sized(b"\x54\x55") + sized(b"\x56")])),
    ("PeerKeyEventsTaken", "PeerAnswer", VERSION + u8(7)),
    ("PairingLogNotYet", "PeerAnswer", VERSION + u8(6) + u8(0) + listed([]) + u8(0)),
    ("PairingLogPage", "PeerAnswer", VERSION + u8(6) + u8(1) + listed([sized(b"\x54\x55") + sized(b"\x56")]) + u8(1)),
    ("PeerAnswered", "PeerAnswer", VERSION + u8(1) + sized(b"\x01\x02") + sized(b"\x04\x05\x06")),
    ("PeerStoreAnswered", "PeerAnswer", VERSION + u8(2) + u8(1) + u32(0) + sized(b"\x09")),
    ("PeerStoreRefused", "PeerAnswer", VERSION + u8(2) + u8(10) + u32(202) + sized(b"")),
    ("PeerKeyGranted", "PeerAnswer", VERSION + u8(3) + u8(1) + u32(0) + sized(b"\x0a\x0b")),
    ("PeerKeyRefused", "PeerAnswer", VERSION + u8(3) + u8(10) + u32(206) + sized(b"")),
    ("PeerBackup", "PeerRequest", VERSION + u8(8) + sized(b"\x61\x62")),
    ("PeerBackupAnswer", "PeerAnswer", VERSION + u8(8) + sized(b"\x63")),
    ("PeerAddresses", "PeerRequest", VERSION + u8(9) + listed([name(0x21) + bytes(10) + b"\xff\xff\x0a\x00\x00\x02" + u16(4100)])),
    ("PeerAddressesTaken", "PeerAnswer", VERSION + u8(9)),
    ("PeerLocks", "PeerRequest", VERSION + u8(10) + sized(b"\x64\x65")),
    ("PeerLocksTaken", "PeerAnswer", VERSION + u8(10)),
    ("PeerLocksNotTaken", "PeerAnswer", VERSION + u8(11)),
    # A storage node and a device are introduced (ADR-131). The eleventh answer is the other answer about the locks.
    ("IntroductionCommit", "PeerRequest", VERSION + u8(11) + u32(87_654_321) + name(0x75)),
    ("IntroductionOpen", "PeerRequest", VERSION + u8(12) + PAIR + name(0x76) + u8(2) + name(0x77)),
    ("IntroductionChallenge", "PeerAnswer", VERSION + u8(12) + PAIR + name(0x78)),
    ("IntroductionOpened", "PeerAnswer", VERSION + u8(13)),
    ("OutsideDo", "PeerRequest", VERSION + u8(13) + sized(b"\x81\x82")),
    ("OutsideFind", "PeerRequest", VERSION + u8(14) + sized(b"\x83")),
    ("OutsideDone", "PeerAnswer", VERSION + u8(14) + sized(b"\x84\x85") + sized(b"\x86")),
    ("OutsideFound", "PeerAnswer", VERSION + u8(15) + sized(b"\x87") + sized(b"\x88")),
    # A suspended device is told (ADR-144): a certificate and a suspension, each with its signatures.
    ("PeerSuspension", "PeerRequest", VERSION + u8(15) + sized(b"\x57\x58") + sized(b"\x59") + sized(b"\x5a") + sized(b"\x5b\x5c")),
    ("PeerSuspensionTaken", "PeerAnswer", VERSION + u8(16)),
  ]


def owner_records():
  """What the person at the screen asks of the broker and is answered, and the development tool's inbox (ADR-076)."""
  prepare = lambda wish: VERSION + u8(1) + group_name(ROOT_ONE) + wish
  known = lambda fill, role, flags, end, heir, frozen: \
    name(fill) + u8(role) + bytes(flags) + end + optional(heir) + u8(frozen)
  devices = [known(0x11, 1, [1, 1, 0, 0], link(9, 0x49), None, 0), known(0x42, 3, [0, 0, 1, 1], link(0, 0), name(0x11), 1)]
  return [
    ("OwnerAsksIdentity", "OwnerRequest", VERSION + u8(1) + sized(b"\x51\x52")),
    ("OwnerAsksPairing", "OwnerRequest", VERSION + u8(4) + sized(b"\x51\x52")),
    ("OpenPairing", "PairingRequest", VERSION + u8(1)),
    ("TypeCode", "PairingRequest", VERSION + u8(2) + u32(123_456)),
    ("JoinAt", "PairingRequest", VERSION + u8(3) + bytes(15) + u8(1) + u16(4100) + u32(12_345_678)),
    ("PairingIsOpen", "PairingResult", VERSION + u8(1) + u32(12_345_678)),
    ("ConfirmJoin", "PairingRequest", VERSION + u8(4) + u32(654_321)),
    ("CodeMatches", "PairingResult", VERSION + u8(2) + u8(1) + u8(1) + PAIR + PAIR + u32(654_321) + u8(0) + u8(1)),
    ("CodeMatchesADevice", "PairingResult", VERSION + u8(2) + u8(1) + u8(1) + PAIR + PAIR + u32(654_321) + u8(1) + name(0x31) + u8(2)),
    ("CodeMatchesARemovedDevice", "PairingResult",
     VERSION + u8(2) + u8(1) + u8(1) + PAIR + PAIR + u32(654_321) + u8(1) + name(0x31) + u8(4)),
    ("CodeMismatch", "PairingResult", VERSION + u8(2) + u8(2) + u8(0)),
    ("JoinBegun", "PairingResult", VERSION + u8(3)),
    ("JoinConfirmed", "PairingResult", VERSION + u8(4) + u8(1)),
    ("AskJoinState", "PairingRequest", VERSION + u8(5)),
    ("JoinStateCodeShown", "PairingResult", VERSION + u8(5) + u8(3) + u32(123_456)),
    ("AskNewKeys", "PairingRequest", VERSION + u8(6)),
    ("JoinNear", "PairingRequest", VERSION + u8(7) + u32(12_345_678)),
    ("JoinStateTwoAnswered", "PairingResult", VERSION + u8(5) + u8(6) + u32(0)),
    ("NewKeysMade", "PairingResult", VERSION + u8(6)),
    ("OwnerAnswerDone", "OwnerAnswer", VERSION + u8(1) + u32(0) + sized(b"\x53")),
    ("OwnerAnswerRefused", "OwnerAnswer", VERSION + u8(10) + u32(208) + sized(b"")),
    ("PrepareAddition", "IdentityRequest", prepare(u8(1) + u8(1) + u8(1) + PAIR + ROOT_ONE)),
    ("PrepareLift", "IdentityRequest", prepare(u8(2) + name(0x42) + u8(3) + link(6, 0x44))),
    ("PrepareRemoval", "IdentityRequest", prepare(u8(3) + name(0x42) + u8(1) + listed([name(0x47)]))),
    ("PrepareHeir", "IdentityRequest", prepare(u8(4) + name(0x42))),
    ("PrepareAcceptance", "IdentityRequest", prepare(u8(5) + name(0x42) + link(6, 0x44))),
    ("PrepareLowerFloor", "IdentityRequest", prepare(u8(6) + u64(START))),
    ("PrepareReplacedRootKey", "IdentityRequest", prepare(u8(7) + group_name(ROOT_TWO) + PAIR)),
    ("PrepareSwitch", "IdentityRequest",
     prepare(u8(8) + FALLBACK + by_name(ROOT_TWO, PAIR) + name(0x47) + listed([name(0x21), name(0x22)]) +
             listed([name(0x33)]) + listed([name(0x42)]))),
    ("PrepareAlgorithms", "IdentityRequest", prepare(u8(9) + algorithms([1, 2], [7]))),
    ("SubmitEvent", "IdentityRequest", VERSION + u8(2) + sized(b"\x54\x55") + sized(b"\x56")),
    ("SuspendDevice", "IdentityRequest", VERSION + u8(3) + name(0x42)),
    ("AskDevices", "IdentityRequest", VERSION + u8(4)),
    ("SubmitSwitch", "IdentityRequest", VERSION + u8(5) + sized(b"\x54\x55") + sized(b"\x56") + sized(b"\x5c")),
    ("SubmitSwitchNothingShown", "IdentityRequest", VERSION + u8(5) + sized(b"\x54\x55") + sized(b"\x56") + sized(b"")),
    ("AskEvents", "IdentityRequest", VERSION + u8(6) + listed([]) + listed([])),
    ("AskEventsWithoutAKey", "IdentityRequest", VERSION + u8(6) + listed([name(0x33)]) + listed([name(0x31), name(0x32)])),
    ("EventPrepared", "IdentityResult", VERSION + u8(1) + sized(b"\x57")),
    ("EventSubmitted", "IdentityResult", VERSION + u8(2) + u8(1) + u8(1)),
    ("DeviceSuspended", "IdentityResult", VERSION + u8(3) + name(0x48)),
    ("DevicesKnown", "IdentityResult", VERSION + u8(4) + listed(devices) + u8(0) + listed([name(0x31), name(0x32)])),
    ("SwitchPrepared", "IdentityResult",
     VERSION + u8(5) + sized(b"\x57") + u8(1) + u8(1) + listed([name(0x31), name(0x32)]) + listed([name(0x33)]) +
     listed([name(0x42)]) + listed([]) + listed([name(0x44)]) + listed([name(0x42), name(0x43)])),
    ("EventsKnown", "IdentityResult",
     VERSION + u8(6) + listed([name(0x21) + u8(1) + name(0x31) + ZEROS + ZEROS + u8(1) + u8(0),
                               name(0x41) + u8(7) + name(0x31) + name(0x32) + name(0x33) + u8(1) + u8(0),
                               name(0x42) + u8(5) + name(0x31) + name(0x43) + ZEROS + u8(0) + u8(1)]) + u8(0) + listed([]) +
     u32(0) + listed([])),
    ("EventsKnownWithRootKeys", "IdentityResult",
     VERSION + u8(6) + listed([]) + u8(1) +
     listed([key + flags for key, flags in sorted([(ROOT_TWO, u8(1) + ZEROS + ZEROS), (PAIR, u8(0) + name(0x21) + group_name(ROOT_TWO))],
                                                  key=lambda known: group_name(known[0]))]) + u32(3) +
     listed([name(0x51), name(0x52)])),
    ("Inbox", "OwnerInbox", VERSION + listed([u64(1) + sized(b"\x58"), u64(3) + sized(b"\x59\x5a")])),
    ("Outbox", "OwnerOutbox", VERSION + u64(3) + listed([u64(3) + sized(b"\x5b")])),
  ]


def datagrams():
  """What two machines send, from the tables in ADR-052. A datagram has at most 1,200 bytes."""
  starter, answerer, cookie = u64(0x0102030405060708), u64(0x1112131415161718), b"\xB1" * 32
  return {
    "Knock": VERSION + u8(1) + starter + bytes(1189),
    "Cookie": VERSION + u8(2) + starter + cookie,
    "HelloFirstPiece": VERSION + u8(3) + starter + cookie + u8(0) + u8(2) + b"\xB2" * 1155,
    "HelloLastPiece": VERSION + u8(3) + starter + cookie + u8(1) + u8(2) + b"\xB3" * 61,
    "ReplyPiece": VERSION + u8(4) + starter + answerer + u8(0) + u8(1) + b"\xB4" * 5,
    "FinishPiece": VERSION + u8(5) + answerer + u8(1) + u8(3) + b"\xB5" * 1187,
    "Sealed": VERSION + u8(6) + answerer + u8(9) + u64(0x2122232425262728) + b"\xB6" * 17,
    "Seek": VERSION + u8(7) + starter + bytes(range(0x70, 0x80)),
    "Here": VERSION + u8(8) + starter + bytes(range(0x70, 0x80)),
  }


def session_contents():
  """What a sealed datagram holds, from ADR-052. It has no version of its own: the datagram's header has it."""
  request, answer = u8(0) + u64(7), u8(1) + u64(6)
  arrived = u8(1) + listed([u64(3) + u64(5), u64(9) + u64(9)])
  return {
    "ContentOfEachItem": listed([arrived, u8(2), u8(3) + answer + u32(1) + u32(2) + sized(b"\xB7" * 9), u8(4) + request]),
    "ContentOfAFullPiece": listed([u8(3) + request + u32(0) + u32(2) + sized(b"\xB8" * 1138)]),
  }


def app_manifests():
  """An app of yours of two components, one with a build for two versions of P-code, and one of somebody else's, from
  ADR-096."""
  gpu = listed([u8(1)])
  # Its role, its name, the kind of its link and the kind of each operation.
  fused = name(0x83) + u8(1) + listed([u8(2), u8(1)])
  splittable = name(0x84) + u8(2) + listed([u8(1)])
  components = [listed([u8(1) + fused, u8(1) + splittable, u8(2) + splittable, u8(3) + name(0x86) + u8(2) + listed([])])
                + listed([u32(1) + name(0x81) + listed([]) + u64(4096) + u64(64),
                          u32(2) + name(0x80) + gpu + u64(1 << 30) + u64(1 << 16)]),
                listed([u8(2) + fused]) + listed([u32(1) + name(0x82) + listed([]) + u64(0) + u64(1)])]
  links = [u32(0) + name(0x83) + u32(1) + u8(1), u32(0) + name(0x84) + u32(0) + u8(2), u32(1) + name(0x83) + u32(0) + u8(2)]
  own = VERSION + sized("Caf\u00e9".encode()) + name(0x87) + optional(None) + u64(3) + listed(components) + listed(links)
  foreign = VERSION + sized(b"A") + name(0x88) + optional(group_name(PAIR) + sized(b"Somebody else")) + u64(1) \
    + listed([listed([]) + listed([u32(1) + name(0x85) + listed([]) + u64(0) + u64(0)])]) + listed([])
  return own, foreign


def effects():
  """What leaves your devices and what is kept of it, from ADR-088 and ADR-089: (sample, record, kind of its name, bytes)."""
  instance, device = u8(2) + name(0x98), u8(1) + name(0x11)
  send_data, booking, payment = u8(1), u8(2), u8(4)
  regions = listed([sized(b"eu-north"), sized(b"eu-west")])

  # Who asks, the kind, the destination and its interface, the operation, the most it may spend, the decision, the
  # approval, and the fields by their numbers.
  data_order = VERSION + instance + send_data + name(0xD1) + name(0x71) + u32(3) + u64(0) + name(0xD2) + optional(None) \
    + listed([u32(0) + sized(b"\x01\x02\x03")])
  booking_order = VERSION + device + booking + name(0xD1) + name(0x71) + u32(4) + u64(250_000) + name(0xD2) \
    + optional(name(0xD3)) + listed([u32(1) + sized(b""), u32(2) + sized(b"\x04\x05")])

  decision = VERSION + name(0x93) + name(0x11) + LIFETIME + name(0xD1) + regions + name(0x71) \
    + listed([u32(3) + u32(0), u32(3) + u32(2), u32(4) + u32(1)])
  permit = VERSION + name(0xD4) + u64(START + HOUR) + regions
  approval = VERSION + name(0x93) + name(0x11) + LIFETIME + instance + payment + name(0xD1)

  # The task, the intent, the call's fingerprint, then what was decided and reserved, and how far it has come. A journal
  # entry of data has no approval: its name is zeros.
  taken = VERSION + name(0x93) + name(0x72) + name(0x78) + instance
  times = u64(START + HOUR) + u64(START + 1)
  dispatching = taken + send_data + name(0xD1) + name(0xD2) + ZEROS + u64(0) + times + u8(1)
  ended = taken + booking + name(0xD1) + name(0xD2) + name(0xD3) + u64(500_000) + times + u8(2) \
    + u8(REJECTED) + u32(256) + u64(200_000) + u64(START + 2) + sized(b"\x06\x07")

  total = VERSION + u64(500_000) + u64(200_000) + u64(3)
  start = VERSION + u64(START) + u8(1)
  return [
    ("EffectOrderData", "EffectOrder", None, data_order),
    ("EffectOrderBooking", "EffectOrder", None, booking_order),
    ("ExportDecision", "ExportDecision", KIND_EXPORT_DECISION, decision),
    ("ExportPermit", "ExportPermit", None, permit),
    ("EffectApproval", "EffectApproval", KIND_EFFECT_APPROVAL, approval),
    ("JournalDispatching", "JournalEntry", None, dispatching),
    ("JournalEnded", "JournalEntry", None, ended),
    ("SpendingTotal", "SpendingTotal", None, total),
    ("JournalStart", "JournalStart", None, start),
  ]


def outside_machines():
  """Two machines that are not yours, in the order of their keys: one that is only sent data, one that is sent effects."""
  compute = (ROOT_ONE, bytes(15) + u8(1) + u16(4300) + u8(1) + name(0x71) + sized(b"us-east") + u8(0) + u8(1))
  system = (PAIR, bytes(10) + b"\xff\xff\x0a\x00\x00\x02" + u16(4301) + u8(2) + name(0x79) + sized(b"eu-west") + u8(1) + u8(3))
  return [keys + rest for keys, rest in sorted((compute, system), key=lambda machine: group_name(machine[0]))]


def task_regions():
  """To which regions a task is limited, signed by the device that decides it (ADR-093)."""
  regions = listed([sized(b"eu-north"), sized(b"eu-west")])
  head = VERSION + name(0x93) + SIGNER
  return {
    "TaskRegions": head + name(0x9A) + u8(1) + regions + listed([]),
    "TaskRegionsNoMore": head + name(0x9B) + u8(0) + listed([]) + listed([name(0x9C), name(0x9D)]),
  }


def outside_records():
  """What a device and a machine that is not yours say to each other, and what the person asks about one (ADR-092,
  ADR-093): (sample, record, kind of its name, bytes)."""
  intent = name(0x72) + u64(START + HOUR)
  fields = listed([u32(1) + sized(b""), u32(2) + sized(b"\x04\x05")])
  head = VERSION + name(0xD1) + bytes([0xD5]) * 32 + name(0x71)
  answer = name(0x74) + u32(6) + sized(b"\x01") + u8(1) + u32(0) + sized(b"\x02\x03")
  refused_answer = name(0x74) + u32(7) + sized(b"") + u8(REJECTED) + u32(256) + sized(b"")
  said = VERSION + name(0xD1) + name(0xD6) + sized(b"eu-west") + u64(START)
  regions = listed([sized(b"eu-north"), sized(b"eu-west")])
  return [
    ("QuestionOfData", "OutsideQuestion", KIND_OUTSIDE_QUESTION, head + u8(1) + optional(None) + u32(3) + u64(0) + fields),
    ("QuestionOfAnEffect", "OutsideQuestion", KIND_OUTSIDE_QUESTION,
     head + u8(1) + optional(intent) + u32(4) + u64(250_000) + listed([])),
    ("QuestionOfALookUp", "OutsideQuestion", KIND_OUTSIDE_QUESTION, head + u8(2) + intent),
    ("StatementOfARun", "OutsideStatement", KIND_OUTSIDE_STATEMENT,
     said + u8(1) + u32(0) + u64(0) + optional(name(0x63)) + sized(b"\x06\x07") + listed([answer, refused_answer])),
    ("StatementOfAnEffect", "OutsideStatement", KIND_OUTSIDE_STATEMENT,
     said + u8(REJECTED) + u32(256) + u64(200_000) + optional(None) + sized(b"") + listed([])),
    ("RunTerms", "RunTerms", None, VERSION + name(0x71) + u32(5) + listed([name(0x74), name(0x75)])
     + listed([u8(2) + name(0x71) + u8(2) + listed([u8(1)])]) + u64(4096) + u64(64)),
    ("KnowMachine", "OutsideRequest", None, VERSION + u8(1) + outside_machines()[0]),
    ("ForgetMachine", "OutsideRequest", None, VERSION + u8(2) + name(0xD1)),
    ("AskMachines", "OutsideRequest", None, VERSION + u8(3)),
    ("LimitRegions", "OutsideRequest", None, VERSION + u8(4) + name(0x93) + regions),
    ("AskTaskRegions", "OutsideRequest", None, VERSION + u8(5) + name(0x93)),
    ("MachineIsKnown", "OutsideResult", None, VERSION + u8(1) + name(0xD1)),
    ("MachineIsForgotten", "OutsideResult", None, VERSION + u8(2)),
    ("MachinesAre", "OutsideResult", None, VERSION + u8(3) + listed(outside_machines())),
    ("TaskRegionsAre", "OutsideResult", None, VERSION + u8(4) + u8(1) + regions),
    ("TaskGoesNowhere", "OutsideResult", None, VERSION + u8(4) + u8(1) + listed([])),
  ] + [(sample, "TaskRegions", KIND_TASK_REGIONS, data) for sample, data in task_regions().items()]


def backup_permits():
  """What a root key signs so that a machine that is no device may read a holding (ADR-082): without a fallback key, and
  with one."""
  head = VERSION + name(0x55) + name(0xA7) + name(0xA8) + LIFETIME
  return {"BackupPermit": head + optional(None), "BackupPermitWithFallback": head + optional(FALLBACK)}


def node_item(kind, fill):
  return u8(kind) + name(fill)


def signed_record(record, signatures):
  return sized(record) + sized(signatures)


def node_records():
  """What a machine and a storage node say to each other, what the node's broker asks of its store, what that store
  keeps and the node's list (ADR-082)."""
  chunk, head = node_item(1, 0xD1), 7
  asked = listed([chunk, node_item(2, 0xD0)])
  # An item of three bytes, which is one piece.
  place = u32(3) + u32(0)
  piece = sized(b"\x64\x65\x66")
  put = chunk + place + piece
  get = chunk + u32(2 * 1024 * 1024)
  names_after = u8(head) + optional(name(0xD2))
  event = signed_record(b"\x54\x55", b"\x56")
  permit = backup_permits()["BackupPermit"]
  have_answer = listed([u8(1), u8(0)])
  put_answer = u8(1) + u32(3)
  get_answer = u8(1) + place[:4] + piece
  list_answer = u8(1) + listed([name(0xD1), name(0xD2)]) + u8(1)
  log_read_answer = u8(1) + listed([event]) + u8(1)
  holding, sender = name(0x55), name(0xA8)
  requests = [
    ("AskNodeHave", u8(1) + asked),
    ("AskNodePut", u8(2) + put),
    ("AskNodeGet", u8(3) + get),
    ("AskNodeList", u8(4) + names_after),
    ("AskNodeLogPut", u8(5) + listed([event])),
    ("AskNodeLogRead", u8(6) + u8(1) + name(0x64)),
    ("AskNodeShowPermit", u8(7) + sized(permit) + sized(signature_record(hash_of(KIND_BACKUP_PERMIT, permit)))),
    # That the machine was given the number of an identity the node stores for (ADR-131).
    ("AskNodeShowProof", u8(8) + name(0x65)),
  ]
  answered = [
    ("NodeHaveAnswered", u8(1) + have_answer),
    ("NodePutAnswered", u8(2) + put_answer),
    ("NodeGetAnswered", u8(3) + get_answer),
    ("NodeListAnswered", u8(4) + list_answer),
    ("NodeLogPutAnswered", u8(5) + u8(1) + listed([u8(1), u8(4)])),
    ("NodeLogReadAnswered", u8(6) + log_read_answer),
    ("NodePermitAnswered", u8(7) + u8(8) + u64(START)),
    # The name of the identity, and the root keys that stand in the node's log of it.
    ("NodeProofAnswered", u8(8) + name(0x55) + listed([ROOT_ONE, PAIR])),
  ]
  calls_of_store = [
    ("NodeStoreHave", u8(1) + holding + sender + asked),
    ("NodeStorePut", u8(2) + holding + sender + u64(1 << 30) + put),
    ("NodeStoreGet", u8(3) + holding + optional(sender) + get),
    ("NodeStoreList", u8(4) + holding + names_after),
    ("NodeStoreKeepLog", u8(5) + holding + listed([event]) + listed([u8(2)]) + listed([name(0x42), name(0x43)])),
    ("NodeStoreReadLog", u8(6) + holding + u8(1) + name(0x64)),
    # How much two machines have used of the holding's room, in ascending order of their names.
    ("NodeStoreUsed", u8(7) + holding + listed([name(0xA8), name(0xA9)])),
  ]
  store_answered = [
    ("NodeStoreHaveAnswered", u8(1) + have_answer),
    ("NodeStorePutAnswered", u8(2) + put_answer),
    ("NodeStoreGetAnswered", u8(3) + get_answer),
    ("NodeStoreListAnswered", u8(4) + list_answer),
    ("NodeStoreLogKept", u8(5) + u8(1)),
    ("NodeStoreLogReadAnswered", u8(6) + log_read_answer),
    ("NodeStoreUsedAnswered", u8(7) + u8(1) + listed([u64(3), u64(0)])),
  ]
  kept = [
    ("NodeKeptPiece", u8(1) + holding + put),
    ("NodeKeptSent", u8(2) + holding + sender + chunk),
    ("NodeKeptLogEvent", u8(3) + holding + event + u8(1)),
    ("NodeKeptLogDrop", u8(4) + holding + listed([name(0x42), name(0x43)])),
  ]
  # A machine that may store, with its room, and one that may read, until a time: in the order of their keys' names.
  served = sorted([(ROOT_ONE, name(0x55) + u8(1) + u64(1 << 30) + u64(0)),
                   (PAIR, name(0x55) + u8(3) + u64(0) + u64(START + HOUR))],
                  key=lambda machine: group_name(machine[0]))
  found = [(sample, "NodeRequest", VERSION + data) for sample, data in requests]
  found += [(sample, "NodeAnswer", VERSION + data) for sample, data in answered]
  found += [(sample, "NodeStoreCall", VERSION + data) for sample, data in calls_of_store]
  found += [(sample, "NodeStoreAnswer", VERSION + data) for sample, data in store_answered]
  found += [(sample, "NodeRecord", VERSION + data) for sample, data in kept]
  found.append(("MachinesServed", "ServedMachines", VERSION + listed([keys + rest for keys, rest in served])))
  found.append(("NoMachineServed", "ServedMachines", VERSION + listed([])))
  # What the person asks at the backup desk of a storage node, and what it answers.
  found.append(("AskServeMachine", "BackupRequest", VERSION + u8(1) + served[0][0] + served[0][1]))
  found.append(("AskStopServing", "BackupRequest", VERSION + u8(2) + name(0x61)))
  found.append(("AskServed", "BackupRequest", VERSION + u8(3)))
  found.append(("ServingChanged", "BackupResult", VERSION + u8(1)))
  found.append(("ServedListed", "BackupResult", VERSION + u8(2) + PAIR + listed([keys + rest for keys, rest in served])
                + listed([u64(3), u64(0)])))
  return found


def backup_records(certificate):
  """What a device's backup is made of, what its broker asks its store when it backs up, what it keeps about the backup,
  and what the person asks about it (ADR-082, ADR-083)."""
  device, generation = name(0x11), u64(2)
  signatures = lambda number, item: sized(signature_record(follow_chain(
    device, [name(fill) for fill in range(1, number)] + [(LINK_KIND_BACKUP_MANIFEST, item)])))
  credential = u8(1) + sized(certificate) + sized(signature_record(hash_of(KIND_CERTIFICATE, certificate)))
  # Where two credentials are: each its own name, and the name of the record that holds it.
  credential_list = u8(2) + listed([name(0x52) + name(0x72), name(0x51) + name(0x71)])
  # A chain's end names its stretches in the order of the chain, which is not the order of the names.
  chain_end = device + link(9, 0x49) + listed([name(0x75), name(0x74)])
  backed_object = name(0x68) + listed([name(0x69), name(0x6A)])
  frontier = listed([name(0x21)])
  manifest = device + generation + optional(name(0x6D)) + link_place(8, 0x61) + u64(START) + frontier \
    + listed([name(0x76)]) + listed([chain_end]) + listed([backed_object]) + listed([name(0x7B)]) \
    + listed([name(0x7C), name(0x7D)])
  # A stretch that does not begin its chain: a change and a key event that the device held, and a call, which no store
  # keeps. Each says the kind that is in its link, and whether it was held.
  stretch = listed([name(0xB1) + u8(LINK_KIND_CHANGE) + u8(1), name(0xB2) + u8(LINK_KIND_KEY_EVENT) + u8(1),
                    name(0xB3) + u8(LINK_KIND_CALL) + u8(0)])
  records = [
    ("BackedCredential", u8(1) + credential),
    ("BackedCredentialList", credential_list),
    ("BackedChain", u8(3) + device + link(6, 0x44) + stretch + sized(signature_record(name(0x49)))),
    # The third way to be held (ADR-130). The sample before this one is as it was when there was a flag in that place.
    ("BackedChainWithoutContent", u8(3) + device + link(6, 0x44) + listed([name(0xB1) + u8(LINK_KIND_CHANGE) + u8(2)])
      + sized(signature_record(name(0x49)))),
    ("BackupManifest", u8(4) + manifest),
    # The bytes of a key event and of its signatures are not looked into here.
    ("BackedSuspensions", u8(5) + listed([sized(b"\x54\x55") + sized(b"\x56"), sized(b"\x57") + sized(b"\x58")])),
  ]
  # The entry is the manifest's record name on its device's chain, and the signatures are over the link it makes.
  item = name(0x6E)
  head = device + generation + u64(8) + u8(LINK_KIND_BACKUP_MANIFEST) + item + name(0x61) + signatures(8, item)

  # A part begins at a section, a name and a number. The last part's cursor is at the end.
  cursor = lambda section, fill, index: u8(section) + (name(fill) if fill else ZEROS) + u64(index)
  questions = [
    ("AskBackupPart", u8(1) + cursor(2, 0x11, 256)),
    ("AskBackupItem", u8(2) + u8(1) + name(0xD1) + u32(2 * 1024 * 1024)),
    ("AskBackupHeld", u8(3) + listed([name(0x69)]) + listed([name(0x71)])),
  ]
  # The items are in no order: a change (kind 8) stands before a chunk.
  part = listed([sized(VERSION + credential_list)]) + listed([u8(8) + name(0xD3), u8(1) + name(0xD1)]) + listed([backed_object]) \
    + listed([chain_end]) + frontier + cursor(5, 0, 0) + u8(1)
  answered = [
    ("BackupPartAnswered", u8(1) + part),
    ("BackupItemAnswered", u8(2) + u32(3) + sized(b"\x64\x65\x66")),
    ("BackupHeld", u8(3) + u32(2) + listed([name(0x69)])),
  ]

  # A node for the backup and one for the checkpoint, in the order of their keys' names.
  address = bytes(15) + u8(1) + u16(4300)
  nodes = listed([keys + address + u8(role) for keys, role in
                  sorted([(ROOT_ONE, 1), (PAIR, 2)], key=lambda node: group_name(node[0]))])
  books = [
    ("BookOfTwoNodes", nodes + u64(3) + optional(name(0x6D)) + u64(2) + u64(START)),
    ("EmptyBook", listed([]) + u64(0) + optional(None) + u64(0) + u64(0)),
  ]

  found = [(sample, "BackupRecord", VERSION + data) for sample, data in records]
  found.append(("BackupHeadOfADevice", "BackupHead", VERSION + head))
  found += [(sample, "BackupQuestion", VERSION + data) for sample, data in questions]
  found += [(sample, "BackupAnswer", VERSION + data) for sample, data in answered]
  found += [(sample, "BackupBook", VERSION + data) for sample, data in books]
  # What the person asks at the backup desk of a home device, and what it answers.
  found.append(("AskNameNode", "BackupRequest", VERSION + u8(4) + PAIR + address + u8(1)))
  found.append(("AskForgetNode", "BackupRequest", VERSION + u8(5) + name(0x61)))
  found.append(("AskBackupState", "BackupRequest", VERSION + u8(6)))
  found.append(("AskBackUpNow", "BackupRequest", VERSION + u8(7)))
  found.append(("NodesChanged", "BackupResult", VERSION + u8(3)))
  found.append(("BackupStateShown", "BackupResult", VERSION + u8(4) + name(0x67) + nodes + u8(3) + u8(1) + u64(2) + u64(START) + u32(2)))
  found.append(("BackupBegun", "BackupResult", VERSION + u8(5)))
  found += [(sample, record, VERSION + data) for sample, record, data in recovery_records(address)]
  return found


def recovery_records(address):
  """What the person asks to come back from a backup and is answered, and what the device keeps of it (ADR-083)."""
  backup_node, checkpoint_node = ROOT_ONE + address + u8(1), PAIR + address + u8(2)
  permit = backup_permits()["BackupPermit"]
  shown = sized(permit) + sized(signature_record(hash_of(KIND_BACKUP_PERMIT, permit)))
  event = key_events()["AddHomeDevice"]
  # A device and the generation and time of its backup, which is proven: in ascending order of the devices' names.
  # The first names one record of the recovery key's locks, the second none.
  devices = listed([name(0x11) + u64(2) + u64(START) + u8(1) + u32(1), name(0x13) + u64(1) + u64(START) + u8(0) + u32(0)])
  # Awaiting the signature, with no trouble, the backup not yet judged and the device to be read-only.
  state = (u8(4) + u8(1) + u8(1) + u8(1) + sized(event) + devices + listed([name(0x13)]) + listed([name(0x13)])
           + u32(0) + u8(0) + u32(0) + optional(None))
  # The search for the nodes failed at the checkpoint, which was not reached.
  failed = (u8(8) + u8(2) + u8(1) + u8(0) + sized(b"") + listed([]) + listed([]) + listed([]) + u32(0) + u8(0)
            + u32(3) + optional(u8(2)))
  locks = VERSION + recovery_key_records()[0][2]
  return [
    # The identity number, 15 bytes, then each node as it was written down: its address and its number, 12 bytes whose
    # last bit is zero (ADR-131).
    ("AskBeginRecovery", "BackupRequest",
     u8(8) + bytes([0x61] * 15) + address + bytes([0x62] * 12) + optional(address + bytes([0x64] * 12))),
    ("AskReadBackup", "BackupRequest", u8(9) + listed([shown])),
    ("AskRecoveryState", "BackupRequest", u8(10)),
    ("AskRecover", "BackupRequest", u8(11) + signed_record(event, signature_record(hash_of(KIND_KEY_EVENT, event)))),
    ("AskContinueFromBackup", "BackupRequest", u8(12)),
    ("RecoveryBegun", "BackupResult", u8(6) + listed([sized(permit)]) + listed([ROOT_ONE])),
    ("RecoveryBegunFinding", "BackupResult", u8(6) + listed([]) + listed([])),
    ("RecoveryStateShown", "BackupResult", u8(7) + state),
    ("RecoveryStateFailedAtANode", "BackupResult", u8(7) + failed),
    # Each node with its permission, the verdict NotYet, and read-only.
    ("NoteOfARecovery", "RecoveryNote",
     backup_node + shown + optional(checkpoint_node + shown) + u8(1) + u8(1) + listed([]) + u8(0) + u32(0)),
    # Verified and no longer read-only, three old versions without content, with the locks two lost devices backed up, the first of them two records.
    ("NoteWithLocks", "RecoveryNote",
     backup_node + shown + optional(None) + u8(2) + u8(0)
     + listed([name(0x11) + u64(2) + sized(locks), name(0x11) + u64(2) + sized(locks), name(0x13) + u64(7) + sized(locks)])
     + u8(0) + u32(3)),
  ] + recovery_key_records()


def recovery_key_records():
  """The private half of the recovery key, locked once for each root key, and what the person asks about it (ADR-136)."""
  sealed = sized(bytes(range(48)))
  # A root key, the kind of its secret (1 a security key's after its PIN, 2 a stand-in), and the salt of the lock.
  first, second = group_name(ROOT_ONE) , group_name(ROOT_TWO)
  low, high = sorted([first, second])
  secret = sized(bytes([0x5E]) * 32)
  locks = name(0x61) + name(0x62) + listed([low + u8(1) + name(0x31) + sealed, high + u8(2) + name(0x32) + sealed])
  return [
    ("LocksOfTwoRootKeys", "RecoveryKeyLocks", locks),
    ("NoLocks", "RecoveryKeyLocks", name(0x61) + name(0x62) + listed([])),
    # What two other home devices told this one they hold, in ascending order of the devices.
    ("LocksOfTwoTellers", "ToldLocks", listed([name(0x11) + sized(VERSION + locks), name(0x13) + sized(VERSION + locks)])),
    ("NoToldLocks", "ToldLocks", listed([])),
    ("AskRecoveryKeyState", "BackupRequest", u8(13)),
    ("AskUnlockRecoveryKey", "BackupRequest", u8(14) + first + u8(1) + secret),
    ("AskLockRecoveryKey", "BackupRequest", u8(15) + first + u8(2) + name(0x33) + secret),
    ("AskForgetRecoveryKey", "BackupRequest", u8(16)),
    ("RecoveryKeyStateShown", "BackupResult",
     u8(8) + u8(1) + listed([low + u8(1) + name(0x31) + u8(1) + optional(None),
                             high + u8(2) + name(0x32) + u8(0) + optional(name(0x11))])
     + u8(1) + u8(0) + u64(3) + listed([name(0x68) + name(0xA2)])),
    # A node and a device are introduced by a code (ADR-131): two requests at the node, two at the device.
    ("AskOpenIntroduction", "BackupRequest", u8(17)),
    ("AskTypeIntroductionCode", "BackupRequest", u8(18) + u32(123_456) + optional(None)),
    ("AskTypeIntroductionCodeWithRoom", "BackupRequest", u8(18) + u32(123_456) + optional(u64(1 << 30))),
    ("AskIntroduceNode", "BackupRequest", u8(19) + bytes(10) + b"\xff\xff\x0a\x00\x00\x07" + u16(4100) + u32(87_654_321) + u8(2)),
    ("AskConfirmNode", "BackupRequest", u8(20) + u32(654_321)),
    ("AskStopRecovery", "BackupRequest", u8(21)),
    ("IntroductionIsOpen", "BackupResult", u8(9) + u32(87_654_321)),
    ("IntroductionCodeMatched", "BackupResult",
     u8(10) + u8(1) + optional(PAIR + name(0x61) + u8(1) + listed([name(0x41), name(0x42)]) + u8(3)) + optional(None)),
    ("IntroductionKept", "BackupResult",
     u8(10) + u8(1) + optional(PAIR + name(0x61) + u8(1) + listed([]) + u8(1)) + optional(u32(42))),
    ("IntroductionCodeWrong", "BackupResult", u8(10) + u8(2) + optional(None) + optional(None)),
    ("NodeAskedShowsCode", "BackupResult", u8(11) + u8(2) + u32(123_456) + u32(0)),
    ("NodeAskedRefused", "BackupResult", u8(11) + u8(3) + u32(0) + u32(74)),
    ("NodeConfirmedAdded", "BackupResult", u8(12) + u8(1)),
  ]


def audit_records():
  """What a device's broker writes into its audit log, and where that log stands, from ADR-091."""
  agent, task = name(0x98), name(0x93)
  read = agent + task + u8(1) + name(0x91) + u32(0) + u32(0) + u64(7) + u64(START) + u64(START + HOUR)
  refused = agent + task + u8(3) + bytes(32) + u32(0) + u32(24) + u64(1) + u64(START) + u64(START)
  effect = task + name(0x72) + u8(2) + agent + name(0x11) + u8(2) + name(0x99) + name(0x95) + u64(500) + u64(START)
  sent = effect + u8(1)
  ended = effect + u8(2) + u8(1) + u32(0) + u64(400)
  gap = optional(u64(START - HOUR) + u64(START))
  whole = u64(3) + u64(START) + u64(START + HOUR) + gap + listed([read, refused]) + listed([sent, ended]) + \
    listed([agent + u64(12)]) + u64(2)
  return [
    ("AuditBatch", "AuditBatch", VERSION + whole),
    ("AuditBatchOfAGap", "AuditBatch",
     VERSION + u64(1) + u64(START) + u64(START) + gap + listed([]) + listed([]) + listed([]) + u64(0)),
    ("AuditMarkAtFirst", "AuditMark", VERSION + u8(0) + u64(1) + u8(0) + optional(u64(START))),
    ("AuditMark", "AuditMark", VERSION + optional(name(0x6A)) + u64(4) + optional(name(0x6B)) + u8(0)),
  ]


def root_key_records():
  """Root keys on security keys: what the person asks, how it goes, and what a device keeps of their credentials (ADR-146)."""
  progress = lambda stage, rest: VERSION + u8(1) + u64(0x77) + u8(stage) + rest
  nothing_made = optional(None) + u8(0) + u8(0) + optional(None) + sized(b"")
  credential = lambda fill: sized(bytes([fill]) * 16) + sized(bytes([fill + 1]) * 97)
  new = credential(0x41) + optional(credential(0x43)) + optional(credential(0x45))
  learned = credential(0x47) + optional(None) + optional(None)
  return [
    ("AskMakeRootKey", "RootKeyRequest", VERSION + u8(1) + u64(0x77) + u8(1)),
    ("AskSignWithRootKey", "RootKeyRequest", VERSION + u8(2) + u64(0x77) + group_name(ROOT_ONE) + u8(3) + sized(b"\x58\x59")),
    ("AskGoOnWithRootKey", "RootKeyRequest", VERSION + u8(3) + u64(0x77)),
    ("AskGiveUpRootKey", "RootKeyRequest", VERSION + u8(4) + u64(0x77)),
    ("AskRootKeyProgress", "RootKeyRequest", VERSION + u8(5) + u64(0x77)),
    ("AskRootKeysHere", "RootKeyRequest", VERSION + u8(6)),
    ("RootKeyTouch", "RootKeyResult", progress(2, optional(group_name(ROOT_ONE)) + u32(1) + u32(7) + nothing_made)),
    ("RootKeySwap", "RootKeyResult", progress(3, optional(None) + u32(2) + u32(7) + nothing_made)),
    ("RootKeyMade", "RootKeyResult",
     progress(4, optional(None) + u32(0) + u32(0) + optional(None) + u8(0) + u8(0) + optional(ROOT_ONE) + sized(b""))),
    ("RootKeySigned", "RootKeyResult",
     progress(4, optional(None) + u32(0) + u32(0) + optional(None) + u8(0) + u8(0) + optional(None) + sized(b"\x5A\x5B"))),
    ("RootKeyNotMade", "RootKeyResult",
     progress(5, optional(None) + u32(0) + u32(0) + optional(u8(10)) + u8(0) + u8(1) + optional(None) + sized(b""))),
    ("RootKeysAreHere", "RootKeyResult", VERSION + u8(2) + listed([name(0x31), name(0x32)])),
    ("BookOfTwoRootKeys", "RootKeyBook", VERSION + listed([new, learned])),
    ("BookOfNoRootKey", "RootKeyBook", VERSION + listed([])),
  ]


def samples():
  """Every sample: (its name, its record, the kind its name is taken with or None, its bytes)."""
  found = [(sample, "KeyEvent", KIND_KEY_EVENT, data) for sample, data in key_events().items()]
  certificate = VERSION + name(0x11) + POSITION + PAIR + LIFETIME
  hosting = VERSION + name(0x91) + name(0x92) + name(0x93) + SIGNER + POSITION + LIFETIME + listed([]) + u8(0) + u8(0)
  approved = VERSION + name(0x91) + name(0x92) + name(0x93) + SIGNER + POSITION + LIFETIME + \
    listed([name(0x96), name(0x97)]) + optional(name(0x95)) + optional(name(0x98))
  found.append(("Certificate", "WorkingKeyCertificate", KIND_CERTIFICATE, certificate))
  found += [(sample, "Token", KIND_TOKEN, data) for sample, data in tokens().items()]
  found.append(("Hosting", "HostingDecision", KIND_HOSTING, hosting))
  found.append(("HostingOnANode", "HostingDecision", KIND_HOSTING, approved))
  found += [(sample, "Approval", KIND_APPROVAL, data) for sample, data in approvals().items()]
  found += [(sample, "ApprovalWithdrawal", KIND_WITHDRAWAL, data) for sample, data in withdrawals().items()]
  found += [(sample, record, None, data) for sample, record, data in task_records()]
  found += [(sample, record, None, data) for sample, record, data in audit_records()]
  found.append(("AgentDelegation", "AgentDelegation", KIND_AGENT_DELEGATION, agent_delegation()))
  found += [(sample, record, None, data) for sample, record, data in root_key_records()]
  found += [(sample, "Change", KIND_CHANGE, data) for sample, data in changes().items()]
  chunks = listed([name(0xA1) + name(0xA2) + name(0x11), name(0xA3) + name(0xA2) + name(0x13)])
  head = VERSION + name(0x68) + name(0x11) + u64(8) + u32(1) + u32(1)
  found.append(("ManifestOfTwoChunks", "Manifest", KIND_MANIFEST, head + chunks))
  epoch = epoch_head() + wrapped(0xC1, 257, 0xD1, 40) + listed([wrapped(0xC0, 257, 0xD2, 40), wrapped(0xC2, 300, 0xD3, 7)])
  found.append(("Epoch", "EpochRecord", KIND_EPOCH, epoch))
  found.append(("Grant", "KeyGrant", KIND_KEY_GRANT, grant_head() + wrapped(0xC3, 257, 0xD4, 40)))
  found.append(("Chunk", "Chunk", KIND_CHUNK, VERSION + sized(b"\xE1" * 35)))
  found.append(("ManifestOfNothing", "Manifest", KIND_MANIFEST, head + listed([])))
  found += [(sample, "CallRecord", KIND_CALL, data) for sample, data in calls().items()]
  found += [(sample, "AnswerRecord", None, data) for sample, data in answers().items()]

  found += [(sample, "Datagram", None, data) for sample, data in datagrams().items()]
  found += [(sample, "SessionContent", None, data) for sample, data in session_contents().items()]
  session = VERSION + SIGNER + name(0xA7) + LIFETIME
  proof = VERSION + PAIR + sized(certificate) + sized(signature_record(hash_of(KIND_CERTIFICATE, certificate))) + \
    sized(session) + sized(signature_record(hash_of(KIND_SESSION, session)))
  found.append(("SessionCertificate", "SessionCertificate", KIND_SESSION, session))
  found.append(("SessionProof", "SessionProof", None, proof))
  # A machine that is no device of anyone's: its own keys sign for its session key (ADR-124).
  machine_session = VERSION + group_name(PAIR) + name(0xA7) + LIFETIME
  found.append(("MachineSessionCertificate", "MachineSessionCertificate", KIND_MACHINE_SESSION, machine_session))
  found.append(("MachineProof", "SessionProof", None, VERSION + PAIR + sized(b"") + sized(b"") + sized(machine_session) +
                sized(signature_record(hash_of(KIND_MACHINE_SESSION, machine_session)))))
  found.append(("Introduction", "SessionIntroduction", None, VERSION + u64(7) + u64(9) + sized(proof)))
  # A locked device (ADR-144): the working key signs for a standing key, and that one for the session key. The proof
  # begins with version 2, by which it is told from a device's.
  standing = VERSION + SIGNER + PAIR + LIFETIME
  locked_session = VERSION + name(0x11) + name(0x13) + name(0xA7) + LIFETIME
  found.append(("StandingCertificate", "StandingCertificate", KIND_STANDING, standing))
  found.append(("LockedSessionCertificate", "LockedSessionCertificate", KIND_LOCKED_SESSION, locked_session))
  # What a device keeps of its standing key, in the clear: the certificate, the working key's signatures, the secrets.
  found.append(("KeysThatStand", "StandingKeys", None, VERSION + sized(standing) +
                sized(signature_record(hash_of(KIND_STANDING, standing))) + listed([u32(1) + sized(bytes([0xC8]) * 32), u32(7) + sized(bytes([0xC9]) * 48)])))
  # The news a device has locked for (ADR-144): the names of two key events, oldest first and in no other order.
  found.append(("NewsThatLocked", "NewsLockedFor", None, VERSION + listed([name(0x5E), name(0x2D)])))
  # What a lock of kind 2 says (ADR-146): the root key, and its credential for unlocking by its ID and its public key.
  found.append(("LockOfASecurityKey", "SecurityKeyLockDetail", None,
                VERSION + name(0xB1) + sized(bytes([0x52]) * 16) + sized(bytes([0x04]) + bytes([0x53]) * 96)))
  found.append(("LockedProof", "LockedSessionProof", None, u16(2) + PAIR + sized(certificate) +
                sized(signature_record(hash_of(KIND_CERTIFICATE, certificate))) + sized(standing) +
                sized(signature_record(hash_of(KIND_STANDING, standing))) + sized(locked_session) +
                sized(signature_record(hash_of(KIND_LOCKED_SESSION, locked_session)))))

  items = [(1, KIND_CERTIFICATE, certificate), (2, KIND_TOKEN, tokens()["TokenFromDevice"]), (3, KIND_HOSTING, hosting),
           (4, KIND_APPROVAL, approvals()["MarkNotSensitive"]), (5, KIND_WITHDRAWAL, withdrawals()["TaskIsSensitive"]),
           (9, KIND_AGENT_DELEGATION, agent_delegation()),
           (10, KIND_TASK_REGIONS, task_regions()["TaskRegions"])]
  items.sort(key=lambda item: hash_of(item[1], item[2]))
  credentials = [u8(number) + sized(data) + sized(signature_record(hash_of(kind, data))) for number, kind, data in items]
  found.append(("CredentialsOfEachKind", "Credentials", None, VERSION + listed(credentials)))
  found.append(("Signatures", "SignatureRecord", None, signature_record(name(0x94))))

  capability = name(0x74) + optional(name(0x75) + optional(name(0x76)))
  imports = [u8(1), u8(2) + capability + name(0x71), u8(3) + name(0x74)]
  program = name(0xC1) + name(0x68) + u8(1) + name(0x11) + sized(b"ab") + listed(imports)
  found.append(("StartedProgram", "StartedPrograms", None, VERSION + listed([program])))
  found.append(("NoStartedProgram", "StartedPrograms", None, VERSION + listed([])))
  views = [name(0x73) + name(0x68) + i32(-1920) + i32(40) + u32(1280) + u32(720),
           name(0x73) + name(0x69) + i32(0) + i32(-1) + u32(1) + u32(65536)]
  found.append(("Screen", "DeviceScreen", None, VERSION + listed(views)))
  found.append(("EmptyScreen", "DeviceScreen", None, VERSION + listed([])))
  own, foreign = app_manifests()
  found.append(("OwnApp", "AppManifest", KIND_APP_MANIFEST, own))
  found.append(("ForeignApp", "AppManifest", KIND_APP_MANIFEST, foreign))
  sizes = listed([u64(1), u64(0x100001), u64(0xF00000)])
  signed = PAIR + sized(signature_record(hash_of(KIND_APP_MANIFEST, foreign)))
  found.append(("OwnPublication", "AppPublication", None, VERSION + sized(own) + optional(None) + sizes))
  found.append(("ForeignPublication", "AppPublication", None, VERSION + sized(foreign) + optional(signed) + listed([u64(9)])))
  found += [(sample, record, None, data) for sample, record, data in launcher_records()]
  found += [(sample, "StoreRecord", None, data) for sample, data in store_records().items()]
  found += [(sample, record, None, data) for sample, record, data in broker_records()]
  found += [(sample, record, None, data) for sample, record, data in owner_records()]
  found += [(sample, "BackupPermit", KIND_BACKUP_PERMIT, data) for sample, data in backup_permits().items()]
  found += [(sample, record, None, data) for sample, record, data in node_records()]
  found += [(sample, record, None, data) for sample, record, data in backup_records(certificate)]
  found += effects()
  found += outside_records()
  return found


def i32(value):
  return value.to_bytes(4, "little", signed=True)


def follow_chain(device, items):
  """The link after the last of `items`, the first items on the chain of `device`: each a kind and a name, or a name
  alone for a change. The kind of an item is in its link (ADR-129)."""
  previous = ZEROS
  for number, item in enumerate(items, start=1):
    kind, item_name = item if isinstance(item, tuple) else (LINK_KIND_CHANGE, item)
    previous = hash_of(KIND_CHAIN_LINK, device + u64(number) + previous + u8(kind) + item_name)
  return previous


def named_values():
  """Names that are not the hash of a whole record: a key group's, a derived intent's, a request's fingerprint, a chain's
  links, what a wrap is bound to, and the names the effects journal keeps things under."""
  request = VERSION + name(0x71) + u32(3) + u8(1) + name(0x74) + listed([name(0x73)]) + sized(b"\x05\x00\x00\x00")
  return {
    "PairName": group_name(PAIR),
    "DerivedIntent": hash_of(KIND_INTENT, name(0x72) + u64(3)),
    "RequestFingerprint": hash_of(KIND_REQUEST, request),
    "FirstLink": follow_chain(name(0x11), [name(0xB1)]),
    "ThirdLink": follow_chain(name(0x11), [name(0xB1), name(0xB2), name(0xB3)]),
    "EpochContext": hash_of(KIND_WRAP_CONTEXT, u32(KIND_EPOCH) + epoch_head()),
    "GrantContext": hash_of(KIND_WRAP_CONTEXT, u32(KIND_KEY_GRANT) + grant_head()),
    "EffectsInterface": hash_of(KIND_INTERFACE, b"NeuronCore effects journal 1"),
    "JournalEntryName": hash_of(KIND_JOURNAL_ENTRY, name(0x93) + name(0x72)),
    "JournalStartName": hash_of(KIND_JOURNAL_ENTRY, name(0x93) + ZEROS),
    "SpendingTotalName": hash_of(KIND_SPENDING_TOTAL, name(0x93) + name(0xD3)),
  }


def hex_lines(data):
  text = data.hex()
  lines = [text[start:start + 120] for start in range(0, len(text), 120)]
  return "\n".join(f'  "{line}"' for line in lines)


def constant(sample):
  return "".join("_" + letter if letter.isupper() and index else letter for index, letter in enumerate(sample)).upper()


def header():
  parts = ["""// Tests/EncodingTests/Samples.h
//
// Written by Build/EncodingSamples.py, which is a second writer of the encodings and shares no code with Encoding/. Do
// not edit it by hand. Each record is in hexadecimal, and beside it the hash that names it, from Python's hashlib.
#pragma once

#include <string_view>

namespace Neuron::EncodingTests
{

// clang-format off
"""]
  for sample, _, kind, data in samples():
    parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)} =\n{hex_lines(data)};\n")
    if kind is not None:
      parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)}_HASH =\n{hex_lines(hash_of(kind, data))};\n")
  for sample, data in named_values().items():
    parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)} =\n{hex_lines(data)};\n")
  parts.append("""// clang-format on

} // namespace Neuron::EncodingTests
""")
  return "\n".join(parts)


def main():
  parser = argparse.ArgumentParser(description="Write the known answers of the canonical encodings.")
  parser.add_argument("--check", action="store_true", help="fail when the committed header is out of date")
  arguments = parser.parse_args()
  text = header()
  if arguments.check:
    if not OUTPUT.is_file() or OUTPUT.read_text(encoding="utf-8") != text:
      print(f"EncodingSamples: {OUTPUT.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
    return 0
  OUTPUT.write_text(text, encoding="utf-8", newline="\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
