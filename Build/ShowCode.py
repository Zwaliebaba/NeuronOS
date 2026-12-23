# TEMPORARY: prints the functions of a dumpbin listing that the diagnosis of HKDF's time is about.
import re
import sys

WANTED = re.compile(sys.argv[2] if len(sys.argv) > 2 else r"Hkdf|Hmac|Blake2bStream|Compress|SecureWipe|FrameExpand")
blocks = []
name = None
lines = []
data = open(sys.argv[1], "rb").read()
text = data.decode("utf-16") if data[:2] in (b"\xff\xfe", b"\xfe\xff") else data.decode("utf-8", errors="replace")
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
