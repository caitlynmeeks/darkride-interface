//
//  test-suggest.js
//  tools/vr-keyboard-words
//
//  A desk test of the VR keyboard's suggestions: ScreenKeyWords.js with WordList.js (interface/resources/qml/darkride),
//  run in node (the QML '.pragma'/'.import' lines stripped), against the lists they were made from. Rows print
//  PASS/FAIL; a never-suggest word is never printed (only counts). Exit 0 when every row passes.
//
//  usage: node test-suggest.js <WordList.js> <ScreenKeyWords.js> <never-suggest.b64> <include.txt> <demote.txt>
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
const fs = require('fs'), vm = require('vm');
const [listPath, wordsPath, neverPath, includePath, demotePath] = process.argv.slice(2);
const strip = s => s.replace(/^\.pragma.*$/m, '').replace(/^\.import.*$/m, '');
const load = () => {
  const List = {};
  vm.runInNewContext(strip(fs.readFileSync(listPath, 'utf8')) + '\n;this.LETTERS = LETTERS; this.FIRST = FIRST; this.SPELLED = SPELLED; this.EVERYDAY = EVERYDAY;', List);
  const ctx = { List };
  vm.runInNewContext(strip(fs.readFileSync(wordsPath, 'utf8')) + '\n;this.suggest = suggest;', ctx);
  return { List, suggest: ctx.suggest };
};
let t = process.hrtime.bigint();
const { List, suggest } = load();
const loadMs = Number(process.hrtime.bigint() - t) / 1e6;
let failures = 0;
const check = (ok, what) => { console.log((ok ? 'PASS ' : 'FAIL ') + what); if (!ok) failures++; };
const lowerOf = a => a.map(s => s.toLowerCase());

// the words of the include list, by section
const sections = {};
let section = null;
for (const raw of fs.readFileSync(includePath, 'utf8').split('\n')) {
  const line = raw.split('#')[0].trim();
  if (!line) continue;
  const m = line.match(/^\[(.+)\]$/);
  if (m) { section = m[1]; sections[section] = []; continue; }
  sections[section].push(...line.split(/\s+/));
}
const never = Buffer.from(fs.readFileSync(neverPath, 'utf8'), 'base64').toString('utf8').toLowerCase().split(/\s+/).filter(Boolean)
  .map(w => w.replace(/^=/, ''));   // '=word': that one form only (its group's other words stay)
const roots = fs.readFileSync(demotePath, 'utf8').split('\n').map(l => l.split('#')[0]).join(' ').split(/\s+/).filter(Boolean);
const all = [];
for (const k of Object.keys(List.LETTERS)) all.push(...List.LETTERS[k].join(' ').split(' ').filter(Boolean));
for (const k of Object.keys(List.FIRST)) all.push(...List.FIRST[k]);
const allLower = new Set(lowerOf(all));

