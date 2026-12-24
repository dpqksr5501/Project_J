import assert from 'node:assert/strict';
import {execFileSync, spawnSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';

function makeCheckout(t) {
  const checkout = fs.mkdtempSync(path.join(os.tmpdir(), 'project-j-doc-links-'));
  t.after(() => fs.rmSync(checkout, {recursive: true, force: true}));
  fs.mkdirSync(path.join(checkout, 'Docs'));
  fs.mkdirSync(path.join(checkout, 'Saved'));
  const scripts = path.join(checkout, 'Scripts', 'Validation');
  fs.mkdirSync(scripts, {recursive: true});
  const validator = path.join(scripts, 'Validate-DocLinks.mjs');
  fs.copyFileSync(new URL('./Validate-DocLinks.mjs', import.meta.url), validator);
  fs.writeFileSync(path.join(checkout, 'README.md'), '');
  fs.writeFileSync(path.join(checkout, 'Docs', '검증 결과 (1).md'), '');
  fs.writeFileSync(path.join(checkout, 'Saved', 'report.json'), '{}');

  return (markdown, setup) => {
    fs.writeFileSync(path.join(checkout, 'Docs', 'Guide.md'), markdown);
    const args = setup?.(checkout) ?? [];
    return spawnSync(process.execPath, [validator, ...args], {encoding: 'utf8'});
  };
}

test('저장소 상대 링크와 공백이 있는 대상은 열 수 있다', t => {
  const run = makeCheckout(t);
  const result = run([
    '[꺾쇠 괄호](<검증 결과 (1).md> "제목")',
    '[URL 인코딩](검증%20결과%20%281%29.md#기록)',
    '[상위 문서](../README.md)',
    '[문서 내 이동](#기록)',
    '[외부 링크](https://example.com/path)',
    '[프로토콜 상대 링크](//example.com/path)',
    '로컬 원자료 (`Saved/report.json`)',
  ].join('\n'));

  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, /3 local links, 0 broken links/);
});

test('다른 폴더의 문서와 Git의 대소문자, 미등록 파일 및 커밋 원본을 구별한다', t => {
  function fixture(cwd) {
    const git = (...args) => execFileSync('git', ['-c', 'core.fsmonitor=false', '-c', 'core.autocrlf=false', ...args], {cwd});
    git('init', '-q');
    fs.writeFileSync(path.join(cwd, 'Scripts', 'README.md'), [
      '[정상](../Docs/Guide.md?raw=1)',
      '[다른 대소문자](../docs/Guide.md)',
      '[사진]: ../Docs/local.txt',
    ].join('\n'));
    fs.writeFileSync(path.join(cwd, 'Docs', 'view.html'),
      '<script>handlers[event.type](event)</script><img src="absent.png">');
    git('add', '--', 'Docs', 'Scripts/README.md', 'README.md');
    git('-c', 'user.email=qa@example.org', '-c', 'user.name=QA', 'commit', '--no-gpg-sign', '-qm', 'fixture');
    fs.writeFileSync(path.join(cwd, 'Docs', 'local.txt'), 'local only');
  }
  for (const snapshot of [false, true]) {
    const run = makeCheckout(t);
    const result = run('', cwd => {
      fixture(cwd);
      if (!snapshot) return [];
      fs.writeFileSync(path.join(cwd, 'Scripts', 'README.md'), '');
      return ['--ref', 'HEAD'];
    });
    assert.equal(result.status, 1, result.stderr);
    assert.match(result.stdout, /4 local links, 3 broken links/);
    assert.match(result.stderr, /Scripts\/README.md:2 -> ..\/docs\/Guide.md/);
    assert.match(result.stderr, /Scripts\/README.md:3 -> ..\/Docs\/local.txt/);
    assert.match(result.stderr, /view.html:1 -> absent.png/);
  }
});

test('누락된 파일과 로컬 PC에 의존하는 링크는 실패한다', t => {
  const run = makeCheckout(t);
  const targets = [
    'missing.md',
    '<누락된 결과.md>',
    '../Saved/report.json',
    '../%53aved/report.json',
    'C:/Desktop/source.md',
    '<C:/Desktop/설계 기록.md>',
    '/C:/Desktop/source.md',
    'file:///C:/Desktop/source.md',
    'C%3A/Desktop/source.md',
    '../../outside.md',
  ];
  const result = run(targets.map(target => `[문서](${target})`).join('\n'));

  assert.equal(result.status, 1, result.stderr);
  assert.match(result.stdout, /10 local links, 10 broken links/);
  assert.deepEqual(result.stderr.trimEnd().split(/\r?\n/), targets.map((target, index) =>
    `Docs/Guide.md:${index + 1} -> ${target.replace(/^<|>$/g, '')}`));
});
