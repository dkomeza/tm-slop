#!/usr/bin/env python3
"""Summarise logs written by host/sim.  usage: report.py log..."""
import re, sys, collections
for f in sys.argv[1:]:
    txt = open(f).read()
    rows = [l for l in txt.splitlines() if " pop=" in l]
    g = lambda k: [float(re.search(k + r"= *(-?[\d.]+)", l).group(1)) for l in rows]
    avg = [float(x) for x in re.findall(r"avg +(\d+)", txt)]
    low = [float(x) for x in re.findall(r"min +(\d+)", txt)]
    h = float(rows[-1].split("h")[0]); nov = [x for x in g("nov") if x >= 0]
    q = len(nov) // 4 or 1
    births, kills = g("births"), g("kills")
    print(f"{f.split('/')[-1]}: {h/24:.1f} days, mean pop {sum(avg)/len(avg):.0f} (hourly means {min(avg):.0f}-{max(avg):.0f}, lowest ever {min(low):.0f}), "
          f"species>=5 cells {sum(g('sp'))/len(rows):.1f}, ever {g('ever')[-1]:.0f}, births {births[-1]:.0f}, kills {kills[-1]:.0f}, "
          f"hours with hunting {sum(b-a>20 for a,b in zip(kills,kills[1:]))/max(1,len(kills)-1):.0%}, slow hours {sum(v<.02 for v in g('v'))/len(rows):.0%}, "
          f"eras {dict(collections.Counter(re.findall(r'cause=(\w+)', txt)))}, novelty first quarter {sum(nov[:q])/q:.1f} last {sum(nov[-q:])/q:.1f} min {min(nov):.1f}")
