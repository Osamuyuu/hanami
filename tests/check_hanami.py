"""Functional checks of the built Hanami plug-in, hosted by HanamiHost (synthetic signals only).

usage: python tests/check_hanami.py <HanamiHost executable> <Hanami.vst3 | Hanami.component> <work dir>
exit code 0 = every check passes
"""
import math
import os
import subprocess
import sys

import numpy as np
import soundfile as sf
from scipy.signal import lfilter

HOST, PLUGIN, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
os.makedirs(WORK, exist_ok=True)

HARM = np.array([0.05, 0.03, 0.02, 0.005])          # 2nd..5th at 12 dB of gain reduction
fails = 0


def static_out(L, T, R, knee=6.0):
    over = L - T
    if knee < 0.01:
        return T + over / R if over > 0 else L
    if 2 * over < -knee:
        return L
    if 2 * abs(over) <= knee:
        t = over + knee / 2
        return L + (1 / R - 1) * t * t / (2 * knee)
    return T + over / R


def harm_scale(gr):
    return min(max(gr, 0.0), 20.0) / 12.0


def check(what, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print(f"[{'OK  ' if ok else 'FAIL'}] {what}" + (f"  ({detail})" if detail else ""), flush=True)


# parameter ranges (Source/Params.cpp): text -> normalised value, so the host sets them the same way in every format
RATIOS = ["1.5:1", "2:1", "4:1", "8:1"]


def _skewed(v, lo, hi, centre):
    skew = math.log(0.5) / math.log((centre - lo) / (hi - lo))
    return ((v - lo) / (hi - lo)) ** skew


def norm(name, value):
    if isinstance(value, str) and value.startswith("@"):
        return value
    if name == "Ratio":
        return f"@{RATIOS.index(value) / (len(RATIOS) - 1):.10f}"
    v = float(value)
    if name == "Threshold":
        return f"@{(v + 80.0) / 86.0:.10f}"
    if name == "Attack":
        return f"@{_skewed(v, 0.1, 100.0, 10.0):.10f}"
    if name == "Release":
        return f"@{_skewed(v, 1.0, 500.0, 80.0):.10f}"
    if name == "Gain":
        return f"@{(v + 12.0) / 24.0:.10f}"
    if name == "Knee":
        return f"@{v / 24.0:.10f}"
    if name == "Mix":
        return f"@{v / 100.0:.10f}"
    raise ValueError(name)


def run(name, x, fs, params, extra=()):
    x = np.asarray(x, dtype=np.float64)
    if x.ndim == 1:
        x = x[:, None]
    inp = os.path.join(WORK, name + "_in.wav")
    out = os.path.join(WORK, name + "_out.wav")
    sf.write(inp, x.astype(np.float32), fs, subtype="FLOAT")
    args = [HOST, PLUGIN, inp, out, "--block", "512"] + list(extra) + [f"{k}={norm(k, v)}" for k, v in params.items()]
    r = subprocess.run(args, capture_output=True, text=True, timeout=600)
    if r.returncode != 0:
        raise RuntimeError(f"{name}: host exit {r.returncode}\n{r.stdout}\n{r.stderr}")
    y, _ = sf.read(out, dtype="float64", always_2d=True)
    lat = int(next(l for l in r.stdout.splitlines() if l.startswith("latency:")).split()[1])
    return x.astype(np.float32).astype(np.float64), y, lat, r.stdout


def sine(fs, f, seconds, amp):
    t = np.arange(int(fs * seconds)) / fs
    return amp * np.sin(2 * np.pi * f * t)


def bin_amp(seg, fs, f):
    """Amplitude of the component at f in a segment that holds a whole number of its cycles."""
    n = len(seg)
    X = np.fft.rfft(seg)
    return 2.0 * abs(X[int(round(f * n / fs))]) / n


def db(v):
    return 20 * math.log10(max(v, 1e-30))


COMMON = {"Attack": "10", "Release": "500", "Gain": "0", "Knee": "6", "Mix": "100", "Auto Gain": "@0", "Bypass": "@0"}

# ---------------------------------------------------------------- 1) static curve (4:1, threshold -20, knee 6 dB = default)
print("1) static curve, 4:1, threshold -20 dB")
fs = 44100
worst = 0.0
for L in (-40, -26, -23, -20, -17, -14, -10, -5, 0):
    A = 10 ** (L / 20)
    x, y, lat, _ = run(f"static_{-L}", sine(fs, 1000, 2.0, A * 0.999999), fs,
                       dict(COMMON, Threshold="-20", Ratio="4:1", Attack="0.1"))
    seg = y[-fs:, 0]
    got = db(bin_amp(seg, fs, 1000)) - db(A)
    want = static_out(L, -20, 4) - L
    worst = max(worst, abs(got - want))
    print(f"   in {L:6.1f} dBFS  gain {got:7.2f} dB  (curve {want:7.2f})")
check("static curve within 0.15 dB of threshold/ratio/knee", worst < 0.15, f"worst {worst:.3f} dB")

print("1b) knee 0 (hard), 12 and 24 dB, 4:1, threshold -20 dB")
worst = 0.0
for knee in (0.0, 12.0, 24.0):
    for L in (-28, -24, -21, -20, -19, -16, -12):
        A = 10 ** (L / 20)
        x, y, lat, _ = run(f"knee_{int(knee)}_{-L}", sine(fs, 1000, 2.0, A * 0.999999), fs,
                           dict(COMMON, Threshold="-20", Ratio="4:1", Attack="0.1", Knee=f"{knee}"))
        got = db(bin_amp(y[-fs:, 0], fs, 1000)) - db(A)
        want = static_out(L, -20, 4, knee) - L
        worst = max(worst, abs(got - want))
    print(f"   knee {knee:4.1f} dB: worst deviation so far {worst:.3f} dB")
check("knee 0 / 12 / 24 dB follow the curve within 0.15 dB", worst < 0.15, f"worst {worst:.3f} dB")

# ---------------------------------------------------------------- 2) ratio buttons
print("2) ratios, 20 dB over the threshold")
worst = 0.0
for name, R in (("1.5:1", 1.5), ("2:1", 2.0), ("4:1", 4.0), ("8:1", 8.0)):
    x, y, lat, _ = run(f"ratio_{R}", sine(fs, 1000, 2.0, 10 ** (-10 / 20)), fs,
                       dict(COMMON, Threshold="-30", Ratio=name, Attack="0.1"))
    gr = -(db(bin_amp(y[-fs:, 0], fs, 1000)) - (-10))
    want = 20 * (1 - 1 / R)
    worst = max(worst, abs(gr - want))
    print(f"   {name:6s} gain reduction {gr:6.2f} dB  (expected {want:6.2f})")
check("each ratio gives 20 * (1 - 1/R) dB", worst < 0.15, f"worst {worst:.3f} dB")

# ---------------------------------------------------------------- 3) harmonics follow the gain reduction
print("3) harmonics (% of the fundamental), 1 kHz, 8:1")
rows = []
for gr_target, L in ((6, -6), (12, -6), (20, -6), (26, -6), (12, -30)):
    over = gr_target / (1 - 1 / 8)
    T = round(L - over, 1)
    x, y, lat, _ = run(f"harm_{gr_target}_{-L}", sine(fs, 1000, 3.0, 10 ** (L / 20)), fs,
                       dict(COMMON, Threshold=f"{T}", Ratio="8:1"))
    seg = y[-fs:, 0]
    a1 = bin_amp(seg, fs, 1000)
    gr = -(db(a1) - L)
    pct = np.array([bin_amp(seg, fs, 1000 * k) / a1 for k in (2, 3, 4, 5)]) * 100
    want = harm_scale(gr) * HARM * 100
    rel = np.abs(pct - want) / want
    rows.append((gr, L, pct, want, rel))
    print(f"   GR {gr:5.2f} dB (in {L:4d} dBFS)  2nd {pct[0]:5.2f}%  3rd {pct[1]:5.2f}%  4th {pct[2]:5.2f}%  5th {pct[3]:5.3f}%"
          f"   expected {want[0]:5.2f} / {want[1]:5.2f} / {want[2]:5.2f} / {want[3]:5.3f}")
worst = max(float(r[4].max()) for r in rows)
check("harmonics = min(GR, 20)/12 x (5, 3, 2, 0.5) %, within 8 % of each value", worst < 0.08, f"worst {worst * 100:.1f} %")
check("12 dB at -6 and at -30 dBFS give the same harmonics (level independent)",
      float(np.max(np.abs(rows[1][2] - rows[4][2]) / rows[1][2])) < 0.05)
check("26 dB of gain reduction stays at the 20 dB amounts", float(np.max(np.abs(rows[3][2] - rows[2][2]) / rows[2][2])) < 0.08)

x, y, lat, _ = run("harm_none", sine(fs, 1000, 2.0, 10 ** (-10 / 20)), fs, dict(COMMON, Threshold="6", Ratio="8:1"))
seg = y[-fs:, 0]
a1 = bin_amp(seg, fs, 1000)
worst = max(db(bin_amp(seg, fs, 1000 * k) / a1) for k in (2, 3, 4, 5))
check("no compression -> no harmonics", worst < -100.0, f"strongest {worst:.1f} dB")

# ---------------------------------------------------------------- 4) aliasing
print("4) aliasing, 9 kHz at 44.1 kHz, 20 dB of gain reduction")
L = -6
T = round(L - 20 / (1 - 1 / 8), 1)
x, y, lat, _ = run("alias", sine(fs, 9000, 2.0, 10 ** (L / 20)), fs, dict(COMMON, Threshold=f"{T}", Ratio="8:1"))
seg = y[-fs:, 0]
a1 = bin_amp(seg, fs, 9000)
aliases = {f: db(bin_amp(seg, fs, f) / a1) for f in (17100, 8100, 900)}   # 3rd, 4th, 5th folded back
h2 = db(bin_amp(seg, fs, 18000) / a1)
print("   folded 3rd/4th/5th at 17.1 / 8.1 / 0.9 kHz: " + ", ".join(f"{v:.1f} dB" for v in aliases.values())
      + f";  2nd at 18 kHz (in band): {h2:.1f} dB")
check("no folded harmonics above -70 dB", max(aliases.values()) < -70.0)

# ---------------------------------------------------------------- 5) attack / release
print("5) attack / release, step -40 -> -10 -> -40 dBFS, threshold -30, 8:1 (48 kHz)")
fs2 = 48000


def envelope(sig, fs_, f):
    n = np.arange(len(sig))
    z = sig * np.exp(-2j * np.pi * f * n / fs_)
    per = int(round(fs_ / f))
    return 2 * np.abs(np.convolve(z, np.ones(per) / per, mode="same"))


for att, rel in ((10.0, 100.0), (30.0, 300.0)):
    t = np.arange(int(fs2 * 5.0)) / fs2
    amp = np.where((t >= 1.0) & (t < 3.0), 10 ** (-10 / 20), 10 ** (-40 / 20))
    xin = amp * np.sin(2 * np.pi * 1000 * t)
    x, y, lat, _ = run(f"ar_{att}", xin, fs2, dict(COMMON, Threshold="-30", Ratio="8:1", Attack=f"{att}", Release=f"{rel}"))
    ein = envelope(x[:, 0], fs2, 1000)
    eout = envelope(y[:, 0], fs2, 1000)
    gr = 20 * np.log10(np.maximum(ein[:len(ein) - lat], 1e-12) / np.maximum(eout[lat:], 1e-12))
    i1, i2 = int(1.0 * fs2), int(3.0 * fs2)
    plateau = float(np.median(gr[i2 - int(0.3 * fs2):i2 - int(0.05 * fs2)]))
    up = np.argmax(gr[i1:] >= 0.632 * plateau) / fs2 * 1000
    down = np.argmax(gr[i2:] <= 0.368 * plateau) / fs2 * 1000
    print(f"   attack {att:5.1f} ms: 63 % reached after {up:6.1f} ms | release {rel:5.0f} ms: 37 % after {down:6.1f} ms"
          f" | gain reduction {plateau:.2f} dB")
    check(f"attack {att:.0f} ms behaves like {att:.0f} ms (63 % within 0.9x .. 1.6x)", 0.9 * att <= up <= 1.6 * att + 1.0)
    check(f"release {rel:.0f} ms within 10 %", abs(down - rel) <= 0.1 * rel + 1.0)

# ---------------------------------------------------------------- 6) gain, bypass, transparency
print("6) gain / bypass / no compression")
noise = np.random.default_rng(3).standard_normal(fs * 2) * 0.05
for gdb in (6.0, -12.0):
    x, y, lat, _ = run(f"gain_{gdb}", sine(fs, 1000, 2.0, 0.1), fs, dict(COMMON, Threshold="6", Gain=f"{gdb}"))
    got = db(bin_amp(y[-fs:, 0], fs, 1000)) - db(0.1)
    check(f"Gain {gdb:+.0f} dB", abs(got - gdb) < 0.05, f"measured {got:+.3f} dB")
x, y, lat, _ = run("bypass", noise, fs, dict(COMMON, Threshold="-60", Gain="9", Bypass="@1"))
err = float(np.max(np.abs(y[lat:, 0] - x[:len(x) - lat, 0])))
check("Bypass = input delayed by the reported latency", err < 1e-6, f"latency {lat} samples, max error {err:.1e}")
# the oversampling filters keep everything up to 20 kHz and roll off above it, so test the audio band:
# noise up to 16 kHz must come out as the input delayed by exactly the reported latency (no phase bending)
from scipy.signal import butter, sosfilt
band = sosfilt(butter(12, 16000, fs=fs, output="sos"), np.random.default_rng(4).standard_normal(fs * 2)) * 0.1
x, y, lat, _ = run("transparent", band, fs, dict(COMMON, Threshold="6"))
n0 = len(x)
cc = np.fft.irfft(np.fft.rfft(y[:, 0], 2 * n0) * np.conj(np.fft.rfft(x[:, 0], 2 * n0)))
best = int(np.argmax(cc[:2000]))
d = y[lat + 2000:, 0] - x[2000:n0 - lat, 0]
rel_db = db(np.sqrt(np.mean(d ** 2)) / np.sqrt(np.mean(x[:, 0] ** 2)))
check("no compression: the output lines up with the input at the reported latency", best == lat, f"best match {best}, reported {lat}")
check("no compression: output = input delayed (noise up to 16 kHz)", rel_db < -60.0, f"difference {rel_db:.1f} dB")

# dry / wet mix: the dry part is the input delayed by the latency, so the two add up in phase
x, y, lat, _ = run("mix0", noise, fs, dict(COMMON, Threshold="-60", Ratio="8:1", Gain="0", Mix="0"))
err = float(np.max(np.abs(y[lat:, 0] - x[:len(x) - lat, 0])))
check("Mix 0 % = the input delayed (compressor out of the signal)", err < 1e-6, f"max error {err:.1e}")
L = -10
x, y, lat, _ = run("mix50", sine(fs, 1000, 2.0, 10 ** (L / 20)), fs, dict(COMMON, Threshold="-30", Ratio="4:1", Attack="0.1", Mix="50"))
g = 10 ** ((static_out(L, -30, 4) - L) / 20)
want = db(0.5 * 10 ** (L / 20) * (1 + g)) - L
got = db(bin_amp(y[-fs:, 0], fs, 1000)) - L
check("Mix 50 %: (dry + compressed) / 2, in phase", abs(got - want) < 0.05, f"{got:.3f} dB, expected {want:.3f} dB")

# ---------------------------------------------------------------- 7) auto gain
print("7) auto gain")


def kweight(sig, fs_):
    A = 10 ** (4 / 40); w0 = 2 * np.pi * 1500 / fs_; al = np.sin(w0) / (2 / np.sqrt(2)); cw = np.cos(w0); sA = np.sqrt(A)
    b = [A * ((A + 1) + (A - 1) * cw + 2 * sA * al), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - 2 * sA * al)]
    a = [(A + 1) - (A - 1) * cw + 2 * sA * al, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - 2 * sA * al]
    sig = lfilter(b, a, sig)
    w0 = 2 * np.pi * 38 / fs_; al = np.sin(w0); cw = np.cos(w0)
    return lfilter([(1 + cw) / 2, -(1 + cw), (1 + cw) / 2], [1 + al, -2 * cw, 1 - al], sig)


