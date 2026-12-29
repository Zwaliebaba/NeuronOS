"""Tries what NeuronCore needs from this PC's TPM, through Windows's key store (ADR-105).

    python TryKeyChip.py

No administrator rights and no packages needed. It makes a few test keys of its own in the TPM, uses them and deletes
them, and says at its end whether one is left. It touches no other key and changes no setting.

    python TryKeyChip.py --clean

lists the test keys that an earlier run left, by their names, and deletes them once you answered yes. It deletes a key only
if its whole name is one that this test makes: "NeuronCore test", a random number and one of the test's six endings, or
"NeuronCore confined trial" and its numbers. The first version left keys, because the TPM's key store refuses to delete with
the flag that this script gave. What it prints is also written to TryKeyChip.txt; it holds no
secret and nothing that identifies the PC beyond its Windows version and the make of its TPM.

What it answers (ADR-105, and "What it rests on" in ADR-144):
1. Does the secret of a P-256 key agreement come out as it is, without Windows deriving a key from it?
2. Can a key need an authorization that we hand over, with no window of Windows's?
3. Does the TPM count a wrong one? This gives ONE wrong authorization. A TPM that Windows set up takes 32 before it
   locks. How fast it forgets one is the TPM's own: the run prints it (7,200 seconds on the owner's x64 PC).
   --wrong-tries, which is not part of the ordinary run, gives five.
4. Does Windows keep the value with which the count can be set back, or is that value empty? This reads the names and
   sizes in the registry, never the bytes of anything that could be a secret, asks the TPM whether such a value is set at
   all, and never resets anything. Without administrator rights Windows may refuse to say. --look, run as
   administrator, answers this question alone and uses no key.
5. Is a key of the TPM kept as a file, so that a copy put back after the key was deleted works again? This is tried
   with a test key's own file.
6. Does a program confined as NeuronCore's broker is reach the TPM, and if not, what does Windows refuse it?
   KeyChipConfined-*.exe beside this file does that, in eleven ways from not confined to confined as `Chip` is meant.

    python TryKeyChip.py --count

is a trial of its own and no part of the ordinary run: can NeuronCore keep a count in the TPM that only goes up, which a
disk put back from a backup can't set back (ADR-154)? It makes a counter in the TPM, raises it, deletes it, makes it anew to
see that it doesn't begin lower, lets KeyChipConfined raise it from each confinement, and deletes it again. It uses no key
and gives no authorization that could be wrong, so the TPM's count of wrong tries stays as it is. WHAT STAYS: nothing that
can be seen or takes room. But a TPM begins every new counter at the highest value any of its counters ever had, so that
number in the TPM is about twenty higher afterwards, for good. It is a number of 64 bits and nothing else reads it. What it
prints is also written to TryKeyChipCount.txt.

The curve arithmetic below is only here to check the TPM's answers against a second source. It is not constant-time
and must never be used for a real key.

--rehearse uses Windows's software keys instead. That shows the script works and says nothing about a TPM.
"""

import argparse
import ctypes
import hashlib
import os
import pathlib
import platform
import re
import secrets
import statistics
import struct
import subprocess
import sys
import time
import uuid

TPM_PROVIDER = "Microsoft Platform Crypto Provider"
SOFTWARE_PROVIDER = "Microsoft Software Key Storage Provider"

IMPL_HARDWARE = 0x1
IMPL_SOFTWARE = 0x2
SILENT = 0x40

ECDSA_PUBLIC_P256 = 0x31534345
ECDH_PUBLIC_P256 = 0x314B4345

AGREEMENT_COUNT = 20

NTE_BAD_FLAGS = 0x80090009
NTE_NO_MORE_ITEMS = 0x8009002A

# Every name that this test gives a key, whole: its own (a random number, then what the key is for) and the confined trial's.
TEST_KEY_NAME = re.compile(
    r"NeuronCore test [0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12} "
    r"(signing|agreement|key with 32 bytes as the key's own value|key with a PIN's text|key that signs|key to copy)"
    r"|NeuronCore confined trial [0-9]{1,20}-[0-9]{1,10}-(outer|kept|[0-9]{1,3})"
)

# The errors that mean "wrong authorization" and "no more tries for now" (COM Error Codes (TPM, PLA, FVE), WinError.h).
WRONG_AUTHORIZATION = {0x80290408, 0x8028008E, 0x80280001, 0x8009000B, 0x8010006B, 0x80280922, 0x8028098E, 0x802809A2}
NO_MORE_TRIES = {0x80290409, 0x80280803, 0x80280921, 0x80284008}

# TPM 2.0 Library, part 2: the properties that say how the TPM counts wrong authorizations.
FIRST_LOCKOUT_PROPERTY = 0x20E
LOCKOUT_PROPERTIES = ("wrong tries counted now", "tries before it locks", "seconds to forget one", "seconds of recovery")
# TPM_PT_PERMANENT and the bits of it that say whether each of the TPM's three authorizations is anything but empty.
PERMANENT_PROPERTY = 0x200
PERMANENT_BITS = ((0, "the owner's"), (1, "the endorsement's"), (2, "THE ONE THAT RESETS THE COUNT OF WRONG TRIES"))
IN_LOCKOUT_BIT = 9

# The count (TPM 2.0 Library, parts 2 and 3). Two places in the part of the TPM that its owner gives out, picked for this
# trial: "NC", and the next one for a confined program to make and delete.
COUNT_INDEX = 0x01804E43
CONFINED_COUNT_INDEX = 0x01804E44
# A counter, written and read with its own authorization, and a wrong one is never counted as a wrong try (TPMA_NV_NO_DA).
COUNT_ATTRIBUTES = 0x02040014
NV_WRITTEN = 0x20000000
TPM_RH_OWNER = 0x40000001
TPM_RS_PW = 0x40000009
TPM_RC_NO_SUCH_HANDLE = 0x18B
NV_PROPERTIES = ((0x202, "places in use"), (0x20A, "counters in use"), (0x20B, "counters still to be had"))


