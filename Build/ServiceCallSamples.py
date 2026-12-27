#!/usr/bin/env python3
"""Build/ServiceCallSamples.py: a second writer of the calls between the services, from the tables in ADR-111.

It is to those calls what Build/EncodingSamples.py is to the canonical encodings, whose helpers it uses, and it shares
no code with Encoding/. Tests/EncodingTests/ServiceSamples.h holds one or more samples of every call and every answer
as this script writes them, and RunFuzz.py gives them all to ServiceCallsFuzz as its seeds.

A change to a call is made in Encoding/, in ADR-111 and here, and the header is written again:

  python Build/ServiceCallSamples.py            writes Tests/EncodingTests/ServiceSamples.h
  python Build/ServiceCallSamples.py --check    fails when the committed header is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import sys

from EncodingSamples import (HOUR, ROOT, START, VERSION, constant, hex_lines, link, listed, name, optional, sized, u8, u16, u32,
                             u64)

OUTPUT = ROOT / "Tests" / "EncodingTests" / "ServiceSamples.h"

# Who asks whom. A fuzzed input begins with a byte that says which reader the rest is for: twice the place in this
# list, and one more for the answer (Fuzz/ServiceCallsFuzz/ServiceCallsFuzz.cpp).
DIRECTIONS = ["RuntimeToInstance", "InstanceToRuntime", "RuntimeToBroker", "BrokerToRuntime", "RuntimeToStore",
              "StoreToRuntime", "RuntimeToPlacement", "BrokerToStore", "StoreToBroker", "BrokerToGate", "GateToBroker",
              "RuntimeToScreen", "ScreenToRuntime"]

# PCode/Outcome.h and Encoding/ServiceAnswer.h.
DONE, CONFLICT, REJECTED = 1, 7, 10
NOT_HERE, CHAIN_MOVED, HEADS_MOVED, INTENT_KNOWN = 192, 195, 196, 197
NO_WRAP = 206
NO_MACHINE_FITS = 238
PICTURE_REFUSED = 240
CAPABILITY_REVOKED = 13

NO = u8(0)
YES = u8(1)
DEVICE = u8(1) + name(0x11)
ACTIVE_OBJECT = u8(3) + name(0x13)
PLAIN = name(0x73) + NO
DELEGATED = name(0x74) + optional(name(0x75) + optional(name(0x76)))
GRANTED = PLAIN + u32(3) + NO
GRANTED_UNTIL = DELEGATED + u32(4) + optional(u64(START + HOUR))
FIRST_SEND = u8(2) + name(0x72) + u64(START + HOUR)
RETRY = u8(3) + name(0x72) + u64(START + HOUR) + name(0x14)
LOOK_UP = u8(4) + name(0x72) + u64(START + HOUR) + name(0x14)
VALUES = sized(b"\x05\x00\x00\x00")
KEPT = listed([name(0x01) + sized(b"\x0a"), name(0x02) + sized(b"")])
SERVED = name(0x72) + DEVICE + name(0x78) + u64(START + HOUR) + sized(b"\x0b\x0c")
NOT_REFUSED = listed([]) + NO + NO
ENTRY_EIGHT = u64(8) + u8(5) + name(0x48) + name(0x47)  # a call (ADR-129)
STRETCH = link(7, 0x47) + listed([u8(5) + name(0x48), u8(1) + name(0x49)])  # a call, then a change
SIGNED = sized(b"\x21\x22") + sized(b"\x23")
ADDRESS = bytes(10) + b"\xff\xff" + bytes([192, 0, 2, 1]) + u16(4433)
HOSTS = [name(0x11) + u8(1) + YES + YES + NO, name(0x14) + u8(3) + u8(2) + NO + NO + optional(u64(21000))]


def request(number, body=b""):
  return VERSION + u8(number) + body


def done(number, body=b""):
  return VERSION + u8(DONE) + u32(0) + YES + u8(number) + body


def refused(outcome, detail, results=None):
  return VERSION + u8(outcome) + u32(detail) + optional(results)


def runtime_and_instance():
  # A shape: the role, the name, the kind of the link and of each operation; then the memory and the frame slots.
  shape = listed([u8(1) + name(0x73) + u8(1) + listed([u8(2), u8(1)])]) + u64(4096) + u64(64)
  member = sized(b"\x01\x02\x03") + shape + listed([u8(1) + u32(1) + u32(2), u8(2) + u32(0) + u64(7)])
  handles = listed([u32(0) + u64(9) + u8(1)])
  returned = u8(1) + u8(DONE) + u32(0) + listed([u64(9)]) + VALUES
  return {
    ("RuntimeToInstance", False): {
      "StartInstance": request(1, listed([member, sized(b"\x04") + listed([]) + u64(0) + u64(0) + listed([])]) + listed([name(0x71) + u64(4096)])
                               + u64(1 << 26) + u64(1 << 20) + u32(256)),
      "EnterInstance": request(2, u32(1) + u32(2) + u32(3) + handles + VALUES),
    },
    ("RuntimeToInstance", True): {
      "InstanceStarted": done(1),
      "InstanceNotStarted": refused(REJECTED, 0),
      "EnteredAndReturned": done(2, returned),
      "EnteredAndConflicted": done(2, u8(1) + u8(CONFLICT) + u32(256) + listed([]) + sized(b"")),
      "EnteredAndEnded": done(2, u8(2) + u64(3)),
      "EnteredAndFaulted": done(2, u8(3) + u32(5) + u32(1) + u32(12) + u32(34) + u32(0)),
    },
    ("InstanceToRuntime", False): {
      "CallOut": request(1, u64(7) + u32(3) + u8(2) + u64(2) + u64(5) + listed([u64(9), u64(4)]) + VALUES),
      "CallOutToLookUp": request(1, u64(7) + u32(3) + u8(3) + u64(2) + u64(5) + listed([]) + VALUES),
    },
    ("InstanceToRuntime", True): {
      "CallOutDone": done(1, handles + VALUES),
      "CallOutRefused": refused(REJECTED, 256),
    },
  }


def runtime_and_broker():
  chunk = name(0xA1) + name(0xA2) + name(0x11)
  route = name(0x71) + u32(3)
  version = name(0x68) + listed([name(0x61), name(0x62)])
  return {
    ("RuntimeToBroker", False): {
      "FindHosts": request(1, name(0x73)),
      "FindCapabilities": request(2, ACTIVE_OBJECT),
      "CheckCapability": request(3, DEVICE + DELEGATED),
      "SendFirst": request(4, DEVICE + name(0x14) + DELEGATED + route + FIRST_SEND + u8(3) + listed([PLAIN]) + VALUES + KEPT
                           + optional(name(0x79))),
      "SendRead": request(4, DEVICE + name(0x14) + PLAIN + route + u8(1) + u8(1) + listed([]) + VALUES + listed([]) + NO),
      "CommitVersion": request(5, version + optional(name(0x75) + NO) + optional(name(0x72)) + u32(1) + u32(2) + listed([chunk])
                               + optional(SERVED) + KEPT),
      "CommitPlainVersion": request(5, version + NO + NO + u32(1) + u32(2) + listed([]) + NO + listed([])),
      "JudgeChanges": request(6, listed([sized(b"\x31"), sized(b"\x32\x33")])),
      "AwaitDevice": request(7, name(0x14)),
      "FindEpoch": request(8, name(0x68) + NO),
      "FindEpochByName": request(8, name(0x68) + optional(name(0xA2))),
      "FindKeepingKey": request(9),
      "OwnerAsks": request(10, sized(b"\x36\x37")),
      "CreateNote": request(11, u8(1) + u32(6) + optional(name(0x73)) + NO + KEPT),
      "CreateTask": request(11, u8(2) + name(0x11) + u32(3) + NO + NO + listed([])),
      "ReadAsAgent": request(12, name(0x98) + name(0x91)),
      "SeatTaken": request(13, u8(1)),
      "SeatLeft": request(13, u8(2)),
    },
    ("RuntimeToBroker", True): {
      "HostsFound": done(1, listed(HOSTS) + u8(3) + NO + listed([])),
      "HostsFoundInRegions": done(1, listed([]) + u8(2) + YES + listed([sized(b"eu-north"), sized(b"eu-west")])),
      "CapabilitiesFound": done(2, u64(6) + listed([GRANTED, GRANTED_UNTIL])),
      "CapabilityChecked": done(3, u64(6) + GRANTED_UNTIL),
      "CapabilityRefused": refused(REJECTED, CAPABILITY_REVOKED),
      "CallAnswered": done(4, YES + listed([GRANTED]) + VALUES),
      "VersionCommitted": done(5, optional(link(8, 0x48)) + NOT_REFUSED),
      "VersionConflicted": refused(CONFLICT, HEADS_MOVED, u8(5) + NO + listed([name(0x61), name(0x63)]) + NO + NO),
      "ChangesJudged": done(6, u64(6) + listed([u8(1), u8(2), u8(3), u8(4)])),
      "DeviceReached": done(7),
      "EpochFound": done(8, name(0xA2) + name(0x11) + bytes([0xE5]) * 32),
      "KeepingKeyFound": done(9, bytes([0xE6]) * 32 + u64(START)),
      "OwnerAnswered": done(10, sized(b"\x38")),
      "ObjectCreated": done(11, optional(link(8, 0x48)) + NOT_REFUSED),
      "ReadAllowed": done(12),
      "SeatTold": done(13, YES),
      "NoWrapForThisDevice": refused(REJECTED, NO_WRAP),
    },
    ("BrokerToRuntime", False): {
      "ServeCall": request(1, name(0x14) + DEVICE + GRANTED_UNTIL + route + RETRY + u8(1) + name(0x78) + YES + listed([GRANTED])
                           + VALUES + u64(START)),
      "ServeLookUp": request(1, name(0x14) + DEVICE + GRANTED_UNTIL + route + LOOK_UP + u8(1) + name(0x78) + NO + listed([]) + VALUES
                             + u64(START)),
      "ViewChanged": request(2, u64(7)),
      "CheckResult": request(3, sized(b"\x51\x52") + listed([u8(2) + name(0x71) + u8(2) + listed([u8(1)])]) + u64(4096) + u64(64) + name(0x71) + u32(5) + VALUES
                             + listed([name(0x74) + u32(6) + sized(b"\x01") + u8(DONE) + u32(0) + sized(b"\x02")])
                             + u8(REJECTED) + u32(256) + sized(b"\x03")),
    },
    ("BrokerToRuntime", True): {
      "CallServed": done(1, NO + listed([DELEGATED]) + VALUES),
      "ViewTaken": done(2),
      "ResultIsSame": done(3, YES),
      "ResultDiffers": done(3, NO),
    },
  }


def runtime_and_store():
  return {
    ("RuntimeToStore", False): {
      "ReadObject": request(1, name(0x68)),
      "ReadChanges": request(2, name(0x68) + u64(3)),
      "ReadItem": request(3, u8(2) + name(0x69) + name(0x68)),
      "KeepChunk": request(4, name(0x68) + sized(b"\x41\x42")),
      "CommitKeptValues": request(5, KEPT + listed([name(0x03), name(0x04)])),
      "ReadServedIntent": request(6, name(0x72)),
      "RuntimeReadsKeptValue": request(7, name(0x01)),
      "RuntimeListsKeptValues": request(8, name(0x01)),
      "ReadSyncState": request(9, name(0x68) + listed([name(0x14), name(0x11)])),
      "ListObjects": request(10, u32(5) + NO),
      "ListMoreObjects": request(10, u32(5) + optional(name(0x68))),
      "StatePinned": request(11, listed([name(0x71) + listed([name(0x61), name(0x68)]), name(0x72) + listed([])]) + u64(1 << 30)
                             + u64(1 << 28)),
      "ReadOfflineState": request(12, name(0x71)),
      "ReadForgottenThrough": request(13, u64(0) + NO),
      "ListServedIntents": request(13, u64(1700000900) + optional(name(0x72))),
      "ForgetIntents": request(14, u64(1700000900) + listed([name(0x72), name(0x73)]) + listed([name(0x03)])),
    },
    ("RuntimeToStore", True): {
      "ObjectRead": done(1, sized(b"\x31") + listed([name(0x61), name(0x62)]) + u64(4)),
      "ChangesRead": done(2, listed([sized(b"\x32") + sized(b"\x33")]) + YES),
      "ItemRead": done(3, sized(b"\x41\x42")),
      "ChunkKept": done(4, name(0xA1)),
      "KeptValuesCommitted": done(5),
      "ServedIntentRead": done(6, optional(SERVED)),
      "NoServedIntentRead": done(6, NO),
      "RuntimeKeptValueRead": done(7, optional(sized(b"\x0a"))),
      "RuntimeKeptValuesListed": done(8, listed([name(0x01), name(0x02)]) + YES),
      "SyncStateRead": done(9, u64(5) + listed([u64(2), u64(0)])),
      "ObjectsListed": done(10, listed([name(0x68), name(0x69)]) + YES),
      "PinnedStated": done(11),
      "ReadyOfflineRead": done(12, u8(1) + u64(7) + u64(7) + listed([])),
      "KeyMissingOfflineRead": done(12, u8(3) + u64(7) + u64(7) + listed([name(0x68) + name(0xA2)])),
      "ServedIntentsListed": done(13, u64(1700000000) + listed([name(0x72) + u64(1700000900 * 10**9)]) + YES),
      "IntentsForgotten": done(14, u64(1700000900)),
    },
    ("StoreToRuntime", False): {"ObjectChanged": request(1, name(0x68) + u64(5)),
                                "SyncStateChanged": request(2, name(0x68)),
                                "OfflineStateChanged": request(3, name(0x71))},
    ("StoreToRuntime", True): {"ObjectChangeTaken": done(1), "SyncStateChangeTaken": done(2),
                               "OfflineStateChangeTaken": done(3)},
  }


def criteria(data, latency, cost, energy):
  return u16(data) + u16(latency) + u16(cost) + u16(energy)


def runtime_and_placement():
  unknown, no, yes = u8(1), u8(2), u8(3)
  gpu, battery, mains = u8(1), u8(2), u8(1)
  regions = listed([sized(b"eu-north"), sized(b"eu-west")])
  needs = no + yes + regions + listed([gpu]) + u64(1 << 20)
  unmeasured = listed([]) + NO + NO + NO + NO + NO
  measured = (listed([gpu]) + optional(u64(1 << 30)) + optional(sized(b"eu-west")) + optional(u64(9000)) + optional(u64(5000000))
              + optional(mains))
  here = HOSTS[0] + unmeasured + yes + unknown + yes + no + yes
  node = HOSTS[1] + measured + yes + yes + yes + yes + no
  return {
    ("RuntimeToPlacement", False): {
      "RankHosts": request(1, name(0x73) + needs + listed([here, node]) + optional(criteria(1000, 2, 3, 4)) + optional(battery)
                           + optional(name(0x14))),
      "RankOneHost": request(1, name(0x73) + unknown + no + listed([]) + listed([]) + u64(0) + listed([here]) + NO + NO + NO),
    },
    ("RuntimeToPlacement", True): {
      "HostsRanked": done(1, listed([name(0x14) + u8(2) + criteria(0, 152, 333, 0), name(0x15) + u8(1) + criteria(1000, 1000, 1000, 500)])
                          + listed([name(0x11) + listed([u8(2), u8(5)])]) + criteria(1000, 2, 3, 4)),
      "NoMachineFits": refused(REJECTED, NO_MACHINE_FITS, u8(1) + listed([]) + listed([name(0x11) + listed([u8(1)])])
                               + criteria(6, 1, 1, 1)),
    },
  }


def runtime_and_screen():
  nowhere = u8(1) + u32(0) + NO
  button = u8(4) + u32(7) + NO
  field = u8(2) + u32(9) + optional(u32(3))

  def took(picture, is_readable, number, body=b""):
    return request(1, u64(picture) + is_readable + u8(number) + body)

  return {
    ("RuntimeToScreen", False): {
      "ShowWorkspace": request(1, u64(1) + sized(b"\x51") + NO + NO),
      "ShowEverything": request(1, u64(2) + sized(b"\x51") + optional(sized(b"\x52") + u32(6) + sized(b"Notes"))
                                + optional(sized(b"\x53\x54") + u64(4))),
      "AskFallbackKey": request(2, listed([name(0x61), name(0x68)])),
      "AskNextFallbackKey": request(3),
      "AskFallbackSignature": request(4, name(0x62)),
      "ForgetFallbackKey": request(5),
    },
    ("RuntimeToScreen", True): {
      "PictureShown": done(1, NO),
      "PictureShownWithoutApp": done(1, YES),
      "PictureRefused": refused(REJECTED, PICTURE_REFUSED),
      "SittingHeard": done(2),
    },
    ("ScreenToRuntime", False): {
      "SurfaceChanged": took(0, NO, 1, u32(81920) + u32(43520) + YES + NO),
      "KeyPressed": took(2, YES, 2, u8(52) + YES + NO + NO + YES),
      "TextTyped": took(1, NO, 3, sized("é".encode())),
      "PointerPressed": took(2, YES, 4, button + u8(1)),
      "PointerReleased": took(2, NO, 5, nowhere + u8(2)),
      "PointerMoved": took(1, NO, 6, field),
      "Scrolled": took(1, NO, 7, field + u32(64) + u32(0xFFFFFFC0)),
      "PressesLost": took(1, NO, 8),
      "FallbackKeyOpened": request(2, u32(3) + sized(bytes([0x63]) * 32)),
      "NextFallbackKeyMade": request(3, name(0x64)),
      "FallbackKeySigned": request(4, sized(b"\x65\x66\x67")),
      "FallbackKeyNotSigned": request(4, sized(b"")),
      "FallbackKeyGivenUp": request(5),
    },
    ("ScreenToRuntime", True): {"InputTaken": done(1)},
  }


def broker_and_store():
  entries = [u8(1) + sized(b"\x31") + sized(b"\x33") + NO, u8(2) + sized(b"\x21"), u8(3) + sized(b"\x24"), u8(4) + sized(b"\x23"),
             u8(5) + name(0x11) + ENTRY_EIGHT, u8(6) + SERVED, u8(7) + u8(2) + name(0x01) + sized(b"\x0a"), u8(8) + name(0x05)]
  signatures = listed([sized(b"\x23"), sized(b"\x25\x26")])
  sync = listed([name(0x68), name(0x73)]) + listed([name(0x74)]) + sized(b"\x51")
  carried = listed([name(0x68), name(0x73)]) + sized(b"\x51")
  scope = u8(1) + listed([name(0x68) + u8(1), name(0x73) + u8(2), name(0x74) + u8(3)])
  everything = u8(2)
  return {
    ("BrokerToStore", False): {
      "CommitEntries": request(1, listed(entries)),
      "CommitCreation": request(1, listed([u8(1) + sized(b"\x31") + sized(b"") + NO])),
      "CommitAsHeir": request(1, listed([u8(1) + sized(b"\x31") + sized(b"\x33") + optional(name(0x69))])),
      "CommitDrop": request(1, listed([u8(9) + listed([name(0x41)]) + listed([name(0x42), name(0x43)])])),
      "ReadKeyEvents": request(2, u64(2)),
      "ReadStoredCredentials": request(3, u64(2)),
      "ReadChain": request(4, name(0x14) + u64(7)),
      "BrokerReadsKeptValue": request(5, name(0x05)),
      "BrokerListsKeptValues": request(6, bytes(32)),
      # The last byte: whether what the device states of itself counts, which it does not for a locked one (ADR-144).
      "ServeSync": request(7, name(0x14) + sized(b"\x51") + scope + YES),
      "ServeSyncOfEverything": request(7, name(0x14) + sized(b"\x51") + everything + NO),
      "ReadCreation": request(8, name(0x68)),
      "CommitKeyRecord": request(1, listed([u8(10) + u8(1) + sized(b"\x34"), u8(4) + sized(b"\x23")])),
      "CommitKeyGrant": request(1, listed([u8(10) + u8(2) + sized(b"\x35"), u8(4) + sized(b"\x23")])),
      "KeepKeyGrant": request(9, sized(b"\x35")),
      "ListEpochs": request(10, name(0x68) + u64(3)),
      "ReadEpoch": request(11, name(0xA2) + name(0xC0) + name(0x11)),
      "ReadWrites": request(12, name(0x68) + u64(4)),
      "ReadHeldThrough": request(13, name(0x14) + u64(9)),
      "StateOrderHead": request(14, name(0x68) + name(0x69)),
      "StateHeirs": request(15, optional(name(0x11)) + listed([name(0x14) + name(0x11) + u64(9), name(0x12) + name(0x14) + u64(0)])),
      "StateNoHeirs": request(15, NO + listed([])),
      "ServeNode": request(16, sized(b"\x61\x62")),
      "ReadForBackup": request(17, sized(b"\x64\x65")),
      "ListEpochsWithoutGrant": request(18, name(0xC0) + name(0x11) + name(0xA1)),
      "ListEpochsWithoutGrantFromTheFirst": request(18, name(0xC0) + name(0x11) + bytes(32)),
      "KeepLogChunk": request(19, sized(b"\x36")),
    },
    ("BrokerToStore", True): {
      "EntriesCommitted": done(1, NOT_REFUSED),
      "IntentAlreadyKnown": refused(REJECTED, INTENT_KNOWN, u8(1) + listed([]) + optional(SERVED) + NO),
      "ChainHadMoved": refused(REJECTED, CHAIN_MOVED, u8(1) + listed([]) + NO + optional(link(9, 0x49))),
      "KeyEventsRead": done(2, listed([SIGNED]) + YES),
      "StoredCredentialsRead": done(3, sized(b"\x24") + u64(3) + NO),
      "ChainRead": done(4, STRETCH + signatures + YES),
      "NoKeptValueRead": done(5, NO),
      "BrokerKeptValuesListed": done(6, listed([]) + YES),
      "SyncServed": done(7, sync),
      "CreationRead": done(8, sized(b"\x31")),
      "NoCreationRead": refused(REJECTED, NOT_HERE),
      "KeyGrantKept": done(9),
      "EpochsListed": done(10, listed([name(0xA2), name(0xA4)]) + YES),
      "EpochRead": done(11, sized(b"\x34") + sized(b"")),
      "EpochReadWithItsGrant": done(11, sized(b"\x34") + sized(b"\x35")),
      "WritesRead": done(12, listed([sized(b"\x31"), sized(b"\x32")]) + u64(6) + YES),
      "HeldThroughRead": done(13, link(9, 0x49) + link(9, 0x49) + listed([])),
      "HeldThroughWithLaterVersions": done(13, link(4, 0x44) + link(9, 0x49) + listed([sized(b"\x31"), sized(b"\x32")])),
      "NothingHeldThrough": done(13, link(0, 0) + link(0, 0) + listed([])),
      "OrderHeadStated": done(14),
      "HeirsStated": done(15),
      "NodeServed": done(16, sized(b"\x63")),
      "BackupRead": done(17, sized(b"\x66")),
      "EpochsWithoutGrantListed": done(18, listed([name(0x68) + name(0xA2), name(0x69) + name(0xA4)]) + name(0xA7) + NO),
      "LogChunkKept": done(19),
    },
    ("StoreToBroker", False): {
      "TakeKeyEvents": request(1, listed([SIGNED])),
      "TakeCredentials": request(2, sized(b"\x24")),
      "TakeChain": request(3, name(0x14) + STRETCH + signatures),
      "CarrySync": request(4, name(0x14) + carried),
      "ReadSyncScope": request(5, name(0x14) + YES),
      "JudgeVersions": request(6, name(0x68) + name(0x81) + name(0x85)),
    },
    ("StoreToBroker", True): {
      "KeyEventsTaken": done(1, listed([u8(1), u8(2), u8(3), u8(4)])),
      "CredentialsTaken": done(2, listed([u8(3)])),
      "ChainTaken": done(3, u64(8)),
      "SyncCarried": done(4, sized(b"\x51") + YES),
      "SyncScopeRead": done(5, scope),
      "ScopeOfEverythingRead": done(5, everything),
      "VersionsJudged": done(6, u8(1) + u64(7) + optional(name(0x85)) + optional(name(0x90))),
      "VersionsNotYetJudged": done(6, u8(3) + u64(7) + optional(None) + optional(None)),
    },
  }


def broker_and_gate():
  datagrams = listed([sized(b"\x61\x62"), sized(b"\x63")])
  place = bytes(range(0x70, 0x80))  # the name of a place (ADR-152): 16 bytes
  return {
    ("BrokerToGate", False): {
      "SendDatagrams": request(1, ADDRESS + datagrams),
      "WaitAtPlace": request(2, place),
      "AskForPlace": request(3, place),
      "LeavePlaces": request(4),
    },
    ("BrokerToGate", True): {"DatagramsSent": done(1), "PlacesNoted": done(2)},
    ("GateToBroker", False): {
      "MessageArrived": request(1, ADDRESS + datagrams),
      "PlaceAnswered": request(2, place + ADDRESS),
    },
    ("GateToBroker", True): {"MessageTaken": done(1)},
  }


def samples():
  """Every sample: (its name, its direction, whether it is an answer, its bytes)."""
  pairs = [runtime_and_instance(), runtime_and_broker(), runtime_and_store(), runtime_and_placement(), broker_and_store(),
           broker_and_gate(), runtime_and_screen()]
  return [(sample, direction, is_answer, data) for pair in pairs for (direction, is_answer), found in pair.items()
          for sample, data in found.items()]


def reader_name(direction, is_answer):
  return direction + ("Answer" if is_answer else "")


def fuzz_seed(direction, is_answer, data):
  return bytes([2 * DIRECTIONS.index(direction) + (1 if is_answer else 0)]) + data


def header():
  parts = ["""// Tests/EncodingTests/ServiceSamples.h
