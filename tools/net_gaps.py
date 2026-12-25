"""Is the console away from the network, or the network itself? Pings the console, the router of its network and
the own router at the same time and lists the gaps. Prints no addresses.
  tools/api.sh /api/status > .cache/tmp/st.json; python3 -I tools/net_gaps.py 80 .cache/tmp/st.json
With the answer of /api/plug as a third argument it also pings the smart plugs, which are in the same Wi-Fi."""
import json, re, subprocess, sys, threading, time
dur = int(sys.argv[1]); s = open(sys.argv[2]).read()
d = json.JSONDecoder().raw_decode(s[s.index('{'):])[0]
dev = (d.get('net') or d.get('wifi'))['ip']
gw = subprocess.run(['ip', '-4', 'route', 'show', 'default'], capture_output=True, text=True).stdout.split()[2]
targets = {'console': dev, 'router of the console\'s network': dev.rsplit('.', 1)[0] + '.1', 'own router': gw}
if len(sys.argv) > 3:
    s = open(sys.argv[3]).read()
    for p in json.JSONDecoder().raw_decode(s[s.index('{'):])[0]['plugs']:
        for h in [p.get('host')] + [u.get('host') for u in p.get('units', [])]:
            if h: targets[f'plug {len(targets) - 2}'] = h.split('//')[-1].split('/')[0].split(':')[0]
seen = {n: [] for n in targets}
def run(n, a):
    p = subprocess.Popen(['ping', '-n', '-i', '0.5', '-w', str(dur), a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
    for l in p.stdout:
        m = re.search(r'icmp_seq=(\d+).*time=([\d.]+)', l)
        if m: seen[n].append((time.time(), int(m[1]), float(m[2])))
t0 = time.time(); th = [threading.Thread(target=run, args=x) for x in targets.items()]
[t.start() for t in th]; [t.join() for t in th]
for n, t in seen.items():
    if not t: print(f'{n}: no answers'); continue
    r = sorted(x[2] for x in t); sent = t[-1][1] - t[0][1] + 1
    gaps = [(time.strftime('%H:%M:%S', time.localtime(a[0])), round(b[0] - a[0], 1)) for a, b in zip(t, t[1:]) if b[1] - a[1] > 2]
    print(f'{n}: {len(t)} of {sent}, median {r[len(r)//2]:.1f} ms, max {r[-1]:.0f} ms, gaps {gaps}, last answer {round(time.time() - t[-1][0], 1)} s before the end')