def tpm_command(code, handles, authorization=None, parameters=b""):
    """One command to the TPM. With an authorization it goes as a password, which is all that a trial needs."""
    body = b"".join(struct.pack(">I", handle) for handle in handles)
    if authorization is not None:
        session = struct.pack(">IHBH", TPM_RS_PW, 0, 0, len(authorization)) + authorization
        body += struct.pack(">I", len(session)) + session
    body += parameters
    return struct.pack(">HII", 0x8001 if authorization is None else 0x8002, 10 + len(body), code) + body


def make_count_command(index, authorization):
    """TPM2_NV_DefineSpace, with the owner's authorization, which has to be empty."""
    public = struct.pack(">IHIHH", index, 0x000B, COUNT_ATTRIBUTES, 0, 8)
    parameters = struct.pack(">H", len(authorization)) + authorization + struct.pack(">H", len(public)) + public
    return tpm_command(0x12A, [TPM_RH_OWNER], b"", parameters)


def raise_count_command(index, authorization):
    return tpm_command(0x134, [index, index], authorization)


def read_count_command(index, authorization):
    return tpm_command(0x14E, [index, index], authorization, struct.pack(">HH", 8, 0))


def look_at_count_command(index):
    return tpm_command(0x169, [index])


def delete_count_command(index):
    return tpm_command(0x122, [TPM_RH_OWNER, index], b"")


def answer_code(answer):
    if len(answer) < 10:
        raise ValueError(f"the TPM answered {len(answer)} bytes")
    return struct.unpack(">I", answer[6:10])[0]


def count_in(answer):
    """The count in the answer to a reading."""
    if answer_code(answer) != 0 or len(answer) < 24 or struct.unpack(">H", answer[14:16])[0] != 8:
        raise ValueError(f"the TPM answered {answer[:24].hex()}")
    return int.from_bytes(answer[16:24], "big")


def is_this_trials_count(answer, index):
    """Whether what stands at a place is a counter as this trial makes one."""
    if answer_code(answer) != 0 or len(answer) < 26:
        return False
    found, _, attributes, policy_size, size = struct.unpack(">IHIHH", answer[12:26])
    return found == index and attributes & ~NV_WRITTEN == COUNT_ATTRIBUTES and policy_size == 0 and size == 8


# P-256 (FIPS 186-4, D.1.2.3; SEC 2, 2.4.2).
P = 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G = (
    0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
    0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5,
)


def is_on_curve(point):
    x, y = point
    return 0 <= x < P and 0 <= y < P and (y * y - (x * x * x - 3 * x + B)) % P == 0


def add(first, second):
    if first is None:
        return second
    if second is None:
        return first
    (x1, y1), (x2, y2) = first, second
    if x1 == x2:
        if (y1 + y2) % P == 0:
            return None
        slope = (3 * x1 * x1 - 3) * pow(2 * y1, -1, P) % P
    else:
        slope = (y2 - y1) * pow(x2 - x1, -1, P) % P
    x3 = (slope * slope - x1 - x2) % P
    return x3, (slope * (x1 - x3) - y1) % P


def multiply(scalar, point):
    result = None
    while scalar:
        if scalar & 1:
            result = add(result, point)
        point = add(point, point)
        scalar >>= 1
    return result


def is_signature_valid(public_key, digest, signature):
    r = int.from_bytes(signature[:32], "big")
    s = int.from_bytes(signature[32:], "big")
    if not (0 < r < N and 0 < s < N):
        return False
    inverse = pow(s, -1, N)
    e = int.from_bytes(digest, "big")
    point = add(multiply(e * inverse % N, G), multiply(r * inverse % N, public_key))
    return point is not None and point[0] % N == r


class Refused(Exception):
    """A call into Windows that gave an error."""

    def __init__(self, function, status):
        self.status = status & 0xFFFFFFFF
        super().__init__(f"{function} answered 0x{self.status:08X}")


