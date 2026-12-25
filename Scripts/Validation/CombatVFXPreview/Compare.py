"""Compare two -Live runs, including contact samples from the actual game."""
from itertools import zip_longest
import json
from pathlib import Path
import sys


def observation(path):
    report = json.loads((path / "report.json").read_text(encoding="utf8"))
    if not report["passed"] or not report["attacks"]:
        raise ValueError(f"Failed capture {path}")
    prefix = "LogProjectJEffectContact: Verbose: "
    samples = []
    with (path / "capture.log").open(encoding="utf8", errors="replace") as log:
        for line in log:
            if prefix in line:
                event = line.split(prefix, 1)[1].strip()
                if event.startswith(("Contact ", "Landing ")):
                    samples.append(event)
    if not any(row.startswith("Contact ") for row in samples):
        raise ValueError(f"Missing contact trace {path}")
    return report, samples


def compare(before, after):
    old, contacts = observation(before)
    new, result = observation(after)
    for field in ("mesh", "preview", "camera", "attacks"):
        if old[field] != new[field]:
            raise ValueError(f"{field} changed from {old[field]} to {new[field]}")
    if contacts != result:
        changed = [(i, a, b) for i, (a, b) in enumerate(zip_longest(contacts, result), 1) if a != b]
        i, a, b = changed[0]
        raise ValueError(f"{len(changed)} differing samples. First at #{i}\nBefore {a}\nAfter  {b}")
    print(f"{old['preview']} / {len(contacts)} samples, camera, montages and hit counts match")


if __name__ == "__main__":
    compare(*map(Path, sys.argv[1:]))
