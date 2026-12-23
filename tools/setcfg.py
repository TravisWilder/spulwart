"""Sets Kconfig values in sdkconfig and sdkconfig.defaults (section at the end of the defaults)."""
import re, sys
changes = [l.split('=', 1) for l in sys.argv[2:]]
section = sys.argv[1]
for path, is_defaults in (('sdkconfig', False), ('sdkconfig.defaults', True)):
    s = open(path).read()
    added = []
    for key, val in changes:
        line = f'# {key} is not set' if (val == 'n' and not is_defaults) else f'{key}={val}'
        pat = re.compile(rf'^(# {re.escape(key)} is not set|{re.escape(key)}=.*)$', re.M)
        if pat.search(s):
            s = pat.sub(line, s, count=1)
        else:
            added.append(line)
    if added:
        if is_defaults:
            s = s.rstrip('\n') + f'\n\n# --- {section}\n' + '\n'.join(added) + '\n'
        else:
            s = s.rstrip('\n') + '\n' + '\n'.join(added) + '\n'
    open(path, 'w').write(s)
