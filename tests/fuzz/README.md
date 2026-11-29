# The NVR image fuzzer

`neura_image_fuzz` (`image_fuzz.cpp`) mutates NVR images and checks what the loader and the runtime do with them. It is phase 2, item 4 of the memory-safety case ([docs/design/MemorySafety031.md](../../docs/design/MemorySafety031.md)).

## What it checks

For each input it:

1. Loads the image with the production loader. A `LoadError` is a correct rejection. Any other exception is a finding.
2. Runs it at tier 0 under small limits: 4,000 steps, 64 frames, 2^16 heap cells, 2^16 handles and 32 tasks.
   - Every host import is bound to a stub. An import whose success type is void succeeds, so programs run past their console output; every other import fails with error 1. No capability is reachable.
3. Runs it again at tier 2, with every block lifted and every program formed at once, and tier 3 on its IR interpreter. Half the inputs use two parallel workers.

**What counts as a finding:**

- a crash, including an AddressSanitizer or UndefinedBehaviorSanitizer report in a sanitized build;
- a hang past 30 seconds;
- an exception from the runtime (an internal error);
- a difference between the two runs in the outcome, the exit status, the trap kind or the step count.

Half the inputs of a campaign run with `NEURA_TIER3_VERIFY=1`. A violation of a Tier 3 verifier rule then aborts the run, which is also a finding.

## Mutations

**Structural.** The fuzzer decodes the image, edits one to four fields, and encodes it again. The fields it edits:

- function result types, further result words, parameter counts and frames;
- a call's result slot and arguments;
- an exit's immediate, target, resume block, state or scheduler operation, arguments, kind and error slot;
- a type's kind or reference;
- a layout's parent or fields;
- a constant's payload or type;
- a block's graph or selector;
- the `TRNS` marks;
- the declared version.

**Byte-level, in place.** Most of these keep the size, so the header and the directory still describe the image:

- bit flips;
- bytes;
- 32-bit values likely to break an index;
- splices from another seed.

The rest insert, erase or truncate.

**Focus.** `--focus` aims a campaign at one area:

| Focus | What it does |
| --- | --- |
| `results` | Overwrites the result type and result-word fields of the first function record in the `FUNC` section, which the writer never encodes out of range |
| `append-run` | Swaps an operand of an existing `append-run` exit for another value of its type, or changes its kind; otherwise plants one with typed operands |
| `kernels` | Swaps an operand of an existing kernel exit, or plants a kernel exit and a `KERN` entry naming a real kernel with random types |
| `hooks` | Plants `hook-enter` and `hook-leave` exits with typed operands |

## Running it

Seeds are `.nvr` files. `make-seeds.py` builds them:

- the trap cases of `tests/backend/runtime-checks`, assembled;
- a few programs, including `seeds/append-runs.nra`, whose standard-library helpers the converter turns into `append-run` exits;
- a copy of `corpus/`.

A sanitized build (`-fsanitize=address,undefined`, as in Tier 2's sanitizer shards) in `build-asan/` makes each memory error a crash that the campaign records:

```sh
python3 tests/fuzz/make-seeds.py --neura build/neura --out build-asan/fuzz-seeds
build-asan/neura_image_fuzz run --seeds build-asan/fuzz-seeds \
    --out build-asan/campaign --seed 1 --hours 1 --focus results
```

A campaign writes these to its `--out` directory:

- each finding, as `findings/<kind>-<seed>-<iteration>.nvr` with its `.log`;
- `rejections.txt`, the distinct loader rejections it reached, with their numbers taken out;
- `interesting/`, the first input of each distinct run outcome mutated from a seed of at most 8 KiB, the candidates for the corpus.

Each input runs in a child process. Everything is a function of `--seed` and the iteration number. Only the campaign's total hours are printed, never the product's speed.

## The corpus

`corpus/` holds minimized images, at most 2 MiB in all, that the CTest entry `image-fuzz-corpus` replays: `neura_image_fuzz replay tests/fuzz/corpus`. Each image is loaded, then run at tier 0 and twice at tier 2. The entry fails if an image no longer loads, on an internal error, or on a difference. Its sanitizer coverage comes from the Tier 2 sanitizer shards.

`corpus/MANIFEST.md` lists, for each file, where it came from, what it pins, and its expected outcome.
