#!/usr/bin/env python3
"""RunOldVersions.py: one machine's part of the run with short days (Design/Demonstrator.md, "Old versions, with short days").

NeuronCore gives up the content of a version 90 days after it was replaced, unless it was itself the value for 90 days
(ADR-130). Here the object store of both machines counts three seconds as a day, so that both can be seen in one sitting.
It runs from the package that Build/PrepareOldVersions.py makes, on each of the two machines, as an administrator:

  python RunOldVersions.py first      on the one machine, which decides the ledger
  python RunOldVersions.py second     on the other one
  python RunOldVersions.py clean      what a closed window left

Start both within a minute of each other. They find each other on the network, and then need nobody for half an hour:
each writes four times, waits, looks at what its store gave up, writes once more, waits and looks again, and writes a last
time on what is left. Or say where they are, on both: --address <this machine> --peer <the other one>.

EVERY KEY IN THE PACKAGE IS PUBLIC. Run it on a private network only, between machines you own.

Exit 0 when everything was as it should be; 1 when it was not; 2 on a usage error. Nothing beyond the Python standard library.
"""
import argparse
import ctypes
import sys
import time

sys.dont_write_bytecode = True
import RunDemonstrator as demonstrator  # beside this file, in Build/ and in the package
import RunInstallation as base
from RunDemonstrator import Failure, note

PACKAGE = base.PACKAGE
RUN = base.RUN
TOOL = base.TOOL
ISSUED_AT = PACKAGE / "IssuedAt.txt"  # the moment both machines write their installations for
MACHINES = ("first", "second")
PROGRAMS = {machine: PACKAGE / f"Programs-{machine}" for machine in MACHINES}
RULES = ("in", "finding")
FIRST_ROUNDS = 4  # each round is one write of each machine
# A day is three seconds (Tools/ShortDayStore/ShortDays.h), so the 90 days take 270. Before they begin and after they end the
# store looks once a minute, asks its broker and the device that decides, and lets go at the look after that.
SETTLING_SECONDS = 600
# Between two writes. A store notes the day of a write once it keeps a count of its days, which it does after its first day,
# and what was written without a noted day stays for good (ADR-130). So each life of the installation has to outlast a day.
PAUSE_SECONDS = 10
CALLER_SECONDS_MAX = 180
LINGER_SECONDS = 150  # the other machine may be this much behind, and its last write needs this one
RUN_SECONDS_MAX = 2400
# Of the versions in the order they were made, by place: the value during the first wait, the one that the two writes
# after it replaced at once, and the value during the second wait.
STOOD_LONG = 2 * FIRST_ROUNDS - 1
STOOD_BRIEFLY = STOOD_LONG + 1
STANDS_NOW = STOOD_LONG + 2
# What came before the store's first look stays, because nobody saw how long it stood: with days this short that is the
# first round, and on a slow machine the second.
GONE_MIN = 3


class Version:
  def __init__(self, line):
    self.name, content, stood = line.split()
    self.is_gone = content == "gone"
    self.has_stood_long = stood == "long"


def read_versions(half):
  """What this machine's store, whose installation is stopped, says of the ledger's versions, and how many chunks went."""
  *lines, last = base.fixture(["--versions", str(half.folder)]).splitlines()
  return [Version(line) for line in lines], int(last.rsplit(" ", 1)[1])


def print_versions(versions, chunk_count):
  for place, version in enumerate(versions):
    what = "gone" if version.is_gone else "kept, it is the value" if version is versions[-1] else \
        "kept, it stood for 90 days or was there before the store began to look" if version.has_stood_long else "kept"
    note(f"version {place + 1:2}  {version.name[:12]}  {what}")
  note(f"{sum(version.is_gone for version in versions)} of {len(versions)} versions are gone, with {chunk_count} chunks of content")


