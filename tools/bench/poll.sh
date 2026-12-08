#!/bin/sh
# poll.sh SECONDS [OUT.csv]: every SECONDS, appends one row per torrent:
#   unix time, name, state, down B/s, up B/s, peers, done bytes, total bytes
# Needs jar.txt from a sign-in (see api.sh). Summarise with summarize.py.
DIR=$(cd "$(dirname "$0")" && pwd); OUT=${2:-download.csv}
while :; do
  J=$("$DIR/api.sh" /api/state)
  echo "$(date +%s) $J" | python3 -c '
import sys,json
l=sys.stdin.read(); t,_,j=l.partition(" ")
try: d=json.loads(j)
except Exception: print(t,"ERR"); sys.exit()
for x in d["list"]: print(t,x["name"][:12],x["state"],x["down"],x["up"],x["peers"],x["done"],x["total"],sep=",")
' >> "$OUT"
  sleep "$1"
done
