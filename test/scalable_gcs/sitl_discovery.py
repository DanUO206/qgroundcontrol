#!/usr/bin/env python3
"""Run staged QGC discovery against real, loopback-only ArduPilot SITL processes."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import threading
import time

from pymavlink.dialects.v20 import ardupilotmega as mavlink


STAGES = {
    2: [(3, "rover"), (2, "quad")],
    5: [(73, "plane"), (2, "rover"), (1, "quad"), (3, "rover"), (17, "quadplane")],
    10: [(201, "rover"), (51, "quad"), (3, "quad"), (1, "rover"), (127, "plane"),
         (2, "rover"), (9, "quadplane"), (17, "rover"), (73, "quad"), (42, "plane")],
}
SITL_BINARIES = {"rover": "ardurover", "quad": "arducopter", "plane": "arduplane", "quadplane": "arduplane"}
DISCOVERY = re.compile(r'Adding new vehicle .*?"[^"\n]*"\s+(\d+)\s+1\s+(\d+)\s+(\d+)')


def wait_for(predicate, timeout, message):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        value = predicate()
        if value:
            return value
        time.sleep(0.1)
    raise RuntimeError(message)


def read_log(path):
    return path.read_text(errors="replace") if path.exists() else ""


def spawn(stack, command, path, *, cwd, env=None, **options):
    stream = stack.enter_context(path.open("wb"))
    child = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT, cwd=cwd, env=env, **options)

    def stop():
        if child.poll() is None:
            child.terminate()
            try:
                child.wait(10)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()

    stack.callback(stop)
    return child


def start_mavlink_relay(stack, path, qgc_port, sysid):
    """Keep a distinct QGC destination per SITL and record the actual receiving peer."""
    endpoint = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
    endpoint.bind(("127.0.0.1", 0))
    endpoint.settimeout(0.2)
    qgc_address = ("127.0.0.1", qgc_port)
    log = stack.enter_context(path.open("w", buffering=1))
    shutdown = threading.Event()

    def relay():
        simulation_address = None
        incoming, outgoing = mavlink.MAVLink(None), mavlink.MAVLink(None)
        incoming.robust_parsing = outgoing.robust_parsing = True
        while not shutdown.is_set():
            try:
                packet, source = endpoint.recvfrom(65536)
            except TimeoutError:
                continue
            to_sim = source == qgc_address
            if to_sim:
                if simulation_address is None:
                    continue
                endpoint.sendto(packet, simulation_address)
            else:
                simulation_address = source
                endpoint.sendto(packet, qgc_address)

            for frame in (outgoing if to_sim else incoming).parse_buffer(packet) or []:
                message = frame.get_type()
                outgoing_control = to_sim and message in {"MANUAL_CONTROL", "RC_CHANNELS_OVERRIDE", "COMMAND_LONG",
                                                          "COMMAND_INT", "SET_MODE", "PARAM_REQUEST_LIST"}
                incoming_identity = not to_sim and message in {"HEARTBEAT", "AUTOPILOT_VERSION"}
                if outgoing_control or incoming_identity:
                    record = {**frame.to_dict(), "monotonic_s": time.monotonic(), "endpoint_sysid": sysid,
                              "sender_sysid": frame.get_srcSystem(), "direction": "to_sitl" if to_sim else "to_qgc"}
                    log.write(json.dumps(record) + "\n")

    worker = threading.Thread(target=relay, name=f"mavlink-relay-{sysid}")
    worker.start()

    def stop():
        shutdown.set()
        worker.join()

    stack.callback(stop)
    return endpoint.getsockname()[1]


def prepare_profile(directory, qgc_port, virtual_joystick):
    env = os.environ.copy()
    for key, child in (("XDG_CONFIG_HOME", "config"), ("XDG_DATA_HOME", "data"),
                       ("XDG_CACHE_HOME", "cache"), ("XDG_RUNTIME_DIR", "runtime"), ("TMPDIR", "tmp")):
        location = directory / child
        location.mkdir(mode=0o700)
        env[key] = str(location)
    profile = directory / "config" / "QGroundControl"
    profile.mkdir()
    (profile / "QGroundControl.ini").write_text(f'''[General]
SettingsVersion=9
firstRunPromptIdsShown="1,2"
audioMuted=true
virtualJoystick={str(virtual_joystick).lower()}
virtualJoystickAutoCenterThrottle=true
[AutoConnect]
autoConnectUDP=true
udpListenPort={qgc_port}
autoConnectPixhawk=false
autoConnectSiKRadio=false
autoConnectRTKGPS=false
autoConnectLibrePilot=false
autoConnectZeroConf=false
''')
    env.update(QT_QPA_PLATFORM="xcb", LIBGL_ALWAYS_SOFTWARE="1")
    return env


def run_stage(args, stage, exercise=None, configure=None):
    directory = args.output / f"stage-{stage}"
    directory.mkdir(parents=True, exist_ok=False)
    qgc_log = directory / "qgc.log"
    qgc_port = args.qgc_port + stage
    env = prepare_profile(directory, qgc_port, args.virtual_joystick)
    fixtures = [(1, "rover"), (73, "quad")] if args.swap_two and stage == 2 else STAGES[stage]
    if configure:
        configure(directory / "config" / "QGroundControl" / "QGroundControl.ini", fixtures)

    with ExitStack() as stack:
        if not args.desktop:
            read_fd, write_fd = os.pipe()
            try:
                xvfb = spawn(stack, [args.xvfb, "-displayfd", str(write_fd), "-screen", "0", "1600x1000x24",
                                    "-noreset", "-nolisten", "tcp"], directory / "xvfb.log", cwd=directory,
                             pass_fds=(write_fd,))
            finally:
                os.close(write_fd)
            with os.fdopen(read_fd) as display:
                ready, _, _ = select.select([display], [], [], 10)
                display_number = display.readline().strip() if ready else ""
            if not display_number.isdigit() or xvfb.poll() is not None:
                raise RuntimeError(f"Xvfb did not provide a display. See {directory / 'xvfb.log'}")
            env["DISPLAY"] = f":{display_number}"
        (directory / "display.txt").write_text(env["DISPLAY"] + "\n")
        qgc = spawn(stack, [args.qgc, "--allow-multiple", "--logging:qgc.vehicle.multivehiclemanager,qgc.comms.udplink,VideoAllLog"],
                    qgc_log, cwd=directory, env=env)
        wait_for(lambda: f"UDP connected to {qgc_port}" in read_log(qgc_log), 30, f"QGC did not bind UDP, see {qgc_log}")

        def discovery():
            return {int(sysid): (int(firmware), int(vehicle_type))
                    for sysid, firmware, vehicle_type in DISCOVERY.findall(read_log(qgc_log))}

        processes = []
        for index, (sysid, model) in enumerate(fixtures):
            vehicle_dir = directory / f"sysid-{sysid}"
            vehicle_dir.mkdir()
            executable = args.plane_bin if SITL_BINARIES[model] == "arduplane" and args.plane_bin else (
                args.ardupilot / "build" / "sitl" / "bin" / SITL_BINARIES[model])
            instance = 30 + index
            base_port = args.sitl_base_port + index * 10
            relay_port = start_mavlink_relay(stack, vehicle_dir / "mavlink.jsonl", qgc_port, sysid)
            command = [executable, "--base-port", str(base_port), f"-I{instance}", "--model", model,
                       "--sysid", str(sysid), "--autotest-dir", args.ardupilot / "Tools" / "autotest",
                       "--serial0", f"udpclient:127.0.0.1:{relay_port}"]
            (vehicle_dir / "command.json").write_text(json.dumps(list(map(str, command)), indent=2) + "\n")
            process = spawn(stack, command, vehicle_dir / "sitl.log", cwd=vehicle_dir, env=env)
            processes.append(process)
            expected_firmware = mavlink.MAV_AUTOPILOT_ARDUPILOTMEGA
            wait_for(lambda: sysid in discovery(), 20, f"QGC did not discover {model} SYSID {sysid}, see {vehicle_dir}")
            if discovery()[sysid][0] != expected_firmware or process.poll() is not None:
                raise RuntimeError(f"Unexpected discovery for {model} SYSID {sysid}, see {vehicle_dir}")

        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as peripheral:
            peripheral.bind(("127.0.0.1", 0))
            peripheral_port = peripheral.getsockname()[1]
            encoder = mavlink.MAVLink(None, srcSystem=244, srcComponent=mavlink.MAV_COMP_ID_AUTOPILOT1)
            heartbeat = mavlink.MAVLink_heartbeat_message(mavlink.MAV_TYPE_CAMERA, mavlink.MAV_AUTOPILOT_INVALID, 0, 0, 0, 3)
            for _ in range(5):
                peripheral.sendto(heartbeat.pack(encoder), ("127.0.0.1", qgc_port))
                time.sleep(0.2)
            if f'"127.0.0.1") {peripheral_port}' not in read_log(qgc_log):
                raise RuntimeError("The test peripheral did not reach QGC")

        observed = discovery()
        if list(observed) != [sysid for sysid, _ in fixtures] or any(p.poll() is not None for p in [qgc, *processes]):
            raise RuntimeError(f"Expected all {stage} vehicles in requested connection order, got {observed}")
        output = {"discovery": observed, "nonvehicle_sysid_244_excluded": True, "simulators": stage}
        status = Path(f"/proc/{qgc.pid}/status").read_text()
        output["qgc_resources"] = {key: value.strip() for key, value in (line.split(":", 1) for line in status.splitlines())
                                   if key in {"VmRSS", "VmHWM", "Threads"}}
        (directory / "summary.json").write_text(json.dumps(output, indent=2) + "\n")
        print(f"PASS {stage} real SITL vehicles, connected SYSIDs {list(observed)}, evidence {directory}", flush=True)
        if exercise:
            exercise(directory, fixtures, env, qgc, stack)
        if args.hold:
            print(f"QGC is running. Close it or press Ctrl+C to stop the fixture. Captures are live in {directory}", flush=True)
            qgc.wait()


def add_fixture_arguments(parser):
    parser.add_argument("--qgc", type=Path, required=True, help="feature Debug/QGroundControl binary")
    parser.add_argument("--ardupilot", type=Path, required=True, help="checkout with the SITL binaries built")
    parser.add_argument("--plane-bin", type=Path, help="optional isolated Plane build from the same revision")
    parser.add_argument("--xvfb", default="Xvfb")
    parser.add_argument("--output", type=Path, required=True, help="new evidence directory")
    parser.add_argument("--stages", type=int, nargs="+", default=[2, 5, 10], choices=STAGES)
    parser.add_argument("--qgc-port", type=int, default=47200, help="UDP port prefix, each stage adds its vehicle count")
    parser.add_argument("--sitl-base-port", type=int, default=47600)
    parser.add_argument("--desktop", action="store_true", help="show QGC on the current desktop for USB testing")
    parser.add_argument("--hold", action="store_true", help="leave the fixture running until QGC closes")
    parser.add_argument("--swap-two", action="store_true", help="start two vehicles as Rover 1 and Copter 73")
    parser.add_argument("--virtual-joystick", action="store_true", help="enable the on-screen joystick in the test profile")


def prepare_args(args):
    for attr in ("qgc", "ardupilot", "output", "plane_bin"):
        if getattr(args, attr) is not None:
            setattr(args, attr, getattr(args, attr).resolve())
    args.output.mkdir(parents=True, exist_ok=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_fixture_arguments(parser)
    args = parser.parse_args()
    prepare_args(args)
    try:
        for stage in args.stages:
            run_stage(args, stage)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
