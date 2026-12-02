#!/usr/bin/env python3
"""Started TCP writes over loopback (Std.Net.TcpPending), in every tier setting.

loopback/cancel-write.nra cancels a started 4 MiB write to a peer that never
reads, and its wait() must return reporting the bytes sent; then a started
4 MiB write to a peer that reads completes in several host writes. Each tier
setting runs it live with --record and replays the trace with every
capability denied in the same setting; output and status must be the same
everywhere.
"""

import argparse
import os
import pathlib
import subprocess
import tempfile

EXPECTED = ("cancelled write: Cancelled, reports the bytes sent\n"
            "full write: Ok\n"
            "peer received 4194304 of 4194304 bytes\n")

TIERS = (
    ("tier 0", ["--tier=0"], {}),
    ("tier 1", ["--tier=1"], {}),
    ("tier 2", ["--tier=2", "--jit=off"], {}),
    ("tier 2 with the JIT", ["--tier=2", "--jit=on"], {}),
    ("NEURA_TIER3=off, tier 2 with the JIT", ["--tier=2", "--jit=on"], {"NEURA_TIER3": "off"}),
)


def run(command, environment=None):
    result = subprocess.run(command, text=True, capture_output=True, timeout=300,
                            env={**os.environ, **(environment or {})})
    assert result.returncode == 0, (command, result.returncode, result.stdout, result.stderr)
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--neura", type=pathlib.Path, required=True)
    args = parser.parse_args()
    here = pathlib.Path(__file__).parent
    with tempfile.TemporaryDirectory(prefix="neura-tcp-started-") as directory:
        root = pathlib.Path(directory)
        image = root / "cancel-write.nvr"
        run([str(args.neura), "build", str(here / "loopback" / "cancel-write.nra"), "-o", str(image)])
        for label, options, environment in TIERS:
            trace = root / "cancel-write.trace"
            live = run([str(args.neura), "run", "--allow-net", *options, "--record", str(trace), str(image)],
                       environment)
            assert live == EXPECTED, (label, live)
            replayed = run([str(args.neura), "run", "--deny-all", *options, "--replay", str(trace), str(image)],
                           environment)
            assert replayed == EXPECTED, (label, "replay", replayed)
            writes = sum(1 for line in trace.read_text().splitlines()
                         if line.startswith("request neura.net.write 2 ") and line.endswith(" started"))
            assert writes >= 3, (label, "the full write took several started host writes", writes)
            print(f"  {label}: output and replay identical, {writes} started writes", flush=True)
        print("PASS a cancelled started write returns, and a full one completes, in every tier with replay",
              flush=True)


if __name__ == "__main__":
    main()
