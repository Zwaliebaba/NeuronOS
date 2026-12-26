# ADR-140 — Where your devices are

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24.

## Context

An installation was started with one address, the launcher's `--peer`, and the broker used it for every device
([ADR-125](ADR-125-a-broker-without-an-identity.md), "What is open"). Three devices did not all reach each other, and
a machine that had joined by a code found nobody unless it was started with the approving device's address.

The one address also made devices that are away expensive. Measured between two simulated installations, in 62
simulated seconds: 330 key agreements with nobody away, 2,742 with 32 nodes in the log that never run. Each try for
an absent device was a whole handshake with whoever was at the one address. The object store asked for each absent
device every 15 seconds for good, and with more than four away it did not rest at all (fixed with this).

## Decision

**Each device keeps, for each other device, where it last saw it. An address is a hint and never a right.**

- **The session says who is there, and the address never does** ([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)). A wrong
  address costs one try and gives nobody anything. Nothing in this ADR is authority, and nothing is replicated: two
  devices may hold different addresses for a third.
- **Seen.** Where a session of this device's own proved the other device: where its handshake came from, or where the
  connection followed it since ([ADR-075](ADR-075-new-keys-and-a-new-address.md), unchanged). One address for each
  device. A device that dials this one is seen as well as one that was dialled.
- **Heard.** Where another device of yours says it saw that device. At most two for each device, the newest first,
  and one for each teller, so one teller can't fill the places.
- **The address the installation was started with names no device.** `--peer` is tried for each device after that
  device's own addresses, until a session of this run of the broker proves an accepted device there. While that device stays
  accepted the start address is tried for nobody else, and after a start it is tried again: what was kept does not
  hold it back. A dial that somebody else answers tells who it was (`Session::AnotherAnswered`): that device proved
  itself in the handshake as fully as the one asked for would have, so it is seen there, and one try finds out whose
  the address is. The dial itself goes on as before, since whoever saw a hello can answer it.
- **A device that is seen where another was seen takes nothing from the other.** Both keep the address. One answer
  from a device in other hands would otherwise take away the only way to one of yours, for good (review finding 48).
  The address of a device that really moved costs one try at the longest pause until it is found elsewhere.
- **A machine that joins by a code keeps the address the person typed**, as where the device that added it was seen:
  the pairing's session proved that device there. It is written by the same commit as the log. So after its restart
  as a device it finds that device with no address on its command line, and the others through it.
- **Order of tries for one device:** seen, then heard, then the start address, one address for each try.

### Passing addresses on

The brief for this package said a device speaks only for its own address unless passing one on is shown to be safe.
A device's own address is not passed on at all: whoever has a session with it sees where it is, which is better than
its word. What is passed on is where a device saw the *others*, and this is why that is safe:

- **Only what the teller saw itself.** Never what it heard. So an address travels one step, and a false one does not
  spread from device to device.
- **Only between accepted devices.** The message (`PeerAddresses`, peer request 10) is on the list of device sessions
  alone (`BrokerCore/TakenMessages.h`). A storage node, a machine that asks to join, a reader and a device that is
  dialled to be told of its lift have no such session, are told nothing and are heard on nothing. Nobody is dialled in
  order to be told.
- **Heard never takes the place of seen.** It is tried after it, and only when the device is not there.
- **Heard never brings a try forward.** See the bounds below: only a session that proves the device ends its pause.
- At most once a minute to one device, when what this device saw has changed or the session with that device is a
  new one: it may have started again and hold nothing of what it was told (review finding 49).
- **What a device passed on is forgotten when it is suspended or removed.**

### Devices that are away cost next to nothing

- **A pause for each device.** After a try that found it not there, the next waits 2 seconds, then twice as long each
  time, up to 2 minutes. It holds whatever asks: sync, a call, the watch for a device. While it lasts the broker
  answers *unreachable* at once and sends nothing.
- **Only a proven session ends the pause.** A request that arrives from the device, or a try that reaches it.
- **One allowance for all devices that are away:** four tries may begin at once, and one more every 5 seconds. So the
  number of tries has a bound that does not grow with the log: 12 a minute, however many devices were added.
