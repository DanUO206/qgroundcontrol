# Scalable multi-vehicle QGroundControl

This build uses QGroundControl v5.0.8. Fly View keeps the native active vehicle for telemetry and regular QGC commands. Video and joystick ownership each have their own SYSID selector.

## Build on Ubuntu 24.04

Install the prerequisites and Qt **6.8.3** desktop modules listed in the [v5.0.8 development guide](../en/qgc-dev-guide/getting_started/index.md). Keep GStreamer, its H.264 decoder plugins, and Qt OpenGL support enabled. Run these commands from the feature checkout.

```bash
git submodule update --init --recursive
qt_683=/path/to/Qt/6.8.3/gcc_64
qgc_build=/path/to/separate/qgc-scalable-build
"$qt_683/bin/qt-cmake" -S . -B "$qgc_build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DQGC_BUILD_TESTING=ON \
  -DQGC_STABLE_BUILD=ON -DQGC_ENABLE_GST_VIDEOSTREAMING=ON
cmake --build "$qgc_build" --parallel
"$qgc_build/Debug/QGroundControl"
```

The feature pins GPSDrivers and libevents to compatible commits. The upstream tag references moving `main` branches for both. When reproducing the clean baseline, pass `-DCPM_px4-gpsdrivers_SOURCE=/path/to/compatible/gpsdrivers` and `-DCPM_libevents_SOURCE=/path/to/compatible/libevents` using the commits recorded in the [development log](PROGRESS.md). Qt, the fixed MAVLink library revision, and the QGC baseline remain at their release versions.

## Video

Open **Fly View** and expand the video tile. The video selector shows connected SYSIDs and whether each has a configured source. **Configure video** lets you add, edit, or remove a source by SYSID, with an optional display name. Choose **Vehicle Video (by SYSID)** under **Application Settings → Video** if the profile was previously configured for a different source.

| Transport | Example endpoint | Meaning |
| --- | --- | --- |
| RTP/UDP H.264 | `0.0.0.0:5600` | Listen on UDP port 5600 on all IPv4 interfaces. The producer sends RTP packets with H.264 payload. |
| RTSP H.264 | `rtsp://192.0.2.10:8554/camera` | Read the H.264 stream published by the RTSP server. |

Give simultaneously configured UDP sources distinct bind endpoints. A wildcard overlaps all IPv4 addresses for the same port. Mappings and the requested video SYSID are stored in the QGC settings profile. A missing stream keeps the selected SYSID and retries that source. The UI blanks the video during switching and shows that SYSID's current reception state. RTSP credentials entered in the endpoint are stored in the local QGC settings file, so keep that file private.

## Joystick

Calibrate the controller using QGC's Joystick Setup and enable joystick input on the intended vehicle. Use the Fly View joystick selector to request its SYSID. The adjacent status reports the actual owner or **No control**. A request requires an available ArduPilot Copter, Plane/VTOL or Rover, disarmed at acquisition, with fresh autopilot telemetry and parameters confirming the configured QGC sender can supply RC input. Hold the calibrated direction sticks centered, use the configured safe throttle position, and release all buttons until the status shows ownership.

Video selection and the native active-vehicle selector do not transfer joystick ownership. Select **No vehicle** to revoke control. A handover invalidates queued input and uses the ArduPilot axis-override release. The target stays inhibited until the previous vehicle's finite `RC_OVERRIDE_TIME` has elapsed and a fresh disarmed heartbeat confirms the handover policy. Loss of the controller or vehicle clears authority, and reconnection requires an explicit request. An unresolved release can keep the next request inhibited until the previous vehicle reconnects and meets the release policy.

## Test evidence

See the [development log](PROGRESS.md) for phase status, toolchain decisions, and the evidence directory. Run the standard native tests using `ctest --test-dir "$qgc_build/test" --output-on-failure`. Simulator and physical joystick verification are tracked separately in the test report.
