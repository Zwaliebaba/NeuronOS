# ADR-153 — Adding a device without typing an address

**Status:** proposed, 2026-12-26. Not yet reviewed by the owner. Packages P63 and P65. **Built: adding by numbers on
one network, with no address** ("What is built"). The rest is a design.

**Reviewed for security once, 2026-12-26, and changed for it.** By numbers on one network (P63) may be built. A device
that shows the picture, with the code, is sound, and waits for the meeting point (P64). **A new machine that shows
the picture was the owner's to decide (D27)**, because as first written it undid the owner's decision of 2026-12-23
that the second number stays. **Decided by the owner on 2026-12-26: nothing is typed on one network, and the second
number of six digits is typed where the two meet at a meeting point.** It changes how the pairing of
[ADR-076](ADR-076-the-owners-door.md) is reached and what a person carries between the two machines, and nothing about
who may add a device.

## Context

Today a person types, on the new machine, the address of a device and eight digits, then six digits at the device, then
six at the new machine, chooses the kind of device and confirms, within five minutes. The owner, 2026-12-26: the
address is the worst part, the numbers are all right, and adding a device has to be *"secure, but also very simple and
seamless"*.

[ADR-152](ADR-152-finding-a-device-without-an-address.md) lets two machines meet at a place. This record says what a
person does, and what the two machines prove to each other.

**What must not get weaker.** The numbers do three jobs today, and each has to be done by something:

