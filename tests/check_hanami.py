"""Functional checks of the built Hanami plug-in, hosted by HanamiHost (synthetic signals only).

usage: python tests/check_hanami.py <HanamiHost executable> <Hanami.vst3 | Hanami.component> <work dir> [<Hanami 1.1.1 plug-in>]
exit code 0 = every check passes
With a Hanami 1.1.1 build as the fourth argument, the output at the default Harmonics / Listen settings is also
compared with it sample by sample, and states are exchanged between the two versions.
"""
import math
import os
import shutil
import subprocess
import sys

import numpy as np
import soundfile as sf
from scipy.signal import lfilter

HOST, PLUGIN, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
BASELINE = os.path.abspath(sys.argv[4]) if len(sys.argv) > 4 else None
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
LISTEN = ["Off", "Delta", "Harmonics"]


def _skewed(v, lo, hi, centre):
    skew = math.log(0.5) / math.log((centre - lo) / (hi - lo))
    return ((v - lo) / (hi - lo)) ** skew


def norm(name, value):
    if isinstance(value, str) and value.startswith("@"):
        return value
    if name == "Ratio":
        return f"@{RATIOS.index(value) / (len(RATIOS) - 1):.10f}"
    if name == "Listen":
        return f"@{LISTEN.index(value) / (len(LISTEN) - 1):.10f}"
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
    if name == "Harmonics":
        return f"@{v / 200.0:.10f}"
    raise ValueError(name)


def run(name, x, fs, params, extra=(), plugin=None, block=512, folder=None):
    with np.errstate(over="ignore"):
        x = np.asarray(x, dtype=np.float64)
        if x.ndim == 1:
            x = x[:, None]
        x32 = x.astype(np.float32)
    inp = os.path.join(folder or WORK, name + "_in.wav")
    out = os.path.join(folder or WORK, name + "_out.wav")
    sf.write(inp, x32, fs, subtype="FLOAT")
    args = [HOST, plugin or PLUGIN, inp, out, "--block", str(block)] + list(extra) + [f"{k}={norm(k, v)}" for k, v in params.items()]
    r = subprocess.run(args, capture_output=True, encoding="utf-8", errors="replace", timeout=600)
    if r.returncode != 0:
        raise RuntimeError(f"{name}: host exit {r.returncode}\n{r.stdout}\n{r.stderr}")
    y, _ = sf.read(out, dtype="float64", always_2d=True)
    lat = int(next(l for l in r.stdout.splitlines() if l.startswith("latency:")).split()[1])
    return x32.astype(np.float64), y, lat, r.stdout


def at(pos, name, value):
    """Host arguments that change a parameter while the audio runs."""
    return ["--at", str(int(pos)), f"{name}={norm(name, value)}"]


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


