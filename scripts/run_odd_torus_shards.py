"""Run or resume independent root ranges. Only a completed prefix is committed."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import fcntl
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import time


def save(path, value):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(value, indent=2) + "\n")
    tmp.replace(path)


def check_witness(row):
    n, k = row["n"], row["target"]
    masks = row["masks"]
    if len(masks) != 4 or any(not 0 <= m < 1 << n for m in masks):
        raise ValueError("invalid witness masks")
    colors = [[], []]
    for r in range(n):
        for c in range(n):
            labels = [(mask >> j) & 1 for mask, j in zip(
                masks, (r, c, (r+c) % n, (r-c) % n))]
            if len(set(labels)) == 1:
                colors[labels[0]].append([r, c])
    if min(map(len, colors)) < k:
        raise ValueError("feasible outcome failed direct cell check")
    for i in range(4):
        projection = lambda r,c: (r,c,(r+c)%n,(r-c)%n)[i]
        if {projection(*p) for p in colors[0]} & {projection(*p) for p in colors[1]}:
            raise ValueError("opposite colors share a line")
    return {"n": n, "lower": min(map(len, colors)), "white": colors[1], "black": colors[0]}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    p.add_argument("--status", action="store_true")
    p.add_argument("--binary", type=Path)
    p.add_argument("--jobs", type=int, default=1)
    p.add_argument("--seconds", type=int, default=60)
    p.add_argument("--nodes", type=int, default=8_000_000)
    p.add_argument("--n", type=int, default=19)
    p.add_argument("--target", type=int, default=37)
    p.add_argument("--mode", choices=("base","group","pivot","fast"), default="group")
    p.add_argument("--chunk", type=int, default=100_000)
    p.add_argument("--worker-mode", choices=("group","fast"),
                   help="change pruning on resume while keeping the same group root order")
    args = p.parse_args()
    directory = args.directory
    if args.status:
        config = json.loads((directory / "plan.json").read_text())
    else:
        if args.binary is None or min(args.jobs,args.seconds,args.nodes,args.chunk)<1:
            p.error("--binary and positive resource limits are required")
        if args.worker_mode and args.mode not in ("group","fast"):
            p.error("--worker-mode only applies to group and fast plans")
        worker_mode = args.worker_mode or args.mode
        binary = args.binary.resolve()
        digest = hashlib.sha256(binary.read_bytes()).hexdigest()
        base = [str(binary),str(args.n),str(args.target)]
        probe = json.loads(subprocess.check_output(
            [*base,"1",worker_mode,"0","0"], text=True, timeout=20))
        config = dict(n=args.n,target=args.target,mode=args.mode,chunk=args.chunk,
                      planned=probe["planned"],binary_sha256=digest)
        directory.mkdir(parents=True,exist_ok=True)

    planned, chunk = config["planned"], config["chunk"]
    ranges = [(start,min(start+chunk,planned)) for start in range(0,planned,chunk)]

    def read(start,end):
        path = directory / f"{start}.json"
        default = dict(start=start,end=end,next=start,cpu=0.0,nodes=0,wall=0.0)
        row = json.loads(path.read_text()) if path.exists() else default
        if row["start"]!=start or row["end"]!=end or not start<=row["next"]<=end:
            raise ValueError(f"invalid checkpoint {path}")
        return row

    def summary():
        rows = [read(a,b) for a,b in ranges]
        complete = all(r["next"]==r["end"] for r in rows)
        witnesses = [r["witness"] for r in rows if "witness" in r]
        result = dict(config, completed_roots=sum(r["next"]-r["start"] for r in rows),
                      cpu_seconds=round(sum(r["cpu"] for r in rows),3),
                      worker_wall_seconds=round(sum(r["wall"] for r in rows),3),
                      nodes=sum(r["nodes"] for r in rows),
                      status="feasible" if witnesses else "infeasible" if complete else "incomplete")
        if witnesses:
            result["best"] = max(witnesses,key=lambda r:r["lower"])
        print(json.dumps(result,indent=2))
        return result

    if args.status:
        summary()
        return
    with (directory / "lock").open("a") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX | fcntl.LOCK_NB)
        manifest = directory / "plan.json"
        if manifest.exists() and json.loads(manifest.read_text())!=config:
            raise ValueError("Incompatible search or changed executable")
        save(manifest,config)
        stop = False

        def interrupt(*_):
            nonlocal stop
            stop = True

        signal.signal(signal.SIGINT,interrupt)
        signal.signal(signal.SIGTERM,interrupt)
        deadline = time.monotonic()+args.seconds

        def run(item):
            nonlocal stop
            start,end = item
            row = read(start,end)
            cap = args.nodes
            while not stop and row["next"]<end and time.monotonic()<deadline:
                begin = row["next"]
                # GNU time runs as its own process so concurrent CPU accounting is isolated.
                meter = directory / f".{start}.time"
                command = ["/usr/bin/time","-f","%U %S %e","-o",str(meter),
                           *base,str(cap),worker_mode,str(begin),str(end)]
                with subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                                      text=True,start_new_session=True) as child:
                    try:
                        output, errors = child.communicate(timeout=max(0.1,deadline-time.monotonic()))
                    except subprocess.TimeoutExpired:
                        try:
                            os.killpg(child.pid,signal.SIGKILL)
                        except ProcessLookupError:
                            pass
                        child.communicate()
                        meter.unlink(missing_ok=True)
                        return
                    if child.returncode:
                        raise RuntimeError(f"worker returned {child.returncode}: {errors}")
                out = json.loads(output)
                cpu,sys,elapsed = map(float,meter.read_text().split())
                meter.unlink()
                if (out["n"],out["target"],out["mode"],out["planned"],out["start"],out["end"]) != (
                    args.n,args.target,worker_mode,planned,begin,end
                ) or not begin<=out["next"]<=end:
                    raise ValueError("invalid worker coverage")
                if out["status"]=="feasible":
                    row["witness"]=check_witness(out)
                    stop=True
                elif out["status"]=="infeasible":
                    if out["next"]!=end:
                        raise ValueError("worker claims completion with remaining roots")
                elif out["status"]!="budget":
                    raise ValueError("unknown worker status")
                row.update(next=out["next"],cpu=row["cpu"]+cpu+sys,
                           wall=row["wall"]+elapsed,nodes=row["nodes"]+out["nodes"])
                assigned=row.setdefault("worker_modes",{})
                assigned[worker_mode]=assigned.get(worker_mode,0)+out["next"]-begin
                save(directory / f"{start}.json",row)
                cap = cap*2 if row["next"]==begin else args.nodes

        if not any("witness" in read(a,b) for a,b in ranges):
            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                list(pool.map(run,ranges))
        save(directory / "summary.json",summary())


if __name__ == "__main__":
    main()
