#!/usr/bin/env python3
"""Check that a source migration leaves every program's image unchanged.

A change of spelling only (a retired form rewritten by `neura check --fix`)
must build every program of the corpus to the same image. This script builds
each tracked `.nra` file under tests/, examples/ and templates/ (and stdlib/
with --include-stdlib) at two Git revisions, each with its own compiler and
its own standard library, and compares:

1. the images built with `--no-source-map`: byte for byte;
2. the images built with the source map: every section but `SMAP` byte for
   byte, and in `SMAP` every record but its line and column (with
   --exact-source-map, `SMAP` byte for byte too; --ignore-section drops a
   section from the comparison, such as `NAME` for a rename of locals).

Each revision is extracted with `git archive` into the same scratch
directory, one after the other, so that nothing that depends on an absolute
path differs. The compiler finds its standard library beside itself
(`<tree>/build/neura` uses `<tree>/stdlib`), so each binary is staged, with
its `lib/neura`, as `build/neura` of its revision's tree: hard links where
the file system allows them, copies otherwise.

The script prints how many programs it built at both revisions and how many
it could not build at either, and fails when the two sets differ, when a
program exists at only one revision, or when any pair of images differs.

Usage:
  check-migration-images.py BASE TIP --neura BIN [--neura-base BIN]
      [--jobs N] [--shard K/N] [--exact-source-map] [--ignore-section TAG]
      [--include-stdlib] [--scratch DIR] [--paths PREFIX...]

`--neura` is the compiler for TIP, and for BASE too unless --neura-base
names another. `--shard K/N` checks every N-th program from the K-th
(1-based), to split a long run. The exit status is 0 when every check passes
and 1 otherwise.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import io
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORPUS = ("tests/", "examples/", "templates/")
TIMEOUT = 300
HEADER = struct.Struct("<4sHHIIQ")
DIRECTORY = struct.Struct("<4sIQQ")


class ImageError(Exception):
    """An image whose section directory cannot be read."""


def sections(data: bytes) -> dict[str, bytes]:
    """The sections of an NVR image by tag (docs/runtime/NVR.md, File header)."""
    if len(data) < HEADER.size:
        raise ImageError("shorter than the header")
    magic, _major, _minor, _profile, count, size = HEADER.unpack_from(data, 0)
    if magic != b"NEUR" or size != len(data):
        raise ImageError("not an NVR image")
    result = {}
    for index in range(count):
        at = HEADER.size + index * DIRECTORY.size
        if at + DIRECTORY.size > len(data):
            raise ImageError("truncated section directory")
        tag, _flags, offset, length = DIRECTORY.unpack_from(data, at)
        if offset + length > len(data):
            raise ImageError(f"section {tag!r} beyond the end")
        result[tag.decode("ascii", "replace")] = data[offset:offset + length]
    return result


def source_map_without_positions(data: bytes) -> bytes:
    """The `SMAP` section with every record's line and column removed.

    A record is `function:u32, block:u32, path:text, line:u32, column:u32`,
    and the section is a vector of them (docs/runtime/NVR.md, Imports and
    optional source maps).
    """
    if len(data) < 4:
        raise ImageError("SMAP shorter than its count")
    (count,) = struct.unpack_from("<I", data, 0)
    at = 4
    out = bytearray(data[:4])
    for _ in range(count):
        if at + 12 > len(data):
            raise ImageError("truncated SMAP record")
        function, block, length = struct.unpack_from("<III", data, at)
        at += 12
        path = data[at:at + length]
        at += length
        if at + 8 > len(data):
            raise ImageError("truncated SMAP record")
        at += 8
        out += struct.pack("<III", function, block, length) + path
    if at != len(data):
        raise ImageError("trailing bytes after the SMAP records")
    return bytes(out)


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def image_digests(data: bytes, exact_source_map: bool, ignored: set[str]) -> dict[str, str]:
    """What the comparison of two source-mapped images looks at."""
    result = {}
    for tag, body in sections(data).items():
        if tag in ignored:
            continue
        if tag == "SMAP" and not exact_source_map:
            body = source_map_without_positions(body)
        result[tag] = digest(body)
    return result


def compare_digests(base: dict[str, str], tip: dict[str, str]) -> list[str]:
    """The sections that differ, by tag."""
    return sorted(tag for tag in set(base) | set(tip) if base.get(tag) != tip.get(tag))


def tracked_programs(revision: str, include_stdlib: bool, prefixes: list[str]) -> list[str]:
    output = subprocess.check_output(["git", "ls-tree", "-r", "-z", "--name-only", revision], cwd=ROOT)
    roots = CORPUS + (("stdlib/",) if include_stdlib else ())
    names = [entry.decode("utf-8") for entry in output.split(b"\0") if entry.endswith(b".nra")]
    return sorted(name for name in names
                  if name.startswith(roots) and (not prefixes or name.startswith(tuple(prefixes))))


def extract(revision: str, tree: Path) -> None:
    if tree.exists():
        shutil.rmtree(tree)
    tree.mkdir(parents=True)
    archive = subprocess.run(["git", "archive", "--format=tar", revision], cwd=ROOT,
                             capture_output=True, check=True).stdout
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        tar.extractall(tree, filter="data")


def link_or_copy(source: Path, target: Path) -> None:
    try:
        os.link(source, target)
    except OSError:
        shutil.copy2(source, target)


def stage(neura: Path, tree: Path) -> Path:
    """Places `neura`, the tools beside it and its shared libraries in
    `<tree>/build`. `neura build` runs the tool `neurac` from its own
    directory, so the tools come too: `neurac` and every `neura-<tool>`."""
    build = tree / "build"
    build.mkdir(exist_ok=True)
    staged = build / neura.name
    for tool in neura.parent.iterdir():
        name = tool.name
        if tool.is_file() and (tool == neura or name.startswith(("neurac", "neura-"))):
            link_or_copy(tool, build / name)
    libraries = neura.parent / "lib"
    if libraries.is_dir():
        shutil.copytree(libraries, build / "lib", copy_function=link_or_copy, dirs_exist_ok=True)
    return staged


def build_one(neura: Path, tree: Path, name: str, output: Path, exact: bool, ignored: set[str]) -> tuple:
    """Builds one program both ways; returns (status, plain digest, mapped digests, error)."""
    source = tree / name
    key = hashlib.sha1(name.encode("utf-8")).hexdigest()[:16]
    plain = output / f"{key}.plain.nvr"
    mapped = output / f"{key}.mapped.nvr"
    environment = dict(os.environ, NEURA_GPU="off")
    try:
        first = subprocess.run([str(neura), "build", "--no-source-map", source.name, "-o", str(plain)],
                               cwd=source.parent, capture_output=True, timeout=TIMEOUT, env=environment)
        second = subprocess.run([str(neura), "build", source.name, "-o", str(mapped)],
                                cwd=source.parent, capture_output=True, timeout=TIMEOUT, env=environment)
    except subprocess.TimeoutExpired:
        return ("timeout", None, None, "timed out")
    try:
        if first.returncode != 0 or second.returncode != 0:
            status = "fail" if first.returncode != 0 and second.returncode != 0 else "mixed"
            lines = (first.stderr or second.stderr).decode("utf-8", "replace").splitlines()
            return (status, None, None, next((line for line in lines if "error" in line), lines[0] if lines else ""))
        try:
            return ("ok", digest(plain.read_bytes()), image_digests(mapped.read_bytes(), exact, ignored), "")
        except ImageError as error:
            return ("unreadable", None, None, str(error))
    finally:
        for path in (plain, mapped):
            path.unlink(missing_ok=True)


def build_revision(revision: str, neura: Path, scratch: Path, programs: list[str], jobs: int,
                   exact: bool, ignored: set[str]) -> dict[str, tuple]:
    tree = scratch / "tree"
    output = scratch / "out"
    extract(revision, tree)
    output.mkdir(exist_ok=True)
    staged = stage(neura, tree)
    results = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = {pool.submit(build_one, staged, tree, name, output, exact, ignored): name for name in programs}
        for future in concurrent.futures.as_completed(futures):
            results[futures[future]] = future.result()
    shutil.rmtree(tree)
    return results


def compare(base: dict[str, tuple], tip: dict[str, tuple]) -> tuple[list[str], dict[str, int]]:
    """The problems and the counts of a comparison of two runs."""
    problems = []
    counts = {"both": 0, "neither": 0, "one": 0, "plain": 0, "mapped": 0}
    for name in sorted(set(base) | set(tip)):
        if name not in base or name not in tip:
            problems.append(f"{name}: exists only at {'TIP' if name in tip else 'BASE'}")
            continue
        old, new = base[name], tip[name]
        old_built, new_built = old[0] == "ok", new[0] == "ok"
        if not old_built and not new_built:
            counts["neither"] += 1
            if old[0] in ("mixed", "unreadable", "timeout") or new[0] in ("mixed", "unreadable", "timeout"):
                problems.append(f"{name}: BASE {old[0]}, TIP {new[0]}: {old[3] or new[3]}")
            continue
        if old_built != new_built:
            counts["one"] += 1
            failed = new if old_built else old
            problems.append(f"{name}: builds only at {'BASE' if old_built else 'TIP'}: {failed[3]}")
            continue
        counts["both"] += 1
        if old[1] != new[1]:
            counts["plain"] += 1
            problems.append(f"{name}: images without a source map differ")
        differing = compare_digests(old[2], new[2])
        if differing:
            counts["mapped"] += 1
            problems.append(f"{name}: images with a source map differ in {', '.join(differing)}")
    return problems, counts


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("base")
    parser.add_argument("tip")
    parser.add_argument("--neura", required=True, type=Path, help="the compiler built at TIP")
    parser.add_argument("--neura-base", type=Path, help="the compiler built at BASE (default: --neura)")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--shard", default="1/1")
    parser.add_argument("--exact-source-map", action="store_true")
    parser.add_argument("--ignore-section", action="append", default=[])
    parser.add_argument("--include-stdlib", action="store_true")
    parser.add_argument("--scratch", type=Path)
    parser.add_argument("--paths", nargs="*", default=[])
    options = parser.parse_args()
    shard, shards = (int(part) for part in options.shard.split("/"))
    if not 1 <= shard <= shards:
        parser.error("--shard expects K/N with 1 <= K <= N")
    tip_neura = options.neura.resolve()
    base_neura = (options.neura_base or options.neura).resolve()
    revisions = {}
    for label, revision in (("BASE", options.base), ("TIP", options.tip)):
        revisions[label] = subprocess.check_output(["git", "rev-parse", "--verify", f"{revision}^{{commit}}"],
                                                   cwd=ROOT, text=True).strip()
    programs = {label: tracked_programs(revision, options.include_stdlib, options.paths)
                for label, revision in revisions.items()}
    union = sorted(set(programs["BASE"]) | set(programs["TIP"]))[shard - 1::shards]
    selected = set(union)
    ignored = set(options.ignore_section)
    print(f"BASE {revisions['BASE']}, TIP {revisions['TIP']}; {len(union)} programs (shard {shard}/{shards})")
    scratch = options.scratch or Path(tempfile.mkdtemp(prefix="neura-migration-images-"))
    scratch.mkdir(parents=True, exist_ok=True)
    try:
        base = build_revision(revisions["BASE"], base_neura, scratch,
                              [name for name in programs["BASE"] if name in selected], options.jobs,
                              options.exact_source_map, ignored)
        tip = build_revision(revisions["TIP"], tip_neura, scratch,
                             [name for name in programs["TIP"] if name in selected], options.jobs,
                             options.exact_source_map, ignored)
    finally:
        if options.scratch is None:
            shutil.rmtree(scratch, ignore_errors=True)
    problems, counts = compare(base, tip)
    for problem in problems:
        print(problem)
    print(f"Built {counts['both']} programs at both revisions; {counts['neither']} built at neither; "
          f"{counts['one']} at only one. Images differ without a source map: {counts['plain']}; "
          f"with a source map{' (exact)' if options.exact_source_map else ' (positions aside)'}: {counts['mapped']}.")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