class KeyStore:
    """One provider of Windows's key store."""

    def __init__(self, provider_name):
        self.dll = ctypes.WinDLL("ncrypt.dll")
        handle, text, number, data = ctypes.c_size_t, ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_void_p
        for name, arguments in {
            "NCryptOpenStorageProvider": [data, text, number],
            "NCryptCreatePersistedKey": [handle, data, text, text, number, number],
            "NCryptOpenKey": [handle, data, text, number, number],
            "NCryptFinalizeKey": [handle, number],
            "NCryptGetProperty": [handle, text, data, number, data, number],
            "NCryptSetProperty": [handle, text, data, number, number],
            "NCryptExportKey": [handle, handle, text, data, data, number, data, number],
            "NCryptImportKey": [handle, handle, text, data, data, data, number, number],
            "NCryptSignHash": [handle, data, data, number, data, number, data, number],
            "NCryptSecretAgreement": [handle, handle, data, number],
            "NCryptDeriveKey": [handle, text, data, data, number, data, number],
            "NCryptDeleteKey": [handle, number],
            "NCryptEnumKeys": [handle, text, data, data, number],
            "NCryptFreeBuffer": [data],
            "NCryptFreeObject": [handle],
        }.items():
            function = getattr(self.dll, name)
            function.argtypes = arguments
            function.restype = ctypes.c_int32
        self.provider = ctypes.c_size_t(0)
        self.call("NCryptOpenStorageProvider", ctypes.byref(self.provider), provider_name, 0)

    def call(self, name, *arguments):
        status = getattr(self.dll, name)(*arguments)
        if status != 0:
            raise Refused(name, status)

    def property(self, handle, name):
        size = ctypes.c_uint32(0)
        self.call("NCryptGetProperty", handle, name, None, 0, ctypes.byref(size), 0)
        value = ctypes.create_string_buffer(size.value)
        self.call("NCryptGetProperty", handle, name, value, size.value, ctypes.byref(size), 0)
        return value.raw[: size.value]

    def number_property(self, handle, name):
        return int.from_bytes(self.property(handle, name), "little")

    def authorize(self, key, authorization):
        """Hands over the key's authorization: at its making to set it, and after each opening to use it."""
        if authorization is not None:
            property_name, value = authorization
            self.call("NCryptSetProperty", key, property_name, value, len(value), SILENT)

    def create(self, algorithm, name, authorization=None):
        key = ctypes.c_size_t(0)
        self.call("NCryptCreatePersistedKey", self.provider, ctypes.byref(key), algorithm, name, 0, 0)
        try:
            self.call("NCryptSetProperty", key, "Export Policy", ctypes.byref(ctypes.c_uint32(0)), 4, SILENT)
            self.authorize(key, authorization)
            self.call("NCryptFinalizeKey", key, SILENT)
        except Refused:
            self.free(key)
            raise
        return key

    def open(self, name, authorization=None):
        key = ctypes.c_size_t(0)
        self.call("NCryptOpenKey", self.provider, ctypes.byref(key), name, 0, SILENT)
        try:
            self.authorize(key, authorization)
        except Refused:
            self.free(key)
            raise
        return key

    def export(self, key, blob_type):
        size = ctypes.c_uint32(0)
        self.call("NCryptExportKey", key, 0, blob_type, None, None, 0, ctypes.byref(size), SILENT)
        blob = ctypes.create_string_buffer(size.value)
        self.call("NCryptExportKey", key, 0, blob_type, None, blob, size.value, ctypes.byref(size), SILENT)
        return blob.raw[: size.value]

    def public_key(self, key, expected_magic):
        blob = self.export(key, "ECCPUBLICBLOB")
        if len(blob) != 72 or struct.unpack("<II", blob[:8]) != (expected_magic, 32):
            raise ValueError(f"the public key has another form than expected: {len(blob)} bytes, begins {blob[:8].hex()}")
        point = int.from_bytes(blob[8:40], "big"), int.from_bytes(blob[40:], "big")
        if not is_on_curve(point):
            raise ValueError("the public key is not a point of P-256")
        return point

    def sign(self, key, digest):
        size = ctypes.c_uint32(0)
        signature = ctypes.create_string_buffer(256)
        self.call("NCryptSignHash", key, None, digest, len(digest), signature, 256, ctypes.byref(size), SILENT)
        return signature.raw[: size.value]

    def agree(self, key, peer_point):
        """The raw secret as Windows hands it out, for the other side's public point."""
        blob = struct.pack("<II", ECDH_PUBLIC_P256, 32) + b"".join(value.to_bytes(32, "big") for value in peer_point)
        peer, secret = ctypes.c_size_t(0), ctypes.c_size_t(0)
        # The other side's key has to be in the same provider as ours.
        self.call("NCryptImportKey", self.provider, 0, "ECCPUBLICBLOB", None, ctypes.byref(peer), blob, len(blob), 0)
        try:
            self.call("NCryptSecretAgreement", key, peer, ctypes.byref(secret), SILENT)
            size = ctypes.c_uint32(0)
            raw = ctypes.create_string_buffer(256)
            self.call("NCryptDeriveKey", secret, "TRUNCATE", None, raw, 256, ctypes.byref(size), 0)
            return raw.raw[: size.value]
        finally:
            if secret.value:
                self.free(secret)
            self.free(peer)

    def delete(self, key):
        """Deletes an open key. The TPM's key store answers NTE_BAD_FLAGS to the silent flag here, and takes none."""
        status = self.dll.NCryptDeleteKey(key, SILENT)
        if status & 0xFFFFFFFF == NTE_BAD_FLAGS:
            status = self.dll.NCryptDeleteKey(key, 0)
        if status != 0:
            self.free(key)  # a deleted key's handle is freed by the deleting
            raise Refused("NCryptDeleteKey", status)

    def names(self):
        """The names of this account's keys in this key store."""
        names, state = [], ctypes.c_void_p()
        try:
            while True:
                entry = ctypes.c_void_p()
                status = self.dll.NCryptEnumKeys(self.provider, None, ctypes.byref(entry), ctypes.byref(state), 0)
                if status & 0xFFFFFFFF == NTE_NO_MORE_ITEMS:
                    return names
                if status != 0:
                    raise Refused("NCryptEnumKeys", status)
                # NCryptKeyName begins with a pointer to the name.
                names.append(ctypes.wstring_at(ctypes.cast(entry, ctypes.POINTER(ctypes.c_void_p))[0]))
                self.dll.NCryptFreeBuffer(entry)
        finally:
            if state:
                self.dll.NCryptFreeBuffer(state)

    def free(self, handle):
        self.dll.NCryptFreeObject(handle)


class Tpm:
    """The TPM through Windows's own service for it."""

    def __init__(self):
        self.tbs = ctypes.WinDLL("tbs.dll")
        self.context = ctypes.c_void_p()
        parameters = (ctypes.c_uint32 * 2)(2, 1 << 2)  # TBS_CONTEXT_PARAMS2: version 2, TPM 2.0
        status = self.tbs.Tbsi_Context_Create(parameters, ctypes.byref(self.context))
        if status != 0:
            raise Refused("Tbsi_Context_Create", status)

    def send(self, command):
        answer, size = ctypes.create_string_buffer(4096), ctypes.c_uint32(4096)
        status = self.tbs.Tbsip_Submit_Command(self.context, 0, 200, command, len(command), answer, ctypes.byref(size))
        if status != 0:
            raise Refused("Tbsip_Submit_Command", status)
        return answer.raw[: size.value]

    def close(self):
        self.tbs.Tbsip_Context_Close(self.context)