COMMON = {"Attack": "10", "Release": "500", "Gain": "0", "Knee": "6", "Mix": "100", "Auto Gain": "@0", "Bypass": "@0",
          "Harmonics": "100", "Listen": "Off"}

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
check("folded 3rd / 4th / 5th of 9 kHz below -70 dB", max(aliases.values()) < -70.0)
# 9 kHz is a favourable case. What the oversampling filters let through: a harmonic between 0.5 and 0.56 x the sample
# rate folds to just under half of it, and the shaper's peak follower, which reads sample values, ripples with a high
# steady tone and adds components that are no harmonics.
for f_in, f_out, limit, what in ((11200, 21700, -28.0, "its 2nd harmonic folded, in the filters' transition band"),
                                 (8000, 400, -55.0, "from the ripple of the peak follower")):
    x, y, lat, _ = run(f"alias_{f_in}", sine(fs, f_in, 2.0, 10 ** (L / 20)), fs, dict(COMMON, Threshold=f"{T}", Ratio="8:1"))
    seg = y[-fs:, 0]
    got = db(bin_amp(seg, fs, f_out) / bin_amp(seg, fs, f_in))
    check(f"{f_in} Hz: the component at {f_out} Hz ({what}) below {limit:.0f} dB", got < limit, f"{got:.1f} dB")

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
check("Bypass = input delayed by the reported latency, bit for bit", err == 0.0, f"latency {lat} samples, max error {err:.1e}")
x, y, lat, _ = run("bypass_switched", noise, fs, dict(COMMON, Threshold="-60", Gain="9", **{"Auto Gain": "@1"}),
                   extra=at(fs // 2, "Bypass", "@1") + at(3 * fs // 2, "Bypass", "@0"))
seg = slice(fs // 2 + 2048, 3 * fs // 2)   # from the end of the 20 ms cross-fade to the switch back
off = float(np.mean(y[seg, 0] != x[seg.start - lat:seg.stop - lat, 0]))
check("Bypass switched on while playing: bit for bit the input once the fade is over", off == 0.0, f"{100 * off:.1f} % of the samples differ")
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

# How the amount moves (what the manual says): it is the ratio of two 2 s power averages, so the loudest recent audio
# decides it. Up soon after a loud entrance, then held through the quiet that follows for many seconds.
rng = np.random.default_rng(7)


def speechy(sec, rms_db):
    """Noise shaped like speech: more bass than treble, a 4 Hz syllable envelope."""
    w = lfilter([1, -1], [1, -0.995], lfilter([1], [1, -0.97], rng.standard_normal(int(sec * fs))))
    w *= 0.55 + 0.45 * np.sin(2 * np.pi * 4 * np.arange(len(w)) / fs)
    return w / np.sqrt(np.mean(w ** 2)) * 10 ** (rms_db / 20)


sig = np.concatenate([speechy(8, -48), speechy(8, -14), speechy(26, -48)])
power = {}
for on in (0, 1):
    _, y, lat, _ = run(f"ag_follow_{on}", sig, fs, dict(COMMON, Threshold="-30", Ratio="4:1", Release="100", **{"Auto Gain": f"@{on}"}))
    c = np.cumsum(np.concatenate([[0.0], y[:, 0] ** 2]))
    win = int(0.05 * fs)
    power[on] = (c[win:] - c[:-win]) / win
amount = 10 * np.log10(np.maximum(power[1], 1e-30) / np.maximum(power[0], 1e-30))   # dB over 50 ms, from sample i on
full = float(amount[int(15.5 * fs)])
rise = np.argmax(amount[8 * fs + lat:] >= 0.9 * full) / fs
after4, after25 = float(amount[20 * fs + lat]), float(amount[41 * fs + lat])
print(f"   quiet 8 s / loud 8 s / quiet: intro {float(amount[7 * fs]):+.2f} dB, 90 % of {full:+.2f} dB after {rise * 1000:.0f} ms,"
      f" 4 s after the loud part {after4:+.2f} dB, 25 s after it {after25:+.2f} dB")
check("Auto Gain, quiet intro under the threshold: no correction", abs(float(amount[7 * fs])) < 0.5)
check("Auto Gain reaches 90 % of its amount within 1 s of a loud entrance", full > 6.0 and rise < 1.0, f"{rise * 1000:.0f} ms")
check("  ... holds at least 80 % of it 4 s into the quiet that follows", after4 > 0.8 * full, f"{100 * after4 / full:.0f} %")
check("  ... and has let go (25 % or less) after 25 s", after25 < 0.25 * full, f"{100 * after25 / full:.0f} %")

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

for blk in (64, 100):
    x, yb, lat, _ = run(f"blocks_fixed_{blk}", voice[:fs * 6], fs, args, block=blk)
    check(f"block size {blk}: sample for sample the output of block size 512", bool(np.array_equal(ya, yb)), f"max diff {float(np.max(np.abs(ya - yb))):.1e}")

# paths that are not in the system code page (the folder the plug-in is handed out in has a Hangul name)
hangul = os.path.join(WORK, "한글 폴더")
os.makedirs(hangul, exist_ok=True)
x, yh, lat, _ = run("한글_입력", voice[:fs * 6], fs, args, folder=hangul)
check("input and output in a folder with a Hangul name: written, the same samples", bool(np.array_equal(ya, yh)))
if PLUGIN.endswith(".vst3"):
    copy = os.path.join(hangul, "Hanami.vst3")
    if not os.path.exists(copy):
        (shutil.copytree if os.path.isdir(PLUGIN) else shutil.copyfile)(PLUGIN, copy)
    x, yh, lat, _ = run("한글_플러그인", voice[:fs * 6], fs, args, folder=hangul, plugin=copy)
    check("the plug-in itself in that folder: loads, the same samples", bool(np.array_equal(ya, yh)))
r = subprocess.run([HOST, PLUGIN, os.path.join(WORK, "blocks_fixed_in.wav"), os.path.join(WORK, "no such folder", "out.wav")],
                   capture_output=True, encoding="utf-8", errors="replace", timeout=600)
check("a file that cannot be written is an error (exit 6)", r.returncode == 6 and "cannot write" in r.stdout, f"exit {r.returncode}")

# text typed into a host's own field for a parameter (HanamiHost's Name=text goes through the format's conversion)
_, _, _, out = run("host_text", voice[:fs], fs, {}, extra=["Ratio=8", "Mix=", "Threshold=abc", "Gain=-3,5"])
said = dict(l.strip()[4:].split(" -> ", 1) for l in out.splitlines() if l.startswith("  set "))
check('host text: Ratio "8" is 8:1; Mix emptied and Threshold "abc" stay where they are; Gain "-3,5" is -3.5 dB',
      said == {"Ratio": "8:1", "Mix": "100 %", "Threshold": "-18.0 dB", "Gain": "-3.5 dB"}, str(said))
line = next((l for l in out.splitlines() if l.startswith("units reported twice")), "not reported")
check("no parameter hands the host its unit twice (value text and unit field)", line == "units reported twice: 0", line)
_, _, _, out = run("host_text_2", voice[:fs], fs, {}, extra=["Threshold=25", "Gain=－3，5", "Ratio=8：1", "Mix=６０％", "Release=250 / 300"])
said = dict(l.strip()[4:].split(" -> ", 1) for l in out.splitlines() if l.startswith("  set "))
check('host text: Threshold "25" is -25 dB; full-width minus, comma, colon, digits and percent sign count as the plain ones; "250 / 300" is 250',
      said == {"Threshold": "-25.0 dB", "Gain": "-3.5 dB", "Ratio": "8:1", "Mix": "60 %", "Release": "250 ms"}, str(said))

for rate in (48000, 96000):
    x, y, lat, out = run(f"rate_{rate}", sine(rate, 1000, 2.0, 10 ** (-10 / 20)), rate,
                         dict(COMMON, Threshold="-20", Ratio="4:1", Attack="0.1"))
    got = -(db(bin_amp(y[-rate:, 0], rate, 1000)) - (-10))
    check(f"{rate // 1000} kHz: 10 dB over at 4:1 -> 7.5 dB", abs(got - 7.5) < 0.15, f"{got:.2f} dB, latency {lat} samples")

STATE = dict(COMMON, Threshold="-27.5", Ratio="1.5:1", Attack="0.3", Release="333", Gain="-4.5", Knee="13.7", Mix="63",
             Harmonics="137")
x, y, lat, out = run("state", voice[:fs], fs, STATE, extra=["--state"])
line = next(l for l in out.splitlines() if l.startswith("state round trip"))
check("plug-in state round trip", " 0 mismatches" in line, line)
# the two switches away from their defaults (a state that only ever holds "off" proves nothing about them)
x, y, lat, out = run("state_on", voice[:fs], fs, dict(STATE, **{"Auto Gain": "@1", "Bypass": "@1"}), extra=["--state"])
line = next(l for l in out.splitlines() if l.startswith("state round trip"))
check("state round trip with Auto Gain and Bypass switched on", " 0 mismatches" in line and "reloaded Auto Gain = On" in out and "reloaded Bypass = On" in out, line)
x, y, lat, out = run("state_listen", voice[:fs], fs, dict(STATE, Listen="Harmonics"), extra=["--state"])
line = next(l for l in out.splitlines() if l.startswith("state round trip"))
reload = [l for l in out.splitlines() if l.startswith("  reloaded Listen")]
check("Listen is not stored: a saved state opens with Listen Off", " 0 mismatches" in line and len(reload) == 1 and reload[0].endswith("= Off"),
      (reload[0].strip() if reload else "no Listen parameter") + "; " + line)

for rate in (44100, 48000, 96000):
    x, y, lat, _ = run(f"lat_{rate}", sine(rate, 1000, 0.2, 0.1), rate, dict(COMMON))
    check(f"latency is 60 samples at {rate} Hz (the figure in the manual)", lat == 60, f"{lat} samples")

# ---------------------------------------------------------------- 9) broken input: Inf / NaN / absurdly large samples
print("9) one Inf / NaN / huge sample in the input")
fs2 = 48000
tone = np.stack([sine(fs2, 1000, 4.0, 0.5), sine(fs2, 1000, 4.0, 0.45)], 1)
P = dict(COMMON, Threshold="-30", Ratio="8:1")
_, yc, lat, _ = run("bad_clean", tone, fs2, P)
late = slice(int(1.5 * fs2), None)


def after(y, ref, what):
    """Finite everywhere, and back to the clean run's output half a second after the bad sample."""
    fin = bool(np.all(np.isfinite(y)))
    dev = float(np.max(np.abs(np.nan_to_num(y[late]) - ref[late]))) if fin else float("inf")
    check(what, fin and dev < 1e-3, f"non-finite samples {int(np.sum(~np.isfinite(y)))}, later difference {dev:.1e}")


for label, bad in (("Inf", np.inf), ("NaN", np.nan), ("1e30", 1e30), ("3e38", 3e38)):
    xb = tone.copy()
    xb[fs2, 0] = bad
    _, y, lat, _ = run(f"bad_{label}", xb, fs2, P)
    after(y, yc, f"{label} sample while compressing: output finite and back to normal 0.5 s later")
    if label == "1e30":
        pk = float(np.max(np.abs(np.nan_to_num(y[fs2 + 1024:], posinf=1e30, neginf=1e30))))
        check("1e30 sample: the output does not stay blown up after it", pk < 4.0, f"peak from 21 ms after it: {pk:.3g}")
xb = tone.copy()
xb[fs2, 0] = np.inf
for label, extra_p in (("Bypass", {"Bypass": "@1"}), ("Mix 0 %", {"Mix": "0"})):
    _, y, lat, _ = run("bad_inf_" + label[:3], xb, fs2, dict(P, **extra_p))
    ref = np.vstack([np.zeros((lat, 2)), np.nan_to_num(xb, posinf=0.0)[:-lat]])
    fin = bool(np.all(np.isfinite(y)))
    dev = float(np.max(np.abs(np.nan_to_num(y) - ref))) if fin else float("inf")
    check(f"Inf sample, {label}: the input comes out delayed, the Inf itself as silence", fin and dev < 1e-6,
          f"non-finite samples {int(np.sum(~np.isfinite(y)))}, max error {dev:.1e}")
# an Inf while nothing is being compressed must not lie in wait for the next loud passage
t = np.arange(fs2 * 4) / fs2
quiet_loud = np.where(t < 2.0, 0.005, 0.5) * np.sin(2 * np.pi * 1000 * t)
_, yq, lat, _ = run("bad_latent_clean", quiet_loud, fs2, P)
xb = quiet_loud.copy()
xb[fs2 // 2] = np.inf
_, y, lat, _ = run("bad_latent", xb, fs2, P)
after(y, yq, "Inf in a quiet passage, loud passage 1.5 s later: finite and normal")
# Auto Gain keeps measuring after a NaN (its loudness filters used to keep the NaN for good)
ag_sig = voice * np.where(np.arange(len(voice)) < 4 * fs, 1.0, 0.1)
PA = dict(COMMON, Threshold="-30", Ratio="4:1", Attack="5", Release="120", **{"Auto Gain": "@1"})
_, ya, lat, _ = run("bad_ag_clean", ag_sig, fs, PA)
xb = ag_sig.copy()
xb[fs] = np.nan
_, yb, lat, _ = run("bad_ag_nan", xb, fs, PA)
end = slice(12 * fs, 14 * fs)
fin = bool(np.all(np.isfinite(yb)))
d_db = db(np.sqrt(np.mean(np.nan_to_num(yb[end, 0]) ** 2))) - db(np.sqrt(np.mean(ya[end, 0] ** 2)))
check("NaN sample with Auto Gain on: the correction keeps following the material afterwards", fin and abs(d_db) < 0.2,
      f"level 11 s later {d_db:+.2f} dB against the clean run")

# ---------------------------------------------------------------- 10) host reset, tail
print("10) host reset between two renders / tail")
# How HanamiHost resets the plug-in between the two renders (read in the JUCE 9.0.6 sources):
# - VST3: JUCE's VST3 hosting switches processing and the plug-in off and on again. The plug-in's reset() is called,
#   but prepareToPlay() follows, so this does not show what reset() does on its own.
# - Audio Unit: JUCE's Audio Unit hosting has no reset() of its own, so HanamiHost calls AudioUnitReset on the
#   Audio Unit, which JUCE's Audio Unit wrapper hands to the plug-in's reset() alone.
# HanamiUiShot calls reset() directly.
loud_end = np.concatenate([voice[:fs * 3] * 0.2, voice[:fs * 2]])
for label, extra_p in (("Mix 50 %", {"Mix": "50"}), ("Bypass", {"Bypass": "@1"}), ("Auto Gain", {"Auto Gain": "@1"})):
    Pr = dict(COMMON, Threshold="-30", Ratio="8:1", Release="500", **extra_p)
    _, y1, lat, _ = run("reset_a_" + label[:3], loud_end, fs, Pr)
    _, y2, lat, out = run("reset_b_" + label[:3], loud_end, fs, Pr, extra=["--reset"])
    dev = float(np.max(np.abs(y1 - y2)))
    head = float(np.max(np.abs(y1[:200] - y2[:200])))
    how = next((l for l in out.splitlines() if l.startswith(("reset()", "AudioUnitReset()"))), "no reset")
    check(f"render after the host's reset = first render, {label}", how.endswith(" called after the first pass") and dev < 1e-7,
          f"{how.replace(' after the first pass', '')}; max difference {dev:.1e} (first 200 samples {head:.1e})")

for label, amp, T, rel in (("default release", 0.5, "-40", "100"), ("hot signal, release 500 ms", 1.0, "-20", "500")):
    stop = np.concatenate([sine(fs, 1000, 1.0, amp), np.zeros(fs * 3)])
    _, y, lat, out = run("tail_" + T[1:], stop, fs, dict(COMMON, Threshold=T, Ratio="8:1", Attack="1", Release=rel))
    tail = float(next(l for l in out.splitlines() if l.startswith("tail:")).split()[1])
    res = np.abs(y[fs + lat:, 0])
    above = np.nonzero(res > 1e-5)[0]
    lasts = (above[-1] + 1) / fs if len(above) else 0.0
    print(f"   {label}: after the input stops the output peaks at {db(float(res.max())):.1f} dBFS and is above -100 dBFS for {lasts * 1000:.0f} ms;"
          f" reported tail {tail:.3f} s")
    check(f"the reported tail covers what comes out after the input stops ({label})", tail >= lasts and tail > 0.0)

# ---------------------------------------------------------------- 11) Harmonics amount
print("11) Harmonics amount (0 .. 200 %), 1 kHz, 12 dB of gain reduction, 8:1")
L = -6
T = round(L - 12 / (1 - 1 / 8), 1)
base = None
for amt in (0, 50, 100, 200):
    x, y, lat, _ = run(f"amt_{amt}", sine(fs, 1000, 3.0, 10 ** (L / 20)), fs, dict(COMMON, Threshold=f"{T}", Ratio="8:1", Harmonics=f"{amt}"))
    seg = y[-fs:, 0]
    a1 = bin_amp(seg, fs, 1000)
    gr = -(db(a1) - L)
    pct = np.array([bin_amp(seg, fs, 1000 * k) / a1 for k in (2, 3, 4, 5)]) * 100
    want = harm_scale(gr) * HARM * 100 * amt / 100
    print(f"   {amt:3d} %: GR {gr:5.2f} dB  2nd {pct[0]:6.3f}%  3rd {pct[1]:6.3f}%  4th {pct[2]:6.3f}%  5th {pct[3]:6.4f}%")
    if amt == 200:
        hf200 = float(np.abs(sosfilt(butter(8, 12000, btype="high", fs=fs, output="sos"), y[:, 0]))[fs // 2:].max())
    if amt == 0:
        # (what is left is the compressor's own distortion: the gain reduction ripples a little at the signal's frequency)
        check("Harmonics 0 %: nothing added (2nd..5th below 0.05 %)", float(pct.max()) < 0.05, f"strongest {db(float(pct.max()) / 100):.1f} dB")
        gr0 = gr
    else:
        check(f"Harmonics {amt} %: {amt / 100:g} x the amounts, within 8 %", float(np.max(np.abs(pct - want) / want)) < 0.08)
        check(f"Harmonics {amt} %: same gain reduction as at 0 %", abs(gr - gr0) < 0.02, f"{gr:.3f} against {gr0:.3f} dB")
L = -6
T = round(L - 20 / (1 - 1 / 8), 1)
x, y, lat, _ = run("alias200", sine(fs, 9000, 2.0, 10 ** (L / 20)), fs, dict(COMMON, Threshold=f"{T}", Ratio="8:1", Harmonics="200"))
seg = y[-fs:, 0]
a1 = bin_amp(seg, fs, 9000)
aliases = {f: db(bin_amp(seg, fs, f) / a1) for f in (17100, 8100, 900)}
print("   200 %, 9 kHz, 20 dB: folded 3rd/4th/5th: " + ", ".join(f"{v:.1f} dB" for v in aliases.values())
      + f"; output peak {db(float(np.max(np.abs(seg)))):.2f} dBFS")
check("Harmonics 200 %: folded 3rd / 4th / 5th of 9 kHz below -70 dB", max(aliases.values()) < -70.0)


def click(y, switches, lat_, fs_, span=0.05):
    """Largest sample-to-sample jump around the switches against the largest one in the settled signal between
    them (1 = no click). The first half second is left out of the settled part: the test tone starts at full
    level there, before the compressor has pulled it down, which is the largest jump in the whole file.
    Also returns the peak of what the switches put above 12 kHz (the tone and its harmonics stay below 6 kHz)."""
    d = np.abs(np.diff(y, axis=0)).max(axis=1)
    around = np.zeros(len(d), dtype=bool)
    for pos in switches:
        around[int(pos + lat_ - 16):int(pos + lat_ + span * fs_)] = True
    settled = ~around
    settled[:fs_ // 2] = False
    top = np.abs(sosfilt(butter(8, 12000, btype="high", fs=fs_, output="sos"), y[:, 0]))
    return float(d[around].max() / max(d[settled].max(), 1e-12)), float(top[1:][around].max())


hp = butter(8, 12000, btype="high", fs=fs, output="sos")
tone1 = sine(fs, 1000, 3.0, 10 ** (-6 / 20))
Pz = dict(COMMON, Threshold="-19.7", Ratio="8:1")
_, y, lat, _ = run("amt_step", tone1, fs, dict(Pz, Harmonics="0"), extra=at(fs, "Harmonics", "200") + at(2 * fs, "Harmonics", "0"))
hf = np.abs(sosfilt(hp, y[:, 0]))[fs // 2:]
check("turning Harmonics 0 <-> 200 % while playing does not click", float(hf.max()) < hf200 * 1.12,
      f"content above 12 kHz peaks at {db(float(hf.max())):.1f} dBFS, steady 200 %: {db(hf200):.1f} dBFS")

# ---------------------------------------------------------------- 12) Listen
print("12) Listen: Delta / Harmonics")
Pl = dict(COMMON, Threshold="-30", Ratio="4:1", Attack="5", Release="120")
vx = voice[:fs * 6]
for label, extra_p in (("Mix 100 %", {}), ("Mix 50 %", {"Mix": "50"}), ("Gain +6", {"Gain": "6"}), ("Gain -6", {"Gain": "-6"}),
                       ("Auto Gain", {"Auto Gain": "@1"})):
    tag = label.replace(" ", "").replace("%", "").replace("+", "p").replace("-", "m")
    x, yo, lat, _ = run("lis_off_" + tag, vx, fs, dict(Pl, **extra_p))
    x, yd, lat, _ = run("lis_delta_" + tag, vx, fs, dict(Pl, Listen="Delta", **extra_p))
    g = 10 ** (float(extra_p.get("Gain", 0)) / 20)
    dry = np.concatenate([np.zeros(lat), x[:-lat, 0]]) * g
    res = db(np.sqrt(np.mean((yd[:, 0] + dry - yo[:, 0]) ** 2)) / np.sqrt(np.mean(yo[:, 0] ** 2)))
    check(f"Delta + dry = the normal output, {label}", res < -110.0, f"residual {res:.1f} dB")
x, yd, lat, _ = run("lis_delta_none", sine(fs, 1000, 2.0, 0.1), fs, dict(COMMON, Threshold="6", Listen="Delta"))
x, yh, lat, _ = run("lis_harm_none", sine(fs, 1000, 2.0, 0.1), fs, dict(COMMON, Threshold="6", Listen="Harmonics"))
dn = db(float(np.max(np.abs(yd[fs:]))) / 0.1)
check("no compression: Delta is silent", dn < -80.0, f"{dn:.1f} dB against the input")
check("no compression: Harmonics is silent", float(np.max(np.abs(yh))) < 1e-9, f"peak {float(np.max(np.abs(yh))):.1e}")

L = -6
T = round(L - 12 / (1 - 1 / 8), 1)
Ph = dict(COMMON, Threshold=f"{T}", Ratio="8:1")
x, yo, lat, _ = run("lis_h_off", sine(fs, 1000, 3.0, 10 ** (L / 20)), fs, Ph)
x, yh, lat, _ = run("lis_h_on", sine(fs, 1000, 3.0, 10 ** (L / 20)), fs, dict(Ph, Listen="Harmonics"))
ho = np.array([bin_amp(yo[-fs:, 0], fs, 1000 * k) for k in (2, 3, 4, 5)])
hh = np.array([bin_amp(yh[-fs:, 0], fs, 1000 * k) for k in (2, 3, 4, 5)])
f1 = bin_amp(yh[-fs:, 0], fs, 1000)
print(f"   Harmonics only: fundamental {db(f1 / hh[0]):.1f} dB against the 2nd harmonic; 2nd..5th "
      + " / ".join(f"{db(v):.1f}" for v in hh) + " dBFS (normal output: " + " / ".join(f"{db(v):.1f}" for v in ho) + ")")
check("Listen Harmonics: the fundamental is gone (at least 35 dB below the 2nd harmonic)", db(f1 / hh[0]) < -35.0)
check("Listen Harmonics: 2nd..5th are the ones in the normal output (within 2 %)", float(np.max(np.abs(hh - ho) / ho)) < 0.02)

# Auto Gain must not chase the (much quieter) harmonics while they are soloed
PAg = dict(Pl, **{"Auto Gain": "@1"})
x, yr, lat, _ = run("lis_ag_ref", voice, fs, PAg)
x, ys, lat, _ = run("lis_ag_solo", voice, fs, PAg, extra=at(6 * fs, "Listen", "Harmonics") + at(9 * fs, "Listen", "Off"))
w = slice(int(9.1 * fs), 14 * fs)
lv = db(np.sqrt(np.mean(ys[w, 0] ** 2))) - db(np.sqrt(np.mean(yr[w, 0] ** 2)))
pk = float(np.max(np.abs(ys[9 * fs:int(9.6 * fs)]))) / float(np.max(np.abs(yr[9 * fs:int(9.6 * fs)])))
check("Auto Gain is where it was when Listen Harmonics is switched off again", abs(lv) < 0.3 and pk < 1.1,
      f"level {lv:+.2f} dB, peak x{pk:.2f} against a run without Listen")
# ... and it must not stand still meanwhile either: on from the start it would never leave 0 dB, and a Threshold raised
# while listening would leave it at the old, now far too large amount
x, yo, lat, _ = run("lis_ag_h_off", sine(fs, 1000, 4.0, 10 ** (L / 20)), fs, dict(Ph, **{"Auto Gain": "@1"}))
x, yh, lat, _ = run("lis_ag_h_on", sine(fs, 1000, 4.0, 10 ** (L / 20)), fs, dict(Ph, Listen="Harmonics", **{"Auto Gain": "@1"}))
ho = np.array([bin_amp(yo[-fs:, 0], fs, 1000 * k) for k in (2, 3, 4, 5)])
hh = np.array([bin_amp(yh[-fs:, 0], fs, 1000 * k) for k in (2, 3, 4, 5)])
check("Listen Harmonics on from the start, Auto Gain on: 2nd..5th are the ones in the normal output (within 2 %)",
      float(np.max(np.abs(hh - ho) / ho)) < 0.02, f"level {db(hh[0]) - db(ho[0]):+.2f} dB")
move = at(3 * fs, "Threshold", "-10")
x, yr, lat, _ = run("lis_ag_move_ref", voice[:fs * 7], fs, dict(PAg, Threshold="-40"), extra=move)
x, ys, lat, _ = run("lis_ag_move", voice[:fs * 7], fs, dict(PAg, Threshold="-40"),
                    extra=move + at(5 * fs // 2, "Listen", "Harmonics") + at(5 * fs, "Listen", "Off"))
back = slice(5 * fs + int(0.03 * fs), 7 * fs)   # after the 20 ms fade
lv = max(abs(db(np.sqrt(np.mean(ys[i:i + fs // 10, 0] ** 2))) - db(np.sqrt(np.mean(yr[i:i + fs // 10, 0] ** 2))))
         for i in range(back.start, back.stop - fs // 10, fs // 10))
pk = [db(float(np.max(np.abs(y_[back])))) for y_ in (ys, yr)]
check("Threshold raised from -40 to -10 dB under Listen Harmonics, then Off: at once the output of a run without Listen (within 0.1 dB)",
      lv < 0.1, f"largest difference over 0.1 s: {lv:.2f} dB, peak {pk[0]:+.1f} dBFS against {pk[1]:+.1f}")
for mode in ("Delta", "Harmonics"):
    x, y, lat, _ = run("lis_byp_" + mode, noise, fs, dict(Pl, Listen=mode, **{"Bypass": "@1"}))
    err = float(np.max(np.abs(y[lat:, 0] - x[:len(x) - lat, 0])))
    check(f"Bypass with Listen {mode} = the input delayed, bit for bit", err == 0.0, f"max error {err:.1e}")
    x, y, lat, _ = run("lis_sw_" + mode, tone1, fs, Ph, extra=at(fs, "Listen", mode) + at(2 * fs, "Listen", "Off"))
    c, top = click(y, (fs, 2 * fs), lat, fs)
    check(f"switching Listen {mode} on and off does not click", c < 1.05 and db(top) < -70.0,
          f"largest jump x{c:.3f} of the settled signal's, above 12 kHz {db(top):.1f} dBFS at the switches")

# ---------------------------------------------------------------- 13) against Hanami 1.1.1
if BASELINE:
    print("13) against Hanami 1.1.1: " + BASELINE)
    worst = 0.0
    cases = (("voice", voice[:fs * 6], dict(Pl)), ("voice_ag", voice[:fs * 6], PAg), ("voice_mix", voice[:fs * 6], dict(Pl, Mix="40", Gain="3")),
             ("sine20", sine(fs, 1000, 2.0, 0.5), dict(COMMON, Threshold="-28.9", Ratio="8:1")),
             ("noise", hot[:fs], dict(COMMON, Threshold="-40", Ratio="2:1", Knee="0", Attack="0.1", Release="5")),
             ("clear", noise, dict(COMMON, Threshold="6")))
    for name, sig, prm in cases:
        _, ynew, lat, _ = run("b_new_" + name, sig, fs, prm)
        _, yold, lat, _ = run("b_old_" + name, sig, fs, prm, plugin=BASELINE)
        worst = max(worst, float(np.max(np.abs(ynew - yold))))
    check("Harmonics 100 %, Listen Off: sample for sample the output of 1.1.1", worst == 0.0, f"{len(cases)} settings, max difference {worst:.1e}")
    st_new = os.path.join(WORK, "state_new.bin")
    st_old = os.path.join(WORK, "state_old.bin")
    run("st_new", vx[:fs], fs, STATE, extra=["--save-state", st_new])
    _, _, _, out = run("st_old_reads_new", vx[:fs], fs, {}, extra=["--load-state", st_new], plugin=BASELINE)
    loaded = {l.split(" = ")[0].replace("  loaded ", ""): l.split(" | ")[1] for l in out.splitlines() if l.startswith("  loaded ")}
    want = {k: float(norm(k, v)[1:]) for k, v in STATE.items() if k not in ("Harmonics", "Listen")}
    ok = all(abs(float(loaded.get(k, "nan")) - v) < 2e-3 for k, v in want.items())
    check("a 1.2 state opens in 1.1.1 with every 1.1.1 parameter in place", ok and len(loaded) == 9, f"{len(loaded)} parameters read")
    run("st_old", vx[:fs], fs, STATE, extra=["--save-state", st_old], plugin=BASELINE)
    _, _, _, out = run("st_new_reads_old", vx[:fs], fs, {}, extra=["--load-state", st_old])
    loaded = {l.split(" = ")[0].replace("  loaded ", ""): l.split(" | ")[1] for l in out.splitlines() if l.startswith("  loaded ")}
    ok = all(abs(float(loaded.get(k, "nan")) - v) < 2e-3 for k, v in want.items())
    check("a 1.1.1 state opens in 1.2 with its settings, Harmonics at 100 %, Listen Off",
          ok and abs(float(loaded.get("Harmonics", "nan")) - 0.5) < 1e-6 and float(loaded.get("Listen", "nan")) == 0.0,
          f"Harmonics {loaded.get('Harmonics')}, Listen {loaded.get('Listen')}")

print("ALL OK" if fails == 0 else f"{fails} FAILED")
sys.exit(1 if fails else 0)
