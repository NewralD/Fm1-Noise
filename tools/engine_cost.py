#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""How heavy is engine()? Counts the instructions in its biggest loop (the per-frame one) from build/brusverk.dis.
A static count, inner loops once: a rough guide to the chip's load, not a measurement."""
import re
from pathlib import Path
txt = Path(__file__).resolve().parents[1].joinpath("build/brusverk.dis").read_text()
m = re.search(r"^(?:[0-9a-f]+ )?<?(engine)>?:\n(.*?)(?=^\S*[<\w.]+>?:\n|\Z)", txt, re.M | re.S)
if not m:
    print("engine() not found (inlined?). Labels:", re.findall(r"^\S.*:$", txt, re.M)[-8:])
    raise SystemExit
rows = []
for ln in m[2].splitlines():
    k = re.match(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} )+\s*\t?(.*)$", ln)
    if k:
        rows.append((int(k[1], 16), k[2]))
print("engine():", len(rows), "instructions")
loops = []
for a, t in rows:
    for h in re.findall(r"<[^>]*: ([0-9a-f]+) >", t):
        b = int(h, 16)
        if rows[0][0] <= b < a and "call" not in t:
            n = [x for x in rows if b <= x[0] <= a]
            loops.append((len(n), hex(b), hex(a), sum("div" in x[1] or " / " in x[1] for x in n), sum("call" in x[1] for x in n)))
for l in sorted(set(loops), reverse=True)[:12]:
    print("loop: %d instructions, %s..%s, %d divisions, %d calls" % l)
print("\n".join(t for _, t in rows[-6:]))
