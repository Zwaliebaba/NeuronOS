# ADR-107 — The workspace on the screen, and how NeuronCore asks you

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P37).

## Context

The workspace and what you decide about it exist as records ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md),
[ADR-087](ADR-087-the-workspace-as-merge-objects.md), [ADR-076](ADR-076-the-owners-door.md)), and nothing showed them. An
approval is the one place where a person's eyes are part of a check. An app that can draw something that passes for one
has got around everything else.

## Decision

### What marks a question of NeuronCore's

**`Screen` draws the mark itself, where no list reaches.** While there is a question:

- the band along the top of the window turns amber and says *NeuronCore asks you*;
- an edge of the same color closes around the whole window;
- everything under the question is shaded, and takes no press.

The band is always there and never an app's. An app is cut off at its frame, the workspace starts below the band, and the
question itself is held inside the edge. The band and the edge are drawn last. **So an app can draw the very list of a
question, and what it shows is inside a frame, under a band that says whose picture it is.** Amber is used for nothing
else in NeuronCore's own views.

The mark is not a secret picture that you choose and an app can't know. That is stronger against a program outside
NeuronCore that opens a window of its own, which this doesn't stop. It asks you to notice that something is missing,
and few people do.

### What the question says

**Every word comes from the bytes that get signed**, read back by the same reader every device uses, and none from whoever
asked. A record that this build can't say in full is not asked about. **A name of yours stands beside the thing's own
number, never in its place**: a name is a word that any device of yours can change. How a name is written, so that
no two look the same, is in [ADR-133](ADR-133-names-that-look-alike.md).

What takes a press and no signature is worded from the request that is then sent.

### What counts as an answer

- `Screen` says whether **every word of the question is in the window, none is cut off or runs out of its place, and all
  of it has been there for 700 ms**. Before that, only *no* is taken.
- A question that doesn't fit has pages. **The yes is on the last.** Each page is a question of its own to `Screen`, so
  each has its 700 ms.
- **A yes is a press and its release on the same button of the same page**, or a key that was pressed anew. A key held
  down is none. The keys begin on the no.
- **A press that ended in *InputLost* does nothing** ([ADR-122](ADR-122-a-window-keys-and-the-pointer.md)).
- What was done at a picture from before the page, or from before the question was gone, goes nowhere.

### What takes a root key

| You ask for | It takes |
|---|---|
| End a suspension, remove a device, mark a task not sensitive, let a node work on a sensitive task | A signature by a root key ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)) |
| Suspend a device, stop an object on a device, mark a task sensitive | A question and a press. They only take something away |
| Let a home device run an object, or a node one of a task that isn't sensitive | A press on the object |

**In the product nothing signs with a root key yet**, so the first row can't be done there and the view says so. P36 brings
the security key. `RuntimeServiceCore/RootKeys` is its place. The tests hand in the fixture's keys, which are in
software, and then the question says that a key in software stands in and that whoever runs the program could sign.

*Remove a device* always makes this device the heir ([ADR-077](ADR-077-who-decides-after-a-removal.md)).

### Who holds the workspace

**The runtime does, in `WorkspaceHost`, and `Views` draws it.** `Views` is a library that knows neither store nor broker.
It gets a plain description of what there is, and what the person wants comes out of it as a wish. So everything on the
screen is tested without a store. It guesses from above how wide a letter is, since the fonts are `Screen`'s. A test
holds the guess to the letters there are, and `Screen` checks the question itself.

- **The runtime reads the workspace as it reads an app's object**, with the broker's verdict on every change. Nothing that
  isn't admitted is shown as if it were.
- **It creates objects through a new call to the broker**, `CommitCreation`, which makes the change, signs and commits it.
  The broker creates nothing this device could not write: a merge object, or one this device decides. An active
  object it creates only for a task, bound to an app that is known here
  ([ADR-128](ADR-128-the-view-of-an-app-you-publish.md)).
- **The first workspace is made at the first thing that has to be put in one**, and not at start. A device that has just
  been added would otherwise make a second before it has heard of the first.
- **There can still be two, made apart.** All are shown as one. What is new goes to one that every device picks alike: one
  made by a device that someone sits at and that is neither suspended nor removed, and among those the one with the lowest
  name. One that a node made is not read. The order of names alone is not enough, since who makes an object can try until
  its name is low.
- **A task that no workspace lists is shown too.** Making one can be cut off before it is listed.
- **Goals and names written apart are all shown, side by side**, until you choose. The choice is written to every
  workspace and every body that has the others.

### How an app's view is shown