def check_count(report, tpm, program):
    """Makes a counter in the TPM, raises it, and deletes it. `tpm` has send(); `program` runs the confined trial or is None."""
    flags = read_properties(tpm.send(struct.pack(">HIIIII", 0x8001, 22, 0x17A, 6, PERMANENT_PROPERTY, 1)), PERMANENT_PROPERTY, 1)[0]
    if flags is None or flags & 1:
        report.say("          the owner's authorization of this TPM is set or can't be seen: nothing is tried, so that none is wrong")
        return False

    def say_room(when):
        try:
            answer = tpm.send(struct.pack(">HIIIII", 0x8001, 22, 0x17A, 6, NV_PROPERTIES[0][0], NV_PROPERTIES[-1][0] - NV_PROPERTIES[0][0] + 1))
            pairs = dict(struct.unpack(">II", answer[19 + 8 * i : 27 + 8 * i]) for i in range(struct.unpack(">I", answer[15:19])[0]))
            report.say(f"          the TPM {when}: " + ", ".join(f"{name} {pairs.get(number)}" for number, name in NV_PROPERTIES))
        except (Refused, ValueError, struct.error) as error:
            report.say(f"          the TPM's room can't be read {when} ({error})")

    def step(name, command, expected=0):
        def body():
            start = time.perf_counter()
            code = answer_code(tpm.send(command))
            return code == expected, f"the TPM answered 0x{code:X}, in {(time.perf_counter() - start) * 1000:.0f} ms"

        return report.check(name, body)

    def is_absent(index):
        return answer_code(tpm.send(look_at_count_command(index))) == TPM_RC_NO_SUCH_HANDLE

    def clear(index):
        """True if nothing stands at the place, after deleting what an earlier trial left there."""
        answer = tpm.send(look_at_count_command(index))
        if answer_code(answer) == TPM_RC_NO_SUCH_HANDLE:
            return True
        if not is_this_trials_count(answer, index):
            report.say(f"  FAILED  place 0x{index:08X} of the TPM holds something that is not this trial's. Nothing is tried")
            report.results["the places are free"] = False
            return False
        report.say(f"          place 0x{index:08X} holds a counter that an earlier trial left")
        return step("deleting it", delete_count_command(index))

    def say_wrong_tries(when):
        try:
            tries = read_properties(
                tpm.send(struct.pack(">HIIIII", 0x8001, 22, 0x17A, 6, FIRST_LOCKOUT_PROPERTY, 1)), FIRST_LOCKOUT_PROPERTY, 1
            )[0]
            report.say(f"          wrong tries that the TPM counts {when}: {tries}")
        except (Refused, ValueError) as error:
            report.say(f"          the TPM's count of wrong tries can't be read {when} ({error})")

    say_wrong_tries("before")
    say_room("before")
    if not (clear(COUNT_INDEX) and clear(CONFINED_COUNT_INDEX)):
        return False
    authorization = secrets.token_bytes(32)
    if not step("MAKING A COUNTER IN THE TPM, without administrator rights", make_count_command(COUNT_INDEX, authorization)):
        report.say("          nothing was made")
        return False
    try:
        values = []

        def raises():
            times = []
            for _ in range(3):
                start = time.perf_counter()
                code = answer_code(tpm.send(raise_count_command(COUNT_INDEX, authorization)))
                times.append(time.perf_counter() - start)
                if code != 0:
                    return False, f"the TPM answered 0x{code:X}"
                values.append(count_in(tpm.send(read_count_command(COUNT_INDEX, authorization))))
            is_good = values[1] == values[0] + 1 and values[2] == values[1] + 1
            return is_good, f"it read {values}, {milliseconds(times)}"

        if not report.check("raising it three times, by one each", raises):
            return False
        say_room("with the counter")
        if not step("deleting it", delete_count_command(COUNT_INDEX)):
            return False
        authorization = secrets.token_bytes(32)
        if not step("making it anew", make_count_command(COUNT_INDEX, authorization)):
            return False

        def begins_higher():
            code = answer_code(tpm.send(raise_count_command(COUNT_INDEX, authorization)))
            if code != 0:
                return False, f"the TPM answered 0x{code:X}"
            values.append(count_in(tpm.send(read_count_command(COUNT_INDEX, authorization))))
            return values[-1] > values[-2], f"it read {values[-1]} after {values[-2]}"

        report.check("A COUNTER MADE ANEW DOES NOT BEGIN LOWER", begins_higher)
        if program is not None:
            second = secrets.token_bytes(32)
            commands = (
                ("raise", raise_count_command(COUNT_INDEX, authorization)),
                ("read", read_count_command(COUNT_INDEX, authorization)),
                ("make", make_count_command(CONFINED_COUNT_INDEX, second)),
                ("delete", delete_count_command(CONFINED_COUNT_INDEX)),
            )
            program(",".join(f"{name}={command.hex()}" for name, command in commands))
            report.check(
                "the count after the confined programs",
                lambda: (True, f"it reads {count_in(tpm.send(read_count_command(COUNT_INDEX, authorization)))} after {values[-1]}"),
            )
    finally:
        step("deleting the counter", delete_count_command(COUNT_INDEX))
        if not is_absent(CONFINED_COUNT_INDEX):
            step("deleting the counter that a confined program left", delete_count_command(CONFINED_COUNT_INDEX))
        report.check("nothing of the trial is left in the TPM", lambda: (is_absent(COUNT_INDEX) and is_absent(CONFINED_COUNT_INDEX), "looked"))
        say_room("after")
        say_wrong_tries("after")
    return True


def run_count(report):
    """The trial of the count, on this PC's TPM."""
    try:
        tpm = Tpm()
    except (Refused, OSError) as error:
        report.say(f"  FAILED  opening the TPM through Windows: {error}")
        return False
    program = pathlib.Path(__file__).resolve().with_name(f"KeyChipConfined-{machine()}.exe")

    def confined(commands):
        if not program.exists():
            report.say(f"          {program.name} is not beside this script: no confined program was tried")
            return
        try:
            done = subprocess.run(
                [str(program), "count", commands], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900, check=False
            )
        except (OSError, subprocess.TimeoutExpired) as error:
            report.say(f"          the confined trial did not run: {error}")
            return
        for line in done.stdout.decode("ascii", "replace").splitlines():
            report.say("          " + line)

    try:
        try:
            check_count(report, tpm, confined)
        except (Refused, ValueError, struct.error) as error:
            report.results["the trial of the count"] = False
            report.say(f"  FAILED  the trial of the count: {error}")
    finally:
        tpm.close()
    failed = [name for name, is_good in report.results.items() if not is_good]
    report.say()
    report.say("RESULT: " + ("the TPM keeps a count for NeuronCore." if not failed else "not everything works. Failed: " + "; ".join(failed) + "."))
    return not failed


