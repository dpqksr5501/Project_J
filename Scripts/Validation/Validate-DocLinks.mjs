// Check published paths with exact Git spelling, even on case-insensitive hosts.
import fs from 'node:fs';
import path from 'node:path';
import {execFileSync} from 'node:child_process';

const root = path.resolve(import.meta.dirname, '..', '..');
const args = process.argv.slice(2);
const snapshot = args[0] === '--ref';
if (args.length && !(snapshot && args.length === 2)) {
  throw new Error('Usage: node Scripts/Validation/Validate-DocLinks.mjs [--ref <commit>]');
}
function git(args, input) {
  return execFileSync('git', ['-c', 'core.fsmonitor=false', ...args],
    {cwd: root, input, maxBuffer: 128 * 1024 * 1024});
}
const commit = snapshot
  ? git(['rev-parse', '--verify', '--end-of-options', args[1] + '^{commit}']).toString().trim()
  : null;
const tracked = snapshot || fs.existsSync(path.join(root, '.git'));
const names = new Set();
const docs = [];
function include(name) {
  if (!name || names.has(name)) return;
  names.add(name);
  for (let dir = path.posix.dirname(name); !names.has(dir); dir = path.posix.dirname(dir)) {
    names.add(dir);
  }
  if (/\.(?:md|html?)$/i.test(name)) docs.push(name);
}
if (tracked) {
  const list = snapshot ? ['ls-tree', '-rz', '--name-only', commit] : ['ls-files', '-z', '--cached'];
  git(list).toString().split('\0').forEach(include);
} else {
  // Exported source trees and small test fixtures have no index.
  for (const item of fs.readdirSync(root, {withFileTypes: true})) {
    if (item.isFile()) include(item.name);
  }
  function walk(dir) {
    for (const item of fs.readdirSync(path.join(root, dir), {withFileTypes: true})) {
      const name = path.posix.join(dir, item.name);
      if (item.isDirectory()) walk(name);
      else if (item.isFile()) include(name);
    }
  }
  walk('Docs');
}

// Only request text blobs. Do not check out assets or run clean/smudge filters.
function* documents() {
  if (!snapshot) {
    for (const file of docs) yield [file, fs.readFileSync(path.join(root, file), 'utf8')];
    return;
  }
  const data = git(['cat-file', '--batch'], docs.map(file => commit + ':' + file + '\n').join(''));
  let offset = 0;
  for (const file of docs) {
    const end = data.indexOf(10, offset);
    const match = data.toString('ascii', offset, end).match(/ blob (\d+)$/);
    if (!match) throw new Error('Cannot read ' + file);
    const size = Number(match[1]);
    yield [file, data.toString('utf8', end + 1, end + 1 + size)];
    offset = end + 2 + size;
  }
}

const inlineLink = /\]\([ \t]*(?:<([^<>\r\n]*)>|((?:\\[()]|[^<>()\s]|\([^()\r\n]*\))*))(?:[ \t]+(?:"[^"\r\n]*"|'[^'\r\n]*'|\([^()\r\n]*\)))?[ \t]*\)/g;
const definition = /^ {0,3}\[[^\]\n]+\]:[ \t]*(?:<([^<>\r\n]+)>|(\S+))/gm;
const attribute = /<(?:a|img|source|video|audio|iframe|script|link)\b[^>]*?\s(?:src|href|poster)\s*=\s*(?:"([^"]+)"|'([^']+)')/gi;
function localPath(target) {
  const raw = target.split(/[?#]/, 1)[0];
  if (!raw) return null;
  if (/^(?:[a-z]:|file:)/i.test(raw)) return raw;
  if (/^(?:[a-z][a-z0-9+.-]*:|\/\/)/i.test(raw)) return null;
  const unescaped = raw.replace(/\\([()])/g, '$1');
  try { return decodeURIComponent(unescaped); }
  catch { return unescaped; }
}
function exists(file, destination) {
  if (/^(?:[a-z]:|file:)/i.test(destination) || path.win32.isAbsolute(destination)) return false;
  const name = path.posix.join(path.posix.dirname(file), destination.replaceAll('\\', '/')).replace(/\/$/, '');
  if (/^(?:\.\.|saved)(?:\/|$)/i.test(name)) return false;
  if (tracked && !names.has(name)) return false;
  return snapshot || fs.existsSync(path.join(root, name));
}

let checked = 0;
const missing = [];
for (const [file, source] of documents()) {
  const patterns = /\.md$/i.test(file) ? [inlineLink, definition, attribute] : [attribute];
  for (const pattern of patterns) {
    for (const match of source.matchAll(pattern)) {
      const target = match[1] ?? match[2];
      const destination = localPath(target);
      if (destination === null) continue;
      checked++;
      if (exists(file, destination)) continue;
      const line = source.slice(0, match.index).split('\n').length;
      missing.push(file + ':' + line + ' -> ' + target);
    }
  }
}
console.log(docs.length + ' documents, ' + checked + ' local links, ' + missing.length + ' broken links');
for (const record of missing) console.error(record);
if (missing.length) process.exitCode = 1;