t = np.arange(fs * 14) / fs
ph = 2 * np.pi * np.cumsum(220 + 40 * np.sin(2 * np.pi * 0.3 * t)) / fs
voice = sum(np.sin(k * ph) / k for k in range(1, 15)) * (0.5 - 0.5 * np.cos(2 * np.pi * np.mod(t, 0.5) / 0.5)) * 0.35
for on, mix in ((0, 100), (1, 100), (1, 50)):
    x, y, lat, _ = run(f"autogain_{on}_{mix}", voice, fs, dict(COMMON, Threshold="-30", Ratio="4:1", Attack="5", Release="120",
                                                                Mix=f"{mix}", **{"Auto Gain": f"@{on}"}))
    seg = slice(fs * 8, fs * 14)
    lin = 10 * np.log10(np.mean(kweight(x[:, 0], fs)[seg.start - lat:seg.stop - lat] ** 2))
    lout = 10 * np.log10(np.mean(kweight(y[:, 0], fs)[seg] ** 2))
    print(f"   Auto Gain {'on ' if on else 'off'}, Mix {mix:3d} %: output {lout - lin:+.2f} dB against the input (K-weighted)")
    if on:
        check(f"Auto Gain brings the output back to the input loudness (within 1 dB), Mix {mix} %", abs(lout - lin) < 1.0,
              f"{lout - lin:+.2f} dB")
    else:
        check("the setting compresses (output quieter without Auto Gain)", lout - lin < -3.0)