def tpm_properties(first, count):
    """`count` of the TPM's own properties from `first` on, read from the TPM itself. This command only reads."""
    tbs = ctypes.WinDLL("tbs.dll")
    context = ctypes.c_void_p()
    parameters = (ctypes.c_uint32 * 2)(2, 1 << 2)  # TBS_CONTEXT_PARAMS2: version 2, TPM 2.0
    status = tbs.Tbsi_Context_Create(parameters, ctypes.byref(context))
    if status != 0:
        raise Refused("Tbsi_Context_Create", status)
    try:
        # TPM2_GetCapability(TPM_CAP_TPM_PROPERTIES), without a session.
        command = struct.pack(">HIIIII", 0x8001, 22, 0x17A, 6, first, count)
        answer, size = ctypes.create_string_buffer(4096), ctypes.c_uint32(4096)
        status = tbs.Tbsip_Submit_Command(context, 0, 200, command, len(command), answer, ctypes.byref(size))
        if status != 0:
            raise Refused("Tbsip_Submit_Command", status)
    finally:
        tbs.Tbsip_Context_Close(context)
    return read_properties(answer.raw[: size.value], first, count)


def lockout_state():
    """How the TPM counts wrong authorizations."""
    return tpm_properties(FIRST_LOCKOUT_PROPERTY, len(LOCKOUT_PROPERTIES))


def read_properties(answer, first, wanted):
    if len(answer) < 19 or struct.unpack(">I", answer[6:10])[0] != 0:
        raise ValueError(f"the TPM answered {answer[:10].hex()}")
    count = struct.unpack(">I", answer[15:19])[0]
    if len(answer) != 19 + 8 * count:
        raise ValueError(f"the TPM's answer has another length than it says: {len(answer)} bytes")
    pairs = dict(struct.unpack(">II", answer[19 + 8 * i : 27 + 8 * i]) for i in range(count))
    return [pairs.get(first + index) for index in range(wanted)]


class Report:
    def __init__(self):
        self.lines = []
        self.results = {}

    def say(self, line=""):
        print(line, flush=True)
        self.lines.append(line)

    def check(self, name, body):
        """Runs one check. A check that fails or can't run doesn't stop the others."""
        try:
            is_good, detail = body()
        except (Refused, ValueError) as error:
            is_good, detail = False, str(error)
        self.results[name] = is_good
        self.say(f"  {'OK    ' if is_good else 'FAILED'}  {name}: {detail}")
        return is_good


def milliseconds(times):
    return f"{statistics.median(times) * 1000:.0f} ms each (median)"


def check_provider(store, report, is_rehearsal):
    def is_hardware():
        kind = store.number_property(store.provider, "Impl Type")
        expected = IMPL_SOFTWARE if is_rehearsal else IMPL_HARDWARE
        return kind & (IMPL_HARDWARE | IMPL_SOFTWARE) == expected, f"Windows says 0x{kind:X} (1 hardware, 2 software)"

    report.check("the kind of key store", is_hardware)
    try:
        maker = store.property(store.provider, "PCP_PLATFORM_TYPE").decode("utf-16-le", "replace").rstrip("\0")
        report.say(f"          the TPM: {maker}")
    except Refused as error:
        report.say(f"          the make of the TPM can't be read ({error})")


def check_key_is_kept_inside(store, report, name, kind):
    """The key is opened by its name again, as after a restart, and must still refuse to come out."""
    key = store.open(name)
    try:
        report.check(
            f"the {kind} key can't be exported, by its policy",
            lambda: ((policy := store.number_property(key, "Export Policy")) == 0, f"policy {policy}"),
        )

        def refuses_export():
            try:
                store.export(key, "ECCPRIVATEBLOB")
            except Refused as error:
                return True, f"refused ({error})"
            return False, "Windows handed the private key out"

        report.check(f"the {kind} key can't be exported, tried", refuses_export)
    finally:
        store.free(key)


def check_signing(store, report, name):
    def signs():
        key = store.open(name)
        try:
            public_key = store.public_key(key, ECDSA_PUBLIC_P256)
            times = []
            for _ in range(AGREEMENT_COUNT):
                digest = hashlib.sha256(secrets.token_bytes(32)).digest()
                start = time.perf_counter()
                signature = store.sign(key, digest)
                times.append(time.perf_counter() - start)
                if len(signature) != 64:
                    return False, f"a signature is {len(signature)} bytes, not 64"
                if not is_signature_valid(public_key, digest, signature):
                    return False, "a signature doesn't hold"
                if is_signature_valid(public_key, bytes(32), signature):
                    return False, "a signature holds for another digest, so this check is broken"
            return True, f"{len(times)} signatures hold, {milliseconds(times)}"
        finally:
            store.free(key)

    report.check("signing a 32-byte digest", signs)


def peer_for(public_key, wants_short_secret):
    """A key pair of the other side, and the secret it shares with `public_key`."""
    while True:
        scalar = secrets.randbelow(N - 1) + 1
        secret = multiply(scalar, public_key)[0]
        # One secret in 256 begins with a zero byte. A store that drops it gives 31 bytes, or shifts the rest.
        if not wants_short_secret or secret >> 248 == 0:
            return multiply(scalar, G), secret


def check_agreement(store, report, name):
    key = store.open(name)
    try:
        public_key = store.public_key(key, ECDH_PUBLIC_P256)

        def compare(count, wants_short_secret):
            times = []
            for _ in range(count):
                point, secret = peer_for(public_key, wants_short_secret)
                start = time.perf_counter()
                raw = store.agree(key, point)
                times.append(time.perf_counter() - start)
                if raw != secret.to_bytes(32, "little"):
                    if raw == secret.to_bytes(32, "big"):
                        return False, "raw, but big-endian: Microsoft documents little-endian"
                    if int.from_bytes(raw, "little") == secret:
                        return False, f"raw, but {len(raw)} bytes long instead of 32"
                    return False, f"{len(raw)} bytes came out that are not the secret"
            return True, f"{count} of {count} are the secret itself, little-endian, {milliseconds(times)}"

        report.check("THE SECRET COMES OUT RAW", lambda: compare(AGREEMENT_COUNT, False))
        report.check("so does one that begins with a zero byte", lambda: compare(2, True))

        def refuses_bad_point():
            point = multiply(secrets.randbelow(N - 1) + 1, G)
            try:
                store.agree(key, (point[0], (point[1] + 1) % P))
            except Refused as error:
                return True, f"refused ({error})"
            return False, "a point that is not on the curve was taken"

        report.check("a false public key is refused", refuses_bad_point)
    finally:
        store.free(key)


