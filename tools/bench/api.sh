#!/bin/sh
# api.sh PATH [POSTDATA]: calls the board's web API with the session in jar.txt.
# Sign in once:  curl -s -H 'X-ESPT: 1' -c jar.txt -X POST --data "key=<k from the serial 'k' link>" http://$BOARD/api/login
BOARD=${BOARD:-esptorrent.local}
if [ -n "$2" ]; then curl -s -m 15 -H 'X-ESPT: 1' -b jar.txt -X POST --data "$2" "http://$BOARD$1"
else curl -s -m 15 -H 'X-ESPT: 1' -b jar.txt "http://$BOARD$1"; fi
