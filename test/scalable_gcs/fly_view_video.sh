#!/usr/bin/env bash
set -euo pipefail

qgc=${QGC_EXECUTABLE:?Set QGC_EXECUTABLE to the feature binary}
sitl=${ARDUPILOT_DIR:?Set ARDUPILOT_DIR to the checkout with ArduPilot SITL binaries}
xvfb=${XVFB_EXECUTABLE:-Xvfb}
xdotool=${XDOTOOL_EXECUTABLE:-xdotool}
python=${PYTHON_EXECUTABLE:-python3}
evidence=${QGC_EVIDENCE_DIR:?Set QGC_EVIDENCE_DIR to an existing evidence directory}
mavlink_port=${QGC_TEST_MAVLINK_PORT:-49161}
red_port=${QGC_TEST_RED_PORT:-49172}
green_port=${QGC_TEST_GREEN_PORT:-49173}
sitl_base_port=${QGC_TEST_SITL_BASE_PORT:-49200}

export QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1
run=$(mktemp -d "$evidence/fly-view-video.XXXXXX")
mkdir -p "$run"/{config/QGroundControl,cache,data,runtime,tmp,copter,rover}
chmod 700 "$run/runtime"
export XDG_CONFIG_HOME="$run/config" XDG_DATA_HOME="$run/data" XDG_CACHE_HOME="$run/cache" XDG_RUNTIME_DIR="$run/runtime" TMPDIR="$run/tmp"
printf '%s\n' "$run"
cat > "$run/config/QGroundControl/QGroundControl.ini" <<INI
[General]
SettingsVersion=9
firstRunPromptIdsShown="1,2"
audioMuted=true

[AutoConnect]
autoConnectUDP=true
udpListenPort=$mavlink_port
autoConnectPixhawk=false
autoConnectSiKRadio=false
autoConnectRTKGPS=false
autoConnectLibrePilot=false
autoConnectZeroConf=false

[MainWindowState]
x=0
y=0
width=1400
height=900
visibility=2

[QGCQml]
MainFlyWindowIsMap=false
IsPIPVisible=true

[Video]
videoSource=Vehicle Video (by SYSID)
streamEnabled=true
forceVideoDecoder=1

[VehicleVideoSources]
selectedSysid=2
2\\transport=0
2\\endpoint=127.0.0.1:$red_port
2\\name=Copter
3\\transport=0
3\\endpoint=127.0.0.1:$green_port
3\\name=Rover
INI

children=()
cleanup() {
    for pid in "${children[@]}"; do
        if [[ $(ps -o ppid= -p "$pid" | tr -d ' ') == "$$" ]]; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    for pid in "${children[@]}"; do
        wait "$pid" 2>/dev/null || true
    done
}
trap cleanup EXIT
wait_for() {
    local description=$1
    shift
    for _ in {1..100}; do
        if "$@"; then
            return
        fi
        sleep 0.1
    done
    echo "Timed out waiting for $description" >&2
    return 1
}
capture() {
    xwd -silent -root | ffmpeg -hide_banner -loglevel error -y -f image2pipe -c:v xwd -i pipe:0 -vf format=rgb24 -frames:v 1 "$run/$1.png"
}

assert_color() {
    capture "$1"
    "$python" - "$run/$1.png" "$2" <<'PYTHON'
import sys
from pathlib import Path
from statistics import median

from PIL import Image

path = Path(sys.argv[1])
expected = sys.argv[2]
with Image.open(path) as image:
    samples = [image.getpixel((x, y)) for x in (480, 530, 580) for y in (330, 430, 530)]
rgb = tuple(median(sample[channel] for sample in samples) for channel in range(3))
red, green, blue = rgb
observed = "red" if red > 2 * max(green, blue) and red > 120 else (
    "green" if green > 2 * max(red, blue) and green > 120 else "neither"
)
print(f"{path.name} {rgb} {observed}")
if observed != expected:
    raise SystemExit(f"Expected {expected} for {path.name}")
PYTHON
}

