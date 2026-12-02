# Hanami — compressor whose harmonics follow the gain reduction (VST3 / AU)

![Hanami](docs/screenshot.png)
![Hanami, Dark theme](docs/screenshot_dark.png)

**Hanami** is a feed-forward compressor that adds 2nd to 5th harmonics in proportion to how hard it is
compressing. At 12 dB of gain reduction a sine gets 5 % 2nd, 3 % 3rd, 2 % 4th and 0.5 % 5th harmonic
(relative to the fundamental); the amounts scale with the gain reduction and stop growing at 20 dB.
No compression, no harmonics.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal)
- Built with [JUCE](https://juce.com) 9 · 4x oversampling, latency 60 samples (host-compensated)

## 다운로드 / Download

**macOS** — 터미널(Terminal)에 아래 한 줄을 붙여 넣고 Enter → DAW 재시작. 관리자 암호 필요 없음, 보안 경고 안 뜸.

```
curl -fsSL https://raw.githubusercontent.com/Osamuyuu/hanami/main/install-mac.sh | bash
```

The macOS build is not notarized. Files downloaded by a browser get macOS's quarantine flag and Gatekeeper
blocks them; files downloaded with `curl` are not quarantined, so the one-liner above installs without that
warning. If you install from the zip instead: System Settings → Privacy & Security → *Open Anyway* after the
first blocked attempt.

**Windows** — [Releases](../../releases)에서 `Hanami-windows.zip` → 압축 해제 → `설치.bat` 더블클릭 → 관리자 승인 → DAW 재시작
(`C:\Program Files\Common Files\VST3`).

## 기능 / Features

| | |
|---|---|
| Threshold | +6 … −80 dB; the threshold line in the graph can be dragged |
| Knee | 0–24 dB (0 = hard knee), default 6 dB |
| Ratio | 1.5:1, 2:1, 4:1, 8:1 |
| Attack / Release | 0.1–100 ms / 1–500 ms |
| Mix | dry / wet 0–100 % (parallel compression); the dry signal is delayed by the plug-in latency, so the two add up in phase |
| Gain | −12 … +12 dB, applied after the mix |
| Auto Gain | slowly (about 2 s) matches the K-weighted loudness of the compressed signal to the input, so turning Mix keeps the level |
| Harmonics | 2nd–5th: 5 / 3 / 2 / 0.5 % at 12 dB of gain reduction, proportional to it, no further growth above 20 dB; they are part of the compressed signal, so lowering Mix thins them out |
| Display | history of input level, output level and gain reduction (sky blue); IN · GR · OUT meters |
| Themes | Sakura (white & pink, the default) or Dark (the look of Tamer), from the gear button; remembered per computer |

## How it works

1. Linked peak detector (the louder channel sets the gain for both), gain computer with a quadratic
   knee of adjustable width, attack / release smoothing of the gain reduction in dB.
2. The compressed signal, normalised by its peak envelope, goes through Chebyshev polynomials
   T2…T5 weighted 5 / 3 / 2 / 0.5 % × min(GR, 20 dB) / 12 dB, so a sine of any level gets exactly
   those harmonic amounts. The generated part is DC-blocked.
3. All of it runs at 4x the sample rate (JUCE half-band FIR filters), so harmonics up to the 5th do not
   fold back. The filters' latency is a multiple of 1/4 sample; it is topped up to a whole sample with a
   plain delay at the oversampled rate (no allpass), so the output lines up with the input exactly.
4. Auto Gain: K-weighted loudness of the compressed signal and of the (latency-aligned) input, 2 s averaging,
   gated below −60 LUFS.
5. Mix cross-fades the latency-aligned input and the (auto-gained) compressed signal; Gain comes last.

`tests/check_hanami.py` measures the built plug-in in a host (`HanamiHost`): static curve, knee widths 0 / 12 / 24 dB,
ratios, harmonic amounts at 6 / 12 / 20 / 26 dB of gain reduction and at two input levels, aliasing,
attack / release, gain, bypass, transparency and latency, dry / wet mix, auto gain (also at Mix 50 %),
stereo link, silence and extreme settings, host block sizes, sample rates and the plug-in state. CI runs it on macOS (VST3 and AU) and on Windows (VST3), plus `auval`
and the UI interaction test (`HanamiUiShot`).

## Build

Requirements: CMake ≥ 3.22, a C++17 compiler (Visual Studio 2019+ / Xcode 12.4+). JUCE 9.0.6 is fetched
automatically (or put a JUCE checkout in `./JUCE`, or pass `-DHANAMI_JUCE_DIR=/path/to/JUCE`).

```
cmake -S . -B build                    # macOS: add -G Xcode
cmake --build build --config Release
```

Artefacts: `build/Hanami_artefacts/Release/VST3/Hanami.vst3` (and `AU/Hanami.component` on macOS).

## License

AGPL-3.0 (see [LICENSE](LICENSE)). Hanami uses the JUCE framework under its AGPLv3 option; if you
distribute a closed-source build you need a commercial JUCE licence instead.
VST is a registered trademark of Steinberg Media Technologies GmbH.
