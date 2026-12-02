# Physical USB joystick verification

**Status: PENDING USER VERIFICATION**. Use only loopback SITL. Disconnect links to physical vehicles and keep the simulators disarmed. Do not select real actuators or turn on force-arm options.

From the feature checkout on your desktop, run the two-simulator fixture with Python 3 and `pymavlink` installed. Use a new output directory for each run.

```bash
fixture_python=/path/to/python-with-pymavlink
qgc_bin=/path/to/qgc-build/Debug/QGroundControl
sitl_tree=/path/to/ardupilot
capture_run=/tmp/qgc-usb-joystick-2-3
"$fixture_python" test/scalable_gcs/sitl_discovery.py \
  --qgc "$qgc_bin" --ardupilot "$sitl_tree" \
  --stages 2 --desktop --hold --output "$capture_run"
```

The fixture gives each simulator its own UDP relay and records the MAVLink packets in `stage-2/sysid-*/mavlink.jsonl`. Closing QGC stops the fixture. Add `--swap-two` and a new output directory for the second pair. Inspect the capture in another terminal. The example includes the assigned **Gripper Close** command.

```bash
python3 - "$capture_run" <<'PY_CAPTURE'
import json
from pathlib import Path
import sys

for path in sorted(Path(sys.argv[1]).glob("stage-2/sysid-*/mavlink.jsonl")):
    for line in path.read_text().splitlines():
        frame = json.loads(line)
        if frame.get("direction") != "to_sitl":
            continue
        if frame.get("mavpackettype") == "MANUAL_CONTROL" or frame.get("command") == 211:
            print(frame)
PY_CAPTURE
```

1. Start the session with a Copter on SYSID 2 and a Rover on SYSID 3. Capture the MAVLink sent from QGC to each simulator and open Fly View. Before selecting a joystick target, move a stick and press an assigned button. Pass if the toolbar says **No control** and the capture contains no joystick `MANUAL_CONTROL` or mapped command.
2. Select each vehicle through the native active-vehicle selector. In Joystick Setup, calibrate the USB device and enable **Allow physical joystick for this vehicle** for both vehicles. Verify that the raw axis monitor and mappings still respond. Assign **Gripper Close** to a button in the simulation. Keep all buttons released, center roll, pitch and yaw, and bring throttle fully down for **Down Zero** or to the center for **Center Zero**.
3. Request **SYSID 2** in the Fly View joystick selector. Pass if control stays inhibited with a deflected stick or held button and shows **Joystick • SYSID 2** after continuously safe input. Move roll through a small range, press the mapped button, and inspect the capture. The `MANUAL_CONTROL.target` and mapped `COMMAND_LONG.target_system` must be 2, and the receiving SITL endpoint must be the one for 2. The MAVLink header contains QGC's sender SYSID separately.
4. While SYSID 2 owns the joystick, switch the video to SYSID 3 and change the native active vehicle. Pass if the toolbar and the packet target stay on 2. Request joystick control of SYSID 3 while holding an input. Pass if ordinary joystick traffic stops to both targets, a release packet goes to 2 with `x=y=z=r=32767` and `buttons=0`, and SYSID 3 acquires only after override expiry, the old vehicle's fresh disarmed heartbeat, and a continuous safe input period. Check that the mapped command and ordinary input then reach only 3. Repeat from 3 back to 2.
5. While a target has authority, unplug the controller. Pass if QGC shows **No control** and ordinary joystick packets stop. Reconnect the same controller. Its calibration should still be available, with no ordinary output until explicitly reselected. Repeat by stopping the controlling simulator and then restarting it with the same SYSID. Pass if no other SYSID picks up authority and the reconnected target requires a new request.
6. Repeat steps 1–5 using `--swap-two` for Rover SYSID 1 and Copter SYSID 73. Restart QGC with the controller plugged in. Pass if startup shows **No control** and there are no ordinary joystick packets until explicit acquisition.

Save the screen recording or screenshots, decoded packet capture, simulator logs, device make and model, and the QGC commit with the reported results. Unexpected targets, automatic reacquisition, or ordinary input during transfer count as failures.
