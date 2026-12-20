"""Render the player-facing table from a saved -KitCheck report and its source CSV."""
import json
import sys
from pathlib import Path

from SpellbladeMobility import DIRECTORY, MOTION, GUARDED, RIGHT_ANGLE
from SpellbladeRoutes import SEAMS


def render(report):
    nodes = report['timing']
    if report['write'] or set(nodes) != set(MOTION) or report['nodes'] != len(nodes):
        raise ValueError('Use -KitCheck on the saved kit matching the mobility sheet.')
    keys = {k: v.keys.replace('.', '+') for k, v in MOTION.items() if v.keys}
    starters = len(keys)
    keys.update(Primary='LMB', Secondary='RMB', Quick='Q', Release='R', Flurry='E',
                BashChain='Caps+E', TwinChain='Caps+Q', ElbowRush='G', QuickFollow='Q 유지+LMB')
    marks = {name:label for action,label in (
        ('PASSAGE','이동 검흔'), ('CROSSCUT','가로 검흔'), ('DETONATE','폭발'))
        for name in SEAMS[action]}
    pairs = sum(len({edge['target'] for edge in row.get('edges', {}).values()}) for row in nodes.values())
    lines = ['# 스펠블레이드 입력과 다음 공격', '',
        f'시작 가능 {starters}개 · 후속 전용 {len(nodes)-starters}개 · 입력 연결 {report["edges"]}개',
        '', f'입력 연결은 각 동작에서 받을 수 있는 명령을 센다. 같은 출발과 도착을 잇는 여러 키를 합치면 {pairs}쌍이다. 두 수치 모두 여러 기술을 묶은 콤보의 총개수와는 다르다.',
        '', '[대표 콤보와 방향](SpellbladeMobility.md) · [선입력과 전환](../Architecture/ComboTiming.md)',
        '', '현재 동작의 맨 오른쪽에서 키를 고른 뒤 화살표 다음 ID 행으로 이동한다. LMB는 좌클릭, RMB는 우클릭이다. /는 같은 후속을 선택할 수 있는 다른 입력이다. 같은 키도 다시 눌러야 한다.',
        '', '거리는 평지 기준이다. 원본은 별도 이동 거리를 지정하지 않은 동작이다. 검흔 폭발은 기존 검흔이 있을 때만 추가로 발생한다. 방어 성공·직각 이동·기준 위치·시전 자원·재사용 시간과 입력 창은 별도로 검사한다.',
        '', '저장한 에셋의 `-KitCheck` 결과를 사용한다. [생성기](../../../Scripts/Authoring/Write-SpellbladeGuide.py)에 검사 JSON 경로를 넘겨 갱신한다. 직접 편집하지 않는다.']
    count = 0
    for start, heading in ((True,'시작 가능'), (False,'후속 전용')):
        lines.extend(['', '## '+heading, '', '| 기술 ID | 시작 키 | 이동과 접촉 | 검흔 | 다음 키 → 기술 ID |',
                      '|---|---|---|---|---|'])
        for name, m in MOTION.items():
            if bool(m.keys) != start:
                continue
            by_target = {}
            for tag, edge in nodes[name].get('edges', {}).items():
                command = tag.rsplit('.',1)[-1]
                target = edge['target']
                if target not in nodes:
                    raise ValueError(target)
                by_target.setdefault(target, []).append(keys[command])
                count += 1
            options = []
            for target, buttons in by_target.items():
                gate = ' (방어 성공)' if target in GUARDED else ' (직각 이동)' if target in RIGHT_ANGLE else ''
                options.append(' / '.join(buttons) + ' → ' + target + gate)
            motion = '원본' if m.axis == '유지' else m.axis + (f' {m.cm/100:g}m' if m.cm else '') + ' ' + m.contact
            lines.append('| ' + ' | '.join([name,keys[name] if start else '—',motion,marks.get(name,'—'),
                                             ' · '.join(options) or '종료']) + ' |')
    if count != report['edges']:
        raise ValueError('Incomplete edge report')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    data = json.loads(Path(sys.argv[1]).read_text(encoding='utf-8'))
    (DIRECTORY/'SpellbladeChainGuide.md').write_text(render(data),encoding='utf-8')

