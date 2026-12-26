#!/usr/bin/env bash
set -euo pipefail
for cmd in ab nginx caddy curl; do command -v "$cmd"; done
tmp=$(mktemp -d)
pid=
cleanup() {
    if [[ -n $pid ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; fi
    rm -rf "$tmp"
}
trap cleanup EXIT
uname -smr
git rev-parse HEAD
cc --version | head -1
nginx -v 2>&1
caddy version
ab -V
export XDG_CONFIG_HOME="$tmp" XDG_DATA_HOME="$tmp"
dd if=/dev/zero of="$tmp/file.txt" bs=1024 count=16 2>/dev/null
cat > "$tmp/nginx.conf" <<CONF
daemon off;
worker_processes 1;
pid "$tmp/nginx.pid";
error_log stderr;
events {}
http {
    access_log off;
    client_body_temp_path body;
    proxy_temp_path proxy;
    fastcgi_temp_path fastcgi;
    scgi_temp_path scgi;
    uwsgi_temp_path uwsgi;
    sendfile on;
    server { listen 127.0.0.1:18762; root "$tmp"; }
}
CONF
mkdir "$tmp/logs"
run() {
    local url="http://127.0.0.1:$1/file.txt"
    shift
    echo "$@"
    "$@" >"$tmp/server.log" 2>&1 &
    pid=$!
    for i in {1..50}; do
        if curl -fs "$url" -o "$tmp/check"; then break; fi
        sleep .1
    done
    kill -0 "$pid" || { cat "$tmp/server.log"; exit 1; }
    cmp "$tmp/file.txt" "$tmp/check"
    echo "ab -n 2000 -c 8 -k $url"
    ab -n 2000 -c 8 -k "$url" > "$tmp/report"
    cat "$tmp/report"
    grep -Eq 'Failed requests: +0$' "$tmp/report"
    ! grep -q 'Non-2xx responses:' "$tmp/report" || exit 1
    kill "$pid"
    wait "$pid" || true
    pid=
}
run 18761 bin/zircon --port 18761 --root "$tmp" --keep-alive
run 18762 nginx -e stderr -p "$tmp/" -c "$tmp/nginx.conf"
run 18763 caddy file-server --listen 127.0.0.1:18763 --root "$tmp"
