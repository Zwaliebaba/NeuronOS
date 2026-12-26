# ADR-146 — Who reaches the chip and the security keys

**Status:** proposed for package P36, 2026-12-24, second version. **Not yet reviewed by the owner.** An attack review
did not pass the first text and passed this one as a design ([What the review changed](#what-the-review-changed)).
`SecurityKey`, its start by the launcher and the broker's half are built: it makes a root key and signs with one, when the
runtime asks ([What the broker asks for](#what-the-broker-asks-for)). The runtime's half is built too
(`RuntimeServiceCore/BrokerRootKeys.h`): where no stand-in is handed to it, the pages that take a root key ask the broker.
Nothing takes a secret from a security key: the locks have no room for its ID so far. `Chip` isn't built. The code gets reviews of its own. What was measured, and what was only read, is
under [What was tried](#what-was-tried).

## Context

The identity broker holds the device's keys and is confined as tightly as any service: no file, no socket, no part of
Windows beyond its channels ([Platform.md](../Platform.md#confinement)). It is also the process that reads what
other devices send, once it has checked who sent it. Two kinds of key hardware now have to be reached, and trials
showed that the broker can reach neither as it is:

- **The chip**, for the device's own keys ([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)). Windows's key store
  refuses a confined process until it is given two capabilities and a folder that it can write.
- **A security key** ([ADR-145](ADR-145-reaching-a-security-key-through-windows.md)). Windows refuses every process in
  an AppContainer, whatever it is given.

They differ in how they are used. The chip signs for every change the device makes, all day. A security key is asked a
few times a year, with the person sitting there.

## Decision

**Each gets a process of its own, and the broker stays as confined as it is.**

| Process | Runs | Confined | Channels, beside the launcher's | Holds |
|---|---|---|---|---|
| **`Chip`** | As long as the broker | Yes, with two capabilities and its own folder more than the others | The broker | Nothing between two asks |
| **`SecurityKey`** | For one ask | **Not in an AppContainer.** With what else a process can give up | The broker | A secret on its way through, and nothing after its answer |

A machine without a chip has no `Chip`. Only an installation that a person sits at ever starts a `SecurityKey`
(`--screen on`), and only while its `Screen` runs.

### The chip's process

- **It is granted the key store** (`ProcessGrants::keyStore`), and no other process is. On Windows that is the
  capabilities `lpacCryptoServices` and `registryRead`, and the folder of its AppContainer's profile, where Windows
  keeps such a process's keys. The profile's registry key stays closed.
- **It answers five asks, each of one fixed size:** make a key of a named use with an authorization, sign 32 bytes,
  agree a secret with a point, delete a key, and say how the chip stands. A key is named by 16 bytes that the broker
  drew. Whatever else arrives ends the process.
- **It carries out ADR-105's checks**: the named provider, that it says hardware, that the key can't be exported. A
  use is fixed when the key is made, so a key for signing never agrees a secret and the other way round.
- **A key's use says whether it has an authorization**, and stands in the key's name in the key store. There are five
  uses: the device's signing key, its unwrapping key and the lock key of a PIN have one; the standing key and the lock
  key of a device that unlocks itself have none (ADR-144). An ask to make or to use one of the first three without an
  authorization is refused before the chip is asked, and so is one of the last two with one. So a mistake in the
  broker can't make a device key that works for anybody, and doesn't cost one of the chip's tries.
- **It keeps no authorization.** The broker sends it with each ask ([ADR-144](ADR-144-unlocking-a-device.md)), and the
  process wipes it before it answers. An agreed secret is wiped likewise. Its memory gets the same two duties as the
  broker's: locked in memory, left out of dumps.
- **It ends when the device locks, and starts again with the broker.** A locked device needs it too: the standing key
  signs for its sessions. No process of NeuronCore holds an authorization then, and neither does a channel between
  two.
- **Of NeuronCore's processes, only the broker and `Chip` ever see an authorization.** It is never in a message to the
  launcher or the runtime. The PIN itself comes through the `Screen` and the runtime, as ADR-144 has it. **Windows
  sees it too**: its key service is a process of its own, and when that wipes what it was given is not known. `Chip`
  closes a key after each use, so that nothing stays open by intent.
- **`Chip` never sees the secret that opens the PIN's lock.** The lock's secret is what the lock key agrees with a
  point that the lock holds. If `Chip` saw it, a `Chip` that was taken over could write it into its folder, and a copy
  of the disk would then open without the chip and without the PIN, also after a new PIN. So the broker *blinds* the
  point: it multiplies it by a random number, has `Chip` agree with the result, and multiplies what comes back by the
  number's inverse. The x that the chip gives is enough for that, because the sign doesn't change the x of the result.
  `Chip` is never given the lock's own point, at the making of the lock neither: there the broker knows the point's
  number, and computes the secret from the lock key's public key. Blinding is how RFC 9497 hides an input from the
  server that evaluates it. **This use of it is ours, and the independent expert has to read it.** It takes
  multiplying any point of P-256 in constant time, which `Crypto/P256Agreement.h` does. The random number is from 1
  to the group's order less 1, new for each ask, and wiped, and its inverse too is worked out in constant time. An x
  that is on no point of the curve is refused. The number of the lock's point is wiped as soon as the lock is made.
- **Its profile is never made anew once a key may be in it.** Windows keeps the keys there, and a trial showed that
  they go with it. The port makes a profile anew today when it finds one that it hasn't closed. For this program it
  makes the profile, closes it, writes that through to the disk, and then notes in the installation's own folder that
  it is done, with the container's name. `Chip` starts only after the note. Without the note, and with no file in the
  profile's folder, no key was ever made: a power cut came between, and the port begins again. If there is a file, the
  note was lost, as when the installation's folder was put back from an older copy, and nothing is made anew. With the
  note, a profile that is open or gone is an error, and never repaired unseen: the lock page says that the chip's keys
  are lost (ADR-144), and starting over with new keys is the person's choice.
- **The folder's rights are set once, before the note.** Afterwards they are only checked, on a handle that follows no
  link. The launcher isn't confined and `Chip` can write there, so setting them by path at each start, as the port
  does for the others, would let `Chip` leave a link and have the launcher change rights somewhere else. Nothing is
  ever loaded or started from that folder.
- **It isn't replaced alone.** When it ends by itself, everything is started again, as when the broker ends
  ([ADR-057](ADR-057-what-is-started-again.md)). The device is then locked.

### The security key's process

**It starts for one ask and ends with it.** The broker asks the launcher for one (`AskSecurityKeyProcess`, 11 bytes
with a number, as the runtime asks for an instance), and gets the channel to it. The launcher refuses while one runs,
while no `Screen` runs, and after the sixth in a minute or the fortieth in an hour, and says which of these it was. It
ends a broker that asks for an instance, and a runtime that asks for this. After an ask that was cancelled or
ran out, which the exit status says, it waits before the next, 5 seconds at first and twice as long each time, up to
five minutes, until one is answered. An honest first setup with two security keys takes about twenty asks: six
credentials, eight secrets for the locks, and the trial and signing at the end. It ends the process when the `Screen`
ends.

**It reads one record from the broker, always of one size.** That is one message of its channel, 2,118 bytes, and its
answer is one message of 1,391 (`Encoding/SecurityKeyRecords.h`). There is no call around them, so this process has no
reader of calls. The answer may hold a secret: both ends wipe their bytes, and the port wipes its copies of every
message, once it is written, lost or handled. **What Windows keeps in the pipe's own buffer is out of our reach**, here
and for `Chip`'s agreed secret. There are three asks:

| Ask | The broker gives | It gives back |
|---|---|---|
| **Make a credential** | The use, 32 random bytes as the number of its owner, new each time, and the IDs of those that exist under that name, at most 8 of 255 bytes | What the security key said, unread |
| **Sign** | The hash to sign, whether the PIN is required, and the IDs of the credentials that may, or none ([Without an ID](#signing-without-an-id)) | The same |
| **Give a secret** | The use, the salt, 32 fresh random bytes, and the IDs. ADR-136 and ADR-144 each say how their salt is made, under labels that differ | The secret, and the same |

- **Each use has a name and a credential of its own.** A root key is one security key with three: one that signs, one
  that gives the recovery key's secret, and one that gives the secret for unlocking a device. `SecurityKey` picks the
  name from the ask. Otherwise a broker that was taken over could wait until you remove a device, and ask for the
  recovery secret in place of the signature: the touch, the PIN and the window would be the ones you expect. Now the
  window belongs to another name. Whether Windows shows that name is to be tried. It costs up to two more touches when
  a root key is made, and it has to be decided now, because a credential's name can't be changed. **Nothing in the
  answers shows that the three are on one security key**, so only one is plugged in while they are made, and all three
  are used once afterwards with the other key out.
- **The three names are constants in this program**, no ask carries one, and none is a name that a web site can have.
  So no broker, taken over or not, can use this process to have a person sign in to a web site.
  They are `signing.neuroncore.invalid`, `recovery.neuroncore.invalid` and `unlocking.neuroncore.invalid`
  (`Crypto/SecurityKeyQuestion.h`): RFC 6761 keeps `invalid` from ever being a name on the network, and Windows opened
  its window for such a name in the trials. A credential is bound to its name, so they never change after the first real
  key. The broker writes each text itself to check an answer, so the text isn't sent between the two.
- **Asked for a secret, it makes a challenge that is no hash**: a fixed text that says so, the salt and the fresh
  bytes. It is longer than a hash, and the check of ADR-104 takes no other length. A signature that comes with a
  secret can therefore never be one on an event, and that no longer rests on the broker. It replaces the hash that
  ADR-145 had for this. The signature shows that a key answered this ask, with the PIN. **It doesn't show that the
  secret is right**: WebAuthn signs no secret. Asked for a signature, the process never asks for a secret.
- **What is asked for at making is fixed**: ES256, the PIN, no attestation. For the two that give a secret, the secret is
  switched on (it can't be added later) and they are not discoverable. The one that signs is discoverable and can give no
  secret ([below](#signing-without-an-id)). The credentials that exist under the same name are excluded, so that one security key
  can't become both root keys. An ID over 255 bytes is refused then, because it could never be asked for again.
- **It writes the client data itself**, from a fixed text and the hash.
- **It doesn't read what the security key said.** A USB stick can say what it likes, and this is the last place to
  parse it. It checks each size against a bound and passes the bytes on. The strict readers of ADR-103, for DER and
  COSE, run in the broker, and not in the port as ADR-103 and ADR-104 have it. The one thing it looks at is which way
  the answer came, which Windows says (ADR-145): anything but USB or NFC is refused.
- **Windows's window belongs to the `Screen`'s.** The launcher gives the process the number of the `Screen` process,
  and it looks up that process's window itself. The launcher holds a handle on the `Screen` meanwhile, so that Windows
  can't give the number to another process. No window's number passes through a confined process.
- **It gives up what it can.** Its token has no privileges and no administrator, at medium integrity, and what it makes
  is the person's. It may not
  create a process or make code at run time, and Windows loads no input methods or global hooks into it. Its job ends
  it and keeps it from the clipboard. It inherits its channel and nothing else. **This is against accidents and simple
  faults, and is no confinement**: it doesn't stop a program of the account from injecting a library, nor this process
  from having Windows start another one for it, through a scheduled task or COM.
- **It guards the secret as far as Windows lets it.** What the key said is kept in memory that is locked and left out of
  Windows's error reports. The record it goes into and the port's copy of that are ordinary memory, for the moment it
  takes to send them. An ordinary fault in the process is not reported at all. **One that ends it at once is**, such as an
  abort or a damaged heap, and the process asks for that report to leave out the heap, where the copies are. All three are wiped, and so is what Windows handed
  over, before Windows frees it. What Windows itself copied on the way is out of our reach.
- **Its end says whether a key answered**: 0 if one did or said that it holds a credential already, and anything else if
  not. That is all the launcher learns.
- **It cancels two minutes after its start, or when the broker's channel closes, waits a second for Windows's answer, and
  ends.** When it was killed without cancelling, Windows's window was gone within half a second.

### Signing without an ID

A security key signs only for a credential that it is shown the ID of, unless that credential is *discoverable*: then the
key keeps it, and needs only the name. **After every device is lost, nobody has the ID.** It stands in the backup, and the
backup is given out only on a permission that a root key signs. So the first text of this ADR, with no credential
discoverable, had no way back at all. Two were weighed: the node hands out the IDs, or the credential that signs is
discoverable. With the first, the last way in rests on a record that a node can lose or falsify. So:

- **The credential that signs is discoverable. The two that give a secret are not.** Their IDs stand in the locks, which
  are read once the permission is given.
- **The key itself keeps the PIN's rule.** The credential is made with the extension `credProtect` at level 2, and making
  fails where the key doesn't have it. Without an ID it then answers only after the PIN, and with the ID on a touch, as
  approvals need ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)). Level 3 would ask for the PIN at every approval.
  The broker reads in the authenticator data that level 2 was taken, and refuses the credential otherwise.
- **The two that give a secret are never used without the PIN.** Their IDs are readable, and CTAP before 2.1 left open
  whether a key gives another secret after its PIN than on a touch. Somebody with the machine and the key would ask
  the key itself, and no check in the broker is in their way. So these two are made with `credProtect` at level 3, and
  making fails where the key doesn't have it. The broker reads in the authenticator data that level 3 was taken and that
  the key gives secrets, as CTAP spells the two, and refuses the credential otherwise. A root key is then not made, and
  the entry of the credential that signs may be left on the key. No root key from before this exists outside tests.
  **A limit:** the level is what the answer says, and nothing signs it. A `SecurityKey` process that was taken over
  while the key was made could ask for a lower level and report this one, and no later answer shows it. So the level
  holds against whoever finds the key, and not against a process or a key that was hostile at the making.
  **Read, and not measured:** that Windows passes level 3 for such a credential together with the secret's extension,
  and that a real key spells its answer so.
- **`SecurityKey` refuses an ask without an ID** unless it is for a signature and requires the PIN. The broker sends one
  whenever it doesn't know the ID: while it comes back from a total loss, for the other root key afterwards, and at a home
  device that was added later. Where it knows which root key it wants, it takes that one's signature alone.
- **Before it makes a root key, it knows the IDs of all that stand**, so that no security key becomes two root keys. One
  that it doesn't know it asks for in this way first, or the page says that it can't tell. It never leaves one out unsaid.
- **Which root key answered is found by trying.** A security key gives no public key with a signature, and the
  signature beside the permission names the root key it was made with. The node therefore gives the public halves of the
  identity's root keys, those that stand as it judges its log, with the identity's name ([ADR-131](ADR-131-introducing-a-storage-node.md), step 4), and the broker takes the one that the
  signature fits. Nothing rests on the node's word: a false public key fits no signature, and the log that is read
  afterwards is judged as before. With two nodes, what both gave is tried. If none fits, the page says that this security
  key is not one of this identity's root keys now, before anything is sent, and lets the person choose again. So it says of
  one that was removed, and of one that replaced another after the last backup: the node would refuse their permission
  by the same log.
- **The ID that comes with the answer is kept** once the signature held for a root key of the judged log, and not before.
  The owner's number that comes with it is neither kept nor passed on.

**What it costs:**

- **A thief with the security key and its PIN can sign on any machine.** Before, they also needed an ID, from a device or
  a backup. Coming back needs exactly this, and the design says that a root key brings everything back.
- **The credential takes a place on the key, and can be deleted there by itself**, with the PIN, in a program that manages
  passkeys. Then that root key is lost. So its title says what it is and not to delete it, and the manual says it too.
- **One that was made and never used stays on the key**, and so does one that was refused after its making. The page then says
  that an entry of today may be deleted. And Windows may then offer a list. The title has the day of the
  making, which `SecurityKey` writes itself. A key that is full is an error of its own, in plain words.

### What the broker does with the answers

- **It reads what the security key said**: the authenticator data, one exact form of a P-256 key, and strict DER of
  bounded length. It is no reader for CBOR in general. It copies nothing before a size is checked.
- **It takes an answer only for a credential that it asked for**, or without an ID for a root key that it was given, and checks the name's hash and the flags for touch
  and PIN itself.
- **When a lock is made, it asks for the secret twice** and compares. That finds a faulty key. A hostile one gives the
  same wrong secret twice, and nothing here finds that.
- **It checks each signature of `Chip`** against its certificate before it is used.
- **Whether a device's keys are in a chip is written down when they are made.** A chip that is missing later is an
  error, and never a change to software keys.

### What the broker asks for

The runtime asks at desk 9 of the owner's door (`Encoding/RootKeyDesk.h`), and never with a hash. It gives a number that it
draws, and asks with that number how it goes. One ask is under way at a time: a new number ends the last one, and the same
number again changes nothing, so an answer that got lost costs no touch.

In the runtime that is `BrokerRootKeys`. Its number is the monotonic clock's time when it begins, or one more than its last
number where the clock stood still: a runtime that starts again begins above whatever the one before it used, so what that
one left under way is ended and never taken for the new ask. It asks again every quarter of a second while a touch is
waited for. A desk that is busy or silent is asked the same again under the same number, twenty times in a row at most,
and then it is given up and the desk is told so. The runtime takes from the answers a key group or the bytes of a
signature, and both are judged where they are handed in. It never gets a secret of a security key or a credential's ID, and
it gives none for the locks of the recovery key.

- **It signs only what it prepared itself.** The runtime sends the whole record and the root key's name. The broker
  remembers the 64 latest that it prepared, by the hash that is signed, the kind and the root key, in memory alone. Any other
  record is refused before a window opens, and one that was forgotten is prepared again.
- **A root key is made in six touches, all with the PIN**: the three credentials, and then each is used once on something
  fresh, with the other key out. Before them comes one ask for every root key that stands and whose ID isn't known here. A person
  who doesn't have that key may go on without it, and is told that nobody can say then whether the new key is that one.
- **The broker prepares the event that adds a root key only for one that it made itself** and that is in no log so far. A public key on
  a page looks no different when it is somebody else's. Only an installation of fixture keys takes others.
- **It adds no root key whose algorithm the log doesn't accept, and makes none where no list ever had it.** A key event counts whatever its root key signs
  with. An approval and a permission to read a backup don't. So such a root key would work until the day that it is
  needed most. **The first event of an identity therefore accepts number 4**, `SecurityKeyP256` (ADR-104), from the start.
- **The IDs are kept before anybody is told of the new key**, as the broker's kept value 17. It holds the three credentials
  of each root key, and at most four keys that no log names. A store that doesn't keep them means that no key was made. Of a
  value that is lost, the first ID comes back at the next signature, which then takes the PIN. The two that give secrets don't:
  they have to stand in the locks before a lock rests on them.
- **A book that this broker can't read is left as it is**, and so is one of which the store said nothing. It may be a newer
  NeuronCore's, and the IDs of the two credentials that give secrets are nowhere else. Until the broker starts again it keeps
  nothing and makes no root key, which it says before the first touch. Every root key still signs, after its PIN. **A limit:**
  a book that is damaged for good reads no better after a restart, so that device never makes a root key again. Nothing
  offers to begin a new book so far.
- **Nothing signs the ID that comes with an answer**, so one that was learned so is not proven. Whoever has the asking process
  once can put a false one beside a true signature. It is forgotten when an ask that names it ends refused, given up, with
  no answer, or because the person left the page, and the next ask goes without an ID and with the PIN. An ID counts as
  known only after the key signed at an ask that named it, since the broker started. Until then a root key that stands is asked
  first when a new one is made, as if its ID weren't known, or the person is told that nobody can tell. The ID is still in
  the list of what the new key must not be made beside, where a true one keeps its security key out. The IDs of a key that was
  made here are proven by their use after the making, and stay.
- **A switch ([ADR-078](ADR-078-the-switch-through-the-owners-door.md)) is signed like any key event, by more keys.** The
  broker notes the switch it prepared for the root key of its past, which may stand no more, and for each root key that it
  names, of which one may be made here and in no log so far. A key that doesn't stand signs a record that reads as a switch
  and no other: an event that was prepared for it while it stood would contest the identity if it were signed later.
- **A switch names a root key that stood in the past it names, or one that was made here.** That the log named a key once
  is not enough, because the forgery that a switch undoes named the forger's. A key that was made here is one that the book
  has and that no event of that past made a root key: an event that the switch leaves out may have named it, and one that
  was a root key and was replaced since may be in a thief's hand. **A limit:** the runtime writes the list of events that a
  switch leaves out. If it leaves out the replacement of a stolen key, that key stands in the past again and the switch may
  name it, and the broker can't tell this from an honest switch away from a forged replacement. So the check stops a mistake
  and the direct way, and not a runtime that was taken over and chooses the list. The screen has to show a root key that a
  switch brings back as one that comes back. Its algorithm has to be accepted by the log
  with the switch in it: a list that a forger stated goes with the events that the switch leaves out, and must not stop it.
  For the same reason a root key can be made wherever any list that the log holds has number 4.
- **A machine that comes back from a total loss makes none and keeps nothing.** It signs the permissions with whichever root
  key is plugged in, because nobody knows the names of theirs, and then the event that adds the machine, with the same one.

### What each is worth to an attacker

| Taken over | What they can do |
|---|---|
| **The broker** | With `Chip`: use the device's keys, as they could if it held them, delete them, and lock the chip with wrong authorizations, for everything on the machine. With `SecurityKey`: open Windows's window up to forty times an hour, and wait for a touch that you expect. **You then sign whatever hash the broker chose.** It can also ask for a secret where you expect to sign, though only under another name: **if Windows doesn't show the name, nothing tells you**. A PIN that is asked for where only a touch was due is a warning, and so is a window that nobody asked for: the manual has to say both |
| **The runtime or the `Screen`** | Show you one thing and ask the broker for another, and your touch then carries it. The `Screen` also owns what stands around Windows's window. They can choose among what the broker offers, and never a hash of their own ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)) |
| **`Chip`** | Use the keys whose authorization passes through it, while the device is unlocked, and **keep those authorizations** in its folder: with the machine in hand, the device's keys work with them until it is removed, and the PIN's lock key until the PIN is changed. Not open the lock record from a copy of the disk, unless they knew the lock's point before, or **had `Chip` already when the lock key was made**, at a change of PIN too: then the key can be one whose private number they know, and the point is on the disk. Say that a key is in the chip when it isn't, at its making, which nothing here would show. Not reach the network, the store or another process of NeuronCore, which is reasoned and not measured |
| **`SecurityKey`** | Everything a program of this account can: read its files, use the network, open the memory of NeuronCore's other processes. **That is as bad as the launcher.** So it reads one record of one size, and what comes from outside it doesn't read |

**So the launcher is no longer the one process that isn't confined.** There are two, and the second is there only while
a person is asked for a security key.

### What the launcher reads now

One call from the broker, of the same size and shape as the runtime's. It holds no key and no secret still, and what is
signed never passes through it.

## What was tried

On 2026-12-24, on GitHub's machines, whose account is an administrator: Windows Server 2025 on x64 and Windows 11 25H2
on ARM64, and for the security key Windows Server 2022 as well.

**The key store, with software keys. None of these machines has a chip**, so whether the chip's provider asks for the
same is open:

| A process confined as the broker, and | |
|---|---|
| Nothing more, or one of the two capabilities | Can't open the key store |
| Both capabilities, its folder closed | Opens it, and can't make a key (`0x80090011`) |
| Both capabilities, its folder open, its registry key closed | Makes a key, finds it again in a later process, agrees a raw secret |
| The same, with its profile made anew | The key is gone |
| A key made outside | Can't be opened |

**A security key, with none plugged in.** What counts is that Windows's window appeared, and that the asker got an
answer when it cancelled:

| The asking process | |
|---|---|
| In a less privileged AppContainer, with up to five capabilities | Refused: not supported in an app container |
| Not confined, naming no window | Refused |
| Not confined, naming a window of a process confined as `Screen` | Works |
| The same, in a job, giving up what is listed above but the rights | Works |
| The same, without administrator rights and privileges, at medium integrity | **Works. This is `SecurityKey`** |
| Starting it so that it may make no code, from a Debug build that was linked incrementally | **Windows doesn't start it** (error 1655): such a link adds a section that is writable and executable. So `SecurityKey` is linked whole |
| That one, killed while Windows's window was open | The window was gone after at most 0.4 seconds, and the next question opened its window |
| The same at low integrity, which would keep it from writing the account's files | The window appears, and no answer ever comes back |

**Not tried:** anything on a chip, an answer from a real security key in any of these, whether Windows's window shows
the name and comes to the front of a full screen, and what the two capabilities open besides the key store. A process
confined as `Chip` is to be probed for that from the inside before real use: sockets, certificate functions that fetch
an address, the account's own keys, and the folder of a second installation.

## If the chip says otherwise

`TryKeyChip.py` tries the confined process on the owner's machine (H2). If the chip's provider wants more than the
software one, this ADR is opened again. The next candidate is a `Chip` that has given up what `SecurityKey` has and
isn't in an AppContainer. That would be a process of that kind that runs all day, and it needs a review of its own.

**That a key demands its authorization is shown and not assumed.** A provider could take the property and do nothing
with it. So after making a key that has one, `Chip` tries it once without, and refuses the key if that works. That may
cost one of the chip's tries, which is measured first on the owner's machine. And `Chip` ends after one wrong
authorization of a device key: those are 32 random bytes, so an honest broker is never wrong, and only a PIN may be.
Every ask to the chip has a deadline, so that a hanging driver is an error and not a device that stands still.

## Alternatives rejected

| Alternative | Why not |
|---|---|
| **The launcher asks the security key** | It holds no key, no secret and no content, on purpose. The recovery secret would pass through the process that starts everything and lives as long as the installation, and the launcher would read answers from hardware |
| **The broker opens the key store itself** | One process and one channel fewer. But the broker reads what other devices send, and it would get a folder to write, a part of the registry to read and Windows's key service to talk to. Each is a way out for whoever takes it over, or a place to stay in |
| **One process for both** | The one that isn't confined would run all day and see every authorization |
| **A `SecurityKey` that runs all the time** | An unconfined process that waits for the broker's bytes, for a few asks a year |
| **The `Screen` asks the security key** | Windows refuses it too. It is confined |
| **One credential for all three uses** | Two touches fewer when a root key is made. A touch for a signature could then be turned into the recovery secret |
| **Low integrity for `SecurityKey`** | It would be the better process, and Windows's answer doesn't reach it |
| **A packaged app's container** | Not tried. NeuronCore would have to be installed as a package, which isn't designed |
| **Keeping a chip key as a sealed blob in our own store, with no folder** | Windows can export some keys that way. It would end the dependence on the profile. Not tried on a chip, and it can replace the folder later without another process changing |

## What it changes in the formats

- **A lock says which credential opens it**: its ID, and its public key, against which the answer is checked. That is
  the lock of ADR-136 and the lock of kind 2 of ADR-144. The first stands in the backup, so a new machine can ask for
  it after every device is lost. Both are changed before the first real root key; the locks of today are a test's.
- **The ID of the credential that signs goes with the root key's public key** wherever a device keeps that, and into
  the backup. An approval then needs a touch and no PIN, and a new root key can't be made on the old one's security key.
  It is no secret. No verifier needs it, so it stays out of the key-event log (ADR-104), and it isn't needed to come back.

## What this doesn't give

- **Protection from other programs of your account.** They can ask a security key too, under any name,
  and can open the memory of a NeuronCore process
  ([Platform.md](../Platform.md#what-is-trusted)).
- **A window that says what is signed.** Windows's says that NeuronCore asks, and no more (ADR-145).
- **A sure way for the person to tell the three uses apart.** They have three names, and whether Windows shows a name
  has to be tried. Otherwise only the screen says which it is.

## What this forecloses

- An installation that nobody sits at never asks a security key.
- Two asks at once.

## How it is to be checked

- In CI: a wrong size, an unknown ask and a second ask each end `SecurityKey`; the launcher refuses the seventh start
  in a minute and the forty-first in an hour, a start without a `Screen` and one from any process but the broker; the
  port refuses the key store to every other program, and doesn't make the profile of `Chip` anew; a probe started with
  each grant shows from the inside what it can and can't reach, as `Tests/PortProbe` does for the others; the readers
  of DER and COSE are fuzzed; an ask without an ID is refused unless it is to sign with the PIN.
- On the owner's machine: the chip, confined; then both security keys, with each of the three asks. A credential made
  with level 2 is asked without an ID on another machine, once with the PIN and once without, which has to fail. It is asked
  with two entries on the key, and what Windows says of a full key is looked at, and whether a real key adds an extension to its answer that nobody asked for. The two credentials that give a secret must
  not be offered there.
- On the same keys: a credential that gives a secret is asked with its ID and without the PIN, outside the broker, and
  that has to fail. What the key writes as its extensions for such a credential is looked at, since the broker takes one
  spelling. A secret is also asked with the IDs of both root keys in one list: Windows may look for the credential
  silently first, which a credential of level 3 doesn't answer, and then each ask could name one ID alone. A security
  key has to follow CTAP 2.1, with `hmac-secret`, `credProtect` and a PIN.
- To try, and no condition: whether `SecurityKey` still asks when Windows loads only Microsoft's libraries into it. That
  would keep out what a program of the account most easily injects.

- Of the blinding: known answers made from ordinary agreement, and a `Chip` in a test that keeps all it sees and can't
  open the lock.

## What the review changed

"Review security of device changes" read the first version on 2026-12-24. It is not the independent expert's review.
It kept the two processes and found seventeen points, of which these changed the design: the blinded point, a
credential for each use, what is in the challenge of a secret, the note that a profile is done, the hourly limit, and
the rows for the runtime and the `Screen`. It also cut down what the first text claimed about the limits on
`SecurityKey` and about who sees an authorization. Three of its points are the measurements that are left, on the
owner's machine and with a real key. It read the second version too and passed it as a design, with six more points,
which are in the text.

On the same day, before the broker's code was written, this thread found that the first text had no way back after a total
loss, and the reviewer found that the root key's name was missing too. [Signing without an ID](#signing-without-an-id) is
the answer to both, with eight points of the reviewer's. No security key was used for it.
