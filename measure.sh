#!/usr/bin/env bash
# Measures on a real board what a connection costs: Pinscope with the classic
# handshake, Pinscope with the post-quantum one (X25519 + ML-KEM-768), and
# TLS 1.3 and 1.2 with mbedTLS, all from the same firmware on the same WiFi.
# Then the post-quantum handshake again on a heap cut into small pieces.
#
#   ./measure.sh [serial port] [target, default esp32s3]
#
# Needs ESP-IDF 5.5 in this shell (. $IDF_PATH/export.sh), Node.js 18 or later
# and openssl, and in the environment:
#   WIFI_SSID, WIFI_PASSWORD   the network the board joins (never printed)
#   PINSCOPE_PROJECT_KEY       a project key from https://pinscope.dev (free)
# Optional:
#   ROUNDS=5                   rounds per variant
#   VARIANTS="pinscope tls13"  only these
#   DRY=1                      build every variant, no board needed
#   PINSCOPE_COMPONENT=<dir>   a local copy of the Pinscope component instead of the registry's
#
# The TLS server runs on this computer, so the board must reach it on the
# network. Output: results/<date>-<target>/ with results.md and every log.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
port=${1:-$(ls /dev/cu.usbmodem* /dev/cu.usbserial* /dev/cu.wchusbserial* /dev/ttyACM* /dev/ttyUSB* 2>/dev/null | head -1 || true)}
target=${2:-esp32s3}
rounds=${ROUNDS:-5}
[ -n "$port" ] || [ -n "${DRY:-}" ] || { echo "no board found; connect it over USB or name the port" >&2; exit 1; }
command -v idf.py >/dev/null || { echo "idf.py not found: run . \$IDF_PATH/export.sh first (ESP-IDF 5.5)" >&2; exit 1; }
: "${WIFI_SSID:?set WIFI_SSID and WIFI_PASSWORD}" "${WIFI_PASSWORD:?set WIFI_PASSWORD}"
case " ${VARIANTS:-pinscope} " in *" pinscope"*|*" pq-"*) : "${PINSCOPE_PROJECT_KEY:?set PINSCOPE_PROJECT_KEY (a free account at https://pinscope.dev gives one)}";; esac

out=$here/results/$(date +%Y-%m-%d)-$target
work=$here/build
mkdir -p "$out" "$work"
echo "board on ${port:-none} ($target), results in $out"

ip=$(ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null || hostname -I 2>/dev/null | awk '{print $1}' || true)
[ -n "$ip" ] || { echo "cannot tell this computer's address on the network" >&2; exit 1; }

# The firmware to build: as it is, or pointed at a local component.
src=$here/firmware
if [ -n "${PINSCOPE_COMPONENT:-}" ]; then
  src=$work/firmware
  rm -rf "$src" && cp -R "$here/firmware" "$src"
  printf 'dependencies:\n  pinscope/pinscope:\n    override_path: "%s"\n' "$(cd "$PINSCOPE_COMPONENT" && pwd)" > "$src/main/idf_component.yml"
fi

# Secrets go to a file only the builds read, removed at the end.
secrets=$work/secrets.conf
umask 077
python3 - "$secrets" <<'EOF'
import os, sys
q = lambda s: '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'
with open(sys.argv[1], 'w') as f:
    f.write(f'CONFIG_MEASURE_WIFI_SSID={q(os.environ["WIFI_SSID"])}\n')
    f.write(f'CONFIG_MEASURE_WIFI_PASSWORD={q(os.environ["WIFI_PASSWORD"])}\n')
    f.write(f'CONFIG_PINSCOPE_PROJECT_KEY={q(os.environ.get("PINSCOPE_PROJECT_KEY", ""))}\n')
EOF
umask 022

pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null || true; done; wait 2>/dev/null || true; rm -f "$secrets"; }
trap cleanup EXIT

