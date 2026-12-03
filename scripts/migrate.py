#!/usr/bin/env python3
"""Rewrite one category of retired forms over the whole repository.

A category of the language revision is a set of diagnostic codes whose
machine-applicable fixes rewrite a retired form (docs/lang/Tooling.md, Fixes).
This script applies them with `neura check --fix --fix-only=<codes>` to every
kind of file that holds Neura source, so that one commit is one category:

1. the standard library, one file at a time, with --fix-library (the working
   tree's own library; run from inside the tree, with its own build);
2. the `.nra` files of tests/, examples/ and templates/, in parallel; a file
   that imports another lets the fix reach it too, so the pass repeats until
   nothing changes;
3. Neura source embedded in tests: CMake bracket arguments (`[=[ ... ]=]`),
   Python triple-quoted strings without escapes, and C++ raw strings. A
   block that checks as a program on its own is fixed as one, with typed
   fixes; a block whose only errors are the category's is fixed with
   `--syntax-only`; any other block that holds a site is listed;
4. the ```neura blocks of the Markdown documentation: `check`, `run` and
   `test` blocks as programs, the others with `--syntax-only`. Running text
   is never edited; the lines that mention the retired form (the category's
   `prose` pattern) are listed for the documentation;
5. then, unless --dry-run, the UI expectations of every area it touched are
   re-blessed (`ui-test.py --bless`; `.fixed` files are regenerated there),
   and check-expectation-shift.py checks them against the source edits.

Files that keep the retired form on purpose (its own tests, history) are the
category's `skip` patterns. The script ends with what needs a hand: sites
without a fix, blocks it could not rewrite, files refused, prose to edit.

Usage: migrate.py CATEGORY --neura BIN [--dry-run] [--jobs N] [--paths PREFIX...]

The exit status is 0 when nothing needs a hand and 1 otherwise.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import dataclasses
import fnmatch
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TIMEOUT = 300


@dataclasses.dataclass(frozen=True)
class Category:
    codes: tuple[str, ...]
    # Paths (fnmatch patterns, repository-relative) that keep the old form.
    skip: tuple[str, ...] = ()
    # Running text that mentions the retired form, listed for the docs.
    prose: str | None = None


HISTORY = ("CHANGELOG.md", "docs/design/*030.md", "docs/design/*031.md")

CATEGORIES = {
    # The parser's missing ';' fix: no retired form, but a real fix that
    # exercises every step of the script. Its own tests keep the old text.
    "missing-semicolon": Category(
        codes=("E0201",),
        skip=HISTORY + ("tests/ui/parser/*", "docs/diagnostics/E0201.md", "tests/frontend.cmake"),
    ),
}

# Strings in tests that may hold Neura source, as (pattern, group, raw).
# A raw string is written back as it is; one with escapes is only listed.
EMBEDDED = {
    ".cmake": [re.compile(r"\[(=*)\[\n?(.*?)\]\1\]", re.DOTALL)],
    ".py": [re.compile(r'(?<![\w])(r?)"""(.*?)"""', re.DOTALL), re.compile(r"(?<![\w])(r?)'''(.*?)'''", re.DOTALL)],
    ".cpp": [re.compile(r'R"([^(\s]*)\((.*?)\)\1"', re.DOTALL)],
    ".hpp": [re.compile(r'R"([^(\s]*)\((.*?)\)\1"', re.DOTALL)],
}
NEURA_HINT = re.compile(r"\b(let|func|import:|class|module|enum)\b")


@dataclasses.dataclass
class Report:
    edits: dict[str, int] = dataclasses.field(default_factory=dict)
    changed: set[str] = dataclasses.field(default_factory=set)
    hands: list[str] = dataclasses.field(default_factory=list)
    refused: set[str] = dataclasses.field(default_factory=set)
    prose: list[str] = dataclasses.field(default_factory=list)

    def read(self, where: str, output: str, count_edits: bool = True) -> None:
        """Takes in one `check --fix --dry-run` report."""
        for line in output.splitlines():
            kind, _, rest = line.partition(" ")
            if kind == "edit" and count_edits:
                code = rest.split(" ", 1)[0]
                self.edits[code] = self.edits.get(code, 0) + 1
            elif kind == "nofix":
                self.hands.append(f"{where}: {rest}")
            elif kind == "refused":
                self.refused.add(f"{where}: {rest}")


def neura_command(neura: Path, arguments: list[str], cwd: Path, stdin: str | None = None):
    environment = dict(os.environ, NEURA_GPU="off")
    return subprocess.run([str(neura), *arguments], cwd=cwd, input=stdin, capture_output=True, text=True,
                          timeout=TIMEOUT, env=environment)


def skipped(category: Category, path: str) -> bool:
    return any(fnmatch.fnmatch(path, pattern) for pattern in category.skip)


def tracked(prefixes: list[str]) -> list[str]:
    output = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT)
    names = sorted(entry.decode("utf-8") for entry in output.split(b"\0") if entry)
    return [name for name in names if not prefixes or name.startswith(tuple(prefixes))]


def fix_file(neura: Path, path: str, codes: str, dry_run: bool, library: bool) -> tuple[str, str, bool]:
    """Fixes one file in place; returns (path, the dry-run report, whether it changed)."""
    source = ROOT / path
    before = source.read_bytes()
    flags = ["check", "--fix", f"--fix-only={codes}"] + (["--fix-library"] if library else [])
    # A library file is checked from the tree's root, where --fix-library
    # applies; a program from its own directory, as a user checks it.
    cwd = ROOT if library else source.parent
    argument = str(source) if library else source.name
    report = neura_command(neura, [*flags, "--dry-run", argument], cwd).stdout
    if dry_run:
        return path, report, has_edits(report)
    if has_edits(report):
        neura_command(neura, [*flags, argument], cwd)
    return path, report, source.read_bytes() != before


def fix_text(neura: Path, text: str, name: str, codes: str, whole: bool) -> tuple[str | None, str]:
    """Fixes one block of source; returns (the new text or None, the report).

    `whole`: the block is a program; it is fixed as one when it checks on its
    own, with typed fixes, and otherwise with --syntax-only.
    """
    if whole:
        with tempfile.TemporaryDirectory(prefix="neura-migrate-") as directory:
            path = Path(directory) / name
            path.write_text(text, encoding="utf-8")
            report = neura_command(neura, ["check", "--fix", f"--fix-only={codes}", "--dry-run", name],
                                   Path(directory)).stdout
            if not any(line.startswith("error ") for line in report.splitlines()):
                neura_command(neura, ["check", "--fix", f"--fix-only={codes}", name], Path(directory))
                return path.read_text(encoding="utf-8"), report
    report = neura_command(neura, ["check", "--fix", "--syntax-only", f"--fix-only={codes}", "--dry-run",
                                   "--stdin-filepath", name], ROOT, text).stdout
    fixed = neura_command(neura, ["check", "--fix", "--syntax-only", f"--fix-only={codes}",
                                  "--stdin-filepath", name], ROOT, text).stdout
    return fixed, report


def has_edits(report: str) -> bool:
    return any(line.startswith("edit ") for line in report.splitlines())


def embedded_blocks(path: str, text: str):
    """The candidate blocks of a test file as (start, end, content, raw)."""
    for pattern in EMBEDDED.get(Path(path).suffix, []):
        for match in pattern.finditer(text):
            content = match.group(2)
            if not NEURA_HINT.search(content):
                continue
            raw = path.endswith((".cmake", ".cpp", ".hpp")) or match.group(1) == "r" or "\\" not in content
            yield match.start(2), match.end(2), content, raw


def fix_embedded(neura: Path, path: str, codes: str, dry_run: bool, report: Report) -> None:
    source = ROOT / path
    text = source.read_text(encoding="utf-8")
    pieces = []
    last = 0
    for start, end, content, raw in embedded_blocks(path, text):
        line = text.count("\n", 0, start) + 1
        where = f"{path}:{line} (embedded)"
        fixed, found = fix_text(neura, content, "embedded.nra", codes, whole=True)
        # A block whose errors are not the category's is not Neura source
        # the fix can be trusted with, unless it holds no site at all.
        foreign = any(entry.startswith("error ") for entry in found.splitlines())
        if not has_edits(found) and not any(entry.startswith("nofix ") for entry in found.splitlines()):
            continue
        if foreign or not raw:
            report.hands.append(f"{where}: holds sites of the category but "
                                f"{'has other errors' if foreign else 'is written with escapes'}; edit it by hand")
            continue
        report.read(where, found)
        if fixed is not None and fixed != content:
            pieces.append(text[last:start] + fixed)
            last = end
    if pieces:
        report.changed.add(path)
        if not dry_run:
            source.write_text("".join(pieces) + text[last:], encoding="utf-8")


def fix_markdown(neura: Path, path: str, codes: str, dry_run: bool, report: Report, prose: str | None) -> None:
    spec = importlib.util.spec_from_file_location("check_doc_examples", ROOT / "scripts" / "check-doc-examples.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    source = ROOT / path
    text = source.read_text(encoding="utf-8")
    lines = text.split("\n")
    blocks = {block.line: block for block in module.parse(path, text)}
    inside = set()
    replacements = []
    for index, language, content in module.fenced_blocks(lines):
        end = index + 1 + content.count("\n")
        inside.update(range(index, end + 1))
        if language != "neura":
            continue
        block = blocks.get(index + 1)
        indent = len(lines[index]) - len(lines[index].lstrip(" "))
        body = "\n".join(line[indent:] if line[:indent].strip() == "" else line
                         for line in content.split("\n"))
        whole = block is not None and block.kind in ("check", "run", "test")
        fixed, found = fix_text(neura, body, "example.nra", codes, whole)
        where = f"{path}:{index + 1}"
        if any(entry.startswith("error ") for entry in found.splitlines()) and has_edits(found):
            report.hands.append(f"{where}: a fragment with other errors holds sites; check the edits by hand")
        report.read(where, found)
        if has_edits(found) and fixed is not None and fixed != body:
            new = "\n".join((" " * indent + line) if line else line for line in fixed.split("\n"))
            replacements.append((index + 1, end, new.rstrip("\n").split("\n")))
    if prose:
        pattern = re.compile(prose)
        for number, line in enumerate(lines):
            if number not in inside and pattern.search(line):
                report.prose.append(f"{path}:{number + 1}: {line.strip()[:120]}")
    if replacements:
        report.changed.add(path)
        if not dry_run:
            for first, end, new in reversed(replacements):
                lines[first:end] = new
            source.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("category", choices=sorted(CATEGORIES))
    parser.add_argument("--neura", required=True, type=Path)
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--paths", nargs="*", default=[])
    options = parser.parse_args()
    category = CATEGORIES[options.category]
    codes = ",".join(category.codes)
    neura = options.neura.resolve()
    files = [path for path in tracked(options.paths) if not skipped(category, path)]
    report = Report()

    library = [path for path in files if path.startswith("stdlib/") and path.endswith(".nra")]
    for path in library:
        _, found, changed = fix_file(neura, path, codes, options.dry_run, library=True)
        report.read(path, found)
        if changed:
            report.changed.add(path)

    programs = [path for path in files if path.startswith(("tests/", "examples/", "templates/"))
                and path.endswith(".nra")]
    counted = set()
    for _ in range(1 if options.dry_run else 3):
        before = set(report.changed)
        with concurrent.futures.ThreadPoolExecutor(max_workers=options.jobs) as pool:
            for path, found, changed in pool.map(
                    lambda path: fix_file(neura, path, codes, options.dry_run, library=False), programs):
                # The first pass counts the edits; a later one only finishes
                # what a race between two programs left.
                report.read(path, found, count_edits=path not in counted)
                counted.add(path)
                if changed:
                    report.changed.add(path)
        if report.changed == before:
            break

    for path in files:
        if path.startswith("tests/") and Path(path).suffix in EMBEDDED:
            fix_embedded(neura, path, codes, options.dry_run, report)
    for path in files:
        if path.endswith(".md") and not path.startswith("wiki/"):
            fix_markdown(neura, path, codes, options.dry_run, report, category.prose)

    if not options.dry_run:
        areas = sorted({str(Path(path).parent) for path in report.changed if path.startswith("tests/ui/")})
        for area in areas:
            subprocess.run([sys.executable, str(ROOT / "scripts" / "ui-test.py"), "--neura", str(neura), "--bless",
                            area], cwd=ROOT, check=False, capture_output=True)
        if areas:
            shift = subprocess.run([sys.executable, str(ROOT / "scripts" / "check-expectation-shift.py"), "HEAD",
                                    "--worktree", "--paths", *areas], cwd=ROOT, capture_output=True, text=True)
            if shift.returncode != 0:
                report.hands.append("re-blessed expectations not explained by the source edits:\n" + shift.stdout)

    for code, count in sorted(report.edits.items()):
        print(f"{code}: {count} edits")
    print(f"{len(report.changed)} files {'would change' if options.dry_run else 'changed'}")
    for line in sorted(report.refused):
        print(f"refused: {line}")
    for line in report.hands:
        print(f"needs a hand: {line}")
    for line in report.prose:
        print(f"prose: {line}")
    needs = bool(report.hands or report.refused)
    print(f"{len(report.hands)} sites or blocks need a hand; {len(report.refused)} refusals; "
          f"{len(report.prose)} prose lines to edit in the documentation phase.")
    return 1 if needs else 0


if __name__ == "__main__":
    sys.exit(main())
