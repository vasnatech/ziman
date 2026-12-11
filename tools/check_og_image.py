#!/usr/bin/env python3
"""og-image.png still shows what the example says.

The card is drawn from tests/lang/readme_example.zm and its .out by tools/gen_og_image.py. Those
two files are live -- the home page shows them, `make check` runs them -- so editing the example
would leave the card quoting code the project no longer has, on every link anyone shares.

Drawing it needs a browser, so this cannot redraw to compare. It checks the one thing it can
offline: that the sources hash to what they hashed to when the card was drawn.

    python3 tools/check_og_image.py
"""

import hashlib
import io
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = "tests/lang/readme_example.zm"
EXPECTED = "tests/lang/readme_example.out"
PNG = "websites/ziman.dev/og-image.png"
RECORD = "websites/ziman.dev/og-image.sources"


def main():
    for p in (PNG, RECORD):
        if not os.path.isfile(os.path.join(ROOT, p)):
            print("check_og_image.py: %s is missing -- run tools/gen_og_image.py" % p,
                  file=sys.stderr)
            return 1

    text = "".join(io.open(os.path.join(ROOT, p), encoding="utf-8").read()
                   for p in (SOURCE, EXPECTED))
    now = hashlib.sha256(text.encode("utf-8")).hexdigest()

    recorded = None
    for line in io.open(os.path.join(ROOT, RECORD), encoding="utf-8"):
        if not line.startswith("#") and line.strip():
            recorded = line.split()[0]
            break
    if recorded is None:
        print("check_og_image.py: %s records no hash" % RECORD, file=sys.stderr)
        return 1

    if recorded != now:
        print("check_og_image.py: %s and %s have changed since og-image.png was drawn\n"
              "                   recorded %s\n                   now      %s\n"
              "                   redraw it: python3 tools/gen_og_image.py"
              % (SOURCE, EXPECTED, recorded[:16], now[:16]), file=sys.stderr)
        return 1

    print("check_og_image.py: og-image.png matches %s and its output" % SOURCE)
    return 0


if __name__ == "__main__":
    sys.exit(main())
