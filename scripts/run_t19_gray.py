#!/usr/bin/env python3
"""Prepare, run, and audit the independent n=19, k=33 Gray-code replay."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import fcntl
from hashlib import file_digest
from itertools import islice, zip_longest
import json
from pathlib import Path
import os
import signal
import subprocess
from time import monotonic
import tempfile

REPO = Path(__file__).resolve().parents[1]
ROOTS = 5_753_948
MASKS = 2_930_777_260_032
CHUNK = 10_000
DOMAIN_SHA = "34ec46f7f6da6c17d21b6db91dc2a40292204b698a8175b0d456c99f85a7d9d6"
SOURCE = "audit_odd_torus_roots.cpp"
FLAGS = ["-O3", "-march=native", "-std=c++20"]
STARTS = range(0, ROOTS, CHUNK)


def digest(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def prepare(directory):
    if directory.exists():
        raise ValueError("prepare requires a new output directory")
    source = (REPO / "experiments" / SOURCE).read_bytes()
    directory.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=directory.parent) as temp:
        stage = Path(temp)
        (stage / SOURCE).write_bytes(source)
        subprocess.run(["g++", *FLAGS, SOURCE, "-o", "gray"], cwd=stage, check=True)
        with (stage / "roots.txt").open("wb") as roots:
            subprocess.run([stage / "gray", "19", "domain"], stdout=roots, check=True)
        if digest(stage / "roots.txt") != DOMAIN_SHA:
            raise ValueError("independent domain differs from the audited domain")
        plan = dict(n=19, target=33, roots=ROOTS, chunk=CHUNK, masks=MASKS,
                    domain_sha256=DOMAIN_SHA, binary_sha256=digest(stage / "gray"),
                    source_sha256=digest(stage / SOURCE),
                    flags=FLAGS, compiler=subprocess.check_output(["g++", "--version"], text=True).splitlines()[0])
        (stage / "plan.json").write_text(json.dumps(plan, indent=2) + "\n")
        (stage / "done").mkdir()
        stage.rename(directory)


def plan_ok(directory, verify_hashes):
    plan = json.loads((directory / "plan.json").read_text())
    for key, value in dict(n=19, target=33, roots=ROOTS, chunk=CHUNK, masks=MASKS,
                           domain_sha256=DOMAIN_SHA).items():
        if plan[key] != value:
            raise ValueError(f"invalid plan field {key}")
    if verify_hashes:
        for name, key in (("roots.txt", "domain"), ("gray", "binary"), (SOURCE, "source")):
            if digest(directory / name) != plan[key + "_sha256"]:
                raise ValueError(f"digest mismatch: {name}")


def completed(directory):
    files = {path.name: path for path in (directory / "done").iterdir()}
    expected = {f"{start}.txt": start for start in STARTS}
    if files.keys() - expected.keys():
        raise ValueError("unexpected checkpoint in done/")
    return {expected[name]: path for name, path in files.items()}


def batches(directory):
    with (directory / "roots.txt").open("rb") as stream:
        for start in STARTS:
            rows = list(islice(stream, CHUNK))
            if len(rows) != min(CHUNK, ROOTS - start):
                raise ValueError(f"incomplete root input at {start}")
            yield start, rows
        if stream.read(1):
            raise ValueError("extra root input")


def check_batch(start, inputs, outputs):
    masks = calls = feasible = 0
    for index, (source, output) in enumerate(zip_longest(inputs, outputs), start):
        if source is None or output is None:
            raise ValueError(f"wrong output length at root {index}")
        r, c, count, dp, found = map(int, output.split())
        a, b = r.bit_count(), c.bit_count()
        expected = 2**19 if a*b >= 33 and (19-a)*(19-b) >= 33 else 0
        if (source.split() != [str(r).encode(), str(c).encode()]
                or found not in (0, 1) or not 0 <= dp <= count <= expected
                or (not found and count != expected) or (found and not dp)):
            raise ValueError(f"invalid output at root {index}")
        masks += count
        calls += dp
        feasible += found
    return masks, calls, feasible


def audit(directory, done):
    plan_ok(directory, verify_hashes=True)
    counts = [0, 0, 0]
    roots = 0
    for start, inputs in batches(directory):
        if start in done:
            with done[start].open("rb") as output:
                batch = check_batch(start, inputs, output)
            counts = [a + b for a, b in zip(counts, batch)]
            roots += len(inputs)
    masks, dp, feasible = counts
    if roots == ROOTS and not feasible and masks != MASKS:
        raise ValueError("full-domain mask count mismatch")
    status = "feasible_reported" if feasible else "infeasible" if roots == ROOTS else "incomplete"
    print(json.dumps(dict(status=status, audited_roots=roots, total_roots=ROOTS,
                          audited_batches=len(done), total_batches=len(STARTS),
                          masks=masks, dp_calls=dp, feasible_roots=feasible)), flush=True)
    return status


def run(directory, jobs):
    with (directory / "lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        done = completed(directory)
        if audit(directory, done) != "incomplete":
            return

        stopping = False

        def stop(_sig, _frame):
            nonlocal stopping
            stopping = True

        def search(start, inputs):
            if stopping:
                return False
            began = monotonic()
            result = subprocess.run([directory / "gray", "19", "pairs", "33", "1"],
                                    input=b"".join(inputs), capture_output=True, check=True, start_new_session=True)
            masks, _, feasible = check_batch(start, inputs, result.stdout.splitlines())
            # Stage on the same filesystem; an interrupted write cannot become a checkpoint.
            with tempfile.NamedTemporaryFile(dir=directory, prefix=".batch-", delete=False) as temp:
                temp.write(result.stdout)
                temp.flush()
                os.fsync(temp.fileno())
            Path(temp.name).replace(directory / "done" / f"{start}.txt")
            print(f"committed [{start},{start + len(inputs)}) masks={masks} "
                  f"feasible={feasible} seconds={monotonic() - began:.2f}", flush=True)
            return bool(feasible)

        for sig in (signal.SIGINT, signal.SIGTERM):
            signal.signal(sig, stop)
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            pending = [pool.submit(search, start, inputs)
                       for start, inputs in batches(directory) if not stopping and start not in done]
            try:
                for future in as_completed(pending):
                    if future.result():
                        stopping = True
            finally:
                stopping = True
        audit(directory, completed(directory))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("prepare", "run", "status", "audit"))
    parser.add_argument("directory", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    directory = args.directory.resolve()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.command in ("prepare", "run") and directory.is_relative_to(REPO / "results"):
        parser.error("choose a separate output directory")
    if args.command == "prepare":
        prepare(directory)
    elif args.command == "run":
        run(directory, args.jobs)
    elif args.command == "audit":
        return 0 if audit(directory, completed(directory)) == "infeasible" else 1
    else:
        plan_ok(directory, verify_hashes=False)
        done = completed(directory)
        roots = sum(min(CHUNK, ROOTS - start) for start in done)
        print(json.dumps(dict(recorded_roots=roots, total_roots=ROOTS,
                              recorded_batches=len(done), total_batches=len(STARTS))))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