//
// Written by Build/ServiceCallSamples.py, which is a second writer of the calls between the services and shares no code
// with Encoding/. Do not edit it by hand. Each call and each answer is in hexadecimal.
#pragma once

#include <array>
#include <string_view>

namespace Neuron::EncodingTests
{

// clang-format off
"""]
  readers = {}
  for sample, direction, is_answer, data in samples():
    parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)} =\n{hex_lines(data)};\n")
    readers.setdefault(reader_name(direction, is_answer), []).append(f"SAMPLE_{constant(sample)}")
  parts.append("// Every sample of a direction, for the tests that hold of all of them.\n")
  for reader, names in readers.items():
    listing = ",\n".join(f"  {sample}" for sample in names)
    parts.append(f"inline constexpr std::array {constant(reader)}_SAMPLES{{\n{listing}}};\n")
  parts.append("""// clang-format on

} // namespace Neuron::EncodingTests
""")
  return "\n".join(parts)


def main():
  parser = argparse.ArgumentParser(description="Write the known answers of the calls between the services.")
  parser.add_argument("--check", action="store_true", help="fail when the committed header is out of date")
  arguments = parser.parse_args()
  text = header()
  if arguments.check:
    if not OUTPUT.is_file() or OUTPUT.read_text(encoding="utf-8") != text:
      print(f"ServiceCallSamples: {OUTPUT.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
    return 0
  OUTPUT.write_text(text, encoding="utf-8", newline="\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
