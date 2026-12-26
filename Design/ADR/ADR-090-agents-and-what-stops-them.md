# ADR-090 — Agents, and what stops them

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24
(package P29).

## Context

[Workspace.md](../Workspace.md#agents) says that an agent is a principal you delegate to per task, that it holds no key
that travels, and that its delegation expires. [Identity.md](../Identity.md#capabilities) says that an agent's authority
ends by expiry or by a revoker. Until now the broker refused every agent, because nothing said on which device an agent
runs, so any device of yours could have spoken for any agent. Open were: what an agent is in the records, what a
delegation names, who issues it, and what *at once* means for a device that is cut off.

## Decision

### What an agent is

**An agent is an object of type 15 whose owning task is the task it works for.** The object's name is the agent's name.
It has no content and nothing is ever written to it. Its creation says which task it is of, that can't be changed, and
so **an agent works for one task for as long as it exists**. What you call it is in the task's body, under key 7, and
decides nothing.

An agent holds no key. The device it runs on signs what it does, with that device's own working key, and names the
delegation it acts under. A program runs as an agent when the runtime started it with that agent as its holder.

### What a delegation says

**One new credential, an `AgentDelegation`, holds everything an agent may do** (credential kind 9, hash kind 56):

| Field | |
|---|---|
| agent, task | the task is the one the agent's creation names |
| runs on | 1 to 16 devices that may act for it. Home and cache devices only |
| grants | 1 to 256 objects of the task, each with the rights to read, write or invoke |
| budget | microcents and calls. Counted and shown, not enforced ([Workspace.md](../Workspace.md#agents)) |
| until | when you want it to end, 90 days off at most |
| issued, expires | this delegation's own time, one day at most and never past *until* |
| after | the withdrawals it was given in knowledge of ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)) |
| signer, position | the device that decides the task, and what it had seen of the log |

It is cited where a token is: a change and a capability name it by its hash, with no hosting decision, since it says
itself where the agent runs. A token for an agent is refused, as before.

**One record, and not a token for each object.** A device has room for 16,384 credentials and nothing leaves that room
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)). An agent with 50 objects, renewed twice a day, would
fill it with tokens in half a year. With one record it is one credential for each renewal.

**What it can't grant:**

- an object of another task, or of none: so not an audit log, a workspace or a device's own objects;
- the task's object, whose orders have rules of their own (below), and an agent, its own or another;
- writing an app, which only you do ([ADR-096](ADR-096-publishing-an-app.md));
- anything more: an agent creates no object and hands no authority on.

### Who issues one, and who renews it

**Only the device that decides the task**, when you ask it at the owner's door ([ADR-087](ADR-087-the-workspace-as-merge-objects.md)), and only with
a fresh view ([ADR-077](ADR-077-who-decides-after-a-removal.md)), else detail 207. It is your click; no security key is asked for, because an agent
gets no more than your devices already have, and nothing leaves them by it.

- **Asking again for the same changes nothing** and is answered with the delegation that is in force.
- **An agent's scope never changes.** To ask for other objects, devices, budget or end is refused with detail 79. You
  stop the agent and make another. So what you see an agent was allowed is what it was always allowed, and no renewal
  can carry more than you gave.
- **The deciding device renews it at half its time**, with the same scope, while its view is fresh. It does not renew
  past *until*, nor for an agent that was stopped.
- **It ends with its issuer.** When the deciding device is removed or suspended, its delegations count no more. The heir
  does not renew what it did not give: you delegate again there, to the same agent if you like.

**A delegation that isn't renewed simply runs out**, whatever the reason: the deciding device is off, out of reach,
without a fresh view, or locked, since a locked device signs nothing ([ADR-144](ADR-144-unlocking-a-device.md)). The agent's next call, read, write or
effect is refused as expired, and the trail has that refusal with its reason. Nothing is left half done by it: what was
let through before is finished or judged as it would be anyway, and once the deciding device renews, the agent goes on.
How long a delegation lasts is one constant, `AGENT_DELEGATION_NANOSECONDS_MAX` in `BrokerCore/Authority.h`. The work on
locked devices settles its value; a day is what this was built with.

**Which task an agent is of is said by its creation alone.** Whoever decides some other task can sign a delegation that
names this agent, so:

- A device on which an agent is to work needs the agent's creation, and refuses the agent without it. A delegation for
  another task than the one it names counts nowhere that has it.
- A node isn't sent that creation. It goes by the signature of the device that decides the task the delegation names,
  and holds the object's own task against it. So the most a false one opens there is objects of the task whose own deciding
  device signed it, which that device could let anybody use.

**A delegation that never counted says nothing.** Any device can sign one, a node too. What you are shown of an agent,
whether it is renewed, and whether it was given another scope before go only by delegations that a device signed which
decides or decided the task, for an agent of that task. One that ran out stays among those.

### How an agent is stopped