def say_lockout(report, when):
    try:
        state = lockout_state()
    except (Refused, ValueError, OSError) as error:
        report.say(f"          how the TPM counts can't be read {when} ({error})")
        return None
    report.say(f"          the TPM {when}: " + ", ".join(f"{n} {v}" for n, v in zip(LOCKOUT_PROPERTIES, state)))
    return state


def say_account(report):
    is_administrator = ctypes.WinDLL("shell32.dll").IsUserAnAdmin() != 0
    report.say(f"          run with administrator rights: {'yes' if is_administrator else 'no'}")
    import winreg

    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"Software\Policies\Microsoft\Tpm") as key:
            names = [winreg.EnumValue(key, index)[:2] for index in range(winreg.QueryInfoKey(key)[1])]
        report.say("          this PC's TPM policy: " + (", ".join(f"{n} = {v}" for n, v in names) or "empty"))
    except OSError:
        report.say("          this PC's TPM policy: none set, so Windows's defaults")


def registry_values(path):
    """The names, types and sizes under a key and the keys in it, never the bytes."""
    import winreg

    advapi = ctypes.WinDLL("advapi32.dll")
    advapi.RegEnumValueW.argtypes = [ctypes.c_void_p, ctypes.c_uint32] + [ctypes.c_void_p] * 6
    found, refused = [], []
    waiting = [path]
    while waiting:
        current = waiting.pop()
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, current) as key:
                key_count, value_count, _ = winreg.QueryInfoKey(key)
                waiting += [current + "\\" + winreg.EnumKey(key, index) for index in range(key_count)]
                for index in range(value_count):
                    name, length = ctypes.create_unicode_buffer(16384), ctypes.c_uint32(16384)
                    kind, size = ctypes.c_uint32(0), ctypes.c_uint32(0)
                    # No buffer for the data: Windows gives its size alone.
                    status = advapi.RegEnumValueW(
                        int(key), index, name, ctypes.byref(length), None, ctypes.byref(kind), None, ctypes.byref(size)
                    )
                    if status == 0:
                        found.append((current, name.value, kind.value, size.value))
        except FileNotFoundError:
            pass
        except PermissionError:
            refused.append(current)
    return found, refused


def look_for_lockout_authorization(report):
    """Whether Windows keeps what resets the TPM's count. Says names and sizes, and reads one number: the level."""
    import winreg

    base = r"SYSTEM\CurrentControlSet\Services\TPM"
    for path in (r"SOFTWARE\Policies\Microsoft\TPM", base, base + r"\WMI", base + r"\WMI\Admin"):
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
                level = winreg.QueryValueEx(key, "OSManagedAuthLevel")[0]
                report.say(f"          OSManagedAuthLevel is {level} (HKLM\\{path})")
        except OSError:
            pass
    found, refused = registry_values(base)
    # A text of 2 bytes is an empty one. Version 3 said every name: about two thousand, and none more that matters.
    kept = [item for item in found if any(word in item[1].lower() for word in ("auth", "lockout", "owner", "hash", "pass"))]
    for path, name, kind, size in kept:
        report.say(f"          kept: HKLM\\{path}, {name}, type {kind}, {size} bytes")
    report.say(f"          {len(found)} values in all where Windows keeps the TPM's, of which {len(kept)} have such a name")
    for path in refused:
        report.say(f"          not readable without administrator rights: HKLM\\{path}")
    # Two numbers that are settings and no secrets, read as they are.
    for path, name in ((base + r"\WMI", "UseNullDerivedOwnerAuth"), (base + r"\WMI\Admin", "LastAuthLevel")):
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
                value, kind = winreg.QueryValueEx(key, name)
                if kind == winreg.REG_DWORD:
                    report.say(f"          {name} is {value}")
        except OSError:
            pass
    say_permanent(report)


def say_permanent(report):
    """Whether the TPM's authorizations are set at all, as the TPM says itself. One that isn't set is empty: anybody has it."""
    try:
        flags = tpm_properties(PERMANENT_PROPERTY, 1)[0]
    except (Refused, ValueError, OSError) as error:
        report.say(f"          what the TPM says of its authorizations can't be read ({error})")
        return
    if flags is None:
        report.say("          the TPM doesn't say whether its authorizations are set")
        return
    for bit, name in PERMANENT_BITS:
        report.say(f"          the TPM says of {name}: {'set' if flags >> bit & 1 else 'NOT SET, so it is empty'}")
    report.say(f"          the TPM says that it is {'LOCKED NOW' if flags >> IN_LOCKOUT_BIT & 1 else 'not locked'} (0x{flags:08X})")


def test_keys(store):
    return sorted(name for name in store.names() if TEST_KEY_NAME.fullmatch(name))


def say_left(store, report):
    """Says, at the end of a run, whether a test key is still there."""
    try:
        left = test_keys(store)
    except Refused as error:
        report.say(f"          whether a test key is left can't be seen ({error})")
        return
    report.results["no test key is left"] = not left
    report.say(f"  {'OK    ' if not left else 'FAILED'}  no test key is left: {len(left)} left")
    if left:
        report.say("          python TryKeyChip.py --clean lists and deletes them")


