"""Compact PIE weapon samples into reusable actor-relative blade paths."""
from pathlib import Path
from math import dist
import json
from BladeArcGuide import interpolate
from GreatswordRoutes import ARTS


def reduce_path(samples,at):
    # Choose the fast part of this cut, even if the authored strike is
    # deliberately delayed after the feet have arrived.
    rows=[]
    for row in samples:
        if not at-.42<=row[0]<=at+.13:continue
        if rows and (rows[-1][0]>=row[0] or dist(rows[-1][1:4],row[1:4])<.9):continue
        rows.append(row)
    if len(rows)<3:return []
    i=max(range(1,len(rows)),key=lambda j:dist(rows[j-1][1:4],rows[j][1:4])/(.08+abs(at-rows[j][0])))
    rows=[v for v in rows if rows[i-1][0]-.066<=v[0]<=rows[i][0]+.075]
    if len(rows)<3:return []
    lengths=[0.]
    for a,b in zip(rows,rows[1:]):lengths.append(lengths[-1]+dist(a[1:4],b[1:4]))
    if lengths[-1]<38:return []
    path=[]
    for n in range(11):
        _,x,y,z,g,h,k=interpolate(rows,lengths,n*lengths[-1]/10)
        path.append([round(v+(v-p)*.16) for v,p in zip((x,y,z),(g,h,k))])
    return path


def export(src):
    from GreatswordBursts import recipes,beats
    payload=json.loads(Path(src).read_text(encoding='utf-8-sig'))
    assert payload['passed'] and len(payload['attacks'])==len(ARTS)
    paths={}
    for label,m in recipes().items():
        if label.startswith(('Gather','Lift','Wave','Wheel','Cliff','Pass')):continue
        data=payload['attacks'][str(m.i)]['samples']
        at=next(t for key,t,_ in beats(m) if key==label)
        points=reduce_path(data,at)
        if points:paths[label]=points
    out=Path(__file__).with_name('GreatswordBladePaths.json')
    out.write_text('{\n'+',\n'.join(f'  "{k}":'+json.dumps(v,separators=(",",":")) for k,v in sorted(paths.items()))+'\n}\n',encoding='utf8')
    print('Blade paths:',len(paths))


if __name__=='__main__':
    import sys
    export(sys.argv[1] if len(sys.argv)>1 else Path(__file__).resolve().parents[2]/'Saved/Logs/GreatswordBladeCapture.json')