**An app hands over its list through an interface the runtime provides, `NcView`, and is told there what the person did.**
`Show` puts a list in the frame, and `Next` waits for the next press, key, text, scroll or size of the frame, at most as
long as it is told to. `Apps/Nc/NcDraw.h` writes a list in C. `Apps/Board` is the first app with a view: it shows the
demonstrator's tally and records one more.

- **A view is a program that is started when you open its app**, and not when the runtime starts. It is found in what the
  app published, and what it may reach is worked out from there and from the task
  ([ADR-128](ADR-128-the-view-of-an-app-you-publish.md)). **Each opening is a run of its own**, with an intent of its own: it doesn't take up the writes of the
  last one, as a program that is started again does ([ADR-060](ADR-060-the-runtime-service.md)). What a view has to keep
  is in objects.
- **One view is open at a time, in the task it belongs to.** Opening another task closes it. Every call it makes states
  that task, and the broker refuses one that names an object of another
  ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)). The same app opened in another task is another
  run of it. A view that is closed is told
  so, and is ended after 5 seconds if it goes on. From the moment it is closed nothing it shows is seen.
- **The runtime doesn't read the list.** `Screen` does, which holds nothing worth taking
  ([ADR-106](ADR-106-the-screens-process.md)). A list that breaks a rule is left out, and the app is told.
- **Keys go to the app after a press in its frame, until a press beside it.** F6 goes there and back, and is never the
  app's, so no app can keep the keyboard.
- **A question of NeuronCore's takes everything.** The app hears that its presses are lost, and nothing else, until the
  question is answered.
- A press that was meant for what was there before the app opened is not the app's. At most 256 events wait for one. After
  that they are dropped, and it is told that its presses are lost.

### Where a state is shown

Each state of [Failure.md](../Failure.md#showing-it-to-you) is a mark on the card of its object, task or device, or on
your identity. A task says in the list how many it has. There is no page that lists them all.

| State | Shown on | Said today by |
|---|---|---|
| Not yet synced, with the device that lacks it | Object, task, workspace | The store's sync state |
| Not available offline | Object, task | The store, which lacks its creation or a part of it |
| Held for review | Object, task, workspace | The broker's verdict on each change |
| Suspended, removed | Device | The broker's log |
| Contested | Identity | The broker's log |
| Can't be opened on this device | Object, task | Reading it. The design's list doesn't have this one |
| Pending, with the host that owns the call | The object that kept the call | The runtime's records of kept calls, on the device that runs the object |
| Needs checking | The object the call was made for | The same, until the object that made it was told. After that nothing keeps it, so what is said later is up to that object. Tests hold how it is drawn, not that record on its way |
| Not confirmed; waiting for approval | Object, task | A test, until the effects journal is built (P28) |
| Ready offline; not ready offline, with how many pieces are missing | Task that is not finished | The store ([ADR-117](ADR-117-what-a-cache-device-keeps.md)). Why it is not ready, such as a missing key, is not said |
| Forked; wrong clock | Device | A test. The broker's answer about devices holds neither |
| The backup's age; that the last try failed | This device | The broker's backup desk ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)) |
| What a restore is | Identity | A test, until coming back is on the screen (P50) |

What only a test says is drawn like the rest and never said wrongly: nothing in the tree claims it.

### The backup of this device

*Added by package P50.* The card of this device leads to a page about its backup: when the last one was made, what failed
and what a person can do about it, and the nodes it goes to, each with its address, its number and what it keeps. You can
back up now and stop using a node.

- **Each device shows its own backup and no other's.** Nothing tells one device how another's stands. The page says so.
- **The age stands beside a failure and not in its place.** That the last try failed says nothing about the one before.
- **The runtime asks again**, each minute and more often while a backup is made, since the broker tells nobody. It asks
  only while there is a screen.
- **To stop using a node is a question and a press, without a root key.** It gives nobody anything. The question says
  what you lose by it, which differs for the backup node and the checkpoint.
- **A node is added by its address and short numbers** ([ADR-131](ADR-131-introducing-a-storage-node.md)). The page says
  before it asks which node goes for it, because a device has one of each use. It says that a code that doesn't match
  means something else answered. Whoever stops adding is done at once here, and the broker puts nothing in its book
  without the second number.

### A machine that is no device yet

*Added by package P50.* Its broker answers nothing but the desks for joining and for the backup
([ADR-125](ADR-125-a-broker-without-an-identity.md)). The runtime learns that from the first answer it gets, and the
window then has one page and none of the workspace: there are no tasks to show, and nothing on it says otherwise.