def clean(report, is_rehearsal, is_sure):
    """Lists the test keys that earlier runs left and deletes them after a yes. No other key is opened or named."""
    store = KeyStore(SOFTWARE_PROVIDER if is_rehearsal else TPM_PROVIDER)
    try:
        names = store.names()
        mine = sorted(name for name in names if TEST_KEY_NAME.fullmatch(name))
        report.say(f"          this account has {len(names)} keys here, of which {len(mine)} are this test's")
        for name in mine:
            report.say(f"          {name}")
        if not mine:
            report.say("RESULT: no test key is left. Nothing was deleted.")
            return True
        if not is_sure and input(f"\nDelete these {len(mine)} keys, and no other? Type yes: ").strip().lower() != "yes":
            report.say("RESULT: nothing was deleted.")
            return True
        for name in mine:

            def delete():
                store.delete(store.open(name))
                return True, "deleted"

            report.check(f"deleting {name}", delete)
        left = test_keys(store)
        after = len(store.names())
        report.say(f"          now this account has {after} keys here, {len(names) - after} fewer")
        report.say(f"RESULT: {'every test key is gone.' if not left else f'{len(left)} test keys are STILL THERE.'}")
        return not left and len(names) - after == len(mine)
    finally:
        store.free(store.provider)


def key_files():
    folder = pathlib.Path(os.environ["LOCALAPPDATA"], "Microsoft", "Crypto", "PCPKSP")
    return {path for path in folder.rglob("*") if path.is_file()}


def check_copy_comes_back(store, report, prefix):
    """Deletes a test key and puts a copy of its file back. For information: neither answer is a failure."""
    name = f"{prefix} key to copy"
    before = key_files()
    store.free(store.create("ECDH_P256", name))
    path = None
    try:
        new = key_files() - before
        if len(new) != 1:
            report.say(f"          the test key is not one file under PCPKSP: {len(new)} new files. Nothing was copied")
            return
        path = new.pop()
        copy = path.read_bytes()
        report.say(f"          a key is one file under PCPKSP, {path.suffix}, {len(copy)} bytes")
        store.delete(store.open(name))
        if path.exists():
            report.say("          deleting the key left its file")
            return
        try:
            store.free(store.open(name))
            report.say("          the deleted key still opens without its file")
            return
        except Refused as error:
            report.say(f"          deleted, it doesn't open ({error})")
        path.write_bytes(copy)
        try:
            authorized_agreement(store, name, None)
            report.say("          A COPY OF A DELETED KEY, PUT BACK, WORKS AGAIN")
        except Refused as error:
            report.say(f"          a copy of a deleted key, put back, does not work ({error})")
    except OSError as error:
        report.say(f"          the copy could not be tried ({error})")
    finally:
        try:
            store.delete(store.open(name))
        except Refused:
            # Gone already, or a copy that doesn't open: then the file that this trial wrote goes.
            if path is not None:
                path.unlink(missing_ok=True)


def authorized_agreement(store, name, authorization):
    """One agreement with the key opened under `authorization`. True if the raw secret is right."""
    key = store.open(name, authorization)
    try:
        point, secret = peer_for(store.public_key(key, ECDH_PUBLIC_P256), False)
        return store.agree(key, point) == secret.to_bytes(32, "little")
    finally:
        store.free(key)


def ways_to_authorize():
    """Two ways the documents give: the TPM's own value for the key, then the text of a PIN."""
    right, wrong = secrets.token_bytes(32), secrets.token_bytes(32)
    yield "32 bytes as the key's own value", ("PCP_USAGEAUTH", right), ("PCP_USAGEAUTH", wrong)

    def text(value):
        return "SmartCardPin", (value.hex() + "\0").encode("utf-16-le")

    yield "a PIN's text", text(right), text(wrong)


def with_test_key(store, report, algorithm, name, authorization, body):
    """Makes a key, runs `body`, and deletes the key whatever happened."""
    store.free(store.create(algorithm, name, authorization))
    try:
        return body()
    finally:

        def delete():
            store.delete(store.open(name))
            return True, "deleted"

        report.check(f"deleting the key {name.rsplit(' key ', 1)[-1]}", delete)


def check_authorization(store, report, prefix, wrong_tries):
    """A lock key as ADR-144 wants it. Gives at most one wrong authorization, unless `wrong_tries` says more."""
    for label, right, wrong in ways_to_authorize():
        name = f"{prefix} key with {label}"

        def body():
            def is_required():
                key = store.open(name)
                try:
                    needs = store.property(key, "PCP_PASSWORD_REQUIRED")
                finally:
                    store.free(key)
                return any(needs), f"Windows says {needs.hex()}"

            # Asked, and not tried: a use without the authorization might count as a wrong one.
            report.check(f"a key with {label} needs it", is_required)
            if not report.check(
                f"A KEY WITH {label.upper()} WORKS, WITH NO WINDOW",
                lambda: (authorized_agreement(store, name, right), "the raw secret came out"),
            ):
                return False
            check_wrong_authorization(store, report, name, right, wrong, wrong_tries)
            return True

        try:
            if with_test_key(store, report, "ECDH_P256", name, right, body):
                check_authorized_signing(store, report, prefix, right)
                return
        except (Refused, ValueError) as error:
            report.results[f"making a key with {label}"] = False
            report.say(f"  FAILED  making a key with {label}: {error}")


def check_wrong_authorization(store, report, name, right, wrong, wrong_tries):
    before = say_lockout(report, "before a wrong try")
    if before and None not in before[:2] and before[0] + wrong_tries + 8 > before[1]:
        report.say("          no wrong try is made: the TPM has counted too many already")
        return
    for number in range(1, wrong_tries + 1):

        def refuses():
            try:
                worked = authorized_agreement(store, name, wrong)
            except Refused as error:
                if error.status in NO_MORE_TRIES:
                    return False, f"no more tries: {error}"
                known = " (wrong authorization)" if error.status in WRONG_AUTHORIZATION else ""
                return True, f"refused{known} ({error})"
            return False, f"a wrong authorization was taken, right secret: {worked}"

        if not report.check(f"wrong authorization {number} is refused", refuses):
            break
    after = say_lockout(report, "after it")
    if before and after and None not in (before[0], after[0]):
        report.say(f"          the TPM {'COUNTED' if after[0] > before[0] else 'DID NOT COUNT'} it")
    report.check(
        "the right one still works after that",
        lambda: (authorized_agreement(store, name, right), "the raw secret came out"),
    )


