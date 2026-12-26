# ADR-152 — Finding a device without an address

**Status:** proposed, 2026-12-26. A design only: nothing of it is built. **Not reviewed for security, which comes
before any of it is built.** The owner decided two things on 2026-12-26, and they are marked. The rest is not yet
reviewed by the owner. Packages P63 and P64.

## Context

After the first run on two machines the owner said that adding a device is far too cumbersome, and that the address is
the worst of it: *"the address I guess. The numbers are ok."* And: *"Registration should be secure, but also very
simple and seamless."* Somebody whose only device is a phone can't look up an address there and type it at a PC.

What there is today:

- Each device keeps where it last saw the others, and passes that on to them
  ([ADR-140](ADR-140-where-your-devices-are.md)). That is a directory already, and no server holds it.
- **It has three gaps.** A new machine is no device yet and is told nothing, so a person types an address. When every
  device changes its address at once, or the only other one was off, nobody learns the new one. And an address behind a
  home router or a mobile network is one that nobody else can dial.
- A phone on mobile data and a PC on wifi are in two networks. Neither can dial the other, and nothing that is said on
  one network is heard on the other. So for them something that both can reach has to stand between.

**Decided by the owner, 2026-12-26: a default meeting point is acceptable.** It can't read data. It does see network
addresses and when devices connect. Running your own stays possible.

## Decision

**A device is looked for in three ways, and an address stays a hint and never a right.** The session says who is there
([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)), so nothing below is authority, and a wrong answer from any of
the three costs a try and gives nobody anything.

1. **Where it was seen or heard**, as ADR-140 has it. Unchanged, and tried first.
2. **At a place.** A place is a random name at which two machines wait for each other. It is asked for on the local
   network and at a meeting point, at the same time.
3. **At an address a person typed.** It stays, for the day when nothing else works.

### A place

- **A place has a name of 16 bytes that only its two parties can work out**, and it lasts for a stated time. What
  the name is made from differs for the two uses below.
- **Whoever waits at a place is sent what the other sends there, unread and unchanged.** These are the datagrams of an
  ordinary session, sealed for the other end. A place adds nothing to who may say what: a stranger that turns up at a
  place is a stranger in a session, as it is at an address.
- **A place takes two parties.** A third is told nothing, as a stranger without the number is told nothing at a pairing
  ([ADR-076](ADR-076-the-owners-door.md)).

**A place where a new machine is added.** Its name is the hash, of a kind of its own, of what the person carried from
one machine to the other: the number, or what the picture holds ([ADR-153](ADR-153-adding-a-device-without-an-address.md)).
It lasts the five minutes of a pairing.

**A place where a device of yours waits for the others.** While it runs, each accepted device waits at one place. Its
name is the hash, of a kind of its own, of your **finding secret**, the name of the device's signing keys and the day.

- **The finding secret is 32 random bytes that your first device makes**, and that a device is told in a device
  session once it was accepted, as it is told addresses (ADR-140, "Passing addresses on"). A storage node, a machine
  that asks to join and a reader are never told.
- **It protects where your devices are, and nothing else. Nothing may ever be let in on it.** Whoever has it can ask
  at a meeting point for a device of yours, and then stands in front of a session that asks for its keys.
- **It is made anew when a device is suspended or removed**, and passed to the others. A device that was away for that
  still waits at the name of the old one for a while, where a device session tells it the new one. The suspended
  device has no device session and is not told.
- The day is in the name so that a name does not follow a device for good. A device waits at yesterday's name and
  tomorrow's too, because the clock is the platform's.

### The local network

**The local network is a meeting point without a machine.** A machine that looks for a place sends its name to every
machine on the network it is on, and the one that waits at that name answers. Only names are said aloud: no key, no
identity, no name of a device.

- **A new machine and the device that adds it** ask this way while the pairing is open, and at no other time.
- **Accepted devices** ask this way for a device that is not where it was seen or heard, under ADR-140's pause and
  allowance, which count such a question as a try.
- Whoever else is on that network can answer in the other's place. It is then a stranger in a session, and at a
  pairing it is the machine in the middle that the numbers are there for.
- The port gets one new thing to do: send a datagram to all machines on the local network, and say which network a
  datagram came in on. That is a change to the platform contract
  ([ADR-025](ADR-025-the-platform-contract.md)). The gate holds the socket, as it holds every other.

This is what takes the address out of the owner's run on two PCs in one house, and it needs no server.

### The meeting point

