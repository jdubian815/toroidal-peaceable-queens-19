# Toroidal peaceable queens on the 19 × 19 board

[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.24943980.svg)](https://doi.org/10.5281/zenodo.24943980)

The maximum is **32 queens per color**. On the board `(Z/19Z)^2`, no opposite-color pair may share a row, column, or either modular diagonal. [Proof of the reduction and exhaustive decision](PROOF.md) · [32-per-color witness](results/cycle4/t33-lower.json)

The witness passes all 1,024 opposite-color pair checks. Two C++20 implementations exclude 33 queens per color over the same 5,753,948 symmetry-reduced roots:

| Implementation | Completed intervals | Work recorded | Feasible roots |
|---|---:|---:|---:|
| Branch and bound | 58 | 250,200,568,832 search nodes | 0 |
| Independent Gray-code traversal | 576 | 2,930,777,260,032 assignments | 0 |

The [branch-and-bound audit](results/audit/t33.json) and [Gray-code audit](results/gray33/audit.json) document the computations. The primary ledger also includes the completed threshold-34 run. The implementations independently generate the roots and share the mathematical symmetry reduction.

This research was conducted with AI assistance. The code, witness and ledgers are project-generated artifacts. The proof credits related work by reference.

## Citation

jdubian815. (2026). *Toroidal peaceable queens on the 19 × 19 board* (Version 1.0.0) [Software]. Zenodo. [10.5281/zenodo.24943980](https://doi.org/10.5281/zenodo.24943980)

Machine-readable citation metadata is available in [CITATION.cff](CITATION.cff).

## Verify the saved results

Run the following from the root of the extracted v1.0.0 archive. The checksum manifest covers the archived README. Use Bash, Python 3.11+, GNU coreutils and a C++20 compiler on Linux.

```bash
set -euo pipefail
sha256sum -c SHA256SUMS
python3 -B scripts/verify_t19.py results/odd-torus
work=$(mktemp -d)
tar -xzf results/gray33/batches.tar.gz -C "$work"
cp results/gray33/{plan.json,gray} experiments/audit_odd_torus_roots.cpp "$work/"
g++ -O3 -std=c++20 experiments/audit_odd_torus_roots.cpp -o "$work/domain"
"$work/domain" 19 domain > "$work/roots.txt"
python3 scripts/run_t19_gray.py audit "$work" > "$work/audit.json"
cmp results/gray33/audit.json "$work/audit.json"
```

This checks the witness, binary identities, root ordering, coverage and reported outcomes. The saved executables are hashed as data. The ledgers record completed work. Recomputing the decisions requires the runs below.

## Reproduce the enumerations

Each full run can take hours. Use fresh output directories. Repeat the same runner command to resume a partial run. The original builds used GCC 15.2.0 with `-O3 -march=native -std=c++20`.

```bash
set -euo pipefail
repro=$(mktemp -d)
python3 scripts/run_t19_gray.py prepare "$repro/gray33"
python3 scripts/run_t19_gray.py run "$repro/gray33" --jobs 4
python3 scripts/run_t19_gray.py audit "$repro/gray33" > "$repro/gray-audit.json"
cmp results/gray33/audit.json "$repro/gray-audit.json"

g++ -O3 -march=native -std=c++20 experiments/odd_torus_shards.cpp -o "$repro/engine"
# Repeat this runner command until its summary reports infeasible.
python3 scripts/run_odd_torus_shards.py "$repro/primary33" --binary "$repro/engine" \
  --target 33 --mode group --jobs 6 --chunk 100000 --nodes 128000000 --seconds 900
python3 scripts/audit_odd_torus_ledger.py "$repro/primary33" "$repro/engine" \
  --expected-roots 5753948
# Expect status infeasible, completed_intervals 58, and witnesses 0.
```
