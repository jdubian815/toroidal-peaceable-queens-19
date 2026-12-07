"""Check ledger coverage and counters without importing the search runner."""
import argparse
from hashlib import sha256
import json
import math
from pathlib import Path


def audit(directory, binary, expected_roots):
    plan = json.loads((directory / "plan.json").read_text())
    size, total = plan["chunk"], plan["planned"]
    if type(size) is not int or type(total) is not int or size <= 0 or total <= 0:
        raise ValueError("invalid coverage plan")
    if expected_roots is not None and total != expected_roots:
        raise ValueError("unexpected coverage size")
    if sha256(binary.read_bytes()).hexdigest() != plan["binary_sha256"]:
        raise ValueError("binary digest mismatch")

    # Treat intervals as explicit ranges to check that successful prefixes
    # tile exactly the claimed subset of the domain.
    expected = {str(start): (start,min(total,start+size)) for start in range(0,total,size)}
    files = {path.stem:path for path in directory.glob("*.json")
             if path.name not in ("plan.json","summary.json")}
    if files.keys() - expected.keys():
        raise ValueError("unexpected checkpoint")
    completed = covered = nodes = witnesses = 0
    cpus, walls = [], []
    for key,(start,end) in expected.items():
        if key not in files:
            continue
        row = json.loads(files[key].read_text())
        reach = row["next"]
        if (row["start"],row["end"]) != (start,end) or type(reach) is not int or not start<=reach<=end:
            raise ValueError(f"invalid checkpoint {key}")
        if type(row["nodes"]) is not int or row["nodes"]<0:
            raise ValueError(f"invalid node count {key}")
        if any(not isinstance(row[k],(int,float)) or not math.isfinite(row[k]) or row[k]<0
               for k in ("cpu","wall")):
            raise ValueError(f"invalid timings {key}")
        modes = row.get("worker_modes",{})
        if (any(k not in ("group","fast","base","pivot") or type(v) is not int or v<0
                for k,v in modes.items()) or sum(modes.values())>reach-start):
            raise ValueError(f"invalid worker coverage {key}")
        completed += reach == end
        covered += reach-start
        nodes += row["nodes"]
        cpus.append(row["cpu"])
        walls.append(row["wall"])
        if "witness" in row:
            w = row["witness"]
            n,k = plan["n"],plan["target"]
            seen = [set(),set()]
            for color,key_name in enumerate(("white","black")):
                for r,c in w[key_name]:
                    if not 0<=r<n or not 0<=c<n or (r,c) in seen[color]:
                        raise ValueError("invalid witness point")
                    seen[color].add((r,c))
            if w["n"]!=n or w["lower"]!=min(map(len,seen)) or w["lower"]<k:
                raise ValueError("invalid witness size")
            for r,c in seen[0]:
                for s,t in seen[1]:
                    if r==s or c==t or (r+c-s-t)%n==0 or (r-c-s+t)%n==0:
                        raise ValueError("attacking witness")
            witnesses += 1
    status = "feasible" if witnesses else "infeasible" if completed==len(expected) else "incomplete"
    checks = dict(completed_roots=covered,nodes=nodes,cpu_seconds=round(math.fsum(cpus),3),
                  worker_wall_seconds=round(math.fsum(walls),3),status=status)
    summary = directory / "summary.json"
    if summary.exists():
        claim = json.loads(summary.read_text())
        for key,value in (plan|checks).items():
            if claim.get(key)!=value:
                raise ValueError(f"summary mismatch for {key}; stop the runner and regenerate its summary")
    return plan | checks | dict(completed_intervals=completed,
                                 unfinished_intervals=len(expected)-completed,witnesses=witnesses)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    p.add_argument("binary",type=Path)
    p.add_argument("--expected-roots",type=int)
    a=p.parse_args()
    print(json.dumps(audit(a.directory,a.binary,a.expected_roots),indent=2))
