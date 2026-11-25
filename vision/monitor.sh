#!/usr/bin/env bash
# Keeps the DroidCam client connected to the phone.
# - reconnects when the app is closed/restarted or the link drops
# - if the phone IP changed, scans the LAN for an open DroidCam port
set -u
PHONE_IP="${PHONE_IP:-192.168.1.4}"
PORT="${DROIDCAM_PORT:-4747}"
LOG=/tmp/opencode/droidcam-monitor.log

log() { echo "[monitor] $(date +%T) $*" >>"$LOG"; }

connected() { ss -tn 2>/dev/null | grep -q "$PHONE_IP:$PORT"; }

scan_phone() {
    local net
    net=$(ip -4 route | awk '/default/ {print $3}' | cut -d. -f1-3)
    [ -z "$net" ] && return 1
    log "scanning $net.0/24 for port $PORT"
    for i in $(seq 1 254); do
        ( timeout 1 bash -c ">/dev/tcp/$net.$i/$PORT" 2>/dev/null \
            && echo "$net.$i" >>"$LOG.found" ) &
    done
    wait
    local ip
    ip=$(head -1 "$LOG.found" 2>/dev/null)
    rm -f "$LOG.found"
    [ -n "$ip" ] && { PHONE_IP="$ip"; log "found phone at $ip"; return 0; }
    return 1
}

log "target $PHONE_IP:$PORT"
fails=0
while true; do
    if connected; then
        fails=0
        sleep 10
        continue
    fi
    # stale client (process alive but no TCP session) -> kill it
    pkill -x droidcam-cli 2>/dev/null
    sleep 1

    if ! timeout 2 bash -c ">/dev/tcp/$PHONE_IP/$PORT" 2>/dev/null; then
        fails=$((fails + 1))
        log "phone $PHONE_IP:$PORT not reachable (attempt $fails) - is the app open?"
        if [ $((fails % 3)) -eq 0 ]; then
            scan_phone || true
        fi
        sleep 5
        continue
    fi

    log "connecting to $PHONE_IP:$PORT"
    droidcam-cli -v "$PHONE_IP" "$PORT" >>/tmp/opencode/droidcam-client.log 2>&1 &
    sleep 5
    if connected; then
        log "connected"
        fails=0
    else
        log "connect attempt failed"
        sleep 3
    fi
done
