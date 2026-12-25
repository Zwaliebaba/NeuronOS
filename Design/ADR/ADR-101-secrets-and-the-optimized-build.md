# ADR-101 — Secrets and the optimized build

**Status:** that CI builds and tests Release for `Crypto` and `CryptoTests`, and for nothing else, is the
owner's decision, 2026-12-22. It narrows the decision of 2026-12-19 that CI doesn't build Release. The rest is
proposed, and waits for a review. Since [ADR-139](ADR-139-arm64-is-built-and-run.md) CI builds and tests Release of the
two on ARM64 as well, with the timing tests; the steps are still recorded on x64 only.

## Context

AGENTS.md R15 forbids a branch, a loop bound or a memory index that depends on a secret, and asks for a
wipe that the optimizer cannot remove. Review can check that in the source. But an optimizer may turn
source without a branch into code with one, and drop a write that nobody reads. So both are properties of
the optimized build, and until now nothing in CI made one.

The usual tool measures time and looks for a difference. It has a weakness: a quiet result may mean that
there is no leak, or that the machine was too noisy to show it. CI's machines are shared, and noisy.

## Decision

**1. Every step is recorded and compared.** `SecretStepsTests.cpp` runs each primitive one instruction at a
time, by the processor's trap flag, with several secrets. For each instruction it notes where it is, the
address it reads or writes, and the numbers of a division, whose time depends on them. All runs have to be
the same from the first instruction to the last. That is R15's rule itself, asked of the machine code that
MSVC made, and noise has no part in it.

**2. Time is measured as well.** `TimingTests.cpp` runs each primitive with one fixed secret and with random
ones, mixed at random, and applies Welch's t-test, as Reparaz, Balasch and Verbauwhede describe ("Dude, is
my code constant time?", 2017). This is for what the steps don't show: an instruction whose own time depends
on its numbers. It fails when |t| is above 10 in all three rounds with the same sign, so that a busy machine
doesn't turn a build red.

*Open since 2026-12-23, not yet reviewed by the owner.* **HKDF's time depends on its key by up to 17 cycles in 15,000,
on two of the three processors measured, and nobody knows why.** The test failed for it on two CI runs. Both kinds of
secret are now fetched the same way, into one buffer and without a branch, and that changed nothing. Then each kind was
measured against each other kind, on four machines, three processes each:

| HKDF, largest absolute t of six rounds a process | EPYC 7763 | EPYC 9V74 | EPYC 9V45 |
|---|---|---|---|
| The same key twice | 2.2 | 2.2 | 1.9 |
| Two sets of 64 random keys | 3.1 | 2.9 | 2.6 |
| One random key against another | 16.5 | 46.9 | 2.9 |
| Zeros against 64 random keys | 26.8 | 6.9 | 2.7 |

So the measurement is sound where the keys are alike, and single keys differ. The size and the sign change from process
to process with the same code. The recorder saw the same instructions and addresses for every key it tried, so no step
depends on the key, and what is left is something inside the processor. SHAKE256 showed nothing in the same runs. The
content cipher reached a t of 10 on the EPYC 9V74 with the same key on both sides, so there the measurement itself is off
by about 3 cycles. This is to be explained, or judged by the independent expert, before real secrets are stored. Until
then the test can fail on some machines, for code that did not change.

**3. Both are shown to work, in every run.** A branch, a table and a division that depend on a secret have to
be found, and so has a comparison that stops at the first difference, by its time.

**4. The wipe is checked where it could be lost.** In Release, a test reads the stack a function has left
behind and looks for the secret it held.

**5. CI does this at the end of the Fuzz job**, for the two projects the owner named and the library they
reference. That job ends long before the longest one, and a sixth job would wait for a runner. It costs
about five minutes of a runner and nothing of the pipeline's length.

Neither suite runs in Debug or Asan, where the code is not the code that ships. The recorder's own checks
do. Everything measured here is x64.

## What it showed

On CI, 2026-12-22, MSVC 14.52.37025, Release|x64: **no step of any primitive depended on its secret, and no
time did.** Nothing had to be changed.

