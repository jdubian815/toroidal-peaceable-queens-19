"""Check the frozen witness and the two completed group-mode ledgers."""
import json
from pathlib import Path
import sys

from audit_odd_torus_ledger import audit


def require(condition, message):
    if not condition:
        raise ValueError(message)


root = Path(__file__).resolve().parents[1]
witness = json.loads((root / 'results/cycle4/t33-lower.json').read_text())
require(witness['n'] == 19 and witness['lower'] == 32, 'witness parameters')
white, black = witness['white'], witness['black']
for points in (white, black):
    require(len(points) == 32, 'witness count')
    for r, c in points:
        require(all(type(x) is int and 0 <= x < 19 for x in (r, c)), 'coordinate')
    require(len(set(map(tuple, points))) == 32, 'duplicate point')
for r, c in white:
    for s, t in black:
        require(all(x % 19 for x in (r-s, c-t, r+c-s-t, r-c-s+t)), 'opposite-color attack')
print('witness: 32 + 32, 1024 pairs checked')

for target in (33, 34):
    ledger = root / f'results/cycle5/t{target}'
    result = audit(ledger, Path(sys.argv[1]), 5_753_948)
    require((result['n'], result['target'], result['chunk'], result['mode'])
            == (19, target, 100_000, 'group'), 'unexpected parameters')
    require(result['status'] == 'infeasible' and result['completed_intervals'] == 58,
            'incomplete ledger')
    for checkpoint in ledger.glob('[0-9]*.json'):
        row = json.loads(checkpoint.read_text())
        require(row['worker_modes'] == {'group': row['end'] - row['start']},
                'unexpected worker coverage')
    expected = json.loads((root / f'results/audit/t{target}.json').read_text())
    require(result == expected, 'audit mismatch')
    print(json.dumps(result))
