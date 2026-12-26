#!/usr/bin/env python3
"""Build/FindTestedTree.py: has CI already passed on exactly these files? (ADR-150)

The first job of a run asks this, and the run's other jobs are skipped when the answer is yes. It happens after a merge:
a pull request that had main merged in was tested on the very files that main then holds. It also happens when a commit
changes only Markdown on a branch that changes code as well, which GitHub's own path filter doesn't see.

The files are compared by one hash over the path, the mode and the content of every file in the commit but Markdown,
which no job reads. The workflows and the scripts are among them, so a change of what is tested is a change of the hash.
A run in which every job passed leaves an artifact named for the hash. It counts only when all of this holds:

  - it is a run of this same workflow, and the run as a whole ended in success;
  - its commit came from this repository. A fork's pull request also runs here and can name an artifact as it likes;
  - it is no older than AGE_DAYS_MAX, because the runner's image and its compiler move without a commit.

Anything else, and any answer from GitHub that can't be read, means: test it. A run that was started by hand always
tests, which is how to ask for a second run of the same files.

Writes `artifact=<name>` and `tested=true|false` to $GITHUB_OUTPUT and says why. Exit 0 with either answer; 1 when the
files can't be hashed. Nothing beyond the Python standard library and git.
"""
import datetime
import hashlib
import json
import os
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request

AGE_DAYS_MAX = 3
ANSWER_SECONDS_MAX = 30


def hash_of_files():
  listing = subprocess.run(["git", "ls-tree", "-r", "-z", "--full-tree", "HEAD"], capture_output=True, check=True).stdout
  entries = [entry for entry in listing.split(b"\0") if entry and not entry.endswith(b".md")]
  if not entries:
    raise ValueError("the commit holds no file")
  return hashlib.sha256(b"\0".join(entries)).hexdigest()


def workflow_path():
  """This run's workflow, as .github/workflows/<name>.yml: GitHub gives <owner>/<repository>/<path>@<ref>."""
  return os.environ["GITHUB_WORKFLOW_REF"].partition("@")[0].split("/", 2)[2]


def ask(path):
  request = urllib.request.Request(f"{os.environ['GITHUB_API_URL']}/repos/{os.environ['GITHUB_REPOSITORY']}/{path}", headers={
    "Accept": "application/vnd.github+json", "Authorization": f"Bearer {os.environ['GITHUB_TOKEN']}"})
  with urllib.request.urlopen(request, timeout=ANSWER_SECONDS_MAX) as answer:
    return json.load(answer)


def find_run(artifact, now):
  """The address of the run that passed on these files, or None."""
  for found in ask(f"actions/artifacts?per_page=100&name={urllib.parse.quote(artifact)}")["artifacts"]:
    made = datetime.datetime.fromisoformat(found["created_at"])
    if found["name"] != artifact or now - made > datetime.timedelta(days=AGE_DAYS_MAX):
      continue
    run = ask(f"actions/runs/{int(found['workflow_run']['id'])}")
    if (run["path"].partition("@")[0] == workflow_path() and run["conclusion"] == "success"
        and run["head_repository"]["id"] == run["repository"]["id"]):
      return run["html_url"]
  return None


def main():
  try:
    artifact = f"tested-{hash_of_files()}"
  except (OSError, subprocess.CalledProcessError, ValueError) as error:
    print(f"FindTestedTree: {error}", file=sys.stderr)
    return 1
  run = None
  if os.environ.get("GITHUB_EVENT_NAME") == "workflow_dispatch":
    print("FindTestedTree: started by hand, so everything runs")
  else:
    try:
      run = find_run(artifact, datetime.datetime.now(datetime.timezone.utc))
    except (OSError, urllib.error.URLError, ValueError, KeyError, TypeError) as error:
      print(f"FindTestedTree: GitHub's answer can't be used, so everything runs: {error!r}")
  if run:
    print(f"::notice title=Tested before::These files passed every job in {run}")
  else:
    print(f"FindTestedTree: no run has passed on {artifact}")
  with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
    output.write(f"artifact={artifact}\ntested={'true' if run else 'false'}\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