- **The page lets a device store its backup here**, by the numbers of ADR-131. What asked is shown before anybody can say
  how much room it gets: its number, the use, the identity it says it is of, who else of that identity stores here, and
  whether what this machine holds of the identity names the device.
- **It lists the machines it serves**, by the numbers of their keys. A name of yours never reaches it.
- **To stop serving one is a question and a press.** What was stored stays.
- What the page knows is asked again after a restart. An introduction that was under way is over then.
- It can also come back from a backup, below.

**It becomes one of your devices** by the numbers of [ADR-076](ADR-076-the-owners-door.md), typed at both screens. The
new machine is told an address and the first number, shows its code, and takes the second number. The device compares the
code, asks what the machine is to be, and has a root key sign. The second number and the signature may come in either
order.

- **The new machine doesn't wait for the answer to the second number.** It asks how the joining stands, because its
  broker may start again before it answers. All services start again with the broker, so the window closes and opens
  with what the machine is then: a device with your work, or nobody's still.
- **A machine whose keys a root key signed for already isn't added twice.** The pairing says so, and the device then
  only shows the second number.
- **The keys of a device that was put out are no new machine's.** The broker says whose keys the code admitted. Those of a
  suspended device lead to ending the suspension, where it is asked which of its work counts. Those of a removed one are
  refused. A machine whose joining failed, and that was then removed, makes new keys at its own screen and comes as
  another machine.
- **What the new machine is has to be said.** Nothing is chosen beforehand, and what the last one was isn't kept: the
  first choice would be the one that may do the most.
- **What can't be stopped has no button for it.** Once the second number was right, the new machine only waits.

### The recovery key

*Added by package P50.* A home device has a page for the recovery key ([ADR-136](ADR-136-the-locked-recovery-key.md),
[ADR-137](ADR-137-locks-that-the-backup-proves.md)). For each root key that counts it says whether there is a lock, and
warns where there is none: with that key alone, your work can't be opened after every device is lost.

- **Opening it and locking it are questions**, each with the root key that is taken. The device that opens it then opens
  what was meant for the lost ones, for an hour at most, and the page counts what it still can't open.
- **What had no key is read again as soon as the recovery key is open**, and once more when the broker has looked through
  the epochs. It is also asked for again by itself, ten seconds later and then less and less often, since a change can
  come before its key. Until 2026-12-24 a task stayed shut until the runtime started again, although the broker could open it.
- **A lock that another device brought isn't called good.** Nobody signs a lock, so whether it opens shows only here, when
  it is opened. Where more than one stands for a root key, they are tried one after another.
- **The secret of a lock comes from what signs with a root key** (`RootKeys`), which also draws the salt of a new one.
  The desk wipes its own copy once it was sent, but nobody wipes those in the record, in the call and in the channel.
  So this road is for stand-ins alone, and with test keys the page says that the lock protects nothing. In the product
  nothing gives a secret yet. A security key's goes from what asks the key to the broker, never through the runtime
  ([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md)). Each lock that is tried then costs a PIN and a touch, so
  the page will have to say before each further one that the last didn't open, and which device brought the next.

### Replacing a root key

*Added by package P37's third part. Not yet reviewed by the owner.* Each root key on the page of your devices has a page
to replace it ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)). There is no removing alone: another key always takes
its place.

- **What stops is on the page before anything is made, and again in the question**: the tasks that become sensitive, the
  objects that a node may run, and the money that may be spent. The page names up to a hundred of each kind and the
  question eight, with the number of the rest. Both say that it is what this device has heard of. The broker answers it for
  the very key that the event names ([ADR-087](ADR-087-the-workspace-as-merge-objects.md), request 10). Without that answer
  there is no question.
- **The new key is made first, and that changes nothing.** The question comes once it is there. *Not now* keeps the new key
  for another try until the runtime ends.
- **Another root key signs where one can be asked here**, and else the replaced one. The question says which.
- **A warning says when no root key that stays has a sure lock of the recovery key**, on the page and in the question, and
  what to do first. A lock that another device brought isn't sure. What this device doesn't know, it says.
- **The question says that what the key signed elsewhere counts only if this device has heard of it**, such as the removal
  of a stolen device ([ADR-033](ADR-033-frontiers-in-layers.md)), and to let your devices sync first.
- **What a thief approved with the key is on the list like your own**, so the page says not to approve again what you don't
  know.
- **Afterwards each thing that stopped says so itself**: a task that it is sensitive again, an object on which node it
  stopped, with the button to approve it again and one to let it be. The page of the replaced key lists all of it, and says
  that it is not finished while the recovery key has no lock for the new one that this device made or opened, or while
  that isn't known here.
