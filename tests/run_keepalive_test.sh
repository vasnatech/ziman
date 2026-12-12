#!/usr/bin/env bash
# A POST on a parked keep-alive connection the server has finished with.
#
# **Why this cannot be a fixture.** The failure needs a peer that sends a FIN and then never
# closes, so that a write from this side still succeeds and only the *read* discovers the
# connection is gone. `net` has no half-close, so the other end is tests/tools/halfclose_server.py.
#
# **Why it is worth a test of its own.** `httpclient_basic` and `httpclient_binary` already post on
# a parked connection their server has closed, and both passed on Linux for months while failing on
# macOS. The reason is a race nothing in the suite controlled: if the RST has arrived by the time
# the client writes the request *body* -- a second write -- the write fails, which httpclient calls
# `Stage.Sending`, where any method may be sent again. If it has not, both writes succeed and the
# EOF turns up while reading the response, which is `Stage.Awaiting`, where a POST must stop rather
# than risk being acted upon twice. Same dead socket; the outcome decided by which packet won.
#
# Linux usually had the RST in time and macOS usually did not. So the two fixtures were not testing
# what they appeared to test, and no amount of running them here would have said so. This test
# removes the race from the measurement: the server never closes, so the write ALWAYS succeeds and
# the old behaviour fails every time.
set -uo pipefail
cd "$(dirname "$0")/.."

BIN=${BIN:-./ziman}
name=keepalive_post_on_a_parked_connection
. tests/needs.sh

# Two things have to be here, and they fail differently. Without sockets this cannot run at all --
# the client has nothing to connect with, which is what made it fail on every wasm32 probe run.
# Without python3 it could run but has no peer that will half-close, which is the whole point.
if ! have sockets; then
    echo "SKIP $name (needs sockets)"
    exit 0
fi

if ! command -v python3 >/dev/null 2>&1; then
    echo "SKIP $name (no python3 for the half-closing peer)"
    exit 0
fi

log=$(mktemp)
python3 -I tests/tools/halfclose_server.py > "$log" 2>&1 &
server=$!
trap 'kill "$server" 2>/dev/null; rm -f "$log"' EXIT

# Wait for the port rather than sleeping a guess.
port=""
for _ in $(seq 1 50); do
    port=$(head -1 "$log" 2>/dev/null)
    [ -n "$port" ] && break
    sleep 0.1
done
if [ -z "$port" ]; then
    echo "FAIL $name: the half-closing server never printed a port"
    exit 1
fi

got=$(PORT="$port" timeout 30 "$BIN" tests/integration/keepalive/post_on_a_parked_connection.zm 2>&1)
want='POST 0 ok 200
POST 1 ok 200
POST 2 ok 200'

if [ "$got" = "$want" ]; then
    echo "PASS $name"
    exit 0
fi
echo "FAIL $name: a POST on a parked connection did not reach the server"
echo "  --- wanted ---"; echo "$want" | sed 's/^/  /'
echo "  --- got ---"; echo "$got" | sed 's/^/  /'
exit 1
