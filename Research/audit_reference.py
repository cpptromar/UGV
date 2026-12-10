#!/usr/bin/env python3
"""Audit source records, not a fit to Phoenix ambient sensor observations."""
import csv
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median

rows = list(csv.DictReader((Path(__file__).parent / 'phoenix_fire_reference_dataset.csv').open(encoding='utf-8-sig')))
print(f'Records: {len(rows)}; unique source URLs: {len({r["source_url"] for r in rows})}')
print('Primary classes:', dict(sorted(Counter(r['nfpa_class_primary'] for r in rows).items())))
print('Contextual C records:', sum(r['nfpa_class_contextual']=='C' for r in rows))
for label, numerator, status in [('CO/CO2 molar equivalent','co_yield_kg_per_kg','co_yield_status'),('soot/CO2 mass yield','soot_yield_kg_per_kg','soot_yield_status')]:
    groups = defaultdict(list)
    for r in rows:
        if r[status]!='measured' or not r[numerator] or not r['co2_yield_kg_per_kg']: continue
        v = float(r[numerator])/float(r['co2_yield_kg_per_kg'])
        if label.startswith('CO/'): v *= 44.0095/28.0101
        groups[r['nfpa_class_primary'],r['project']].append(v)
    print('\n'+label)
    for (c,p),v in sorted(groups.items()):
        print(f'{c} | {p} | n={len(v)} | min={min(v):.8g} median={median(v):.8g} max={max(v):.8g}')
    print('Total by class:',dict(sorted(Counter({c:sum(len(v) for (cc,_),v in groups.items() if cc==c) for c,_ in groups}).items())))
print('\nDo not treat soot yield as SPS30 ambient PM mass or published VOC mass as SGP41 index.')
print('No matched six-state Phoenix recordings, no independent classification accuracy estimate.')