def judge(versions, chunk_count, is_second_look):
  """Raises Failure where what is gone is not what should be. The other machine may have written once more already."""
  print_versions(versions, chunk_count)
  needed = STANDS_NOW if is_second_look else STOOD_LONG
  if len(versions) <= needed:
    raise Failure(f"there should be {needed + 1} versions by now. The other machine's writes did not arrive")
  gone = [place for place, version in enumerate(versions) if version.is_gone]
  if any(versions[place].has_stood_long for place in gone):
    raise Failure("a version that stood for 90 days is gone")
  if any(place >= needed for place in gone):
    raise Failure("the value is gone")
  if len(gone) < GONE_MIN or chunk_count < len(gone):
    raise Failure("the versions that were replaced quickly did not go")
  if is_second_look:
    if versions[STOOD_LONG].is_gone or not versions[STOOD_LONG].has_stood_long:
      raise Failure(f"version {STOOD_LONG + 1} was the value for 90 days, and the store does not say that it stays")
    if not versions[STOOD_BRIEFLY].is_gone:
      raise Failure(f"version {STOOD_BRIEFLY + 1} was replaced at once, and did not go")


def wait_for_days():
  """Waits for the 90 days, and says every other minute how long it still takes."""
  end = time.monotonic() + SETTLING_SECONDS
  while (left := end - time.monotonic()) > 0:
    note(f"the days pass: {left / 60:.0f} more minutes. Nothing to do")
    time.sleep(min(left, 120))


class Machine:
  """This machine's installation, which is stopped and started again for every write."""

  def __init__(self, half, programs):
    self._half = half
    self._programs = programs
    self.installation = None

  def start(self):
    self.installation = demonstrator.start(self._half, self._programs)

  def stop(self):
    installation, self.installation = self.installation, None
    if installation is None:
      return
    status = installation.stop()
    if status != 0:
      raise Failure(f"the {self._half.name} " + ("had to be ended" if status is None else f"stopped with status {status}"))

  def await_write(self):
    """The caller ends well once its write is at the other machine too. Then a few of the short days pass."""
    if not self.installation.wait_for(base.CALLER_ENDED, CALLER_SECONDS_MAX):
      raise Failure("the program did not write, or the other machine did not take it. Its lines above say how far it came")
    time.sleep(PAUSE_SECONDS)

  def write_again(self, look=None):
    """Stops, looks at what the store holds if that is asked, and writes once more on it."""
    self.stop()
    if look is not None:
      look(*read_versions(self._half))
    if not base.joined_step(self._half, "start"):
      raise Failure("the installation does not hold what its program needs to write")
    self.start()
    self.await_write()


def follow(machine):
  """The whole run on one machine."""
  machine.start()
  machine.await_write()
  for _ in range(FIRST_ROUNDS - 1):
    machine.write_again()
  note("both machines have written, and each write replaced the one before it at once. Now 90 days pass, in short")
  wait_for_days()
  machine.write_again(lambda versions, chunk_count: judge(versions, chunk_count, False))
  note("the last version stood for 90 days before these writes replaced it, so it has to stay. The first of the new two may go")
  wait_for_days()
  machine.write_again(lambda versions, chunk_count: judge(versions, chunk_count, True))
  note(f"the machine started again without those versions, read the value and wrote on. {LINGER_SECONDS} seconds more for the other one")
  time.sleep(LINGER_SECONDS)
  machine.stop()


def find(role):
  """This machine's address and the other's, once both scripts run."""
  other = MACHINES[1 - MACHINES.index(role)]
  note(f"looking for the other machine. Start its part there now: python RunOldVersions.py {other}")
  result = base.powershell(f"New-NetFirewallRule -DisplayName {base.quote(base.rule_name(role_name(role), 'finding'))} "
                           f"-Group {base.quote(base.RULE_GROUP)} -Protocol UDP -Direction Inbound -Action Allow "
                           f"-Profile Private,Domain -LocalPort {base.FINDING_PORT} -RemoteAddress LocalSubnet | Out-Null")
  if result.returncode != 0:
    raise Failure(f"Windows did not add a firewall rule. Give --address and --peer on both. It says:\n{result.stderr.strip()}")
  try:
    own, peer = base.find_other(role == "first", base.package_commit(), base.own_addresses())
  finally:
    base.remove_rules(role_name(role), ("finding",))
  note(f"found: this machine is {own}, the other one is {peer}")
  return (own, base.PORT_DEFAULT), (peer, base.PORT_DEFAULT)


