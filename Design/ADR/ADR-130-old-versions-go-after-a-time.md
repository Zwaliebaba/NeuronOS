# ADR-130 — Old versions go after a time

**Status:** in part in the code, not yet reviewed by the owner. Taken while carrying out package P49 of the build plan,
2026-12-26. The owner decided the two numbers it starts from: old versions are kept for 90 days (D7), and a version that
was itself current for 90 days or longer stays (D12). **Nothing is dropped yet.** What is in the code is the counting of
days and the way an object says that its old versions may go. The design was reviewed for security before anything was
built, and the code that drops is reviewed again before it merges.

## Context

Every version of every object stays, and each edit of a large content keeps the pieces it replaced
([ADR-127](ADR-127-an-edit-names-what-it-did-not-touch.md)). What is dropped can't come back, so this record first says
what may never go.

- **A merge object has no old versions.** Its value is every operation it was given
  ([ADR-048](ADR-048-the-merge-types.md)). Nothing of one goes.
- **A log**, where each version adds an entry, would lose its past: a task's effects journal
  ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)) and the audit trail
  ([ADR-091](ADR-091-the-audit-trail.md)). Nothing of one goes.
- **Of a version, only chunks go.** The signed change, its link, its signatures and its manifest stay for ever, so chains,
  judging (AGENTS.md R25), sync and an heir's start are as before.
- **The current version never goes**, however old it is.

## Decision

### An object says that each version is its whole value

**The creation says it**, once, signed with the rest of it. A list of types could not work for apps: an app's objects are
made for it, and nothing registers what a type holds.

- **It is the mode's number.** A creation's mode is written as 1, 2 or 3 (merge, decided by one device, single
  writer). **4 is an object that one device decides and whose every version is its whole value**, with the body of 2. So
  a creation that does not say so has the bytes it always had, the same creation has one encoding, and a build that
  knows three modes refuses a fourth as a number it does not know. It never reads it as an object that keeps everything
  on one device and drops on another. In memory it is `CreateObject::isEachVersionWhole`.
- **Only an app's value that one device decides may say so**: `DecidedByOneDevice`, a binding to an app, and
  `VALUE_OBJECT_TYPE` (`Encoding::MayEachVersionBeWhole`). Anything else that says so is refused when it is written and
  when it is read, as a *contradiction*. The reader is the place, because every device then refuses the same creations
  whoever made them, with no list to hand around.
- **Why so narrow.** A task's object is decided by one device too, and its order of writes is the effects journal. A
  device of yours that was stolen could create one that names your PC and says that old versions may go, and your PC
  would drop its own journal. Such an object has no binding, so it can't say so. `IsTaskObject` is false for one that
  does, which is the second lock: nothing that serves a task's object would take it.
- **The runtime says so** for an object it makes for an app's component that imports `NcValue` or `NcContent`
  (`RuntimeServiceCore/ViewHanding`, `ObjectFor`). Each of their writes is the whole value, they are served only on an
  object that one device decides, and no interface offered to an app reads any version but the current one. The rule
  rests on that, and a comment at `RuntimeCore::BindImport` says so.
- **Nothing else says so**: not the workspace, a task or its body, the audit trail, a device's screen, or an object that
  the fixture tool makes. Those keep everything.
- **A single-writer object can't say so.** The runtime reads one version by version, and none that exists has a whole
  value worth dropping.

### A store counts days itself

No change carries a time, and dropping is no replicated logic (AGENTS.md R21, R25). **Each store counts its own days**
(`ObjectStoreCore/DayCount`), and nobody else's word will make a version old on it.

- **The steady clock counts**, which nobody sets, **added up across starts.** The state is written about once an hour
  (store entry 15, `DayCountEntry`, alone in its commit), and what was not written when the process ends is lost. Every
  full 24 hours are one day. The steady clock goes on while the machine sleeps, so a PC that slept for 100 days counts
  100, which is true.
- **Time away is credited at most once in each life of the process**, at the first day that is counted in it, however
  many starts the part was added up over, **and at most 7 days.** It is the wall clock's distance from where the count
  stood, and only from a clock that is not behind **the highest wall clock this store ever saw.** A machine with an
  empty clock battery starts years back until the network sets the time, and credits nothing.
- **The count never goes down**, and a store that is written anew ([ADR-114](ADR-114-the-store-is-written-anew.md))
  takes it along.

**Every way of being wrong counts too few days, with one exception.** A crash loop counts nothing. A laptop that is on
for an hour a day takes about nine months for 90 days. The exception is a wall clock that is pushed ahead: it costs at
most 7 days for each day that a new life of the process completes, so on a machine that is started every day it can
bring 90 days down to 12 at the least, and on one that runs without a break not at all. The 7 and the hour are in
`DayCountRule`. Neither was measured.

## What follows, and is not built

The rules by which a version becomes old, the three states of a version, what sync says about a version without its
content, what a backup and an heir make of one, and the dropping itself. They come in two further pull requests, and
this record is completed with them. In short, a version of such an object will go only when all of this holds on the
device that drops it:

- the broker says that every version from it up to the head is admitted, on a view of your identity that is fresh by
  the word of a device that wrote none of them, and not contested;
- the object has one head, and the head is whole on this device and was read back from its disk;
- 90 days have passed by this store's own count since the broker first said so;
- the version was itself current for less than 90 days;
- no other version that is kept, of any object, names the chunk.

**Who may vouch that the view is fresh where you have only two devices** is the owner's to decide. Until then the other
device counts, as it does for a call. This is not yet reviewed by the owner, and it is one line in the broker.

## What was not done

- **A list of types whose old versions go.** Nothing registers an app's types.
- **A field behind the creation that is there only when it says yes.** A creation is inside other records, where a field
  that may be missing has no place. The mode's number has, and an older build refuses it by a check it already makes.
- **A new version of the change's encoding.** Then every build would have to read two, for one bit.
- **Time from a peer, or from a signed change.** A peer that was taken over could push it, and a change carries none.
- **A period that the owner sets while it runs.** The number is in one place and easy to change in a build.

## What this leaves open

- **An object made before this, or by the fixture tool, keeps everything.** Nothing changes a creation afterwards.
- **Nothing lets a person go back to an earlier version.** No interface reads one. The owner's reason for D12 was that
  a theft found late can be undone, and what will be kept for that has nothing to choose it by yet.
- **On a storage node nothing will go.** Whoever lets nodes delete has to say first what they keep.

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer. MSVC runs in CI.

- `Tests/EncodingTests/ChangeTests.cpp`: the known answer of such a creation, which differs from the one that does not
  say so in the one byte. A reader of the mode as it was before, a choice among three, refuses its bytes. Said by a
  merge object, a single-writer object, an object without a binding, a task's object, an audit log or a counter, it is
  refused when written and when read. `IsTaskObject` is false for one that says so.
- `Tests/RuntimeServiceCoreTests/ViewHandingTests.cpp`: an object for a value and one for large content say so.
  `Tests/BrokerCoreTests/AuditLogTests.cpp`: the audit trail's creation does not, and may not.
- `Tests/ObjectStoreCoreTests/DayCountTests.cpp`: a process that runs, time added up across starts, a service that is
  started again and again, a clock that is pushed ahead while the process runs and one that is ahead at a start, an
  empty clock battery, a clock that went back, time away within its bound, and a machine that slept.
  `RewriteTests.cpp` and `CrashTests.cpp`: the count goes into a store written anew, and a store at rest writes nothing.
