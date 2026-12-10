"""Evaluate independently labeled captured PHX1 frames. No synthetic accuracy claims.
CSV columns: trial_id,truth,packet (packet without trailing newline). Truth N,A,B,C,D,K.
Report frame-level counts plus one vote per trial (ties/unavailable -> UNKNOWN).
"""
import csv
import sys
from collections import Counter, defaultdict
from phoenix_receiver import decode, STATES
LABELS=('N','A','B','C','D','K')

def evaluate(rows):
    trials=defaultdict(list); truths={}; matrix=Counter(); rejected=0; tied=0
    for row in rows:
        trial=row['trial_id'].strip(); truth=row['truth'].strip().upper()
        if not trial or truth not in LABELS: raise ValueError('missing trial ID or invalid truth')
        if trial in truths and truths[trial]!=truth: raise ValueError('mixed truth in trial '+trial)
        truths[trial]=truth
        try:
            f=decode(row['packet'].rstrip('\r\n')+'\n')
            if f.tie: tied+=1
            pred=STATES[f.gpio] if f.status&1 and not f.no_data and f.detector!=6 and f.gpio>=2 and not f.tie else 'UNKNOWN'
        except (ValueError,UnicodeError):
            rejected+=1; pred='UNKNOWN'
        trials[trial].append(pred); matrix[truth,pred]+=1
    votes=Counter()
    for trial,preds in trials.items():
        ranks=Counter(preds).most_common()
        pred=ranks[0][0] if len(ranks)==1 or ranks[0][1]>ranks[1][1] else 'UNKNOWN'
        votes[truths[trial],pred]+=1
    return matrix,votes,rejected,tied

def main(path):
    with open(path,newline='') as src: matrix,votes,rejected,tied=evaluate(csv.DictReader(src))
    if not votes: print('No labeled trials: accuracy not available.'); return
    for name,m in [('Frame counts (correlated)',matrix),('Trial counts',votes)]:
        total=sum(m.values()); correct=sum(m[x,x] for x in LABELS)
        print(name, 'total',total,'correct',correct,'unknown',sum(m[x,'UNKNOWN'] for x in LABELS))
        print('Truth\\Pred,'+','.join((*LABELS,'UNKNOWN')))
        for x in LABELS: print(x+','+','.join(str(m[x,y]) for y in (*LABELS,'UNKNOWN')))
        print(f'Accuracy including unknowns: {correct/total:.1%}')
    print('Rejected packets:',rejected,'Tied frames:',tied)
    print('Use independent held-out trials; do not interpret this as calibrated probabilities.')

if __name__=='__main__': main(sys.argv[1])