- **A request to a device that is there** joins its connection, and one to a device that is being tried joins that
  try. Neither counts. A try that reaches its device is not counted either. A try that another device answered is
  counted: a device that answers for the others would otherwise lift the allowance (review finding 50).
- **The object store rests as long.** A device that did not answer is asked again after up to 2 minutes, where it was
  15 seconds. The rest ends when that device states something to this store, which it does when it is back. After a
  short break the wait is no longer than the break was.
- **A free round of sync goes to the device that waited longest**, not to the first by name (review finding 47).
  Eight devices that took a question and never answered held all four rounds for good, and a device behind them was
  not heard.
- None of these times was measured against a real network.

### What is kept

Broker kept value 13 (`Encoding/DeviceAddresses.h`): for at most 256 devices, the address seen and the addresses
heard, each with its teller. Written at most once a minute. Read at a start; a record that does not read is none,
because every address can be learnt again. Addresses of a device that was removed are forgotten, and so is what it
passed on. Those of a suspended device are kept: its lift is carried to where it was last
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)).

## What a stolen device has, and what it can do

- **It keeps what it was told and what it saw:** the addresses of your other devices as they were. Suspending it does
  not take them back. They are network addresses and no keys. From the suspension on it is told nothing new, and a
  device that moves afterwards is not where the thief knows it.
- **Until it is suspended it can say false addresses**, one for each of your devices. Each device that hears it keeps
  one such address for each device, tries it only for a device that is not there, after the address it saw itself,
  and under that device's pause. Measured: one device that is told every minute that an absent device is at a third
  machine's address sends that machine 44 datagrams in 8 minutes, about 5 a minute (`DeviceAddressTests`). For all absent devices together the allowance holds it to 12 tries a minute. So the thief
  gets less traffic to a third machine out of each of your devices than it could send itself.
- **It cannot take a device's address away.** On the network path it can answer a hello in place of another device,
  and is then seen at that address as well. The other device keeps the address, so when the thief is off the path the
  two find each other again. While it stays on the path it can keep them apart, as anybody there can.
- **Where it answers once at the start address, that address is tried for nobody else** until it is suspended or the
  broker starts again. That matters only for a device this one never saw, which is then found when it dials or when
  another device passes its address on.
- **After its suspension** nothing it says is heard, it has no device session, and what it said before is forgotten.

## Consequences and limits

- A start without `--peer` is ordinary: the launcher took one already.
- **If a device changes its address while every other device is off, nobody learns it.** The same when two move at
  once. A person then starts one of them with the other's address (`--peer`), which is tried after the old one. There
  is no screen for this yet (P50).
- Nothing here finds machines on a local network by itself, passes a NAT or uses a relay. That is proposed in
  [ADR-152](ADR-152-finding-a-device-without-an-address.md) (P63, P64). A device behind a
  NAT is seen at the address the NAT gave it, which another device may not be able to dial.
- After the network between two running devices was cut for long, they find each other up to about 2 minutes after
  it is back, where it was 15 seconds.
- The addresses of your devices are in the store of each device in the clear, as everything in the first stage's
  store is.
- A person can't yet see or correct what a device keeps.

## How it was tested

Between whole simulated installations with the real stores (`Tests/SystemTests/JoinedMachineTests.cpp`), on Linux
only: a center, an edge started with the center's address, and a machine that joins by a code and is given none. All
three come to have seen each other; with the center off, what a root key signs at the new device reaches the edge;
after every machine started again with no address at all, the same. A device that comes back at another port while
it can't reach the edge is seen at the new address by both. With 32 nodes in the log that never run, the simulation
takes 147,539 steps in 20 idle minutes against 142,279 with none. Without the passing on, the first test fails.

Between simulated brokers (`DeviceAddressTests`, `AddressBookTests`): what is kept and read, what is passed on and to
whom, that heard is never seen, the pause, the allowance with 8 and with 200 devices, and the false address above.

Never built by MSVC before CI, and never run on two machines.