| Operation | Instructions | Mean cycles |
|---|---|---|
| Comparing 32 bytes | 242 | 92 |
| BLAKE2b-512 of 200 bytes | 9,825 | 1,750 |
| SHA-256 of 200 bytes | 20,712 | 3,515 |
| SHA-512 of 200 bytes | 17,917 | 3,240 |
| SHA3-256 of 200 bytes | 18,571 | 2,960 |
| SHAKE256, 200 bytes in and out | 28,073 | 4,470 |
| HKDF, 200 bytes out | 85,433 | 14,900 |
| ChaCha20-Poly1305 of 200 bytes, sealing | 18,665 | 3,300 |
| The same, opening | 19,673 | 3,480 |
| Content cipher of 200 bytes, sealing | 59,499 | 10,600 |
| The same, opening | 60,651 | 10,900 |
| X25519 | 1,620,318 | 466,000 |
| Ed25519, making a key and signing | 4,758,018 | 1,270,000 |
| ML-KEM-768, encapsulating | 908,311 | 156,000 |
| ML-KEM-768, decapsulating | 1,088,744 | 190,000 |
| Unwrapping a key | 2,740,058 | 670,000 |

The largest |t| was 3.5, in one round of three. The comparison that stops early, put there to be found, gave
3,100 to 3,600.

**The recorder finds a real mistake.** In the container, under g++ at `-O2`, the mask at the end of ML-KEM's
decapsulation was replaced by an `if`. The runs parted at step 1,943,910 of 1,947,518. With the mask back
they were the same. What reads the instructions was checked against the Capstone disassembler on 270,810
different instructions of glibc, OpenSSL and this code. The 221 where the two disagreed are data read as
code, or instructions no program may use.

**An ordinary fill with zeros is dropped.** MSVC left all 32 bytes of a secret on the stack when it was
cleared with `std::array::fill`, and none when a `SecretBytes` was destroyed.

**Multiplying on P-256, since 2026-12-24.** The four operations of `Crypto/P256Agreement.h` are in the list: the
public key of a scalar, agreeing, blinding a point and unblinding
([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md)). Each is run with zeros, which stand for the scalar 1, and with one random secret, because a run is millions of steps;
the job's limit went from 30 to 40 minutes for them. Before CI saw them they were run in the container under
Valgrind's memcheck with the secrets marked as undefined, which reports every branch and every address that depends on
one: built by g++ 13.3 and by clang 18.1, at `-O2` and at `-O3`, each operation has exactly one such branch, the last
one, on whether the answer was taken or refused. That is the one thing the design lets show. On ARM64 their time is
measured and their steps are not recorded, as for every other primitive: nothing here says that MSVC's code for ARM64
has no such branch.

On CI, 2026-12-24, Release|x64, on a Xeon Platinum 8573C: **no step of the four depended on its secret, and no time
did.** The largest |t| of the twelve rounds was 1.6.

| Operation | Instructions | Mean cycles |
|---|---|---|
| P-256, the public key of a scalar | 7,000,962 | 1,230,000 |
| P-256, agreeing | 7,006,093 | 1,240,000 |
| P-256, blinding a point | 7,005,960 | 1,230,000 |
| P-256, unblinding | 7,906,373 | 1,380,000 |

They are the longest runs that are recorded, at less than half of what the recorder has room for. The step that tests
the cryptography in Release took 8 minutes 49 seconds with them, against 2 minutes 53 before, and the whole job 32
minutes.

## What it doesn't show

- **Other processors.** Our code runs the same instructions on every x64 processor, though the C runtime's
  `memcpy` may choose by processor, but how long an instruction takes differs. Intel documents a mode in
  which some instructions' time doesn't depend on their data, and no code here asks for it. The time was
  measured on whatever machine CI gave.
- **ARM64.** No steps are recorded there. The timing tests run there since ADR-139. MSVC makes other code for it, so
  nothing above carries over.
- **Making an ML-KEM key.** Its steps depend on the matrix, which is public but comes from the same seed as
  the secret, so two seeds can't be compared. Each routine it hands a secret to also runs in encapsulating
  or decapsulating, but the optimizer may have made another copy of it here.
- **Signing with SLH-DSA.** It takes billions of instructions, and each costs the platform about five
  microseconds here. The SHA-256 it is made of is recorded.
- **Wrapping a key**, which is encapsulating, X25519, SHAKE256 and sealing, and shares with unwrapping what
  joins them. **The handshake and the session's ciphers** are made of the parts above as well, and were not
  recorded as a whole.