# ---------------------------------------------------------------- 8) stereo link, robustness, blocks, rates, state
print("8) stereo link / robustness / block sizes / sample rates / state")
st = np.stack([sine(fs, 1000, 2.0, 10 ** (-6 / 20)), sine(fs, 1000, 2.0, 10 ** (-40 / 20))], 1)
x, y, lat, _ = run("link", st, fs, dict(COMMON, Threshold="-30", Ratio="4:1", Attack="0.1"))
gl = db(bin_amp(y[-fs:, 0], fs, 1000)) - (-6)
gr_ = db(bin_amp(y[-fs:, 1], fs, 1000)) - (-40)
check("stereo link: the quiet channel gets the same gain as the loud one", abs(gl - gr_) < 0.1, f"L {gl:.2f} dB, R {gr_:.2f} dB")

x, y, lat, _ = run("silence", np.zeros((fs, 2)), fs, dict(COMMON, Threshold="-80", Ratio="8:1", Gain="12", **{"Auto Gain": "@1"}))
check("silence in -> silence out, no NaN", np.all(np.isfinite(y)) and float(np.max(np.abs(y))) < 1e-9)
hot = np.random.default_rng(5).uniform(-1, 1, (fs * 2, 2))
x, y, lat, _ = run("extreme", hot, fs, dict(Threshold="-80", Ratio="8:1", Attack="0.1", Release="1", Gain="12",
                                            **{"Auto Gain": "@1", "Bypass": "@0"}))