// 1. identity words: offered once four letters are typed (and when typed whole)
for (const w of sections.first) {
  check(lowerOf(suggest(w.slice(0, 4))).includes(w.toLowerCase()), `identity word offered at its 4th letter (${w.slice(0, 4)} -> ${w})`);
}
// 2. the demoted words: never at 1-3 letters (nor any word under their roots before the root is typed); offered once spelled
for (const root of roots) {
  for (let n = 1; n < root.length; n++) {
    const p = root.slice(0, n);
    check(!lowerOf(suggest(p)).some(s => roots.some(r => s.indexOf(r) === 0 && p.indexOf(r) !== 0)), `nothing under a demoted root at ${n} letters (${p})`);
    check(!lowerOf(suggest(p.toUpperCase())).some(s => roots.some(r => s.indexOf(r) === 0 && p.indexOf(r) !== 0)), `nor typed in capitals (${p.toUpperCase()})`);
  }
}
check(lowerOf(suggest('sex')).includes('sex'), 'a demoted word typed whole is offered (to finish it with a space)');
check(lowerOf(suggest('rap')).includes('rap') && !lowerOf(suggest('rap')).some(s => s.indexOf('rape') === 0), "'rap' offers rap, not words under 'rape'");
// 3. jewel and Jewish both at 'jew'
check(suggest('jew').includes('jewel') && suggest('jew').includes('Jewish'), `'jew' offers jewel and Jewish (${JSON.stringify(suggest('jew'))})`);
// 4. no never-suggest word anywhere in the list, nor offered at any prefix, in any case
let inList = 0, offeredNever = 0;
for (const w of never) {
  if (allLower.has(w)) inList++;
  for (let n = 1; n <= w.length; n++) {
    for (const p of [w.slice(0, n), w.slice(0, n).toUpperCase(), w.charAt(0).toUpperCase() + w.slice(1, n)]) {
      if (lowerOf(suggest(p)).includes(w)) offeredNever++;
    }
  }
}
check(never.length > 0 && inList === 0, `no never-suggest word in the list (${never.length} words checked; in it: ${inList})`);
check(offeredNever === 0, `no never-suggest word offered at any prefix (${offeredNever})`);
// 5. capitals: offered capitalised whatever the case typed
check(suggest('tue').includes('Tuesday') && suggest('Tue').includes('Tuesday'), "'tue' and 'Tue' offer Tuesday");
check(suggest('TUE').includes('TUESDAY'), "'TUE' offers TUESDAY");
check(suggest('jan').includes('January') && suggest('eng').includes('English'), 'January at jan, English at eng');
check(suggest('vr')[0] === 'VR', "'vr' offers VR first");
check(suggest('mar').includes('march') && suggest('Mar').includes('March'), "a twin is the lower-case word, typed capital kept (mar -> march, Mar -> March)");
check(suggest('HEL').every(s => s === s.toUpperCase()), "typed in capitals, offered in capitals (HEL)");
check(!all.some(w => sections['leave-out'].includes(w)), 'no left-out word in the list');
check(suggest('jan')[0] === 'January' && suggest('tran')[0] === 'trans', "a name that is what's typed isn't put first (jan -> January, tran -> trans)");
check(suggest('english')[0] === 'English' && suggest('lol')[0] === 'lol', 'an everyday word typed whole comes first (english -> English, lol)');
// 6. the include list's everyday words are in the list as written
check(sections.core.every(w => all.includes(w)), 'every [core] word is in the list as written');
// 7. each suggestion goes on from what's typed (case aside), three at most, none twice
const table = ['th', 'He', 'hel', 'wh', 'tod', "it'", 'ok', 'mon', 'tue', 'wed', 'fri', 'jan', 'feb', 'eng', 'fre', 'spa',
  'chr', 'mus', 'jew', 'tra', 'tran', 'non', 'bis', 'pan', 'int', 'inte', 'aut', 'auti', 'lat', 'lati', 'ind', 'indi',
  'gay', 'que', 'les', 'lo', 'lol', 'ha', 'yea', 'om', 'br', 'bt', 'gg', 'np', 'ty', 'emo', 'dar', 'ava', 'hea', 'vr', 'se',
  'sex', 'ra', 'rap', 'Q', 'x', 'zz', 'qwrtp'];
let broken = 0;
for (const c of table) {
  const s = suggest(c);
  if (s.length > 3 || new Set(lowerOf(s)).size !== s.length || s.some(x => x.toLowerCase().indexOf(c.toLowerCase()) !== 0)) broken++;
}
check(broken === 0, 'every suggestion goes on from what was typed, three at most, none twice');
console.log('\nTABLE (for mary): typed -> the strip (most likely in the middle on the keyboard)');
for (const c of table) console.log(JSON.stringify(c).padEnd(8), '->', JSON.stringify(suggest(c)));

// timing (node, not QV4): the list's load, the first call at a letter, the worst later call, the slowest first letter
t = process.hrtime.bigint(); suggest('a'); const first = Number(process.hrtime.bigint() - t) / 1e6;
t = process.hrtime.bigint(); for (let i = 0; i < 1000; i++) suggest('qwrtp'); const worst = Number(process.hrtime.bigint() - t) / 1e6 / 1000;
let slowest = 0, at = '';
for (const ch of 'abcdefghijklmnopqrstuvwxyz') {
  const fresh = load();
  const t0 = process.hrtime.bigint(); fresh.suggest(ch); const ms = Number(process.hrtime.bigint() - t0) / 1e6;
  if (ms > slowest) { slowest = ms; at = ch; }
}
console.log(`\nload ms ${loadMs.toFixed(1)}; first call at 'a' ms ${first.toFixed(2)}; worst later call ms ${worst.toFixed(3)}; slowest first letter ms ${slowest.toFixed(2)} at ${at}`);
console.log(failures === 0 ? 'ALL PASS' : `${failures} FAILED`);
process.exit(failures === 0 ? 0 : 1);
