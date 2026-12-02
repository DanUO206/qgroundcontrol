#!/usr/bin/env python3
"""Verify rendered Fly View video for every source in the real SITL test stages."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import time

from PIL import Image, ImageStat

from sitl_discovery import add_fixture_arguments, prepare_args, read_log, run_stage, spawn, wait_for


COLORS = [(225, 22, 30), (22, 206, 47), (30, 45, 237), (242, 222, 31), (208, 28, 206),
          (35, 205, 220), (239, 133, 31), (124, 56, 22), (245, 245, 245), (92, 81, 219)]


def bound_udp_ports(pid):
    socket_inodes = set()
    for fd in Path(f"/proc/{pid}/fd").iterdir():
        try:
            target = os.readlink(fd)
        except FileNotFoundError:
            continue
        if target.startswith("socket:["):
            socket_inodes.add(target[8:-1])
    return {int(fields[1].split(":")[1], 16)
            for entry in Path(f"/proc/{pid}/net/udp").read_text().splitlines()[1:]
            if (fields := entry.split())[9] in socket_inodes}


def configure_profile(profile, vehicles, port_base):
    with profile.open("a") as settings:
        settings.write("\n[MainWindowState]\nx=0\ny=0\nwidth=1400\nheight=900\nvisibility=2\n"
                       "[QGCQml]\nMainFlyWindowIsMap=false\nIsPIPVisible=true\n"
                       "[Video]\nvideoSource=Vehicle Video (by SYSID)\nstreamEnabled=true\nforceVideoDecoder=1\n"
                       "[VehicleVideoSources]\nselectedSysid=0\n")
        for index, (sysid, _) in enumerate(vehicles):
            settings.write(f"{sysid}\\transport=0\n{sysid}\\endpoint=127.0.0.1:{port_base + index}\n"
                           f"{sysid}\\name=Camera {index + 1:02d}\n")


def start_stream(stack, directory, sysid, color, port, env):
    rgb_hex = "".join(f"{channel:02x}" for channel in color)
    command = ["gst-launch-1.0", "-q", "videotestsrc", "is-live=true", "pattern=solid-color",
               f"foreground-color=0xff{rgb_hex}", "!", "video/x-raw,format=I420,framerate=12/1,width=320,height=180",
               "!", "textoverlay", f"text=SYSID {sysid}", "font-desc=Sans Bold 26", "halignment=center",
               "valignment=center", "!", "x264enc", "tune=zerolatency", "key-int-max=6",
               "!", "rtph264pay", "config-interval=1", "pt=96", "!", "udpsink", "host=127.0.0.1", f"port={port}"]
    (directory / f"video-{sysid}.command.json").write_text(json.dumps(command) + "\n")
    return spawn(stack, command, directory / f"video-{sysid}.log", cwd=directory, env=env)


def exercise_video(args, port_base, directory, vehicles, env, qgc, stack):
    env["QT_SCALE_FACTOR"] = "1"
    streams = [start_stream(stack, directory, sysid, COLORS[index], port_base + index, env)
               for index, (sysid, _) in enumerate(vehicles)]
    all_ports = set(range(port_base, port_base + len(vehicles)))
    qgc_log = directory / "qgc.log"

    def xdo(*command):
        return subprocess.check_output([args.xdotool, *map(str, command)], env=env, text=True, stderr=subprocess.DEVNULL).strip()

    def event_count(sysid):
        return read_log(qgc_log).count(f"Decoding video for SYSID {sysid} (")

    def select(index):
        xdo("mousemove", 633, 80, "click", 1, "key", "Home")
        for _ in range(index + 1):
            xdo("key", "Down")
        xdo("key", "Return")

    def screenshot(label):
        path = directory / f"{label}.png"
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "x11grab", "-draw_mouse", "0",
                        "-video_size", "1600x1000", "-i", env["DISPLAY"], "-frames:v", "1", "-threads", "1", str(path)],
                       check=True, env=env)
        return path

    window = xdo("search", "--onlyvisible", "--pid", qgc.pid).splitlines()[0]
    xdo("windowsize", window, 1400, 900, "windowmove", window, 0, 0, "windowfocus", window)
    xdo("mousemove", 915, 425, "click", "--repeat", len(vehicles) + 2, "--delay", 180, 1)

    outputs = []
    for index, (sysid, _) in enumerate(vehicles):
        count = event_count(sysid)
        select(index)
        try:
            wait_for(lambda: event_count(sysid) > count, 10, f"SYSID {sysid} did not decode, see {qgc_log}")
        except RuntimeError:
            screenshot(f"selection-failure-{sysid}")
            raise
        time.sleep(0.35)
        path = screenshot(f"decoded-{sysid}")
        with Image.open(path) as frame:
            rgb = ImageStat.Stat(frame.convert("RGB").crop((380, 300, 410, 330))).mean
        if max(abs(expected - actual) for expected, actual in zip(COLORS[index], rgb)) > 28:
            raise RuntimeError(f"SYSID {sysid} rendered {rgb}, expected {COLORS[index]}. See {path}")
        ports = bound_udp_ports(qgc.pid) & all_ports
        if ports != {port_base + index} or any(stream.poll() is not None for stream in streams):
            raise RuntimeError(f"SYSID {sysid} expected one QGC bound video port, found {ports}")
        outputs.append({"sysid": sysid, "udp_port": port_base + index, "pixel_rgb": rgb, "evidence": path.name})
        print(f"PASS Fly View SYSID {sysid}, observed RGB {rgb}, bound UDP video port {port_base + index}", flush=True)

    source_starts = re.findall(r"Starting video for SYSID (\d+)", read_log(qgc_log))
    if source_starts != [str(sysid) for sysid, _ in vehicles]:
        raise RuntimeError(f"Unexpected receiver start sequence {source_starts}")
    (directory / "rendered-video.json").write_text(json.dumps(outputs, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_fixture_arguments(parser)
    parser.add_argument("--xdotool", default="xdotool")
    parser.add_argument("--video-port-base", type=int, default=48200)
    args = parser.parse_args()
    if args.desktop or args.hold:
        parser.error("The video comparison requires its isolated Xvfb display.")
    prepare_args(args)
    for stage in args.stages:
        port_base = args.video_port_base + 10 * stage
        run_stage(args, stage,
                  configure=lambda profile, fleet: configure_profile(profile, fleet, port_base),
                  exercise=lambda *fixture: exercise_video(args, port_base, *fixture))


if __name__ == "__main__":
    main()
