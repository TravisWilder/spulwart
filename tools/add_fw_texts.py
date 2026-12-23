"""Appends display texts: add_fw_texts.py < lines "kKey | German | English"."""
import json, sys
rows = [[p.strip() for p in l.split(' | ')] for l in sys.stdin.read().splitlines() if l.strip()]
assert all(len(r) == 3 and r[0].startswith('k') for r in rows), [r for r in rows if len(r) != 3]
hpp, cpp = 'firmware/main/i18n.hpp', 'firmware/main/i18n.cpp'
h, c = open(hpp).read(), open(cpp).read()
rows = [r for r in rows if f'    {r[0]},\n' not in h]
end = c.index('\n};', c.index('kTexts'))
assert h.count('    kKeyCount\n') == 1
q = lambda s: json.dumps(s, ensure_ascii=False).replace('\\\\n', '\\n')
h = h.replace('    kKeyCount\n', ''.join(f'    {r[0]},\n' for r in rows) + '    kKeyCount\n')
c = c[:end] + ''.join(f'\n    {{{q(r[1])}, {q(r[2])}}},' for r in rows) + c[end:]
open(hpp, 'w').write(h)
open(cpp, 'w').write(c)