check("full-scale noise at the extreme settings stays finite", np.all(np.isfinite(y)), f"peak {db(float(np.max(np.abs(y)))):.1f} dBFS")

args = dict(COMMON, Threshold="-30", Ratio="4:1", Attack="2", Release="60", **{"Auto Gain": "@1"})
x, ya, lat, _ = run("blocks_fixed", voice[:fs * 6], fs, args)
x, yb, lat, _ = run("blocks_random", voice[:fs * 6], fs, args, extra=["--random"])
check("random host block sizes give the same output", float(np.max(np.abs(ya - yb))) < 1e-5, f"max diff {float(np.max(np.abs(ya - yb))):.1e}")

for rate in (48000, 96000):
    x, y, lat, out = run(f"rate_{rate}", sine(rate, 1000, 2.0, 10 ** (-10 / 20)), rate,
                         dict(COMMON, Threshold="-20", Ratio="4:1", Attack="0.1"))
    got = -(db(bin_amp(y[-rate:, 0], rate, 1000)) - (-10))
    check(f"{rate // 1000} kHz: 10 dB over at 4:1 -> 7.5 dB", abs(got - 7.5) < 0.15, f"{got:.2f} dB, latency {lat} samples")

x, y, lat, out = run("state", voice[:fs], fs, dict(COMMON, Threshold="-27.5", Ratio="1.5:1", Attack="0.3", Release="333", Gain="-4.5",
                                                  Knee="13.7", Mix="63"),
                     extra=["--state"])
line = next(l for l in out.splitlines() if l.startswith("state round trip"))
check("plug-in state round trip", " 0 mismatches" in line, line)

print("ALL OK" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
