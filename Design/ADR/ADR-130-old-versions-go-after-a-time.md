# ADR-130 — Old versions go after a time

**Status:** in the code and **switched on by the owner on 2026-12-28**. Taken while carrying out package P49 of the
build plan, 2026-12-26. The owner decided the two numbers it starts from: old versions are kept for 90 days (D7), and
a version that was itself current for 90 days or longer stays (D12). The owner answered two questions on 2026-12-27,
both under *What this leaves open*: a household of two devices may drop, and a device asks the deciding device before it
drops. The design was reviewed for security before anything was built, and the code before the rule that lets a store give
a version up, `HistoryRule::isDroppingOn`, was turned on. It holds for every home device's store of every installation, and
no file and no command line turns it off. **A store counts from the day it first runs with the rule on**, so on a store
from before nothing goes for 90 days of its count, and a version whose days of writing its decider never noted, as before
2026-12-27, stays for good. It was tested beside the real broker on simulated machines, with short
days. It has not run for a real day, nor between real machines. For the second there is a
[run with short days](../Demonstrator.md#old-versions-with-short-days), whose store is a test program of its own with the
length of a day in its code. The product's store has no setting for it.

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

### A store notes what it knows of a version

**A version is in one of three states on a store**: here with its content, **given up here**, or **taken without
content** because another device gave it up. The states and what leads to them are store entry 16
(`Encoding::VersionNotesEntry`): for a version, the day it became the head, the day the count of its 90 days began,
that the count stopped, that it stood long (by this store's count, or on a device's word, which can be put out again),
the two states without content, and that the content is here again. With *given up* the entry names the chunks that go.
A version counts as without content only while a chunk it names is not here: the note alone does not say so, since the
chunks may have come from a device that kept them (`StoreIndex::LacksContent`).

- **The commit judge refuses what must never go** (`ObjectStoreCore/CommitJudge`), whoever writes the entry: a note on
  an object that does not say that each version is its whole value; a day that is not this store's count; giving up on
  any store that is not known to be a home device's, a head, below a head that is not whole here, a version that was
  never counted, whose count has not run for the period, that stood long, or of which the object's decider did not say
  that it did not stand long; the decider's word to itself that its own days do not bear out; and a chunk that is not here, is wanted for good, or is named by a manifest
  of any version that is kept. So the 90 days are held in two places, by whoever asks and by the judge.
- **A version taken without content may lack its chunks** where the commit says so first. That is the only new way for
  a home device to hold a change without its content.
- A store that is written anew ([ADR-114](ADR-114-the-store-is-written-anew.md)) takes the notes along.

### What stores say to each other

Sync has version 3 ([ADR-062](ADR-062-what-object-stores-say-to-each-other.md)), and a build reads it alone.

- **A statement of chains says where no content is vouched for**, in at most sixteen spans of each chain
  (`ChainStatement::withoutContent`). They cover versions *taken without content*. A cache device lets nothing go on the
  word of a home device for a version in such a span ([ADR-117](ADR-117-what-a-cache-device-keeps.md)).
- **A fetch of a chunk of a version given up is answered with *given up***, and with the object's one whole head
  (`ItemsFetched::givenUp`), so that the asker does not wait for it.
- **The asker takes nothing on that word.** The version it is told stands for the old one proves nothing: a store that
  lies can name any version. It **holds such a change back** and takes it in the same record as **the next version of
  the object that comes whole and is its value**: a write that counts for the object's order and follows the last change
  held back, with a note *without content* at the front. Any device of yours can send another write to the object,
  which moves no head, and that closes nothing. So the value on a device that was away
  goes from the version it had to a whole one, and a cut connection leaves it at one or the other. A change is taken
  alone only where it can't become the value: it does not count for the object's order and every head is whole here.
- ***Given up* for an object that keeps everything** ends the round with that store.
- **What is held back is bounded**, to 16,384 changes and 16 MiB for each other store (`HistoryRule`), and kept between
  rounds with it. Beyond the bound, what was held back last for **another** object is forgotten and read from its chain
  again later.
- **A read of content that was given up here** answers *not available offline* with the detail *not kept* (68), after
  the others were asked as for any item that is not here. **The runtime passes that detail on to the app** with its
  refusal (`RuntimeCore::FailContent`), so an app can tell content that no waiting brings back from this device from
  content that has not come yet. Nothing gives content up yet, so no app sees it.
- **A home device goes on asking for the content of a version it took without.** Another device may have kept it.
  At each look at what is kept (`ContentKeeping::LookForContent`), once the runtime has stated its tasks, the missing
  chunks of such versions are wanted like any single item (`ItemFetching`): asked of every device that can be reached,
  held against their names, and asked for once more after each round with a device. What this store gave up itself
  is not asked for, and a cache device asks for nothing of the kind.
  **256 chunks are asked for at once**, in the order of the versions' names. One that no device in reach could give makes
  way for the next until a round has ended again, so content that nobody kept does not stand in the way of content
  that somebody kept. Up to 65,536 such chunks are remembered; beyond that they stay wanted and the rest waits.
- **Once every chunk of such a version is here, the store notes that its content is here** (kind 9), in a record of
  its own that the store judges as its own writes. Until that is written the state is worked out from the chunks, so nothing depends on it.

### The broker says whether versions are admitted

A store never hears of a suspension, so it can't know whether what replaced a version stands. **It asks the broker**
(`StoreToBroker` 6, `JudgeVersions`): the object, a version, and the head the store sees. Nothing asks yet.

- **The broker judges every write from that version on** as it judges any change (`Authority::JudgeChange`), reading
  them from the store a page at a time (`BrokerCore/VersionJudging`). One that is held or refused, or a second head, is
  *not admitted*. Another head than the store named, a version that is not among the writes, something that can't be
  judged yet, or more writes than an order is judged over (65,536) is *not yet*.
- **A write of a device outside the deciding line is passed over**, as in an order
  ([ADR-077](ADR-077-who-decides-after-a-removal.md)): what follows it counts as following what it followed. So
  a write that any device of yours can make does not keep every version.
- **Yes is said only on a view that is fresh by the word of a device that signed none of those versions**, and is not
  this device. A stolen device signed what replaced the version, and is no witness for its own work. Where the log
  names no other device the view is fresh.
- **Nothing is admitted while the identity is contested**: nobody can suspend anything then. The answer names the judged
  log as it stands (below, *When a version goes*), so that a store can start its counts again after a contest or
  anything else it never saw.
- **The answer names the version that is the value now**: where an heir decides, the end of the order as the broker
  judges it, and else the head, only together with *admitted*. Under a suspension the write that nothing follows is
  not the value, so none is named then. A removed device's writes above its heir's start are no part
  of the order. They are held, so nothing more of such an object is admitted.
- **The answer carries the number of the broker's view**, which grows whenever the broker takes something it judges
  by. The writes are judged a page at a time, and a view that changed between the question and the answer is *not yet*.

### An heir's start

An heir goes on from as far as its store holds what the removed device made
([ADR-077](ADR-077-who-decides-after-a-removal.md)). A version without content is not held in that sense. **The store
answers with two places** (`HeldThroughRead`): the one before the first version without content, and the one it gets
to when such a version counts because a later version of the same object, on the same chain and not above the cut, is
whole here. With the second it gives those later versions, 64 at most. **The broker takes the second place only if it
admits each of them**, and the first otherwise: the store can't know what is admitted.

### Backups

A backup lists the changes and items a store holds, and never works out chunk names from a manifest. Asked whether it
holds a change whole (`ObjectStoreCore/BackupReading`), a store counts a version given up or taken without content as
complete where every head of its object is whole, and names it as one without content.

**The backup says which versions its device had no content of.** A stretch of a chain says of each item how it was held
(`Encoding::BackedAs`): *not held*, *held*, or *held without content*. The last is said only of a change, and only by
the store's own notes: given up or taken without content, a chunk of it not here, and every head of the object whole. A
chunk that is merely not there makes no version *held without content*: the version is *held*, and a restore finds that
something is missing. The stretch has its name from its bytes, the manifest names it, and the manifest is a link of its
device's chain. So who runs a node can't change the word. It stands in the place of a flag whose two values read as they
did, so the records' version stays.

**The word of the newest backup stands.** Every backup names its stretches anew. A version that was *held* in one and
went after it is *without content* in the next, and one whose content came back is *held* again. A restore reads a
device's newest manifest, and an earlier one that is given out in its place is *stale* by the checkpoint, as any (ADR-083).
A node deletes nothing, so what an earlier backup sent is there all the same and comes back whole; the word matters where
a node was emptied or replaced. A version may go while a backup is being made. Where that changes a stretch that was sent
already, the broker finds a name in the chain's end that it has no record for, and begins again after five minutes.

**A device that comes back from a backup takes the old versions the backup has no content of.** The broker answers the
new device's store in the lost device's place (ADR-083). Where the node does not have a chunk it was asked for, and the
backup says that its device held the version without content, the answer names the version as *not in the backup* (`ItemsFetched::notInBackup`, since version 5 of the messages). The
store takes that at its word only where its own rule lets old versions go (`HistoryRule::isDroppingOn`): while no device
drops anything, a chunk that is not there was lost or is withheld, and the backup is not whole. Where the rule is on,
the store does what it does with *given up*: of an object whose versions are each its whole value, the version waits
for a later one that comes whole, and is taken in one record with it. Of any other object, and where no later version
comes whole, the chunk is missing as before, and the backup is not whole.

**For the verdict each stretch is held against its own word.** It counts as held only if every version that the store
names as without content is one of which that same stretch says so. Where two lost devices' backups differ, the store may
have taken a version on the word of one: the other, which says *held*, is then not whole, and the restore is incomplete.
The names are kept up to 65,536 over all backups while the store asks for items. Of what is beyond that the chunks are
missing, which errs to incomplete.

**The person is told how many.** The broker counts the versions that the store names and the backup says so of, each once
however many backups name it, keeps the number with the verdict and shows it (`RecoveryState::withoutContentCount`), also
where the backup is verified. At 65,536 it says *or more*. The words say that the lost device had no content of them, and that
its backup says so.

### When a version goes

`ObjectStoreCore/VersionAging` looks at the versions at most once a minute, and only when something was stored since
its last look. The store's own count of days is such a write, so a store that takes nothing else still looks.

A look reads each write of each object once, from the last one down with the earliest day a later one became the
value. Measured on Linux, g++ 13 with `-O2`, one core of a 2.6 GHz Xeon: with one object of 10,000 versions a look
takes 0.9 ms with dropping off and 2.4 ms with it on, the question 1.9 ms, its answer 5.9 ms, and an answer to
another device that carries one change of it 1.7 to 6.7 ms. With 10,000 objects of two versions a look takes 11 ms
with dropping off and 43 ms with it on. Not measured with MSVC or on ARM64.

**A home device notes the day it took a version as its object's value**, whether its own dropping is on or off, for
objects that say yes and for one head only: two heads count for neither. A version whose successor was noted 90 days
or more after it has stood long, and stays for good. So does the head a store finds when it first looks at an object:
nobody saw there how long it stood before.

**A count begins with the broker's yes.** For each object the store asks about its oldest version that may go, at most
16 objects after one look, in turn. A yes begins the count of every version from that one up to the head. A no stops
them, and so does a second head or a head that is not whole. *Not yet* changes nothing, and neither does a yes that
names no log: the broker always names one. While a count runs the object
is asked about again every 7 days and once in each life of the store: what the broker judges a version by is more than
its key log.

**The broker names the judged log as it stands** with every answer: the hash, under `HashKind::IdentityTurn`, of every
event that cannot be left out with its standing, and of whether the identity is contested. A lift, accepted held work,
a removal and a switch each give another name. A store that is given another name than it noted starts every count
again and drops nothing on that answer. So a version that was held and counts again is never dropped on a count from
before. The name is compared and nothing is looked up by it.

**A version goes when its count has run 90 days and the broker says yes once more.** The store compares its receipt
with the one it asked at and writes the entry in the same turn, with nothing awaited between: an answer that is older
than anything the store took is thrown away. It is then asked again at once, a single time until the next look. The
question alone makes that needed: it wakes a broker that nothing else woke for a minute, and that broker keeps its time
floor in the store before it answers. Without the second question a quiet device threw every answer away and dropped
nothing, which the first run with short days on Windows showed. Then all of this holds:

- the object has one head, which is whole here, durable, and was read back from the byte store in this life;
- nothing of the object was read or written in the last minute, and no chunk of the version was stored again in this
  life, but for one that the head names as well;
- the deciding device has said that the version did not stand long there, to itself as to any other device (below);
- the store knows its device, and the key event that added it says that it is a home device;
- nothing keeps the version for good (`VersionAging::StayingForGood`, the one place for it): it did not stand long here,
  no device's word that it stood long there stands or waits, and how long it stood is worked out;
- the store is not being written anew. The copy is checked against the store item by item and holds that a home
  device's store drops none, so a drop during a copy would end it as *not the same*;
- a chunk goes only if no manifest of a version that is kept names it, in any object.

The entry names the versions and the chunks, so that reading the store again never works out another set. An entry
holds 4,096 chunks. Of the versions that are due, as many go, oldest first, as it has room for, and the rest at a
later answer.

**A version given up that is the value again** comes back: where the broker names it as the value, or a version below
it, it is noted as without content and asked of the other devices as one taken without content is. That does not
depend on the switch: a store that dropped and has dropping off now asks all the same.

### A device says which versions stood long on it

A device that is added, or was away, sees a version as the value for less time than the device that wrote it. So sync
version 3 has the answering device say it. An answer with changes names the versions those changes came after that
stood long on it, and an answer with items names those of the changes asked about. It speaks from its own count only,
of what two days work out: the day it noted the version as the value and the day it noted a later one, or today where
the later one has no day yet. It never passes on another device's word, and it says nothing of the head it found when
it first looked at an object, which it keeps itself.

The asker checks the answer: each version named is one that answer could speak of, or nothing of the answer is taken.
It checks who speaks: the device the broker carried the question to, which the key events here name as a home device,
and which no event here suspends or removes. It then notes the word under that device, once the version's change is
stored. Of one device's words for an object the 16 latest stand, and no word puts out another device's: one device
keeps at most 16 versions of an object on every other, and an object at most 16 times the home devices of the log. A
word that stands stays when its device is removed later.

### A device asks the deciding device before it drops

A word that a version stood long does not pass through a third device: a device that took the change from a storage
node or from a device that did not count the days hears nothing, and would go by its own shorter count. The owner
decided on 2026-12-27 that a device then asks. So a version goes only after the device that the object's creation names
as its decider said that it did not stand long, and without contact to it nothing of the object goes elsewhere.

**The decider goes by its own answer.** It notes the same word for itself, of the same versions and by the same function
(`StoodOnDecider`), and the commit judge works that function out again before it takes the note. With its count alone it
would drop what it calls *not known* to every other device: after it came back from a backup, versions that stood for years
on the store it lost, of which it may hold the only copy.

- **The question** is sync version 4's sixth: an object and up to 1,024 of its versions. The answer has one of *not
  known*, *stood long* and *did not stand long* for each, in their order. An answer of another length is not taken.
- **The decider answers only by days on which it wrote a version itself.** When a store takes a write from its own
  device's broker it notes that day (`VersionAging::NoteWritten`, note *written here*), in a store's first hour with
  the first day it keeps, if that is day 0. It tries once: a day noted late makes a version look as if it stood
  shorter, so a write that the store had no room to note stays without a day. *Did not stand long* is said of a version that this device signed, that is no head, that it
  does not keep for having stood long, and that lies between two such days less than the period apart: its own day,
  or that of the nearest write before it, and the earliest day of a write after it, all of them this device's own and
  signed in that order by its chain. A day that a look noted is not such a day, and neither is the day a write came
  by sync, which is later than the day it was written, also for this device's own writes where it came back from a
  backup. *Stood long* is said of what it keeps for that. Everything else is *not known*. It answers only for an
  object it shares with the asker.
- **Who is asked and whose answer counts.** A home device by the key events here that no event suspends or removes,
  and only if it is the creation's decider. No heir answers: the store can't know the heir without the broker.
- **What the asker keeps** is a note *not long by the decider's word* for each such version, which the commit judge
  takes only for the creation's decider and for a version that is no head. It never
  wins over this store's own count, a word that a version stood long, or days that are not worked out. For *stood
  long* and *not known* nothing is noted: the version stays.
- **The word stands until the identity turns.** The entry that names another turn clears it with the counts, since
  the decider may be suspended or removed by then.
- **When.** After a look, for versions whose count has begun, one question at a time for a device, from behind the
  last version it answered for. Once it has answered for all of an object's, they are asked about again after 7 days.

## What was not done

- **A list of types whose old versions go.** Nothing registers an app's types.
- **A field behind the creation that is there only when it says yes.** A creation is inside other records, where a field
  that may be missing has no place. The mode's number has, and an older build refuses it by a check it already makes.
- **A new version of the change's encoding.** Then every build would have to read two, for one bit.
- **Time from a peer, or from a signed change.** A peer that was taken over could push it, and a change carries none.
- **A period that the owner sets while it runs.** The number is in one place and easy to change in a build.

## What this leaves open

- **With two devices, the other one vouches for its own versions.** Where the log names two devices and the other one
  signed the versions, it counts as the witness all the same, as it does for a call. With the strict answer nothing
  that the other device decides would ever go in a household of two. The owner decided on 2026-12-27 that a household
  of two may drop: one stolen device can then get old versions dropped by itself. It is one line in
  `VersionJudging::IsViewFreshFor`.
- **Without the deciding device nothing goes on the others.** A decider that is seldom there delays every drop. With
  a decider that is removed or suspended, or that has an heir, nothing of the object goes any more on any device that
  is not the creation's decider.
- **What a decider wrote before its store began stays everywhere.** A decider that came back from a backup, or whose
  store is new, has no day of its own for its earlier writes, answers *not known*, and they stay on every device, its own
  too. So does all that was replaced before a build noted days (2026-12-27), and a write that a store had no room to note.
- **A lost device in other hands can sign a backup that calls versions *without content* that it did hold.** It can leave
  them out of its backup as well (ADR-083). Where another device's backup says *held*, the verdict shows it.
- **A version that goes between the reading of its chain and that of its items is *held* in that backup, and its content
  is not sent.** An earlier backup sent it, unless the node is new: then a restore from this one backup is incomplete, and
  the next, an hour later, has the right word.
- **A household that let more than 65,536 old versions go always comes back incomplete.** So many names a restore keeps,
  over all its backups, while the store asks for items. The versions beyond them are missing by the verdict, though they
  went as they should.
- **A drop writes stretches of the backup anew**, about 40 KB for each 1,024 links that hold a version that went. A node
  never deletes the earlier ones.
- **A device that came back with a build from before the number was kept does not start with this one**: the note of its
  recovery got a field, and there is no release yet.
- **A day noted late makes a version look shorter than it stood.** Where the process ended between a write and its
  note, the day is that of the nearest write before it. Days on which the machine was off beyond the credit of 7 are
  not counted at all. A write that the broker commits again after a crash gets the day of the second commit. For a
  version that stood long all of that errs to dropping on the others, against D12.
- **After another turn of the identity some versions wait up to 7 days** before the deciding device is asked about them
  again: those before the place it was last asked through.
- **An object that no single device decides never drops.** The broker says yes only for those today.
- **A busy store may keep no answer.** An answer is thrown away when the store took anything since it asked, and so is the
  answer to the second question. A store that takes writes without a pause for months drops nothing. That errs to keeping.
- **One old version that is refused for good keeps every later one.** The question starts at the oldest version that
  may go, and a no stops every count of the object. A device that was once valid and wrote one version that never
  counts switches the dropping off for that object. No content is lost by it.
- **Whoever gets a key event taken puts the dropping off.** Every event that stays in the log gives it another name,
  also one that is not authorized, and each restarts every count: one event in 90 days is enough. That takes a device
  that can show this device's broker an event with signatures that hold. No content is lost by it.
- **A version stays on a device that wrote it while a chunk it names was stored again there**, until that device's
  object store starts again. A chunk that the current version names as well does not count for that, since it stays
  whatever goes: so large content of one length, which has the same layout chunk in every version, does go. No content
  is lost by it.
- **Nothing goes before the runtime has stated its tasks**, because the store reads nothing back until then. It states
  none before the household has a workspace, which its first task makes. And nothing goes in the first days of a
  store's count.
- **A word can be lost.** Words wait in memory for their version's change, 256 for a device. A store that ends before
  the change is stored hears the word again with the change, but one that already took the change from elsewhere does
  not. A peer that speaks sync version 2 says nothing, and is not synced with at all.
- **The first head a store sees stays for good on it.** That is one version for each object on that device, kept
  although it may have been current for a minute. The device says nothing of it to the others.
- **A version of more than 4,096 chunks stays.** One entry gives up a version with all its chunks, and holds no more.
  Such a version is not asked about. That is large content ([ADR-126](ADR-126-large-content-from-an-app.md)), which would
  gain most.
- **A version that was replaced before a device began to note days has none**, and goes by its count, however long
  it stood.
- **A device whose suspension was lifted says nothing here until this store starts again**, so a version that stood
  long on it can go here meanwhile.
- **A word that waits is lost when the store ends.**
- **A version that was a head beside a second head has no day**, and counts as never having been current.
- **One object can have a version without content as its value for a while.** Where a device was away for more
  versions of one object in a row than are held back, they are taken as they are, so that it gets to the newest at all.
  Until that one has come the object reads *not available offline*. A store that lies can't make such versions up.
- **A crash between two records** of more than 512 held-back changes leaves the same, until the next round.
- **An object made before this, or by the fixture tool, keeps everything.** Nothing changes a creation afterwards. The
  tool's code can make one that says yes (`FixtureInput::isCentralWhole`), and only a test asks it to.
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
- `Tests/ObjectStoreCoreTests/CommitJudgeTests.cpp`, `VersionNotesTests`: each refusal above, the chunks a version
  takes with it, the count that starts over when the identity turns, and a store written anew.
- `Tests/SyncTests/SyncMessageTests.cpp` and the samples: version 2, the spans and *given up*, and the versions next
  to it refused.
- `Tests/ObjectStoreCoreTests/SyncTrustTests.cpp`, `VersionsWithoutContentTests`: a device that was away takes four
  versions without content in one step with the newest, and at every moment its value is whole; with no whole version
  the old value stays; the version a store names is no reason to take one; one more than the bound still arrives;
  three objects do not pass the bound together; a write that does not count for the order closes nothing; what was
  held back and came whole from a third device is not noted; content that a third device kept is fetched and noted
  as here, also after a start; content that nobody kept does not stand in the way of content that somebody kept; *given up* for an object that keeps everything is refused; a backup
  counts those versions as complete.
- The same class, for a backup: old versions it lacks are taken with a later one that is whole, and named once each; a
  value it lacks is missing, and so is anything of an object that keeps everything, and any old version while nothing is
  dropped.
- `Tests/BrokerCoreTests/BackupTests.cpp`: which versions the broker names as not in the backup, and the number in the
  verdict and in what is kept; a version without content that the backup calls held makes the restore incomplete, also
  where nothing was asked of the node; of two backups the word of the later one stands, both ways round, and the earlier
  one given out as the last is stale; a stretch that changed while the store was read is in no manifest.
  `SyncTrustTests.cpp`: a store that lost a chunk, of an old version or of the value, says *held*.
  `Tests/EncodingTests/EveryRecordTests.cpp`: bytes from when there was a flag read as they did. `Tests/ViewsTests/WorkspaceViewTests.cpp`: what the person reads.
- `Tests/SystemTests/RecoveryTests.cpp`: a center that let the ledger's old versions go makes its backup and is lost. The
  new device has the whole history and the value, the backup is verified, and the number is right. The test writes the
  record that says the versions went. The same backup is incomplete where dropping is off, and one whose center lost the
  same chunks and noted nothing is incomplete also where it is on.
- `Tests/BrokerCoreTests/HeirTests.cpp`: the heir starts beyond versions without content only where the broker admits
  the later version the store names. `SyncTrustTests.cpp`: the two places a store gives.
- `Tests/BrokerCoreTests/VersionJudgingTests.cpp`: yes only once a device that signed none of the versions was heard
  from; another head or an unknown version; two heads; a write from outside the line; a version above a suspension's
  cut; a contested identity; an heir that has written nothing and one that has; the view's number; a view that moves while the writes are read. The stand-in store gives two writes a page, so each of these reads several. **Not tested:** a
  household of two, and an object with more writes than are judged.
- `Tests/RuntimeServiceCoreTests/ContentCallTests.cpp`: an app is told *not kept* where the store says so, and not
  where a chunk is only missing.
- `Tests/ObjectStoreCoreTests/VersionAgingTests.cpp`, the class by itself on a store with days that the test sets:
  the day of a head, a version that stood for the period, the first head, a second head; the count from the first yes,
  a no, *not yet*, an answer older than the store, another name of the log; once for an object and 16 after a look;
  again after 7 days and in a new life; a version that goes on the second yes with the head read back, and nothing
  that goes on a no, on another name, for an object used lately, or of a chunk that a kept version names; a version
  given up that is the value again; a version that goes although the broker writes something at each question, which was
  seen to fail without the second question; a word that keeps a version, one that waits for its version, the 16 latest of one
  device and none of another put out; what a device says with the change that ended a version, and that it says nothing of the
  first head; a yes that names no log; a drop cut to what one entry holds, and a version of more chunks than that,
  which is not asked about; a version given up that is asked for again with dropping off; a device that does not
  decide, on which a version goes only on the decider's *did not stand long*, and not on an answer that is another
  device's, not whole, *stood long* or *not known*; the decider asked again after 7 days; a turn that clears its word;
  what the decider answers by the days it wrote versions on, between two such days, of a version it keeps, of the
  versions a decider that came back found, and where the store is not the decider's or does not know whose it is;
  the day noted when this device writes; nothing asked while
  dropping is off; nothing given up while the store is written anew, and a drop forced then ends the copy as *not the
  same*. That test was seen to fail without the guard.
- `Tests/ObjectStoreCoreTests/VersionDroppingTests.cpp`, whole stores on simulated machines, a period of two days and
  a day of ten minutes: an old version goes on two devices and the value stays; a store left alone after a start
  still lets versions go, which was seen to fail while the count of days was kept after the look; a version that
  stood long on its writer stays on a device that saw it for no time; a home device's word is taken, under its own
  name, and a cache device's is not; an answer that speaks of a version it could not speak of is not taken; three
  stores that are written anew whenever they grew by a tenth, with a machine going down in every quarter of a day for
  six days, end whole, with the value there and old versions gone; a device that does not reach the deciding device
  for longer than the period keeps every version, and lets the short ones go once it has its answer. `CommitJudgeTests`
  hold what the judge asks of the two new notes. A suspended device's word is not taken
  either. `VersionAgingTests`: of more than 256 words that wait for a device the oldest goes. **Not tested:** a real day.
- `Tests/SystemTests/OldVersionTests.cpp`: two whole installations with the real brokers, and an app that writes the
  versions. Both devices let go what was replaced and nothing else, the app reads and writes the value afterwards, and
  both start again. A device apart from the deciding one keeps everything, and a version that stood long stays on both.
- `Tests/BrokerCoreTests/VersionJudgingTests.cpp` also: the log has another name after a suspension, a lift and
  accepted held work, the same after a start and in whatever order its events came, and an event that can be left out
  is not in it.
- `Tests/SyncTests/SyncMessageTests.cpp` also: version 3, the two lists, their order and bounds, version 2 refused.
- `Tests/ObjectStoreCoreTests/ItemFetchingTests.cpp`: a chunk makes way only once no device in reach may still give
  it. **Not tested:** asking for content where more than 65,536 chunks came to nothing.
