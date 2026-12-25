#!/usr/bin/env python3
"""A whole session against a fake panel, phone and audio daemon.

session.py BINARY PANEL_LIB CORES GAME.nes [picture-dir]
The phone side speaks XPAD as XREAL Stream does; the picture is read back from the panel.
"""
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

binary, panel_lib, cores, rom = map(os.path.abspath, sys.argv[1:5])
shots = sys.argv[5] if len(sys.argv) > 5 else None
W, H = 1920, 1080
A, B, SELECT, START, GUIDE = 1, 2, 64, 128, 1 << 16
UP, RIGHT, DOWN, LEFT = 1, 2, 4, 8

work = tempfile.mkdtemp(prefix="xr")
roms = work + "/roms"
os.makedirs(roms + "/nes")
shutil.copy(rom, roms + "/nes/Test Game.nes")
state = {"b": 0, "h": 0, "peer": None, "quiet": True}
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
udp.bind(("127.0.0.1", 27197))


ports = set()


def listen():
    while True:
        data, peer = udp.recvfrom(64)
        if data == b"XPADHELLO":
            ports.add(peer)
            state["peer"] = peer


def send():
    while True:
        if state["peer"] and not state["quiet"]:
            udp.sendto(b"XPAD" + struct.pack("<I6hBB", state["b"], 0, 0, 0, 0, 0, 0, state["h"], 0), state["peer"])
        time.sleep(0.02)


pcm = [0]


def tap(b=0, h=0, wait=0.25):
    state.update(b=b, h=h)
    time.sleep(0.09)
    state.update(b=0, h=0)
    time.sleep(wait)


def luma():
    with open(work + "/panel", "rb") as f:
        return f.read(W * H)


def box():
    """Lines of the panel that show anything."""
    y = luma()
    used = [r for r in range(H) if any(y[r * W:(r + 1) * W])]
    return (used[0], used[-1] + 1) if used else (0, 0)


def shot(name):
    if shots:
        y = luma()
        with open(f"{shots}/{name}.pgm", "wb") as f:
            f.write(b"P5\n%d %d\n255\n" % (W, H) + y)


for t in (listen, send):
    threading.Thread(target=t, daemon=True).start()

env = dict(os.environ, FAKE_PANEL=work + "/panel", XREAL_PHONE_IP="127.0.0.1", XREAL_WORN_ALWAYS="1")
env["DYLD_INSERT_LIBRARIES" if sys.platform == "darwin" else "LD_PRELOAD"] = panel_lib
cmd = [binary, "--roms", roms, "--data", work + "/data", "--cores", cores]


def start():
    p = subprocess.Popen(cmd, env=env)
    time.sleep(1.8)
    return p


def check(what, ok):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        shot("failed")
        p.kill()
        sys.exit(1)


p = start()
try:
    udp.settimeout(None)
    time.sleep(8)               # a quiet phone: every new socket would take a place in the USB tunnel
    check(f"does not open a socket after a socket ({len(ports)})", len(ports) == 1)
    state["quiet"] = False
    time.sleep(1.5)
    check("the list of games is shown and the pad has been found", state["peer"] and any(luma()))
    shot("1-list")
    tap(A)                      # into nes/
    tap(A, wait=2.0)            # start the game
    top, bottom = box()
    check(f"the game runs at x3 (lines {top}..{bottom})", 600 < bottom - top <= 720)
    shot("2-game")
    tap(SELECT | START)
    shot("3-menu")
    tap(h=DOWN)
    tap(A)                      # Размер экрана, on the picture itself
    before = box()
    tap(h=RIGHT, wait=0.4)
    tap(h=RIGHT, wait=0.4)
    after = box()
    check(f"the size grows in the game ({before} -> {after})", after[1] - after[0] > before[1] - before[0] + 150)
    shot("4-size")
    tap(B)
    tap(B, wait=0.6)            # back to the game
    big = box()
    check(f"the new size stays ({big})", big[1] - big[0] > 800)
    tap(GUIDE)
    tap(h=UP)                   # the last row: leave
    tap(A, wait=0.6)
    p.terminate()
    check("ends cleanly", p.wait(5) == 0)
    conf = open(work + "/data/retro.conf").read()
    check("settings are saved", "view_fceumm=8 " in conf and "Test Game.nes" in conf)
    check("progress is saved", os.path.getsize(roms + "/.saves/fceumm/Test Game.nes.auto") > 1000)
    p = start()
    tap(A, wait=1.5)            # first row: continue
    now = box()
    check(f"continues at the chosen size ({now})", now[1] - now[0] > 800)
    p.terminate()
    check("a stop during the game is clean", p.wait(5) == 0)
finally:
    p.kill()
    shutil.rmtree(work)