- **A slow leak in a slow primitive.** X25519 is timed some 1,700 times in a round and unwrapping some 450
  times, so a difference well below a percent would pass. For these the steps are the evidence.
- **A secret that takes other steps only rarely.** Each run tries zeros, a few chosen secrets and at least one
  random one. They are new every time, so CI looks further with each run.
- **What the processor does ahead of itself**, its power use, and an attacker on the same core. One case of it
  is known: see below.
- **Copies of a secret in registers, or where the compiler put one down for a moment.** The wipe doesn't
  reach those.

### HKDF on AMD's Zen 3 and Zen 4

On EPYC 7763 and EPYC 9V74 the time of `HkdfExpand` follows the low six bits of key bytes 0 and 8, by 5 to 17
cycles in 17,000, in steps of the kind an address in a cache line makes. The steps recorded are the same
for every key, and our code uses no key byte as an address or a length, so the processor does this ahead of
itself. Which wrong path it takes is not known. EPYC 9V45 (Zen 5) and Xeon 8573C never showed it. Whether a
build shows it depends on where its code came to lie: one build failed in 14 of 36 processes on EPYC 7763,
the next in none of 30. One hash or one HMAC alone never showed it. No change to our code is known to
remove it, and none could be judged, because a build that shows nothing proves nothing.

So on AMD's family 19h the timing test prints that it saw a difference and doesn't fail, for HKDF
(Stefan, 2026-12-23) and for an operation whose secret is the key of an HKDF (Stefan, 2026-12-25). Such an
operation is marked where it is made, in `SecretOperations.cpp`; today that is the content cipher, sealing
and opening, whose writer key is one HKDF of the epoch key. On an EPYC 9V74 its sealing showed the same 5
cycles, in 10,600, in a run where HKDF showed 6 and ChaCha20-Poly1305 alone none. That it is the same
effect is read from the code and that log, not shown by an experiment. The steps are still compared
there, and every other primitive still fails there. Somebody who can time many derivations with one key on such a machine may learn those bits. This is
for the independent review to look at before a real secret is derived on such a machine.

### SHA-3 on Intel's Xeon 8370C

On a Xeon Platinum 8370C (Ice Lake) SHA3-256 and SHAKE256 of 200 zero bytes ran 22 to 34 cycles shorter
than of random bytes, in 4,480 and 6,720, in every round (t from -58 to -118), in two builds a day apart.
The steps recorded are the same. No other processor showed it: EPYC 7763, 9V74 and 9V45, Xeon 8573C and
6973P-C. It isn't HKDF's case: another maker, the same size in every build, and the same size in both
functions although SHAKE256 does a third permutation, which puts it where the bytes are taken in.

The bytes were taken in one at a time, each read of a lane waiting for the write before it, eight times a
lane. On the 8370C SHA3-256 also took half again as long as on the newer Xeons, where the other hashes
took a quarter or less more, which fits a processor that is slow at exactly that. `Keccak::Add` now takes
in a whole lane in one step where the bytes allow it. **Whether that removes the difference is not known**:
the 8370C came up in about one job in a hundred, so no run could be aimed at it. The test is unchanged and
fails there if the difference is still there; it prints the processor's name now, so the next log says.

It isn't a review. Until somebody independent has done one, no real secret is trusted to this code
(AGENTS.md R15; [BuildPlan.md](../BuildPlan.md), H4).

## What this forecloses

- **A primitive whose steps depend on a secret can't land**, even when the difference is argued to be harmless.
- **A new primitive that handles a secret is added to `SecretOperations.cpp`**, and is then in both suites.
- **Release for the rest of the tree** is still built by whoever makes a claim about it (AGENTS.md §3).

## Alternatives

- **Timing alone.** It is what the plan named. It can't tell a clean result from a noisy one.
- **Valgrind or MemorySanitizer with the secret marked as uninitialized**, as was done for Ed25519
  ([ADR-030](ADR-030-ed25519.md)). It follows the secret itself, so it needs no luck with inputs, and it
  handles the making of an ML-KEM key. But it sees what clang or g++ made on Linux, which is not what ships.
- **Reading the disassembly** for branches and divisions. Somebody has to say of each whether it touches a
  secret, again after every change of the compiler.
