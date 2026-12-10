import csv, subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[1]
r = subprocess.run([sys.executable, str(root / 'Receiver/raw_capture_decode.py'), sys.argv[1]], capture_output=True, text=True, check=True)
rows = list(csv.DictReader(r.stdout.splitlines()))
assert len(rows) == 1 and 'rejected=1' in r.stderr
v = rows[0]
assert v['co_ppm_milli']=='9000' and v['co_ppm_epoch']=='2'
assert v['pm25_milli']=='1100000' and v['pm25_epoch']=='3'
assert v['co2_ppm_milli']=='-2147483648' and v['co2_ppm_sample_ms']=='5000'
assert v['A_x100']=='5442' and v['gpio']=='3'
print('PASS: raw capture round trip, degraded CO, saturated PM, missing CO2, CRC rejection')
