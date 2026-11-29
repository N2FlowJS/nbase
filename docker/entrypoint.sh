#!/bin/bash
set -eu

/usr/local/bin/nbased &
server_pid=$!
nginx -g 'daemon off;' &
nginx_pid=$!
stopping=0

terminate() {
  [ "$stopping" -eq 0 ] || return 0
  stopping=1
  kill -TERM "$nginx_pid" "$server_pid" 2>/dev/null || true
  wait "$nginx_pid" 2>/dev/null || true
  wait "$server_pid" 2>/dev/null || true
}
trap 'terminate; exit 0' INT TERM

set +e
wait -n "$server_pid" "$nginx_pid"
status=$?
set -e
terminate
exit "$status"
