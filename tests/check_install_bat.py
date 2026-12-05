"""Checks of the Windows installer / uninstaller scripts (packaging/windows), run on copies that install into a
temporary folder: nothing is written to Program Files and nothing asks for administrator rights.

usage: python tests/check_install_bat.py [<folder with the two .bat files>]
exit code 0 = every check passes

The copies differ from the real scripts in three lines only: the destination (a temp folder), the
"am I administrator" test (replaced by a command with a fixed answer; left as it is when this already runs
as administrator), and the line that restarts the script with administrator rights (replaced by a marker
file, so the test can see whether that line was reached).
"""
import ctypes
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(HERE, "..", "packaging", "windows")
fails = 0


def check(what, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print(f"[{'OK  ' if ok else 'FAIL'}] {what}" + (f"  ({detail})" if detail else ""), flush=True)


def script(kind):
    """The installer (kind 0) or uninstaller (kind 1): told apart by content, the file names are not ASCII."""
    for name in sorted(os.listdir(SRC)):
        if name.lower().endswith(".bat"):
            text = open(os.path.join(SRC, name), "rb").read().decode("ascii")
            if ("xcopy" in text) == (kind == 0):
                return text
    raise RuntimeError("script not found in " + SRC)


IS_ADMIN = subprocess.run("fltmc", shell=True, capture_output=True).returncode == 0


def make(work, text, admin):
    """A copy of the script that installs into work/dst. admin: True / False = the answer its administrator
    test gets, None = keep the real test."""
    dst = os.path.join(work, "dst", "Hanami.vst3")
    marker = os.path.join(work, "relaunched.txt")
    out, n_dst, n_admin, n_ps = [], 0, 0, 0
    for line in text.splitlines():
        if line.startswith('set "DST='):
            line, n_dst = f'set "DST={dst}"', n_dst + 1
        elif re.match(r"(net session|fltmc)\b", line):
            n_admin += 1
            if admin is not None:
                line = "ver >nul" if admin else "cmd /c exit 1"
        elif line.startswith("powershell ") or line.strip().startswith("powershell "):
            line, n_ps = line[:len(line) - len(line.lstrip())] + f'echo relaunch>>"{marker}" & ver >nul', n_ps + 1
        out.append(line)
    assert (n_dst, n_admin, n_ps) == (1, 1, 1), (n_dst, n_admin, n_ps)
    path = os.path.join(work, "run.bat")
    open(path, "w", newline="").write("\r\n".join(out) + "\r\n")
    return path, dst, marker


def run(path, arg):
    r = subprocess.run(["cmd", "/c", path, arg], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120)
    return r.stdout + r.stderr


def payload(work, content):
    d = os.path.join(work, "Hanami.vst3", "Contents", "x86_64-win")
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "Hanami.vst3"), "wb").write(content)
    os.makedirs(os.path.join(work, "Hanami.vst3", "Contents", "Resources"), exist_ok=True)
    open(os.path.join(work, "Hanami.vst3", "Contents", "Resources", "moduleinfo.json"), "w").write("{}")


def lock(path):
    """Hold the file the way a host holds a loaded plug-in: others may read it, not write or delete it."""
    k = ctypes.windll.kernel32
    k.CreateFileW.restype = ctypes.c_void_p
    h = k.CreateFileW(path, 0x80000000, 0x1, None, 3, 0, None)   # GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING
    assert h not in (None, ctypes.c_void_p(-1).value), "could not lock " + path
    return h


def unlock(h):
    ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(h))


NEW, OLD = b"new plug-in " * 1000, b"old plug-in " * 700
dll = os.path.join("Contents", "x86_64-win", "Hanami.vst3")
admin = None if IS_ADMIN else True
print("running as administrator: " + ("yes (the real administrator test is used)" if IS_ADMIN else "no (the test is answered 'yes')"))

with tempfile.TemporaryDirectory(prefix="hanami_bat_") as work:
    payload(work, NEW)
    bat, dst, marker = make(work, script(0), admin)

    out = run(bat, "/nopause")
    check("install into an empty folder: [OK] and the file is in place", "[OK] Installed" in out
          and open(os.path.join(dst, dll), "rb").read() == NEW, out.strip().splitlines()[-1] if out.strip() else "no output")

    # an older version is installed and a host has it loaded
    open(os.path.join(dst, dll), "wb").write(OLD)
    h = lock(os.path.join(dst, dll))
    out = run(bat, "/nopause")
    unlock(h)
    still_old = open(os.path.join(dst, dll), "rb").read() == OLD
    check("plug-in in use (file locked): the old file is still there ...", still_old)
    check("... and the installer says so instead of [OK]", "[OK]" not in out and "[FAIL]" in out and "in use" in out,
          " / ".join(l.strip() for l in out.strip().splitlines()[-2:]))
    out = run(bat, "/nopause")
    check("after the host is closed the same installer replaces it", "[OK] Installed" in out and open(os.path.join(dst, dll), "rb").read() == NEW)

    # the copy started with administrator rights ("/elevated") must never ask for them again,
    # also where the administrator test cannot succeed
    bat, dst, marker = make(work, script(0), False)
    shutil.rmtree(os.path.join(work, "dst"))
    out = run(bat, "/elevated")
    check("installer /elevated with a failing administrator test: no second request", not os.path.exists(marker))
    check("  ... and it did the copying", os.path.exists(os.path.join(dst, dll)))
    if os.path.exists(marker):
        os.remove(marker)
    if not os.path.exists(os.path.join(dst, dll)):
        shutil.copytree(os.path.join(work, "Hanami.vst3"), dst)
    out = run(bat, "/nopause")
    check("installer without rights: asks once, then verifies", os.path.exists(marker) and open(marker).read().count("relaunch") == 1
          and "[OK] Installed" in out)
    os.remove(marker)

    ubat, dst, marker = make(work, script(1), False)
    check("  (installed before the uninstaller runs)", os.path.exists(os.path.join(dst, dll)))
    out = run(ubat, "/elevated")
    check("uninstaller /elevated with a failing administrator test: no second request", not os.path.exists(marker))
    check("  ... and it removed the plug-in", not os.path.exists(dst))

    ubat, dst, marker = make(work, script(1), admin)
    out = run(ubat, "/nopause")
    check("uninstaller with nothing installed says so", "Not installed" in out, out.strip())
    bat, dst, marker = make(work, script(0), admin)
    run(bat, "/nopause")
    ubat, dst, marker = make(work, script(1), admin)
    h = lock(os.path.join(dst, dll))
    out = run(ubat, "/nopause")
    unlock(h)
    check("uninstall while the plug-in is in use: reported as not removed", "[FAIL]" in out and "[OK]" not in out, out.strip().splitlines()[0] if out.strip() else "")
    out = run(ubat, "/nopause")
    check("uninstall: [OK] and the folder is gone", "[OK] Removed" in out and not os.path.exists(dst))

print("ALL OK" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
