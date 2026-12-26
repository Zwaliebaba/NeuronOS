# ADR-153 — Adding a device without typing an address

**Status:** proposed, 2026-12-26. A design only: nothing of it is built. **Not reviewed for security, which comes
before any of it is built.** Not yet reviewed by the owner. Packages P63 and P65. It changes how the pairing of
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

1. At a device you sit at: *Add a device*. It shows a number, for five minutes.
2. At the new machine: *Make it one of my devices*, and type the number. It shows a code of six digits.
3. At the device, type the code. It shows the keys by name and a second number of six digits.
4. At the new machine, type the second number. A root key signs at the device.

- The exchange, the commitment, both hashes, the three wrong tries and the five minutes are as they are. Whoever
  answers at the place is pinned, as whoever answered the dial is today.
- **On one network the first number stays eight digits.** Whoever can answer there is on your network already.
- **Through a meeting point it has ten.** The name of the place is all that keeps a stranger out of it, and at a
  meeting point every machine on the internet can try names. A stranger that hits a name takes the one attempt and
  becomes the machine in the middle. With eight digits and many pairings open at once, that can be done on purpose.
  Ten digits and the meeting point's bound on wrong names for each address make it rare. The page shows ten when
  the device could not be found on the network and shows eight otherwise, and the new machine takes either.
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

**A picture counts for five minutes and for one exchange.**

#### A new machine shows it, and a device of yours reads it

This is the owner's example: the phone is a device, and the PC is new.

1. At the new machine: *Make it one of my devices*. It shows the picture.
2. At the device: *Your devices*, *Add a device*, and point the camera at it.
3. The device says what it is about to do, you choose the kind of device, and a root key signs.
4. The new machine says whose device it now is.

Nothing is typed. What does the three jobs:

- **Job 1, the keys.** The device has the names of the new machine's keys from the picture, in full. It meets the
  machine at the place, and the session shows those keys or the device stops. This is stronger than the six digits:
  nobody in the middle has even one chance in a million.
- **Job 2, the identity.** The new machine takes the identity of whoever proves, inside the session, that it knows the
  picture's secret: a hash, of a kind of its own, over the secret and the names of both machines' keys as the session
  showed them. Only a machine that saw the picture can send it, and it can't be passed on by a machine in the middle,
  because the keys are in it.
- **Job 3** is unchanged.

#### A device of yours shows it, and the new machine reads it

The other way round: the PC is a device, and the phone is new.

1. At the device: *Add a device*. It shows the picture.
2. At the new machine: *Make it one of my devices*, and point the camera at it. It shows **a code of six digits**.
3. At the device, type the code. It shows what asks, you choose the kind of device, and a root key signs.

- **Job 2, the identity.** The new machine has the names of the device's keys and of its identity from the picture, in
  full. Stronger than the second number, which is gone.
- **Job 1, the keys.** The new machine proves that it knows the picture's secret. **That alone is not enough, so the
  code stays.** Anybody who saw the picture in those five minutes can prove the same: somebody behind you, a camera in
  the room, or a call in which your screen is shared. Without the code that machine would be put before your root
  key in the place of your phone, with your phone's name on it. The code is the one of ADR-076, and it is of the
  secret too.

**Why the two directions differ.** A stranger who saw the picture on a *new* machine can make that machine a device of
the stranger's identity. It holds nothing yet, and your device says that the adding failed. A stranger who saw the
picture on a *device* would become a device of yours. So the second case keeps six digits and the first needs none.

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
- The device is in the list of your devices from then on, with the day it was added, and is removed as any other.

**What is left.** A person who is talked through it, at a live web page, and who then opens *Add a device*, points
the camera and touches the security key, adds the attacker's machine. Nothing here can tell a machine in front of you
from a picture of one, when the two are in different networks by design. The numbers have the same hole: such a
person types the attacker's number as well.

### What is as it was

- Who may open a pairing, who may send its messages, what a joining machine takes and when, and what is refused at
  the door (ADR-076). A suspended or removed device's keys are refused as before.
- One pairing at a time, by one way.
- **After it was added**, the new device is told, in a device session, the addresses of the others (ADR-140), the
  finding secret and the meeting points (ADR-152). Where the pairing ran through a place, the address it keeps for
  the device that added it is the one the session moved to.

## Weak points

For the security review, which decides them:

- **A meeting point is in the middle of every pairing by numbers that goes through it.** One chance in a million for
  each pairing is what ADR-076 accepted for a machine that has to get onto your network path first. The default
  meeting point is on everybody's path. Each try makes a pairing fail in front of a person, so trying them all is
  loud, and trying a few is one in a million of a few. Whether that is still few enough is open. Longer numbers are
  the price of closing it. The picture closes it without one.
- **The picture's secret is on a screen.** The first direction rests on nobody else seeing it for five minutes.
- **Ten digits against eight** is reckoned and not measured, and rests on a bound that the meeting point keeps. A
  meeting point that does not keep it only makes pairings fail.
- **A new machine that two parties answer.** It pins the first. Where a second one proves the secret too, it should
  stop and say so and take neither.
- **The kind of device is chosen after a scan as lightly as after a code.** A device that was added by somebody's
  mistake reads everything.
- **The reader of a picture is a parser of what a stranger shows**, and needs a fuzz target and a bound.

## What can be built before there is a phone

- **Now:** the numbers with no address, on one network and through a meeting point (P63, P64). That alone takes the
  address out of the owner's run.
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
