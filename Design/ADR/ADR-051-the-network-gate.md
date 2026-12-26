# ADR-051 — The network gate

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without waiting for a review of
each choice.

## Context

[Platform.md](../Platform.md#the-network-gate) says what the gate is for: it holds every socket and no key, checks what
can be checked without a key, and passes whole messages on. It left open how much the gate holds, for one sender and for
all of them. The datagrams are [ADR-052](ADR-052-datagrams-and-the-session.md)'s, and the calls to and from the broker
are [ADR-111](ADR-111-the-calls-between-the-services.md)'s.

Anyone who can reach the machine can send anything, from any address they care to write on it. So the question for
each thing the gate does is what a stranger can make it cost, and whom it then costs.

## Decision

### What becomes of a datagram that arrives

| Kind | What the gate does |
|---|---|
| Knock | Answers with a cookie, and keeps nothing. The broker does not hear of it |
| Hello | With a cookie that holds, takes it as a piece. Without, answers with a new cookie and keeps nothing |
| Cookie, reply | Takes it only for a connection the broker starts, from the address it started it with |
| Finish | Takes it only for a connection the broker answered, from the address it answered |
| Sealed | Passes it on by itself, and first if its connection ID is one the broker drew |
| Seek | Answers with a here, if the broker waits at the place it names. Otherwise drops it. The broker does not hear of it ([ADR-152](ADR-152-finding-a-device-without-an-address.md)) |
| Here | Tells the broker the address it came from, if it answers what the broker asks for now and that address was not told yet |
| Anything else | Drops it, and says nothing |

- **To a stranger the gate sends nothing of its own but a cookie**, 43 bytes, and only in answer to a larger datagram,
  **and a here**, 27 bytes, in answer to a seek of the same size, while the broker waits at a place, eight in a second
  at most, and none in a second in which sixteen seeks named another place. So it can't be used to flood someone else, which is stricter than the three times that
  [Vision.md](../Vision.md#open-topics) allows. While the broker asks for a place, the gate sends one seek a second to
  the local network, for six minutes at most. That is the only datagram it sends without having been sent one.
  What the broker sends is the broker's to decide: a knock goes to an address that has sent nothing, by design. Following
  a connection to a new address is the session's, and so is the bound that goes with it.
- **An address that has not answered costs no memory between two datagrams.** Pieces are kept only after a cookie that holds,
  or for a connection the broker already has.

### The cookie

- **A cookie is HMAC-BLAKE2b, cut to 32 bytes, over the sender's address and port number, its connection ID, and the
  number of the present period of 30 seconds.** HMAC is ADR-038's, and RFC 2104 allows the cut. The key is 32 bytes from the port's generator,
  made when the gate starts and stored nowhere.
- **It holds in its own period and the next**, so for 30 to 60 seconds. It carries no time: the gate tries the two
  periods. A time in it would tell strangers how long the machine has been on.
- **It can be used again** while it holds, from that address and for that connection. All it shows is that someone receives there.

### Which connection IDs are the broker's

- **The gate learns them from the headers of what it sends**: the starter's ID from a knock and a hello, the answerer's
  from a reply. Each is 64 random bits, so whoever can't see the traffic can't guess one.
- **It is a filter and no proof.** Someone on the way can copy an ID. The broker authenticates everything, as before.
- **4,096 are remembered**, and the one used longest ago is forgotten first. One sender can fill only 64 of them by
  making the broker answer it.
- **A gate that starts again knows none.** Sealed datagrams still pass, as unknown ones, so a connection
  survives. It loses its place in front until it is made again.

### What is held, and for whom

A **sender** is an IPv4 address, or the first 64 bits of an IPv6 one. A port number and the rest of an IPv6 address
cost nothing to change.

| What | For one sender | For all |
|---|---|---|
| Messages of which pieces are missing: hellos | 8 | 1 MiB |
| The same, replies and finishes | 8 | 4 MiB |
| Messages with the broker | 128 | 256, and 4 MiB |
| Of those, without a connection of the broker's | 16 | 64 with an address that was shown, 64 without |

- **Pieces are kept for 5 seconds.** The room a message may come to need is counted when its first piece arrives. When there
  is none, the oldest makes way: first the sender's own, then anyone's. Hellos and what the broker waits for are counted
  apart, so strangers can't push out an answer the broker asked for.
- **There is no queue.** A message the broker has no room for is dropped, as the network may drop any datagram, and its
  sender sends it again. A queue would only make what is in it older.
- **The shares only hold if the broker states a window of at least 256 calls and 4 MiB.** The two numbers are in
  `Encoding/BrokerGateCalls.h`, for both.
- **The numbers are guesses.** Nothing was measured, and each is one constant.

### Sending

- **What the broker asks to have sent goes in the order it asked.** An ask is answered *done* once the platform took it.
  When the platform is full the rest waits, inside a window of 64 asks and 2.5 MiB.
- **An ask that is canceled or whose deadline passes before its first datagram left is not started**, which the broker
  sees as *busy*. If the platform refuses every datagram of an ask, it is *unreachable*. If it refuses some, those count as lost on
  the way.
- **The gate reads the header of what it sends and changes nothing.** An ask that holds anything but the datagrams of
  ADR-052, or a cookie, is *rejected* whole. That keeps AGENTS.md R24 true whatever the broker does.
- **A cookie the platform has no room for is dropped.** So strangers can't put a queue in front of the broker.

### Its life

- **It is started with the launcher's record** (ADR-056): one channel to the launcher, one to the broker, and the address.
- **It ends when the launcher asks**, with status 0. It ends with another status when it can't start, when the launcher
  is gone, or when the broker sends what the contract does not allow. `GateExit` lists them.
- **Without a broker it closes its socket and waits.** Whether it is replaced is the launcher's decision.
- **A failure to take its address is also said on the console**, because it is the commonest mistake in starting two
  installations on one machine.

## What was weighed and not chosen

- **Dropping a sealed datagram whose ID is unknown.** It would stop a flood sooner, and would end every connection
  whenever the gate starts again.
- **Letting the broker tell the gate which connections it has authenticated.** The gate could then prefer those to ones that
  are only answered. It is one more call, and the attacker it stops needs many real addresses. It can be added.
- **A time in the cookie, or a cookie that is used once.** The first shows the clock, and the second needs memory for each.

## What it does not stop

- **Someone with many real addresses.** Each can complete a round trip and take a share, and four of them can take
  what is there for addresses that were shown. One or two that the broker has answered can take most of the rest. The shares
  bound memory, and keep out those who make up an address. They don't keep the service up against these.
- **A full link.** Datagrams that never reach the socket can't be told apart by it.
- **Someone on the way**, who can copy a cookie or a connection ID, drop or repeat. The session's cryptography is what
  counts there.
- **Machines behind one address translator, or in one /64, share one sender's part.** One of them can take it from the others.

## How it was tested

- **`Tests/GateCoreTests`**: each kind of datagram from each kind of sender, each limit at its last place and one past it,
  and the gate as a program on a simulated machine: a handshake both ways, a flood from made-up addresses with a broker that does not
  answer, more to send than the platform holds, and each way it ends.
- **`Fuzz/GateFuzz`** runs scripts of what arrives and what the broker sends, and holds the gate to the promises
  above. It ran 1.69 million scripts in five runs of 50 s, clean.
- **36 single changes** to the code were each run against the suite. Eight were not noticed. Five of those have a test
  now. The other three change nothing that can be seen: two make the gate do later or again what it does anyway, and in
  the third the IPC cancels the call by itself.
- All of this ran in the container, under g++ 13.3 or clang 23.1.7 with AddressSanitizer and
  UndefinedBehaviorSanitizer. **It had not run then on Windows, nor over a real socket, nor with the real broker or
  session.** It has since, between installations on one machine ([ADR-070](ADR-070-the-system-tests.md)).

## What this forecloses

- **A gate that answers for the broker.** It knows no device and no version but the header's, so a machine that speaks
  another version hears nothing.
- **A machine that answers from another address than the one it was asked at.** Its cookie and its reply are dropped.
- **Trying two addresses at once under one connection ID.** The gate remembers the last one. A second address takes a second ID.
