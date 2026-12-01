"""B-W9 on the model host: retained growth after mount and unmount cycles.

Builds retained-growth.nra for 100 cycles and for 10,000 cycles
(100,000 clicks, each a turn that updates, renders and commits). Both runs
must end with no open subscription. The short run establishes the smallest
working heap limit. The long run must complete under that limit plus the
allowance for longer decimal counters in the host log. The heap limit checks
reachability at allocation safepoints. The browser host measures listener counts.
"""

import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

NEURA = Path(sys.argv[1]).resolve()
HERE = Path(__file__).resolve().parent
ENV = dict(os.environ, NEURA_GPU="off")
# Cells for longer decimal counters in the long run's log lines.
TEXT_ALLOWANCE = 32


def build(directory, cycles):
    source = (HERE / "retained-growth.nra").read_text()
    marker = "last cycles = 100;"
    if marker not in source:
        sys.exit("retained-growth.nra no longer sets its cycle count")
    program = directory / f"retained-{cycles}.nra"
    program.write_text(source.replace(marker, f"last cycles = {cycles};"))
    image = directory / f"retained-{cycles}.nvr"
    built = subprocess.run([str(NEURA), "build", str(program), "-o", str(image)], capture_output=True, text=True,
                           env=ENV)
    if built.returncode != 0:
        sys.exit(built.stderr)
    return image


def run(image, cycles, heap_limit=None):
    command = [str(NEURA), "run", "--stats"]
    if heap_limit is not None:
        command.extend(["--max-heap-cells", str(heap_limit)])
    command.append(str(image))
    result = subprocess.run(command, capture_output=True, text=True, env=ENV)
    if result.returncode != 0:
        if heap_limit is not None and result.returncode == 137 and re.search(
                r"^.+: trap: heap limit exceeded\b", result.stderr, re.MULTILINE):
            return None
        sys.exit(f"run failed with status {result.returncode}\n{result.stdout}{result.stderr}")
    peak = re.search(r"peak heap cells (\d+)", result.stderr)
    if not peak:
        sys.exit("no heap statistics\n" + result.stderr)
    expected = f"subscriptions 0, value {cycles * 10}"
    if result.stdout.strip() != expected:
        sys.exit(f"expected {expected!r}: subscriptions remain open or clicks were lost\n{result.stdout}")
    cells = int(peak.group(1))
    if heap_limit is not None and cells > heap_limit:
        sys.exit(f"peak heap cells {cells} exceeded the configured limit of {heap_limit}")
    return cells


def minimum_heap(image, cycles):
    low = 1
    high = run(image, cycles)
    while low < high:
        limit = (low + high) // 2
        if run(image, cycles, limit) is None:
            low = limit + 1
        else:
            high = limit
    if run(image, cycles, low) is None:
        sys.exit(f"the {cycles}-cycle run failed at the calibrated heap limit of {low}")
    return low


def main():
    with TemporaryDirectory() as temporary:
        directory = Path(temporary)
        short = build(directory, 100)
        long = build(directory, 10000)
        short_limit = minimum_heap(short, 100)
        budget = short_limit + TEXT_ALLOWANCE
        long_peak = run(long, 10000, budget)
    if long_peak is None:
        sys.exit(f"10,000 mount and unmount cycles exceeded the heap budget of {budget} cells "
                 f"({short_limit} for 100 cycles plus {TEXT_ALLOWANCE} for longer counters)")
    print(f"100-cycle minimum heap limit {short_limit}. "
          f"10,000 cycles completed under {budget} cells with a peak of {long_peak}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