1. The device learns that the keys it adds are those of the machine in front of you (the code).
2. The new machine learns that the identity it joins is that of the device you sat at (the second number).
3. A root key signs the event that adds the device, as it signs any other
   ([Identity.md](../Identity.md#device-lifecycle)). No number of devices acting alone adds one.

## Decision

**There are two ways, and the new machine offers both on one page.** Which one is used follows from whether one of the
two machines can read a picture. The typed address stays as a third, for when the two can't meet.

### By numbers, with no address

It is the pairing of ADR-076, with one change: **the first number names the place where the two meet**, and the address
is gone.

1. At a device you sit at: *Add a device*, and say whether the new machine is **on this network** or **somewhere
   else**. It shows a number, for five minutes.
2. At the new machine: *Make it one of my devices*, say the same, and type the number. It shows a code of six digits.
3. At the device, type the code. It shows the keys by name and a second number of six digits.
4. At the new machine, type the second number. A root key signs at the device.

- The exchange, the commitment, both hashes, the three wrong tries and the five minutes are as they are. Whoever
  answers at the place is pinned, as whoever answered the dial is today.
- **On one network the first number stays eight digits.** The new machine says the place's name to every machine
  there, and anybody undoes that hash in a second. **So the number keeps nobody on your network out**: a guest's
  machine or a lamp has it, can take the pairing's one attempt, or can answer first and stand in the middle with its
  one chance in a million. Today that takes getting onto the path between the two. It is the same kind of attacker
  with less work, and the code and the second number are what stop it, as before.
- **Somewhere else it has ten.** The name of the place is all that keeps a stranger out of it, and at a meeting point
  every machine on the internet can try names. A stranger that hits a name takes the pairing's one attempt, and that
  pairing is over. With eight digits and many pairings open at once, that can be done on purpose. Ten digits and
  the meeting point's bound on wrong names for each address make it rare.
- **Eight digits never reach a meeting point.** With eight, both ends wait and ask on the local network only. With
  ten, at a meeting point. The two lengths are hashed under kinds of their own, so a place of the one is never a
  place of the other. That is why the person says first where the new machine is.
- **Where two answer, the new machine takes neither** and says so. On a local network it waits a moment for a second
  answer before it dials.
- **A code that was typed right and did not match is said in words**, the second time it happens: *somebody may be
  between the two machines*. One failed try reads as a slip of the finger, and whoever is in the middle counts on
  that.
- This way needs no camera and no phone, and is the first thing built (P63).

### By a picture

**One machine shows a picture, and the other reads it with its camera.** The picture is a QR code. It is drawn by
NeuronCore, which draws everything itself (D3).

**What the picture holds**, about 120 bytes:

- a version, and which of the two directions below it is for;
- **the name of the showing machine's signing keys and of its unwrapping keys**, whole: the hashes, and not the keys,
  which are too long for a picture;
- **32 random bytes, made for this one picture**, which are the secret of the exchange. The name of the place is a
  hash of them, of a kind of its own;
- which meeting point to go to, by address and the name of its keys, where it is not on the default list;
- when a device shows it, the name of its identity.

**It is not a link.** It begins with no address of a website and names no program, and NeuronCore tells the platform
of no kind of link that it would open. A camera app that reads it shows bytes and starts nothing. **A picture is taken
in only from the page *Add a device*, or from the page of a machine that has no identity.**

**A picture counts for five minutes and for one exchange.** It ends as well at the first party that fails the proof
below, so that somebody who watches gets no tries. The machine that showed it forgets the secret then, also over a
restart, so a photograph of the screen is worth nothing later.

#### A new machine shows it, and a device of yours reads it

This is the owner's example: the phone is a device, and the PC is new.

1. At the new machine: *Make it one of my devices*. It shows the picture.
2. At the device: *Your devices*, *Add a device*, and point the camera at it.
3. The device says what it is about to do, and a root key signs.
4. **Where the two did not meet on one network**, the device shows a second number of six digits, and you type it at
   the new machine. *Decided by the owner on 2026-12-26 (D27).*
5. The new machine says whose device it now is.

On one network nothing is typed. What does the three jobs:

- **Job 1, the keys.** The device has the names of the new machine's keys from the picture, in full. It meets the
  machine at the place, and the session shows those keys or the device stops. This is stronger than the six digits:
  nobody in the middle has even one chance in a million.
- **Job 2, the identity.** The new machine takes the identity of whoever proves, inside the session, that it knows the
  picture's secret: a hash over the secret, the names of both machines' keys as the session showed them, the name of
  the place and the meeting point's keys. Each direction has a kind of its own for it. Only a machine that saw the
  picture can send it, and it says nothing at any other exchange.
- **Job 2 has a hole, which the second number of step 4 is there for.** Anybody who sees the picture within the five
  minutes can prove the same: somebody behind you, a camera, a call in which your screen is shared. The new machine
  would join that stranger's identity. Your device says that the adding failed, and the new machine says that it
  joined, **which is the case the owner decided against on 2026-12-23**, when the second number stayed
  ([ADR-076](ADR-076-the-owners-door.md)). "It holds nothing yet" is true for a minute. Then you work at that PC,
  and what you make there is the stranger's to read. The ways out:
  1. Keep the second number in this direction, always.
  2. **Nothing typed on one network, and the second number where the two meet at a meeting point.** The watcher
     then has to be on your network as well. *Proposed.*
  3. Accept the hole, as a decision that replaces the one of 2026-12-23 for this case.
- **Job 3** is unchanged.

#### A device of yours shows it, and the new machine reads it

The other way round: the PC is a device, and the phone is new.

1. At the device: *Add a device*. It shows the picture.
2. At the new machine: *Make it one of my devices*, and point the camera at it. It shows **a code of six digits**.
3. At the device, type the code. It shows what asks, and a root key signs.

- **Job 2, the identity.** The new machine has the names of the device's keys and of its identity from the picture, in
  full. Stronger than the second number, which is gone.
- **Job 1, the keys.** The new machine proves that it knows the picture's secret. **That alone is not enough, so the
  code stays.** Anybody who saw the picture in those five minutes can prove the same: somebody behind you, a camera in
  the room, or a call in which your screen is shared. Without the code that machine would be put before your root
  key in the place of your phone, with your phone's name on it. The code is the one of ADR-076, and it is of the
  secret too.

**Why the two directions differ.** A stranger who saw the picture on a *device* would become a device of yours, which
is the worst that can happen here. So that case keeps its six digits everywhere. A stranger who saw the picture on a
*new* machine can make that machine a device of the stranger's identity, which is bad enough to need a number
wherever the stranger need not be in your house.

### What stops somebody from having you read their picture

This is the attack that was used against the linked devices of messaging apps: a picture on a web page or in a letter
that says *scan this to log in*, which is in truth an attacker's machine asking to be added.

- **A picture alone adds nothing.** A root key signs, with a touch of your security key (D5), after the device has said
  what it is about to do.
- **The page says it in words that can't be read as anything else:** *The machine that shows this picture becomes one
  of your devices. It will read everything you have. Go on only if that machine is yours and is in front of you.* It
  is a page of NeuronCore's own, which no app can imitate ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).
- **The picture is taken in only from *Add a device*.** No link, no notice and no other app leads there.
- **It counts for five minutes and once.** A printed picture, or one in a letter, is dead.
- **The device says when the machine is not on your network**, which it knows from the way the two met: *This machine
  is not on your network. Go on only if you know why.* A picture on a web page is always a machine somewhere else. At
  home the sentence rarely shows, so it is not one that people learn to skip.
- **A machine that was added by a picture starts as the least that a device can be**, and the kind is not offered on
  the page that adds it. It is raised afterwards, from *Your devices*.
- The device is in the list of your devices from then on, with the day it was added, and is removed as any other.
  Whether the event that adds a device also records by which way it was added, so that a later doubt can be looked
  up, is to be settled with the package: it is a change to a format.

**What is left.** A person who is talked through it, at a live web page, and who then opens *Add a device*, points
the camera and touches the security key, adds the attacker's machine. Nothing here can tell a machine in front of you
from a picture of one, when the two are in different networks by design. The numbers have the same hole: such a
person types the attacker's number as well.

### What is as it was

- Who may open a pairing, who may send its messages, what a joining machine takes and when, and what is refused at
  the door (ADR-076). A suspended or removed device's keys are refused as before.
- One pairing at a time, by one way.
- **After it was added**, the new device is told, in a device session, the addresses of the others (ADR-140), the
  finding secret and the meeting points (ADR-152). **A pairing's session never moves and says no address** (ADR-152).
  So after a pairing through a meeting point the new device keeps no address for the device that added it, and
  finds it at its place after the restart.

## Weak points

For the security review, which decides them:

- **A meeting point is in the middle of every pairing by numbers that goes through it.** The review's judgement: the
  one in a million holds, whatever the meeting point computes. Two things around it are weaker than ADR-076 reckoned.
  A meeting point that tries each pairing once makes everybody's first try fail and the second work, which nobody
  takes for an attack. And it pays without a target: against one chosen person it stays hopeless, and against
  everybody it is one identity, a random one, for each million pairings. For a meeting point of your own that is as
  safe as today. For a default one it is acceptable while use is small, **and is decided again before a default
  list is filled (D24)**. What would close it then: a code of nine digits through a meeting point that is not yours
  (only the code matters, since a win there puts the attacker's key before your root key), the picture, or the
  password-authenticated exchange below.
- **The picture's secret is on a screen.** The first direction rests on nobody else seeing it for five minutes.
- **Ten digits against eight** is reckoned and not measured, and rests on a bound that the meeting point keeps. A
  meeting point that does not keep it only makes pairings fail.
- **The reader of a picture is a parser of what a stranger shows**, and needs a fuzz target and a bound.

## What is built

P63's first half, on 2026-12-26: **a new machine on the same network joins with the number alone.**

- **The place.** `BrokerCore::PairingPlaceOf` makes the name from the eight digits, under a hash kind of its own
  (`PairingPlace`). The place is decided by the number's length, and there is only this one length yet. Nothing of
  eight digits is ever said to a meeting point, since there is none.
- **The device waits.** While it shows a number, the broker tells its gate to wait at the place (`WaitAtPlace`), and
  to leave it when the pairing is over. The gate answers a question for that name with a datagram of the same size, to
  the address it came from, eight times a second at most, and tells the broker nothing about who asked. Questions for
  other places are counted, and after sixteen in a second it is silent for the rest of that second.
- **The new machine asks.** *Make it one of my devices* takes the number, and the address only if you type one. With
  no address the broker tells its gate to ask (`AskForPlace`). The gate sends the question to every machine on the
  local network once a second, and tells the broker each address that answers, four at most. The broker waits a
  second and a half after the first answer. If no other address answered by then, it dials that one exactly as if
  you had typed it, and everything after that is the pairing of ADR-076, unchanged. **Before that moment it asks
  nothing of anybody**, so its asking shows no machine its keys.
- **Two that answer.** If a second address answers in that time, the machine asks neither, stops, and says so on its
  page and in its log. The typed address is the way on from there.
- **Both ends stop by themselves**: the broker after the pairing's five minutes, and the gate after six whatever
  the broker does.
- The two datagrams (`SeekDatagram`, `HereDatagram`, kinds 7 and 8 of [ADR-052](ADR-052-datagrams-and-the-session.md)'s header) carry
  a name of 16 bytes and a number that ties an answer to its question. The broker cannot send either itself.
- Tests: the gate alone and as a program, the gate's fuzz target, whole brokers with a second machine that answers,
  and whole simulated installations with real gates (`JoinedMachineTests`).

### What is not built of the first way

- **Accepted devices do not ask on the local network.** That waits for the rule of the finding secret
  ([ADR-152](ADR-152-finding-a-device-without-an-address.md), ADR-155), so a device that moved is found by ADR-140
  alone, as before.
- **The words for a right code that did not match twice** are not written yet.
- **Which way a device was added** is not recorded.
- **"Somewhere else"**, the ten digits and the meeting point (P64).

### Limits of what is built

- **Any machine on your network can end a pairing by answering.** One answer beside the device's is enough, and the
  new machine cannot tell which of the two is yours. That was so before for whoever sat between the two machines.
  Now it is anybody on the network. It costs you a typed address and adds no device.
- **A machine that answers alone, faster than your device or in its place, is dialled.** It is then the machine in the
  middle that the code and the second number are there for, with its one chance in a million.
- **An answer after the second and a half is not seen.** The new machine has dialled by then.
- **The device answers whoever names its place, from any address that reaches its port**, on your network or not,
  and before any new machine has asked. So that asking for every place tells nobody the number, the gate looks at
  sixteen questions for other places in a second and then answers nothing for the rest of that second. That leaves
  some five thousand tries in a pairing's five minutes, of a hundred million. A machine on your network needs none
  of them once the new machine has asked: it hears the place and undoes the hash ("By numbers, with no address").
- **Sixteen questions a second for any other place keep the device silent**, and then the new machine finds nobody
  and the address is typed. So do nine a second for the right place, which use up its eight answers.
- **"Two that answer" catches a mistake, and not somebody who tries.** Whoever uses up the device's answers is the
  only one that answers, and is dialled. It is then the machine in the middle again.
- **The address that answers is a claim, and may be anywhere.** A machine on your network can answer with an address
  that is not its own, also one on the internet. The new machine then dials that address for the pairing's five
  minutes, with full-size knocks, and shows whoever answers there its public keys, as it would at an address you
  typed wrong.
- **Not yet: answering and dialling only on a network this machine is directly on.** That closes the two points above
  for whoever is not on your network. The port cannot say yet which networks a machine is on, and it comes with the
  first run on real machines.
- **IPv4 only.** A network with IPv6 alone finds nobody, and the address is typed.
- **Both machines must have the same port number.** The question goes to the port number the asking gate has itself.
  That is 4100 unless somebody chose another.
- **Never run on real machines.** Whether Windows lets the question out and in without asking, on a socket that is
  bound to one address, is not known. Nor is which network Windows says it on when the PC has a VPN or a virtual
  switch: it may leave on another one than yours. The simulated network says nothing about either. It has to be
  tried on the owner's two PCs, once with a VPN on.

## What can be built before there is a phone

- **Now:** the numbers with no address on one network (P63). That alone takes the address out of the owner's run.
- **After the meeting point's session is designed and reviewed:** the numbers through a meeting point (P64).
- **Now:** showing a picture, and both exchanges, tested by handing the picture's bytes to the other machine (P65).
- **Not before a platform has a camera:** reading a picture. NeuronCore has no port for a camera
  ([ADR-131](ADR-131-introducing-a-storage-node.md), "Alternatives"), and the build plan leaves a phone out. A PC's
  camera could read one, which is awkward and is a new thing for the port to do. Whether it is worth it before a
  phone is the owner's to say.
- **A root key on a phone** is reached through that platform's own way to a security key, which is a question like
  D23 and comes with the phone.

## Alternatives

- **The security key as the proof**, plugged into the new machine (BuildPlan.md, "To look at once hardware keys
  work"). It hands the PIN to the machine you know least. Still to be looked at, and it would stand beside this.
- **Bring the phone close to the PC**, by radio. No port has such a radio, and it does nothing for two networks.
- **A password-authenticated key exchange over one typed number**, in place of three. ADR-076 put it aside because
  that cryptography is neither built nor reviewed here. It stays the way to fewer digits if the numbers ever are the
  complaint.
- **Keep the code in both directions.** Safer where a screen is watched, and one thing more to type in the case the
  owner named. Left to the review.
- **Sign in to an account.** There is none, by design.
