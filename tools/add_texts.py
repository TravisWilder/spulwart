"""Inserts web app texts into both languages: add_texts.py < lines "key | German | English"."""
import json, sys
path = 'webapp/src/lib/i18n.svelte.js'
s = open(path).read()
rows = [[p.strip() for p in l.split(' | ')] for l in sys.stdin.read().splitlines() if l.strip()]
assert all(len(r) == 3 for r in rows), [r for r in rows if len(r) != 3]
for lang, col in (('de', 1), ('en', 2)):
    mark = f'  {lang}: {{\n'
    assert s.count(mark) == 1
    body = ''.join('    %s: %s,\n' % (r[0], json.dumps(r[col], ensure_ascii=False)) for r in rows if f'\n    {r[0]}: ' not in s[s.index(mark):].split('\n  },')[0])
    s = s.replace(mark, mark + body)
open(path, 'w').write(s)
