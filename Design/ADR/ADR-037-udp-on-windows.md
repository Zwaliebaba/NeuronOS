# ADR-037 — UDP on Windows, and what granting the network gives a process

**Status:** decided while building, 2026-12-22. The owner has not reviewed it yet. It completes the
network row of [ADR-025](ADR-025-the-platform-contract.md) and corrects what that ADR left open.

## Context

[ADR-025](ADR-025-the-platform-contract.md#the-other-rows-on-windows) chose one overlapped socket,
IPv6 and IPv4 at once unless the address is IPv4, several receives posted on it, ICMP errors turned
off and datagrams cut short dropped. It left two things open. Winsock does not start in a less
privileged AppContainer (LPAC) with no capability, so what the network gate must be granted was not
known. And `Port.h` promised that an event says when there is room again after `Full`, with no such
event for a socket.

## Decision

**The contract**

- **`SocketWritable` says that a socket which answered `Full` has room again**, for a datagram of
  any size. It is `ConsoleWritable`'s answer to the same gap, which the owner chose for the console
  (ADR-025). The project's coordinator, and not the owner, confirmed it for sockets.
- **The contract does not say which port number a socket bound to 0 was given.** A process that is
  to be sent to first chooses its number. Nothing in the first stage needs more, since its addresses
  are fixed.

**The port**

- **A socket is bound with `SO_EXCLUSIVEADDRUSE`**, so that no other program can bind the same
  address and take its datagrams.
- **Four receives are posted on each socket**, each with room for `UDP_DATAGRAM_BYTES_MAX`, so a
  socket holds 256 KiB to receive into. The receive whose datagram `Wait` returned is posted again
  by the next `Wait`, so the bytes are not copied.
- **A send is in flight until the port has seen it finish**, which it does only while its process
  waits. Beyond `UDP_BYTES_IN_FLIGHT_MAX`, or 1,024 datagrams, which bounds the empty ones
  (AGENTS.md R16), `SendDatagram` answers `Full`.
- **A socket that is closed may take with it a datagram just sent**, which UDP allows for.
- **Winsock is started when the first socket is opened.** `ws2_32.dll` is linked, so every process
  with the port loads it, confined ones included, and only a granted one can start it. Where it does
  not start, a process the port started is answered `Denied`.

**The grant**

- **`grants.network` gives a process three capabilities:** `internetClientServer`,
  `privateNetworkClientServer` and `registryRead`. Without any capability, `WSAStartup` fails with
  10107. With the three, a confined process opens a socket, sends and receives.
  `registryRead` is needed: with the two network capabilities alone, the probe had not answered
  after 20 seconds. Both were seen on CI's Windows Server 2025.

**Loopback.** ADR-025's exemption was tried on CI's Windows Server 2025, by a temporary test with
one end confined and one not, on `127.0.0.1`. With no exemption, a datagram from the confined
process did not arrive, and one sent to it did. After `CheckNetIsolation LoopbackExempt -a` for its
AppContainer, both arrived. The inbound mode, `-is`, changed nothing there. Whether the runner's
firewall is on was not checked, and Windows 11 was not tried, so the inbound half should not be
relied on until it has been.

## What this forecloses

- **A gate with nothing but the network.** `registryRead` lets the gate read every registry key
  that grants that capability, and it is the process that strangers reach. Confinement still keeps
  files, the keys' process and other programs from it.
- **Confinement that limits the gate to UDP.** The two network capabilities allow TCP too. That the
  gate speaks only UDP (AGENTS.md R24) rests on the port opening nothing else, and not on Windows.
- **Link-local IPv6 addresses.** `UdpAddress` carries no scope, so an `fe80::` address can't name
  the link it is on. A second stage across two machines uses other addresses, or the contract gains
  a scope.
- **Telling why a send failed.** A network or host that can't be reached is `Failed`, like any
  other. The session learns of it by its deadline (AGENTS.md R20).
