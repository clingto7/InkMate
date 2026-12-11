#!/usr/bin/env python3
"""Switch the current macOS login session between the two installed tablet drivers."""
import argparse
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

XP = Path("/Applications/XPPen/XPPenTablet.app")
OTD = Path("/Applications/OpenTabletDriver.app")
SUPPORT = Path("/Library/Application Support/PenDriver")
PLIST = "/Library/LaunchAgents/com.ugee.Pentablet2.0.plist"
DOMAIN = f"gui/{os.getuid()}"
JOB = DOMAIN + "/com.ugee.xppenTablet"
SESSION = Path(tempfile.gettempdir()) / f"inkmate-drivers-{os.getuid()}"
APPS = {"official": XP, "otd": OTD}
NAMES = {"official": "XPPen 官方", "otd": "OpenTabletDriver"}
OTD_BIN = OTD / "Contents/MacOS"
EXECUTABLES = {
    "official": [XP / "Contents/MacOS/XPPenTablet"] +
                [SUPPORT / (name + ".app") / "Contents/MacOS" / name
                 for name in ("XPPenDriver", "XTouchDriver")],
    "otd": [OTD_BIN / "OpenTabletDriver.UX.MacOS", OTD_BIN / "OpenTabletDriver.Daemon"],
}


def processes():
    rows = subprocess.check_output(["/bin/ps", "-axww", "-o", "uid=,pid=,comm="], text=True)
    found = {}
    for row in rows.splitlines():
        uid, pid, path = row.strip().split(None, 2)
        if int(uid) == os.getuid():
            found.setdefault(Path(path), []).append(int(pid))
    return found


def state():
    found = processes()
    return {key: [path.name for path in paths if path in found]
            for key, paths in EXECUTABLES.items()}


def show():
    for key, names in state().items():
        print(f"{NAMES[key]}  " + (", ".join(names) if names else "已停止"))


def job_loaded():
    return subprocess.run(["/bin/launchctl", "print", JOB],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def wait_until(check, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if check():
            return True
        time.sleep(.2)
    return check()


def stop(key):
    if key == "official" and job_loaded():
        subprocess.run(["/bin/launchctl", "bootout", JOB], check=True)
        (SESSION / "restore-launchagent").touch()
    for path in EXECUTABLES[key]:  # Close the GUI/watchdog before its helpers.
        for pid in processes().get(path, []):
            try:
                os.kill(pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        if not wait_until(lambda: path not in processes(), 4):
            raise RuntimeError(f"{path.name} 未退出")
    if state()[key]:
        raise RuntimeError(f"{NAMES[key]} 已重新启动，无法独占切换")


def start(key):
    marker = SESSION / "restore-launchagent"
    if key == "official" and marker.exists():
        if not job_loaded():
            subprocess.run(["/bin/launchctl", "bootstrap", DOMAIN, PLIST], check=True)
        marker.unlink()
    # LaunchServices handles normal first-run and macOS permission prompts.
    subprocess.run(["/usr/bin/open", "-a", str(APPS[key])], check=True, timeout=20)
    core = EXECUTABLES[key][1]
    if not wait_until(lambda: core in processes(), 60 if key == "otd" else 20):
        raise RuntimeError(f"{core.name} 未就绪，请查看 macOS 提示")
    if key == "otd":
        def detected():
            reply = subprocess.run([str(OTD_BIN / "OpenTabletDriver.Console"), "log"],
                                   capture_output=True, text=True, timeout=10)
            return reply.returncode == 0 and "Found tablet 'XP-Pen Deco 01 V3'" in reply.stdout
        if not wait_until(detected, 10):
            raise RuntimeError("OTD 尚未报告检测到 Deco 01 V3；请检查连接和输入权限")
        print("OpenTabletDriver 已检测到 XP-Pen Deco 01 V3")


def switch(target):
    other = "official" if target == "otd" else "otd"
    if not APPS[target].is_dir():
        raise RuntimeError(f"找不到 {APPS[target]}")
    before = state()
    official_job = job_loaded()
    if (not before[other] and EXECUTABLES[target][1].name in before[target]
            and not (target == "otd" and official_job)):
        show()
        return
    try:
        stop(other)
        start(target)
        if state()[other]:
            raise RuntimeError("检测到另一个驱动重新启动")
    except (OSError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
        print(f"切换未完成：{exc}", file=sys.stderr)
        stop(target)
        if before[other] or (other == "official" and official_job):
            start(other)
            print(f"已恢复 {NAMES[other]}", file=sys.stderr)
        raise RuntimeError("请用 status 查看当前状态") from exc
    show()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", nargs="?", choices=["status", "official", "otd"])
    mode = parser.parse_args().mode
    if sys.platform != "darwin":
        parser.error("本工具用于 macOS")
    if mode is None:
        show()
        answer = input("切换驱动：1 官方，2 开源，回车退出 > ").strip()
        if not answer:
            return
        if answer not in ("1", "2"):
            parser.error("请输入 1 或 2")
        mode = {"1": "official", "2": "otd"}[answer]
    if mode == "status":
        show()
        return
    SESSION.mkdir(mode=0o700, exist_ok=True)
    with (SESSION / "lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("另一次驱动切换正在进行")
        switch(mode)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
