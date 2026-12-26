# ADR-066 — The starting state of the first stage, and the tool that writes it

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[ActiveObjects.md](../ActiveObjects.md#what-the-first-stage-is-made-of) has a fixture tool make the
key-event log, the task and the keys that the first stage does not build in full. It does not say
where the keys come from, what goes into which installation, or how it gets there.

## Decision

**The tool is `Fixture --seed <n> --center <folder> --edge <folder> --merge <component>
--central <component> [--caller <component> [--both-ways]] [--time <seconds>]`.** With `--both-ways`
both machines run the caller, and the center has a token on the merge object too. The tool's two other
uses, for the test of a backup, are in [Demonstrator.md](../Demonstrator.md#backup-and-recovery). Both
folders have to exist, as they do for the launcher. It writes each installation's object store through
the port, as the store itself reads it, and refuses a store that holds anything.

- **Every key comes from `--seed`, so no fixture key is a secret.** Each secret is a hash of one
  sentence that says so, the number and the key's purpose. The same number and time give the same
  bytes. A seed is a small decimal number on purpose: it can't be taken for a real source of
  randomness. `DeviceKeys` says *Open*, which no build that takes a real secret accepts.
- **The unwrapping and recovery keys are real ones, from the seed**, and the app is sealed in a real
  epoch that both machines open ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)).
  Nobody holds the recovery key's secret. The fallback key is committed to and
  can never be shown, so a fixture identity can't switch its root keys.
- **The log** is an inception with two root keys, the central machine as a home device and the edge
  as a node on your premises. No root secret is written anywhere.
- **The task** is an object that one device decides, the central machine, because that is the one way
  a creation can name the task's deciding device.
- **Both installations hold the same** log, certificates, creations, hosting decisions and tokens, and
  an approval that marks the task not sensitive, without which the edge could host nothing of it
  ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)). Each holds its own device's keys.
- **One app** of all the components given, with every link that fits, which the central machine
  publishes ([ADR-096](ADR-096-publishing-an-app.md)). The tool checks the links before it signs, so
  components that don't fit each other are refused here.
- **Hosting:** the app and the merge object at both, the central object at the center.
- **Two tokens**, both issued by the central machine, both to invoke and without a caveat: the edge
  device's on the merge object, and the merge object's on the central one.
- **An object is called by the one interface its component exports whose name does not begin with
  `Nc`.** Such a name is NeuronCore's own, which the runtime calls ([ADR-068](ADR-068-what-an-active-object-is-handed.md)).
- **One commit for each thing and its signature**, as a broker would write them, with the
  app's chunks and manifest before the change that names them.
- **The edge is told to start the caller** by a `StartedPrograms` record, a kept value of the
  runtime's. Its imports follow the component's own order: a watch on the merge object for `NcWatch`,
  the console for `NcConsole`, and the merge object, with the edge's token, for its interface.
  A caller that imports anything else is refused. Without `--caller` there is no record, and none
  for one that imports `NcView`: that is a view, which a person opens
  ([ADR-128](ADR-128-the-view-of-an-app-you-publish.md)).
- **Certificates, tokens and decisions last a year** from `--time`, or from the clock.

## What it does not do

- **Object types** are 1 for the counter, 2 for the central object and 3 for the task. An app is 4.
  NeuronCore itself knows 3 and 4, and numbers of its own from 5 for the workspace and the screen
  ([ADR-087](ADR-087-the-workspace-as-merge-objects.md)).
- **A program's helper is handed nothing.** The caller may be fused to another component, but the
  record covers the caller's own imports only.
- **An app with a flaw is made for the system tests alone**, through the library: one the node signed,
  and one with a wrong link. The command line has no way to ask for either.
- It writes no kept time floor, so a broker starts from its own clock.

## How it is tested

`FixtureCoreTests` holds what the tool writes against the things that read it: the key-event log
against the rules, every signature against `Crypto::VerifySignature`, every record against the
object store's index and its judge of commits, and each device's secrets against the keys the log and
its certificate name. The writing is run on the simulated platform. That a real installation starts
from these records is the system test's to show.

## Alternatives

- **Keys from the platform's generator.** Real randomness for keys that must protect nothing would
  make them look like keys that protect something, and no two runs would give the same bytes.
- **Writing the store's file directly.** A second writer of the port's framing, to keep in step.
- **One run for each installation.** The two share every name, and a second run that was given other
  input would give an installation that does not fit the first.

## What this forecloses

Nothing that lasts. A later stage that pairs devices does not read a fixture at all.