def role_name(role):
  """What the firewall rules of this run are called by, which are not those of the two-machine test."""
  return f"old versions {role}"


def write_installations(role):
  """Both machines write both installations, for one moment and from one seed, and each keeps its own."""
  for machine in MACHINES:
    base.remove_folder(RUN / machine)
    (RUN / machine).mkdir(parents=True)
  base.fixture(["--seed", str(base.SEED), "--time", ISSUED_AT.read_text(encoding="ascii").strip(), "--both-ways", "--both-home",
                "--center", str(RUN / "first"), "--edge", str(RUN / "second"), "--merge", str(TOOL / "Tally.component"),
                "--central", str(TOOL / "Ledger.component"), "--caller", str(TOOL / "Caller.component")])
  base.remove_folder(RUN / MACHINES[1 - MACHINES.index(role)])


def run(role, own, peer):
  ctypes.WinDLL("kernel32").AllocConsole()  # fails if there is a console, which is what stopping an installation needs
  programs = PROGRAMS[role]
  base.remove_rules(role_name(role), RULES)  # what an earlier run left, if its window was closed
  base.check_network(own, peer)
  half = base.Half(role, own, peer)
  machine = Machine(half, programs)
  added = []
  try:
    write_installations(role)
    base.grant_libraries(programs)
    if peer[0].is_loopback:
      added = demonstrator.exempt_gates((half,))
    base.open_gate(role_name(role), "in", own, peer[0], (peer[1],), programs)
    follow(machine)
    note("the run passed on this machine")
    return 0
  except KeyboardInterrupt:
    note("stopped before the end")
    return 1
  finally:
    if machine.installation is not None:
      machine.installation.stop()
    base.remove_rules(role_name(role), RULES)
    demonstrator.remove_exemptions(added)


def clean():
  for role in MACHINES:
    base.remove_rules(role_name(role), RULES)
    if (RUN / role).exists():
      sid = demonstrator.gate_sid(base.Half(role, None, None))
      if demonstrator.is_exempt(sid):
        demonstrator.remove_exemptions([sid])
  note("the firewall rules and loopback exemptions of this package are gone")
  return 0


def main():
  parser = argparse.ArgumentParser(description="One machine's part of the run with short days.")
  parser.add_argument("role", choices=(*MACHINES, "clean"))
  parser.add_argument("--address", type=base.read_endpoint, help="this machine's address on the network, with :port if not 4100")
  parser.add_argument("--peer", type=base.read_endpoint, help="the other machine's")
  arguments = parser.parse_args()
  if (arguments.address is None) != (arguments.peer is None):
    parser.error("--address and --peer go together")
  if arguments.address is not None and arguments.address[0].version != arguments.peer[0].version:
    parser.error("--address and --peer are both IPv4 or both IPv6")
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    if not ctypes.WinDLL("shell32").IsUserAnAdmin():
      raise Failure("this changes the Windows firewall, which takes an administrator. Right-click your command prompt in the\n"
                    "Start menu, choose 'Run as administrator', go to this folder and run this again")
    if arguments.role == "clean":
      return clean()
    launcher = PROGRAMS[arguments.role] / "Launcher.exe"
    if not launcher.exists() or not ISSUED_AT.exists():
      raise Failure(f"{PACKAGE} is not the package that PrepareOldVersions.py makes")
    if demonstrator.program_machine(launcher) != demonstrator.native_machine():
      raise Failure("these programs are built for another processor than this PC has. Build and prepare on this PC itself")
    note(f"this package was made from commit {base.package_commit()}")
    own, peer = (arguments.address, arguments.peer) if arguments.address is not None else find(arguments.role)
    return run(arguments.role, own, peer)
  except Failure as failure:
    print(f"RunOldVersions: {failure}", file=sys.stderr)
    return 1
  except KeyboardInterrupt:
    return 1


if __name__ == "__main__":
  sys.exit(main())