- **What rests on the key can be approved with another one first, and then it goes on.** Each task and each object on the
  list has a button for it while another root key counts, and each takes a question and a touch of its own. The key that
  goes is never asked. What a node runs of the task is decided anew by the new approval at once, without a question, since
  the old decision ends with its key. The broker says then what still runs there, so what you stopped while the key was
  being looked for stays stopped. The page says not to do this if somebody else may have the key: then it is replaced
  first.
- **Money can't be approved first.** Until the key is replaced both amounts could be spent, and nothing on the screen
  approves an amount outside an order. So it stops, and the page says that the next order asks.

### Asking for a security key

*Added by package P37's third part. Not yet reviewed by the owner.* A person has to find the key and touch it, so what
makes or signs with one answers later, step by step (`RuntimeServiceCore/RootKeys`). One thing at a time asks for a key.

- **What to do stands below every page until it is done**, with the root key that is meant and *Give it up*. It is given up
  too when the window is gone.
- **What is given up does nothing**, also when the key is touched after all: the signature is dropped.
- **The other root key may be the one you have here.** What is signed names its key, so *I have the other one here* drops
  the first, and the next question is for the other one, until the runtime ends. When a root key is replaced there is no
  such choice.
- **A new root key belongs on a security key of its own.** Where a root key of yours was not there to compare, and this
  device doesn't know it, the page says that you could lose both at once, and makes the key only if you say that you are
  sure.
- **What can't be signed any more is asked about anew.** Whoever signs may have forgotten what it prepared. Then it is
  prepared again, and the question comes again too, since the bytes are others.
- **An entry that nothing uses may be left on the security key** when making one fails. It is said, so that you can delete
  it there.
- **You can't approve the same thing with both keys here**, so what a key approved can't be moved to the other one before it
  is replaced. It stops, and is approved again afterwards.

### Bringing in an app

*Added by package P57.* The button *Bring in an app* stands in each task, at a home device that you sit at. What became
of the door ([ADR-142](ADR-142-bringing-in-an-app.md)) is said in the task where it was pressed, and the list of tasks
says where an app waits.

- **The question opens when you press on what waits.** *Not now* leaves the package there until its hour is over. *Drop it*
  is the no, and needs no question.
- **What the maker says is said to be the maker's word**: an app "calls itself" something. The button that opens an app
  has the name that you gave it, or its number.
- **What an app asks for is said in words.** Each interface that NeuronCore provides has its own sentence. For one without
  a sentence there is no question, and so no yes. An import that leads to another app says whether it can change things
  there, and the interface's number.
- **At most eight of the objects are named** in which a new version will run, those in sensitive tasks and those that a
  node may run first. Of the rest it says how many there are, how many of them are in sensitive tasks and how many a
  node may run. Objects that can't be read here are counted too, because they may be made for the app.
- **What the question compares with is in the facts that you say yes to**: the names of the apps you have, and the
  publishers. A publisher is known by an app of theirs, and not by a version that somebody else put beside another
  maker's: a device that was taken over can write such a one.
- **Where nobody signed a version, only your word ties it to the app**, and the question says that.
- **Two versions that were published apart stand below each other**, with what one asks for and the other doesn't. One that
  is not by the app's maker says so and has no button.
- **The version before can be published again** with a button beside the app. Why an app that was published doesn't start is
  not on the screen yet.

### Where work runs

*Added by package P37's second part. Not yet reviewed by the owner.* What placement went by and what it decided
([ADR-094](ADR-094-how-placement-chooses-and-says-why.md), [ADR-095](ADR-095-the-description-of-your-machines.md)). **None of
it lets a machine run anything**, and the page says so. That stays a decision with its own button and, for a node, its
own question.

- **Each machine has a page of what is known of it.** What was measured stands apart from what you typed in: its region,
  what it costs for an hour, and its power. What nobody said is "Not known". What several devices typed apart is all
  shown and said not to count, until you keep one or type another.
- **On an object stands why its last call from this device went where it did**: the machine that came first, and the one
  thing that put it before the next. Below that stands each machine that was left out, with every reason. Where no
  machine fits it says that the call went nowhere. It is this device's own last call: another device may have had another
  reason, and one that made no call says nothing.
- **You prefer a machine among those that may run the object.** Where the one you preferred may no longer, the card says
  that others do it. An object that another task owns is preferred there.
- **What counts is set in four amounts**, not at all, a little, more and most, for each of the four things, below the list
  of your devices. The first press starts from the usual weights (6, 1, 1, 1). They hold for all your devices, on battery
  too, where the usual ones would count power more.
- None of this asks a question. It can be undone by a press, and it only orders machines that were allowed already.