# A TLS server with a fresh P-256 certificate, pinned in the firmware.
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 2 -subj /CN=pinscope-measure \
  -addext subjectAltName=DNS:pinscope-measure -keyout "$work/tls-key.pem" -out "$work/tls-cert.pem" 2>/dev/null
node "$here/tls-server.mjs" "$work/tls-key.pem" "$work/tls-cert.pem" 8443 > "$work/tls.log" 2>&1 &
pids+=($!)

run() {  # run <name> <sdkconfig lines...>
  local name=$1; shift
  if [ -n "${VARIANTS:-}" ] && [[ " $VARIANTS " != *" $name "* ]]; then return; fi
  local b=$work/$name conf=$work/$name.conf
  printf '%s\n' "CONFIG_PINSCOPE_DEVICE_NAME=\"pq-benchmark\"" "CONFIG_MEASURE_ROUNDS=$rounds" \
    "CONFIG_MEASURE_TLS_HOST=\"$ip\"" "$@" > "$conf"
  echo "== $name: build"
  (cd "$src" && idf.py -B "$b" -D SDKCONFIG="$b/sdkconfig" -D IDF_TARGET="$target" \
     -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;$secrets;$conf" -D MEASURE_CA="$work/tls-cert.pem" build) \
    > "$work/$name-build.log" 2>&1 \
    || { echo "build failed, see $work/$name-build.log" >&2; tail -20 "$work/$name-build.log" >&2; exit 1; }
  (cd "$src" && idf.py -B "$b" -D SDKCONFIG="$b/sdkconfig" size) > "$work/$name-size.txt" 2>/dev/null || true
  [ -n "${DRY:-}" ] && { echo "   built"; return; }
  echo "== $name: flash and measure ($rounds rounds)"
  (cd "$src" && idf.py -B "$b" -D SDKCONFIG="$b/sdkconfig" -p "$port" flash) > "$work/$name-flash.log" 2>&1 \
    || { echo "flash failed, see $work/$name-flash.log" >&2; exit 1; }
  python3 - "$port" "$out/$name.log" "$((rounds * 40 + 60))" <<'EOF'
import re, sys, time, serial
port, out, limit = sys.argv[1], sys.argv[2], float(sys.argv[3])
s = serial.Serial()
s.port, s.baudrate, s.timeout, s.dtr, s.rts = port, 115200, 1, False, False
s.open()
end = time.time() + limit
with open(out, 'w') as f:
    while time.time() < end:
        line = s.readline().decode('utf-8', 'replace')
        if not line:
            continue
        line = re.sub(r'\b\d{1,3}(\.\d{1,3}){3}\b', '<ip>', line)  # no addresses in the logs
        f.write(line); f.flush()
        if line.startswith('MEASURE'):
            print('  ' + line.strip())
        if line.startswith('MEASURE done'):
            break
EOF
}

# The post-quantum one first; the rest is compared with it.
run pinscope-pq    "CONFIG_PINSCOPE_PQ=y"
run pinscope       "CONFIG_PINSCOPE_PQ=n"
run tls13          "CONFIG_MEASURE_TLS=y"
run tls12          "CONFIG_MEASURE_TLS=y" "CONFIG_MEASURE_TLS12=y"
run pq-frag16      "CONFIG_PINSCOPE_PQ=y" "CONFIG_MEASURE_FRAG_KB=16"
run pq-frag8       "CONFIG_PINSCOPE_PQ=y" "CONFIG_MEASURE_FRAG_KB=8"
run pq-frag4       "CONFIG_PINSCOPE_PQ=y" "CONFIG_MEASURE_FRAG_KB=4"
[ -n "${DRY:-}" ] && exit 0

TARGET=$target ROUNDS=$rounds node "$here/summarize.mjs" "$out" "$work"
grep "^tls:" "$work/tls.log" | sort | uniq -c | sed 's/^/  /' || true
echo "results: $out/results.md"