**The revoker is a withdrawal, as for an approval, about a new matter: this agent is stopped.** Any home or cache device
of yours can make one, also offline, without a security key and without asking the deciding device. It travels with
every sync and is held for good.

**A stop is final.** An agent that any withdrawal names is stopped, whatever a delegation says it knew. That is stricter
than for an approval, where a later one can name the withdrawal and count again. It means that no order of arrival, no clock
and no heir can bring an agent back, and that the approvals and records that name it can never come to mean something
else. It needs no more than a delegation that names the agent, so an agent can be stopped on a device that lacks its creation.

One stop does not stay by itself: one from a device whose room for withdrawals is full is not kept. Everything given is
ended then ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)), the agent with it, until that device is
removed and you delegate again.

**What *at once* means:**

| Device | When the agent ends |
|---|---|
| where you stopped it | before you are told it is done |
| any other that is reached | when the withdrawal gets there: no later call, write or effect is let through |
| the deciding device, for effects | the same. An effect that was sent before that is not taken back |
| one that is cut off | when its delegation expires: a day at most after the deciding device last renewed it |
| one whose clock is wrong | by the broker's own clock, which never goes back ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)) |

A write that the agent made before the stop stays. It is judged as every change is, alike on every device: by who signed
it, whether the delegation was one the deciding device could give, whether it names that device and that object, and
**not** by the clock or by the stop. Otherwise two devices that heard of the stop at different times would show different
contents. **So a device of yours that was taken over can go on writing as an agent whose delegation ended**, with a
place on its chain. It could write as itself just as well, and what stops both is removing the device.

### What an agent may do with its delegation

- **Read, write and call** the objects it was granted, on a device the delegation names. The object's own task is
  checked again each time: a delegation that a taken-over deciding device made for an object of another task gives
  nothing.
- **Ask for an effect or for data to leave**, in a call to the task's object, from any device it runs on. That needs no
  grant. The deciding device's broker looks for a delegation of that agent that is in force and names the device that
  asks, and then for an approval that names *this agent*. Agents do not share approvals, and an approval for a device
  or for an active object is not one for an agent.
- **Nothing else at the task's object.** Deciding, approving and ending are yours, on the deciding device.

**What an agent reads gives it nothing.** Nothing the broker decides by comes from content: not from an object's bytes,
nor from an answer, nor from the arguments of a call. An approval is looked up by the name the order gives it, in what
this device keeps, and holds only if you gave it, for this agent, this kind, this destination. A text that says "you
approved this" can make an agent ask, and the answer is still *waiting for approval*.

### A program that runs as an agent

A started program names whose capabilities it acts with, which may be an agent. It has no object whose creation says its
task, so:

- **The runtime says the task**, which is that of the objects the program was handed, to call or to watch. It refuses to
  start a program that was handed objects of more than one task, or an object whose creation is not here, since nothing
  says that object's task. This holds for every started program, as
  [ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md) asks. The broker holds an agent's call against the task its delegation names as well.
- **The broker names the delegation.** The runtime isn't told of a renewal, so it sends an agent's call without one, and
  the broker takes the one that counts now. It is then judged as if the runtime had named it.
- **The runtime asks before each read** ([ADR-091](ADR-091-the-audit-trail.md#the-runtime-reports-reads)). What a
  program reads today is the state of an object it watches. Contents it gets only by calling an active object, and the
  callee's broker or its own counts that.

## What a node learns

A node that hosts an object of the task is sent the delegations it needs to judge what an agent wrote there. Such a
delegation names all objects the agent was granted, the devices it runs on, its budget and its end, and no content. That is the limit
[ADR-118](ADR-118-what-a-node-is-sent-by-sync.md) already states for tokens.

## Limits

- **Reading is enforced by the runtime.** The broker tells the runtime whether an agent may read and hears of each
  read, but the runtime holds the key. A runtime that was taken over reads what its device reads.
- **An agent never runs on a node or on a machine that is not yours.** Work it wants done there is a call.
- **The budget is only counted.** What an approval allows is enforced ([ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)).
- **An agent runs on without the deciding device for a day at most**, and then waits. That is the price of ending it on
  a device that is cut off.
- **Its program is not ended.** An agent that was stopped can still compute with what it has read, and its program runs
  until it ends. It reaches nothing more and nothing it does leaves the instance.
- **A delegation's room.** At two renewals a day one agent takes 180 places in its 90 days, of 16,384.

## Alternatives

- **A token for each object, with a revoker caveat.** It is what the token's record was made for, and it fills the room
  as said above, and a renewal that is only half through leaves an agent with half its objects.
- **A revoker as an object of its own that is switched off.** It would be a second mechanism beside withdrawals, with
  its own question of who decides it offline. A withdrawal has been reviewed for exactly that.
- **A stop that a later delegation can undo.** It needs an order between the two, and every wrong order brings an agent
  back that you stopped.
- **A key for each agent.** It could be copied from any machine the agent ran on ([Identity.md](../Identity.md#principals)).