### A device that came back from a backup

*Added by package P50.* While it only reads ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md), "Coming back"), its page is the
first thing in the window, and a button to it stays beside the list of tasks. It says which of the four results was
found, from when each backup is, and which device was suspended. A write that is refused meanwhile says why.

- **Going on is a question and a press**, and the question says what you accept: that a later backup may exist, that a
  part is gone, that a suspension was perhaps not yours. It needs no root key, as the broker's own rule has it.
- What was found stays on the device's card afterwards.
- The page then says what is left to do: remove the lost devices, and give this one a storage node of its own.

### The numbers you write down, and coming back with them

*Added by package P50, not yet reviewed by the owner.* The numbers are those of
[ADR-131](ADR-131-introducing-a-storage-node.md): one for your identity, one for each storage node.

- **A device shows them on one page**, each node's with its address. The page opens by itself after a node was added,
  because that is when a number changes. A node shows its own number too, and for each machine it serves the number of
  the identity, so that the paper can be compared at both places.
- **You type back what you wrote, from the paper.** Only a number that matches is taken as written down. A wrong one is
  said to be wrong, and which of them it is.
- **What was typed back is remembered in your workspace** (`WorkspaceCore/WrittenDown.h`, key 12), by the name of the
  identity, and by the name of the node's keys with its address. A node that was installed anew has other keys, and one
  that moved has another address, so both are asked about again. Two devices that reach one node by different addresses
  each want theirs on the paper, and the last one typed back is the one remembered. It is a reminder and nothing rests on it: any device of yours can write it, and what that takes away is a
  warning.
- **An empty machine asks for both numbers and the address of a node**, and for a second node where you have one. It says
  which node didn't answer, wasn't the one you wrote down, or keeps nothing for that identity.
- **Leaving out the node that knows the latest backup is said to be what it is**, at the moment it doesn't answer: nobody
  then notices an old backup, and whoever blocks that node may want just that.
- **The root keys that can sign are the node's word.** So a refused signature is not blamed on the security key: the page
  says that the node may be at fault. Each node takes its own permission, asked for one after the other.
- **Any of your root keys lets the machine read.** Who lost everything may not know which one they still have, so none is
  named. The one that signed has to sign the event that adds the machine too.
- **What is signed is what the question was made from**, and both questions name the identity by the number on the paper.
  The event that adds the machine names only what it rests on, so there the identity is the one of the permissions.
- **It can be stopped until the machine is made a device.** What was typed is forgotten then, and a key that is touched
  too late signs for nothing.
- **What had no key is read again once the recovery key is open.** Until 2026-12-24 a task stayed shut until the runtime
  started again, although the broker could open it.

## What it leaves

- **The view of a device is of what that device has heard.** An approval that counts here can have been withdrawn
  elsewhere already. The view follows the broker, and shows nothing as decided because it was just asked for.
- **Another program of your account** can open a window that looks like this one. NeuronCore can't stop that on Windows.
- Lifting asks whether all of the work or none of it counts. Choosing up to where is not in the view.
- **A state that comes or goes above the frame moves it.** A press that was under way then counts for nothing, because its
  release is on something else.
- The state of your own screen, what is open and where, is not kept yet (`DeviceScreen` of ADR-087).

## Tests

`Tests/ViewsTests` shows each state on its thing and on no other, holds that a changed byte is a changed question, and
that nothing but the press above is a yes. `Tests/ScreenCoreTests` holds that no list reaches the mark, whatever it
draws. `Tests/SystemTests/ScreenTests.cpp` has two installations show the same workspace, a name given apart, and each
request of the table carried out by pressing. There too the board, compiled by ncc and run by the interpreter, is used
by its button and by keys, and an app that hands over bytes that are no list, imitates a question, draws far beyond its
frame and doesn't end when it is closed gets nowhere. A press on the board at one device shows on the board at the
other, and until it is there the first says what is not yet synced. `Tests/RuntimeServiceCoreTests/AppFrameTests.cpp`
holds whose input is whose. In `ScreenTests` a backup is also made by pressing, first at a storage node that is off and
then at one that is on, and the node is dropped. A node
is added by pressing and typing at both machines, with a wrong number at each, and the backup then goes there. A
machine joins by pressing and typing at both, with the second number first, with the signature first, and with its
broker ended before and just as the second number reaches it. A
device that came back from an unknown backup refuses a new task until the person goes on, also after a power cut. After the loss of every
device an empty machine comes back by pressing and typing what was on paper: with a wrong number first, stopped and
begun again, and with a key touched too late. It then opens an old task with the recovery key, and makes a new one.
