"""Reference decoder for optional PHX1 UART diagnostic frames. No actuator interface."""
from dataclasses import dataclass
import binascii
import sys
import time

STATES = ('UNKNOWN', 'PREP', 'N', 'A', 'B', 'C', 'D', 'K')

@dataclass(frozen=True)
class Frame:
    seq: int
    tick: int
    bench: int
    gpio: int
    detector: int
    status: int
    reasons: int
    families: int
    mask: int
    scores: tuple

    @property
    def tie(self): return bool(self.status & 2)

    @property
    def no_data(self): return bool(self.status & 4)


def decode(line):
    if isinstance(line, str): line = line.encode('ascii')
    if not 8 <= len(line) <= 160 or not line.endswith(b'\n'):
        raise ValueError('length or delimiter')
    payload, sep, crc = line.rstrip(b'\r\n').partition(b'*')
    if not sep or len(crc) != 4 or any(c not in b'0123456789ABCDEFabcdef' for c in crc):
        raise ValueError('CRC format')
    if binascii.crc_hqx(payload, 0xffff) != int(crc,16): raise ValueError('CRC mismatch')
    fields = payload.split(b',')
    if len(fields) != 16 or fields[0] != b'PHX1' or not all(x.isdigit() for x in fields[1:]):
        raise ValueError('schema')
    seq,tick,bench,gpio,det,status,reasons,families,mask,*scores = map(int,fields[1:])
    if not (0<=seq<=0xffffffff and 0<=tick<=0xffffffff and bench in (0,1) and
            0<=gpio<=7 and 0<=det<=6 and 0<=status<=31 and 0<=reasons<=0xffffffff and
            0<=families<=15 and 0<=mask<=31 and all(0<=v<=10000 for v in scores)):
        raise ValueError('field range')
    if bench and abs(sum(scores)-10000)>3: raise ValueError('bench score sum')
    return Frame(seq,tick,bench,gpio,det,status,reasons,families,mask,tuple(x/100 for x in scores))

class Receiver:
    """Arrival watchdog and sequence checks; not an authenticated or safety-rated link."""
    def __init__(self, timeout=3.0):
        self.timeout=timeout
        self.last=None
        self.arrival=None
        self.consecutive=0
        self.error='NO FRAME'

    def ingest(self, line, now=None, gpio=None):
        now=time.monotonic() if now is None else now
        try:
            frame=decode(line)
            if gpio is not None and gpio != frame.gpio: raise ValueError('GPIO mismatch')
        except (ValueError, UnicodeError, TypeError) as e:
            self.last=None; self.arrival=None; self.consecutive=0; self.error=str(e)
            return False
        consecutive=False
        if self.last is not None and self.arrival is not None and 0<=now-self.arrival<=self.timeout:
            ds=(frame.seq-self.last.seq)&0xffffffff
            dt=(frame.tick-self.last.tick)&0xffffffff
            if ds==0 or (ds<0x80000000 and dt==0):
                self.consecutive=0; self.error='DUPLICATE'; return False
            consecutive=(ds==1 and 0<dt<=3000 and frame.bench==self.last.bench)
        self.consecutive=min(2,self.consecutive+1) if consecutive else 1
        self.last=frame; self.arrival=now; self.error=''
        return True

    def status(self, now=None):
        now=time.monotonic() if now is None else now
        if self.last is None: return self.error or 'NO FRAME'
        if self.arrival is None or not 0<=now-self.arrival<=self.timeout: return 'STALE'
        if self.consecutive<2: return 'ACQUIRING'
        f=self.last
        if self.error: return self.error
        if not (f.status&1) or f.no_data or f.detector==6: return 'UNAVAILABLE'
        if f.bench: return 'BENCH ONLY: '+STATES[f.gpio]+(' (TIE)' if f.tie else '')
        return 'ADVISORY ONLY: '+STATES[f.gpio]

if __name__=='__main__':
    r=Receiver()
    # This offline stream viewer displays on arrival. In a live event loop
    # call status() periodically even when no packet arrives.
    for line in sys.stdin.buffer:
        r.ingest(line)
        print(r.status(), r.last.scores if r.last else '',flush=True)