assert_bound_video_port() {
    "$python" - "$qgc_pid" "$red_port" "$green_port" "$1" <<'PYTHON'
import os
import sys
from pathlib import Path

pid, red, green, expected = map(int, sys.argv[1:])
process = Path(f"/proc/{pid}")
sockets = set()
for descriptor in (process / "fd").iterdir():
    try:
        target = os.readlink(descriptor)
    except FileNotFoundError:
        continue
    if target.startswith("socket:["):
        sockets.add(target[8:-1])
rows = (process / "net/udp").read_text().splitlines()[1:]
bound = {int(row.split()[1].split(":")[1], 16) for row in rows if row.split()[9] in sockets}
selected = bound & {red, green}
print(f"QGC video ports {selected}")
if selected != ({expected} if expected else set()):
    raise SystemExit(f"Expected only video port {expected}, found {selected}")
PYTHON
}

start_qgc() {
    local log=$1
    "$qgc" --allow-multiple --logging:qgc.vehicle.multivehiclemanager,qgc.videomanager.videomanager,qgc.videomanager.videoreceiver.gstreamer.gstvideoreceiver \
        > "$run/$log" 2>&1 &
    qgc_pid=$!
    children+=("$qgc_pid")
    wait_for 'Qt window' "$xdotool" search --onlyvisible --pid "$qgc_pid" > "$run/window" 2> "$run/window-search.log"
    window=$(head -1 "$run/window")
}

start_rover() {
    local log=$1
    (cd "$run/rover" && exec "$sitl/build/sitl/bin/ardurover" --base-port "$sitl_base_port" -I1 --model rover --sysid 3 \
        --autotest-dir "$sitl/Tools/autotest" --serial0 "udpclient:127.0.0.1:$mavlink_port") >"$run/rover/$log" 2>&1 &
    rover_pid=$!
    children+=("$rover_pid")
}

dismiss_notices() {
    # Native QGC can show both a connection notice and its upstream version notice.
    "$xdotool" windowfocus "$window" mousemove --window "$window" 915 427 click --repeat 3 --delay 350 1
}

sender() {
    local name=$1
    local port=$2
    gst-launch-1.0 -q videotestsrc is-live=true pattern="$name" ! \
        video/x-raw,format=I420,framerate=12/1,width=320,height=180 ! \
        x264enc tune=zerolatency key-int-max=6 ! rtph264pay config-interval=1 pt=96 ! \
        udpsink host=127.0.0.1 port="$port" > "$run/$name.log" 2>&1 &
    media_pid=$!
    children+=("$media_pid")
}

choose_video() {
    local id=$1
    # In this controlled profile the first entry is No video selected. Rover joined first.
    local moves=1
    if [[ $id == 2 ]]; then
        moves=2
    fi
    "$xdotool" mousemove --window "$window" 635 80 click 1 key Home
    for ((step = 0; step < moves; step++)); do
        "$xdotool" key Down
    done
    "$xdotool" key Return
}

event_count() {
    rg -c "$1" "$run/qgc.log" || true
}

new_event() {
    local pattern=$1 prior=$2
    local now
    now=$(event_count "$pattern")
    [[ ${now:-0} -gt $prior ]]
}

"$xvfb" -displayfd 3 -screen 0 1600x1000x24 -nolisten tcp -noreset 3>"$run/display" >"$run/xvfb.log" 2>&1 &
children+=("$!")
wait_for 'Xvfb display number' test -s "$run/display"
export DISPLAY=":$(cat "$run/display")"
xdpyinfo >/dev/null

start_qgc qgc.log
sender red "$red_port"
start_rover stdout.log
wait_for 'Rover discovery' rg -q 'Adding new vehicle.* 3 1 ' "$run/qgc.log"

(cd "$run/copter" && exec "$sitl/build/sitl/bin/arducopter" --base-port "$((sitl_base_port+30))" -I0 --model quad --sysid 2 \
    --autotest-dir "$sitl/Tools/autotest" --serial0 "udpclient:127.0.0.1:$mavlink_port") >"$run/copter/stdout.log" 2>&1 &
children+=("$!")
wait_for 'Copter discovery' rg -q 'Adding new vehicle.* 2 1 ' "$run/qgc.log"
if ! wait_for 'Copter video decoding' rg -q 'Decoding video for SYSID 2' "$run/qgc.log"; then
    capture boot-failure
    exit 1
fi
dismiss_notices
sleep 0.3
assert_color copter red
assert_bound_video_port "$red_port"
active_vehicle_changes=$(event_count 'MultiVehicleManager::_setActiveVehiclePhase2')

