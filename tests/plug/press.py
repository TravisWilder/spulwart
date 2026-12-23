"""On the mock plug: press.py <port> on|off (button) or press.py <port> slow <ms> (replies with a delay)"""
import sys, urllib.request
port, what = sys.argv[1], sys.argv[2]
path = f"slow?ms={sys.argv[3]}" if what == "slow" else f"press?on={int(what == 'on')}"
urllib.request.urlopen(f"http://127.0.0.1:{port}/test/{path}", timeout=2).read()
