import pathlib,sys,unittest
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'Receiver'))
from evaluate import evaluate
from collections import Counter
import binascii

def pkt(gpio=3,status=9):
    p=f'PHX1,1,1000,1,{gpio},3,{status},0,10,31,400,5000,1000,1000,1000,1600'.encode()
    return (p+b'*'+f'{binascii.crc_hqx(p,65535):04X}'.encode()).decode()
class Evaluation(unittest.TestCase):
    def test_counts(self):
        rows=[dict(trial_id='1',truth='A',packet=pkt()),dict(trial_id='1',truth='A',packet=pkt()),dict(trial_id='2',truth='A',packet=pkt(status=11)),dict(trial_id='3',truth='B',packet='bad')]
        m,v,r,t=evaluate(rows)
        self.assertEqual(m['A','A'],2); self.assertEqual(v['A','A'],1)
        self.assertEqual(v['A','UNKNOWN'],1); self.assertEqual(v['B','UNKNOWN'],1); self.assertEqual((r,t),(1,1))
    def test_empty(self): self.assertEqual(evaluate([]),(Counter(),Counter(),0,0))
if __name__=='__main__': unittest.main()
