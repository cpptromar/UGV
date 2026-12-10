"""Decode terminal log into CSV. Usage: python raw_capture_decode.py capture.txt > readings.csv"""
import csv, sys, binascii
HEADER = ['record', 'seq', 'tick_ms', 'gpio', 'state', 'frame_ok', 'reasons', 'families', 'N_x100', 'A_x100', 'B_x100', 'C_x100', 'D_x100', 'K_x100', 'temp_c_milli', 'temp_c_quality', 'temp_c_sample_ms', 'temp_c_epoch', 'rh_pct_milli', 'rh_pct_quality', 'rh_pct_sample_ms', 'rh_pct_epoch', 'voc_raw_milli', 'voc_raw_quality', 'voc_raw_sample_ms', 'voc_raw_epoch', 'nox_raw_milli', 'nox_raw_quality', 'nox_raw_sample_ms', 'nox_raw_epoch', 'co2_ppm_milli', 'co2_ppm_quality', 'co2_ppm_sample_ms', 'co2_ppm_epoch', 'scd_temp_c_milli', 'scd_temp_c_quality', 'scd_temp_c_sample_ms', 'scd_temp_c_epoch', 'scd_rh_pct_milli', 'scd_rh_pct_quality', 'scd_rh_pct_sample_ms', 'scd_rh_pct_epoch', 'pm1_milli', 'pm1_quality', 'pm1_sample_ms', 'pm1_epoch', 'pm25_milli', 'pm25_quality', 'pm25_sample_ms', 'pm25_epoch', 'pm4_milli', 'pm4_quality', 'pm4_sample_ms', 'pm4_epoch', 'pm10_milli', 'pm10_quality', 'pm10_sample_ms', 'pm10_epoch', 'nc05_milli', 'nc05_quality', 'nc05_sample_ms', 'nc05_epoch', 'nc1_milli', 'nc1_quality', 'nc1_sample_ms', 'nc1_epoch', 'nc25_milli', 'nc25_quality', 'nc25_sample_ms', 'nc25_epoch', 'nc4_milli', 'nc4_quality', 'nc4_sample_ms', 'nc4_epoch', 'nc10_milli', 'nc10_quality', 'nc10_sample_ms', 'nc10_epoch', 'particle_size_um_milli', 'particle_size_um_quality', 'particle_size_um_sample_ms', 'particle_size_um_epoch', 'co_ppm_milli', 'co_ppm_quality', 'co_ppm_sample_ms', 'co_ppm_epoch', 'voc_index_milli', 'voc_index_quality', 'voc_index_sample_ms', 'voc_index_epoch', 'nox_index_milli', 'nox_index_quality', 'nox_index_sample_ms', 'nox_index_epoch']
writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(HEADER)
valid = bad = 0
with open(sys.argv[1], encoding="ascii", errors="replace") as f:
    for line in f:
        line = line.strip()
        if not line.startswith("RAW1,"): continue
        try:
            body, crc = line.rsplit("*", 1)
            row = body.split(",")
            if len(crc)!=4 or binascii.crc_hqx(body.encode("ascii"), 0xffff)!=int(crc,16) or len(row)!=len(HEADER): raise ValueError()
            for v in row[1:]: int(v)
        except (ValueError, UnicodeError):
            bad += 1
            continue
        writer.writerow(row); valid += 1
print(f"valid={valid} rejected={bad}", file=sys.stderr)
if not valid: sys.exit(1)
