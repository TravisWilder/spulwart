"""Lists the dropouts of the console as seen from here: seconds in which answers are lost or later than 800 ms,
grouped. Prints no addresses.
  tools/api.sh /api/status > .cache/tmp/st.json; python3 -I tools/dropouts.py 150 .cache/tmp/st.json"""
import json, re, subprocess, sys, time
dur = int(sys.argv[1]); s = open(sys.argv[2]).read()
dev = json.JSONDecoder().raw_decode(s[s.index('{'):])[0]['net']['ip']
step = 0.25; got = {}; sent = 1; t0 = time.time()
p = subprocess.Popen(['ping', '-n', '-i', str(step), '-w', str(dur), dev], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
for l in p.stdout:
    m = re.search(r'icmp_seq=(\d+).*time=([\d.]+)', l)
    if m: got[int(m[1])] = float(m[2])
    m = re.match(r'(\d+) packets transmitted', l)
    if m: sent = int(m[1])
# What ping really sent: it is a little slower than asked for, counting by the clock shows a dropout at the end
n = sent - 1; step = (time.time() - t0) / sent
bad = [q for q in range(n) if got.get(q, 9e9) > 800]
groups = []
for q in bad:
    if groups and (q - groups[-1][1]) * step <= 4: groups[-1][1] = q; groups[-1][2] += 1
    else: groups.append([q, q, 1])
clock = lambda q: time.strftime('%H:%M:%S', time.localtime(t0 + q * step))
print(f'{clock(0)} to {clock(n)}: {len([q for q in got if q < n])} of {n} answers, {len(bad)} lost or late')
for a, b, c in groups:
    if c >= 3: print(f'  dropout {clock(a)} for {(b - a) * step + step:.0f} s ({c} of {b - a + 1} answers lost or late)')