def check_authorized_signing(store, report, prefix, authorization):
    name = f"{prefix} key that signs"

    def signs():
        key = store.open(name, authorization)
        try:
            digest = secrets.token_bytes(32)
            signature = store.sign(key, digest)
            is_valid = is_signature_valid(store.public_key(key, ECDSA_PUBLIC_P256), digest, signature)
            return len(signature) == 64 and is_valid, f"{len(signature)} bytes"
        finally:
            store.free(key)

    def body():
        report.check("a signing key with an authorization signs, with no window", signs)

    with_test_key(store, report, "ECDSA_P256", name, authorization, body)


def machine():
    """The machine's own processor, also when this Python is emulated."""
    kernel = ctypes.WinDLL("kernel32.dll")
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    process, native = ctypes.c_uint16(0), ctypes.c_uint16(0)
    kernel.IsWow64Process2.argtypes = [ctypes.c_void_p] * 3
    kernel.IsWow64Process2(kernel.GetCurrentProcess(), ctypes.byref(process), ctypes.byref(native))
    return {0x8664: "x64", 0xAA64: "arm64"}.get(native.value, f"0x{native.value:X}")


def check_confined(report, is_rehearsal):
    """Runs KeyChipConfined, whose lines say what a confined program reached."""
    program = pathlib.Path(__file__).resolve().with_name(f"KeyChipConfined-{machine()}.exe")

    def runs():
        if not program.exists():
            return False, f"{program.name} is not beside this script"
        try:
            done = subprocess.run(
                [str(program), "software" if is_rehearsal else "tpm"],
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                timeout=900,
                check=False,
            )
        except (OSError, subprocess.TimeoutExpired) as error:
            return False, f"it did not run: {error}"
        for line in done.stdout.decode("ascii", "replace").splitlines():
            report.say("          " + line)
        return done.returncode == 0, f"exit status {done.returncode}, see the lines above"

    report.check("A CONFINED PROGRAM REACHES THE KEYS", runs)


def run(report, is_rehearsal, wrong_tries):
    try:
        store = KeyStore(SOFTWARE_PROVIDER if is_rehearsal else TPM_PROVIDER)
    except Refused as error:
        report.say(f"  FAILED  opening the TPM through Windows: {error}")
        report.say()
        report.say("RESULT: Windows gives no access to a TPM on this PC. tpm.msc shows whether it has one that is ready.")
        return False
    check_provider(store, report, is_rehearsal)
    say_account(report)
    prefix = f"NeuronCore test {uuid.uuid4()}"
    try:
        for algorithm, kind, use in (
            ("ECDSA_P256", "signing", check_signing),
            ("ECDH_P256", "agreement", check_agreement),
        ):
            name = f"{prefix} {kind}"

            def create():
                start = time.perf_counter()
                store.free(store.create(algorithm, name))
                return True, f"made in {(time.perf_counter() - start) * 1000:.0f} ms"

            if not report.check(f"making the {kind} key", create):
                continue
            try:
                check_key_is_kept_inside(store, report, name, kind)
                use(store, report, name)
            except (Refused, ValueError) as error:
                report.results[f"using the {kind} key"] = False
                report.say(f"  FAILED  using the {kind} key: {error}")
            finally:

                def delete():
                    store.delete(store.open(name))
                    return True, "deleted"

                report.check(f"deleting the {kind} key", delete)
        if is_rehearsal:
            report.say("          keys with an authorization: left out, Windows's software keys have none")
        else:
            check_authorization(store, report, prefix, wrong_tries)
            look_for_lockout_authorization(report)
            try:
                check_copy_comes_back(store, report, prefix)
            except (Refused, ValueError) as error:
                report.say(f"          the copy could not be tried ({error})")
    finally:
        store.free(store.provider)
    check_confined(report, is_rehearsal)
    store = KeyStore(SOFTWARE_PROVIDER if is_rehearsal else TPM_PROVIDER)
    try:
        say_left(store, report)
    finally:
        store.free(store.provider)

    failed = [name for name, is_good in report.results.items() if not is_good]
    report.say()
    if is_rehearsal:
        report.say("RESULT: a rehearsal with software keys. It says nothing about the TPM.")
    elif not failed:
        report.say("RESULT: the TPM gives everything NeuronCore needs.")
    else:
        report.say("RESULT: not everything works. Failed: " + "; ".join(failed) + ".")
    return not failed


def main():
    parser = argparse.ArgumentParser(description="Tries what NeuronCore needs from this PC's TPM.")
    parser.add_argument("--rehearse", action="store_true", help="use Windows's software keys, to test this script")
    parser.add_argument("--wrong-tries", action="store_true", help="give five wrong authorizations; ask first")
    parser.add_argument("--look", action="store_true", help="only look for a kept lockout authorization")
    parser.add_argument("--clean", action="store_true", help="list the test keys that earlier runs left, and delete them")
    parser.add_argument("--yes", action="store_true", help="with --clean: delete without asking")
    parser.add_argument("--count", action="store_true", help="a trial of its own: keep a count in the TPM, and delete it")
    arguments = parser.parse_args()
    is_rehearsal = arguments.rehearse
    if sys.platform != "win32":
        sys.exit("This runs on Windows only.")
    report = Report()
    report.say(f"TryKeyChip 6, Windows {platform.version()}, {machine()}, Python {platform.python_version()}")
    if arguments.look:
        say_account(report)
        look_for_lockout_authorization(report)
        return 0
    if arguments.clean:
        try:
            return 0 if clean(report, is_rehearsal, arguments.yes) else 1
        except Refused as error:
            report.say(f"  FAILED  {error}")
            return 1
    if arguments.count:
        is_good = run_count(report)
        path = pathlib.Path(__file__).resolve().with_name("TryKeyChipCount.txt")
    else:
        is_good = run(report, is_rehearsal, 5 if arguments.wrong_tries else 1)
        path = pathlib.Path(__file__).resolve().with_suffix(".txt")
    try:
        path.write_text("\n".join(report.lines) + "\n", encoding="utf-8")
        print(f"\nAlso written to {path}")
    except OSError as error:
        print(f"\nCould not write {path} ({error}). Copy the text above instead.")
    return 0 if is_good else 1


if __name__ == "__main__":
    sys.exit(main())
