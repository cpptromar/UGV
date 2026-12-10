import binascii
import pathlib
import sys
import unittest
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'Receiver'))
from phoenix_receiver import Receiver, decode

# Fixtures emitted by actual C encoder, not a hand-written equivalent.
FIXTURES = pathlib.Path(sys.argv.pop(1)).read_bytes().splitlines(keepends=True)

def packet(seq,tick,bench=1,gpio=3,status=11,det=3):
    p=f'PHX1,{seq},{tick},{bench},{gpio},{det},{status},10,10,31,400,1920,1920,1920,1920,1920'.encode()
    return p+b'*'+f'{binascii.crc_hqx(p,0xffff):04X}\n'.encode()

class Protocol(unittest.TestCase):
    def test_c_interop(self):
        f=decode(FIXTURES[0]); self.assertEqual(f.scores,(4,19.2,19.2,19.2,19.2,19.2))
        self.assertEqual(f.gpio,3); self.assertTrue(f.tie)
        r=Receiver(); self.assertTrue(r.ingest(FIXTURES[0],0,3)); self.assertEqual(r.status(0),'ACQUIRING')
        self.assertTrue(r.ingest(FIXTURES[1],1,3)); self.assertEqual(r.status(1),'BENCH ONLY: A (TIE)')
        self.assertEqual(r.status(4.1),'STALE')
    def test_corruption_and_mismatch(self):
        r=Receiver(); self.assertFalse(r.ingest(FIXTURES[0].replace(b'1920',b'1921',1),0))
        self.assertFalse(r.ingest(FIXTURES[0],1,4)); self.assertEqual(r.status(1),'GPIO mismatch')
    def test_duplicate_gap_and_recovery(self):
        r=Receiver(); r.ingest(packet(1,1000),0); r.ingest(packet(2,2000),1)
        self.assertFalse(r.ingest(packet(2,2000),2)); self.assertNotIn('BENCH ONLY',r.status(2))
        r.ingest(packet(5,5000),3); self.assertEqual(r.status(3),'ACQUIRING')
        r.ingest(packet(6,6000),4); self.assertIn('BENCH ONLY',r.status(4))
        r.ingest(packet(1,1000),5); self.assertEqual(r.status(5),'ACQUIRING')
    def test_no_data_and_guarded(self):
        r=Receiver(); r.ingest(packet(1,1000,status=5),0); r.ingest(packet(2,2000,status=5),1)
        self.assertEqual(r.status(1),'UNAVAILABLE')
        r.ingest(packet(3,3000,bench=0,gpio=0),2); r.ingest(packet(4,4000,bench=0,gpio=0),3)
        self.assertEqual(r.status(3),'ADVISORY ONLY: UNKNOWN')
    def test_wrap(self):
        r=Receiver(); r.ingest(packet(0xffffffff,0xffffff00),0); r.ingest(packet(0,744),1)
        self.assertIn('BENCH ONLY',r.status(1))
    def test_schema(self):
        for bad in (b'',b'garbage\n',packet(1,1000,gpio=8),packet(1,1000,det=7)):
            with self.assertRaises(ValueError): decode(bad)

if __name__=='__main__': unittest.main()
