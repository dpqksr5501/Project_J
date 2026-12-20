"""Single editorial source for body motion and additional edges. Not loaded at runtime."""
import csv
from dataclasses import dataclass
from pathlib import Path

DIRECTORY = Path(__file__).resolve().parents[2] / 'Docs/Combat/Authoring'
AXES = {
    '전': (1,0), '후': (-1,0), '좌': (0,-1), '우': (0,1), '제자리': (0,0),
    '직전 좌': (0,-1), '직전 우': (0,1), '직전 후': (-1,0), '기준 후': (-1,0),
    # Fold faces back along the previous travel. Its local motion is forward.
    '횡단 반대': (1,0),
}
CARDINAL_DASH = {'Dawn','Fade','RailL','RailR'}

@dataclass(frozen=True)
class Motion:
    keys: str
    cm: int
    axis: str
    contact: str
    shape: str

    @property
    def passage(self):
        return self.contact in ('경로','경로+종점')

    @property
    def offset(self):
        x,y=AXES[self.axis]
        return self.cm*x,self.cm*y

def table(stem):
    with (DIRECTORY/(stem+'.csv')).open(encoding='utf-8-sig',newline='') as f:
        rows=csv.reader(f)
        next(rows)
        yield from rows

def load_motion():
    motion={}
    for name,_,entry,keys,_,metres,axis,contact,shape,_ in table('SpellbladeMobility'):
        assert name not in motion and bool(keys)==(entry=='시작 가능'),name
        assert axis in AXES or (axis=='유지' and not metres),name
        cm=round(float(metres or 0)*100)
        assert 0<=cm<=3400 and (cm>0)==(axis not in ('제자리','유지')),name
        assert contact in ('유지','경로','종점','경로+종점','이동','반격'),name
        motion[name]=Motion(keys.replace('+','.'),cm,axis,contact,shape)
    return motion

MOTION=load_motion()
GUARDED={'Riposte','Flashpoint'}
RIGHT_ANGLE={'LongNight'}

def wire_additions(links,moves):
    commands={m.keys.replace('.','+'):m.name for m in moves if m.keys}
    commands.update(LMB='Primary',RMB='Secondary',F='Kick',Q='Quick',R='Release',E='Flurry')
    for source,keys,target,gate in table('SpellbladeMobilityLinks'):
        assert source in MOTION and target in MOTION and source!=target,(source,target)
        expected='반격 성공' if target in GUARDED else '직전 두 이동이 직각' if target in RIGHT_ANGLE else '일반'
        assert expected==gate,(source,keys,target,gate)
        command=commands[keys]
        row=links.setdefault(source,{})
        assert command not in row,(source,keys,target)
        row[command]=target