choose_video 3
if ! wait_for 'Rover video starts' rg -q 'Starting video for SYSID 3' "$run/qgc.log"; then
    capture selection-failure
    exit 1
fi
assert_color rover-waiting neither
wait_for 'Rover missing-source stop' rg -q 'Stopped video for SYSID 3' "$run/qgc.log"
assert_color rover-unavailable neither
if rg -q 'Decoding video for SYSID 3' "$run/qgc.log"; then
    echo "Missing Rover sender was reported as decoded" >&2
    exit 1
fi

sender green "$green_port"
green_pid=$media_pid
wait_for 'Rover video recovers' rg -q 'Decoding video for SYSID 3' "$run/qgc.log"
sleep 0.4
assert_color rover green
assert_bound_video_port "$green_port"

prior=$(event_count 'Decoding video for SYSID 2')
choose_video 2
wait_for 'Copter video returns' new_event 'Decoding video for SYSID 2' "$prior"
sleep 0.4
assert_color copter-return red
assert_bound_video_port "$red_port"

prior=$(event_count 'Decoding video for SYSID 3')
choose_video 3
choose_video 2
choose_video 3
wait_for 'Latest rapid selection decodes' new_event 'Decoding video for SYSID 3' "$prior"
sleep 0.4
assert_color rover-rapid green
assert_bound_video_port "$green_port"

prior=$(event_count 'Stopped video for SYSID 3')
kill "$green_pid"
wait "$green_pid" || true
wait_for 'Rover stream loss interrupts decode' new_event 'Stopped video for SYSID 3' "$prior"
assert_color rover-stale neither

prior=$(event_count 'Decoding video for SYSID 3')
sender green "$green_port"
wait_for 'Rover video resumes without reselection' new_event 'Decoding video for SYSID 3' "$prior"
sleep 0.4
assert_color rover-resumed green
assert_bound_video_port "$green_port"

[[ $(event_count 'MultiVehicleManager::_setActiveVehiclePhase2') == "$active_vehicle_changes" ]]
rg -q '^selectedSysid=3$' "$run/config/QGroundControl/QGroundControl.ini"

prior=$(event_count 'Stopped video for SYSID 3')
kill "$rover_pid"
wait "$rover_pid" || true
wait_for 'selected Rover heartbeat loss stops its video' new_event 'Stopped video for SYSID 3' "$prior"
assert_color rover-disconnected neither
assert_bound_video_port 0

prior=$(event_count 'Decoding video for SYSID 3')
start_rover reconnect.log
wait_for 'selected Rover returns and resumes its video' new_event 'Decoding video for SYSID 3' "$prior"
dismiss_notices
sleep 0.4
assert_color rover-reconnected green
assert_bound_video_port "$green_port"

"$python" - "$run/qgc.log" <<'PYTHON'
import re
import sys
from pathlib import Path

session = None
cycles = 0
for action, sysid in re.findall(r"(Starting|Stopped|Decoding) video for SYSID (\d+)", Path(sys.argv[1]).read_text()):
    if action == "Starting":
        assert session is None, f"Started {sysid} before {session} stopped"
        session = sysid
        cycles += 1
    else:
        assert session == sysid, f"{action} callback for {sysid} while session is {session}"
        if action == "Stopped":
            session = None
assert cycles >= 8
print(f"Verified serialized lifecycle over {cycles} receiver sessions")
PYTHON

"$xdotool" mousemove --window "$window" 808 80 click 1
sleep 0.3
capture video-source-editor
"$xdotool" key Escape

kill "$qgc_pid"
wait "$qgc_pid" || true
start_qgc qgc-restart.log
wait_for 'persisted Rover decodes on QGC restart' rg -q 'Decoding video for SYSID 3' "$run/qgc-restart.log"
dismiss_notices
sleep 0.4
assert_color rover-after-qgc-restart green
assert_bound_video_port "$green_port"
if rg -q 'Starting video for SYSID 2' "$run/qgc-restart.log"; then
    echo "An unselected Copter receiver started after QGC restart" >&2
    exit 1
fi

echo "PASS Fly View switching, loss and persistence with Copter SYSID 2 and Rover SYSID 3"
