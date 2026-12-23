# TEMPORARY: prints the functions of a dumpbin listing that the diagnosis of HKDF's time is about.
import re
import sys

WANTED = re.compile(r"Hkdf|Hmac|Blake2bStream|Compress|SecureWipe|LocalExpand|FrameExpand|DiagnoseLevels")
blocks = []
name = None
lines = []
with open(sys.argv[1], encoding="utf-16", errors="replace") as listing:
    text = listing.read()
if "\x00" in text or len(text) < 1000:
    with open(sys.argv[1], encoding="utf-8", errors="replace") as listing:
        text = listing.read()
for line in text.splitlines():
    if line and not line.startswith(" ") and line.rstrip().endswith(":"):
        if name is not None:
            blocks.append((name, lines))
        name = line.rstrip()
        lines = []
    elif name is not None:
        lines.append(line)
if name is not None:
    blocks.append((name, lines))
print(f"{len(blocks)} labels in the listing")
for name, lines in blocks:
    if WANTED.search(name):
        print("=== " + name + f" ({len(lines)} lines)")
        shown = lines if len(lines) <= 700 else lines[:350] + ["  ..."] + lines[-350:]
        print("\n".join(shown))
