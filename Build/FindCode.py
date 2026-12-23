# TEMPORARY: prints where two functions lie in a dumpbin listing, as offsets from the image's base.
import re
import sys

data = open(sys.argv[1], "rb").read()
text = data.decode("utf-16") if data[:2] in (b"\xff\xfe", b"\xfe\xff") else data.decode("utf-8", errors="replace")
lines = text.splitlines()
for name, label in (("NEURON_OLD_HMAC", "?HmacBlake2b@Crypto@Neuron@@"), ("NEURON_OLD_EXPAND", "?HkdfExpand@Crypto@Neuron@@")):
    for index, line in enumerate(lines):
        if line.startswith(label) and line.rstrip().endswith(":"):
            address = int(re.match(r"\s*([0-9A-Fa-f]+):", lines[index + 1]).group(1), 16)
            print(f"{name}={address - 0x180000000:x}")
            break