**A meeting point is a machine of a kind of its own.** It runs NeuronCore and is reached in its protocol over UDP, as
every machine is (AGENTS.md R24). It is not trusted, and it is the *relay* that
[Execution.md](../Execution.md#machines) names: it holds nothing, and passes on traffic it can't read.

- **It keeps places, and passes on between the two parties of one.** Nothing else.
- **It never tells one party the address of another.** It is no directory that can be asked: there is no request that is
  answered with an address, and none that says whether a place exists.
- **It proves its keys in a session**, and a device names a meeting point by its address and the name of its keys. So
  somebody else at that address can only stand in the way.
- **It keeps nothing on a disk.** A place is in its memory while somebody waits there.

**First through the meeting point, then straight.** This is how a NAT is passed, and it follows the pattern of ICE that
[Vision.md](../Vision.md#open-topics) names.

1. The session is set up through the place. Its handshake proves both ends, as always.
2. **Only inside that session** the two say where they might be reached: the addresses of their own network
   interfaces, and the address the meeting point says it saw them at.
3. Both try those, each from its side at the same moment, which opens most home routers for the other's datagrams.
4. **The session moves to the first path that answers**, as it follows a device whose address changes
   ([ADR-075](ADR-075-new-keys-and-a-new-address.md)): the connection is named in every datagram and not by its
   address.
5. Where no straight path answers, the session stays on the meeting point.

So a device's address is said only to a machine that has proven it is yours, and the meeting point needs no say in it.

**What passes through a meeting point is bounded**, for each place and for each address that sends, in datagrams and in
bytes. The default one carries little: enough for key events, the workspace, a question and its answer. Large content
waits for a straight path or for a meeting point of your own. The bounds are numbers nobody measured yet.

**Which meeting points a device uses.** Each installation keeps a short list, each entry an address and the name of the
meeting point's keys. It is filled from three places:

- **Your own.** Any machine of yours that others can dial can be started as a meeting point, and a person names it at a
  device. For one person this is the whole of it, and it is what the tests and the owner's runs use.
- **The default**, a list that comes with the release and is signed with it (P38). **It is empty until somebody runs
  one**, and that is the owner's decision (D24).
- What your other devices use, told in a device session.

A new machine has only the default list, and what a picture told it (ADR-153).

## What a meeting point sees, and what it can do

- **It sees** the network address of every machine that waits or asks, when, for how long and how much. From that it
  can tell which addresses belong together, so which devices are one person's, and when each is on.
- **It can't** read or change anything, add a device, pose as one, or learn a device's name or keys from a place's
  name. A session's handshake is as it is at an address.
- **It can stop** two machines from meeting, and it can pass on slowly. Then ADR-140's addresses and the typed address
  are what is left. Devices that have met straight no longer need it.
- **At a pairing by numbers it is the machine in the middle**, and it has what ADR-076 gives one: one chance in a
  million for each pairing that a person begins and sees fail. That it sits in the middle of everybody's pairings is
  new. See [ADR-153](ADR-153-adding-a-device-without-an-address.md), "Weak points". A pairing by a picture does not
  have this limit.

## What running the default one means

Whoever runs it is answerable for a service on the internet that strangers use:

- **Network addresses are personal data** under European law. It needs a statement of what is processed, and the less it
  keeps the better: nothing on disk, no accounts, no logs of who met whom.
- **It can be asked by an authority** for what it has. By design that is only what is in its memory at that moment.
- **It costs traffic**, and it is an open door: the bounds above, and the rule that it only passes on between the two
  parties of a place, are what keep it from being used to flood somebody or to carry other people's data.
- **It has to be there.** New users can't add a device across two networks when it is down.

**Proposed, and the owner's to decide (D24):** the design carries a default list, and it stays empty until real use
comes near, which is also when the cryptography has been reviewed (H4). Until then the only meeting point is the
owner's own, on a test network, with fixture keys.

## What a stolen device has, and what it can do

- It has the finding secret as it was, and the list of meeting points. Until the secret is made anew it can work out
  where your devices wait. That brings it in front of a session that it can't complete once it is suspended. It
  learns that a device is on only if that device answers a stranger's hello, which is the same as at an address it
  knows from ADR-140.
- It can't wait at another device's place in its stead for long: the others take whoever proves that device's keys.

## Limits

- **A network that blocks UDP** lets none of this through. NeuronCore has no other transport (R24).
- **Two networks that both hide their machines behind changing addresses**, as many mobile networks do, leave only the
  meeting point's path, which is slow by design. How often that is so was not measured.
- A meeting point that is down, or far away, is felt by everybody who has no straight path.
- The default list names addresses. A meeting point that moves needs a new release, or a name that is looked up, which
  NeuronCore does not do yet (Vision.md, open topics).
- The platform may ask the person whether NeuronCore may be heard on the local network. On Windows that is its
  firewall's question. It has to be tried on the owner's two machines.

## Alternatives

- **One central server that holds the directory.** The owner asked about it. It would close the same gaps. But it holds
  a lasting list of which devices are whose and where, which can be asked, copied and demanded. A meeting point sees
  the same traffic while it passes, and keeps none of it.
- **A public directory without a server**, as BitTorrent's. It needs well-known machines to start from, shows the same
  to strangers, and is far more code to write here.
- **The platform's name lookup and its own discovery on the local network.** Not written here (R14), and a name needs
  somebody who runs it.
- **Asking the home router to open a port.** It helps a PC at home and nobody else. It can be added later as one more
  address to try.
- **Other people's relays.** They speak protocols that are not NeuronCore's.

## How it is to be tested

Between whole simulated installations, with networks that hide addresses in the ways routers do: a place on one
network, a place through a meeting point, the move to a straight path, the stay on the meeting point, a meeting point
that drops, repeats and lies about addresses, and a stranger at each place. A fuzz target for what a meeting point
reads. Then on the owner's two machines, in one network and in two.
