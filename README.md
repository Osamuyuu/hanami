# Hanami — compressor whose harmonics follow the gain reduction (VST3 / AU)

큰 소리를 눌러 고르게 만들고, 누른 만큼만 배음을 더하는 컴프레서입니다.

![Hanami, Simple](docs/screenshot_simple.png)
![Hanami, Simple, Dark 테마](docs/screenshot_simple_dark.png)

## 한눈에 보기

| 컨트롤 | 하는 일 | 언제 돌리나 |
|---|---|---|
| **Threshold** | 이 크기를 넘는 소리부터 누릅니다. 그래프의 가로 선을 끌어도 됩니다 | 맨 먼저. 낮출수록 많이 눌립니다 |
| **Ratio** | 넘은 소리를 누르는 세기 | 아직 들쭉날쭉하면 8:1 쪽, 답답하면 2:1 쪽 |
| **Harmonics** | 누른 만큼 더해지는 배음의 양 | 소리를 진하게 하려면 올리고, 배음 없이 누르기만 하려면 0 % |
| **Mix** | 누른 소리와 원음을 섞는 비율 | 세게 눌러서 납작해졌을 때 내립니다 |
| **Gain** | 마지막에 나가는 크기 | 다음 단계로 넘길 크기를 맞출 때 |
| **Auto Gain** | 누른 소리를 원음과 같은 체감 크기로 맞춥니다 | 누르기 전과 비교할 때 |

오른쪽 큰 파란 숫자가 **지금 누르고 있는 양**입니다 (최근 1.5초 중 가장 큰 값, dB). 0.0이면 아무것도 누르지 않는 상태입니다.

오른쪽 위 **Simple | Full**로 화면을 바꿉니다. Simple은 위의 여섯 개만 크게, Full은 Knee · Attack · Release · Listen · A / B까지
모두 보여 줍니다. 화면만 바뀌고 소리와 설정은 그대로입니다. Full에서 바꾼 설정이 소리에 걸려 있으면 `Full (2)`처럼 개수가 나오고,
그 위에 마우스를 올리면 맨 아래 줄에 무엇인지 적힙니다. 톱니바퀴에서 테마(Sakura / Dark)와 화면 배율(UI Scale 75 ~ 200 %)을 고릅니다.

## 이렇게 쓰세요

1. 소리를 틀어 놓고 **Threshold**를 내립니다. 큰 소리가 날 때 파란 숫자가 −3 ~ −6 dB쯤 나오는 자리에서 시작해 보세요.
2. **Ratio**로 누르는 세기를, **Harmonics**로 배음의 양을 고릅니다.
3. **Auto Gain**을 켜고 **Bypass**를 켰다 껐다 하며 비교합니다. 크기가 비슷해지니 소리가 어떻게 달라졌는지만 들을 수 있습니다. 너무 눌린 것 같으면 **Mix**를 내립니다.

노브 더블클릭 = 기본값, Shift(또는 Ctrl / Cmd) + 드래그나 휠 = 미세 조절, 숫자 칸 더블클릭 = 직접 입력. 컨트롤 위에 마우스를 올리면 맨 아래 줄에 설명이 나옵니다.

## 다운로드 / Download

**macOS** — 터미널(Terminal)에 아래 한 줄을 붙여 넣고 Enter → DAW 재시작. 관리자 암호 필요 없음, 보안 경고 안 뜸.

```
curl -fsSL https://raw.githubusercontent.com/Osamuyuu/hanami/main/install-mac.sh | bash
```

The macOS build is not notarized. Files downloaded by a browser get macOS's quarantine flag and Gatekeeper
blocks them; files downloaded with `curl` are not quarantined, so the one-liner above installs without that
warning. If you install from the zip instead: System Settings → Privacy & Security → *Open Anyway* after the
first blocked attempt.

Remove it again (the one-liner leaves no uninstaller behind):

```
rm -rf ~/Library/Audio/Plug-Ins/VST3/Hanami.vst3 ~/Library/Audio/Plug-Ins/Components/Hanami.component
```

**Windows** — [Releases](../../releases)에서 `Hanami-windows.zip` → 압축 해제 → `설치.bat` 더블클릭 → 관리자 승인 → DAW 재시작
(`C:\Program Files\Common Files\VST3`). 제거는 `제거.bat`. Close the DAW first: a plug-in file that is in use cannot be replaced,
and the installer says so.

## Full view

![Hanami, Full](docs/screenshot.png)
![Hanami, Full, Dark theme](docs/screenshot_dark.png)
![Hanami, Full: slot B, Harmonics at 150 %, Listen on Delta](docs/screenshot_compare.png)

**Hanami** is a feed-forward compressor that adds 2nd to 5th harmonics in proportion to how hard it is
compressing. At 12 dB of gain reduction a sine gets 5 % 2nd, 3 % 3rd, 2 % 4th and 0.5 % 5th harmonic
(relative to the fundamental); the amounts scale with the gain reduction and stop growing at 20 dB.
No compression, no harmonics.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal)
- Built with [JUCE](https://juce.com) 9 · 4x oversampling, latency 60 samples (host-compensated)

## 기능 / Features

| | |
|---|---|
| Threshold | +6 … −80 dB; the threshold line in the graph can be dragged (double click = default). With Shift, Ctrl or Cmd held the line and the knobs move a tenth as far, the knobs with the wheel too. Typed without a sign it is negative: 25 = −25 dB (up to 6 it is taken as typed, a + makes it positive) |
| Knee | 0–24 dB (0 = hard knee), default 6 dB |
| Ratio | 1.5:1, 2:1, 4:1, 8:1 |
| Attack / Release | 0.1–100 ms / 1–500 ms |
| Mix | dry / wet 0–100 % (parallel compression); the dry signal is delayed by the plug-in latency, so the two add up in phase |
| Gain | −12 … +12 dB, applied after the mix |
| Auto Gain | matches the K-weighted loudness of the compressed signal to the input, so turning Mix keeps the level. The amount follows the loudest recent audio: up within about 0.3 s of a loud entrance, down over 10 to 25 s of the quiet that follows (see *How it works*). 0 to +24 dB; the readout adds (max) when the match would need more |
| Harmonics | 2nd–5th: 5 / 3 / 2 / 0.5 % at 12 dB of gain reduction, proportional to it, no further growth above 20 dB; they are part of the compressed signal, so lowering Mix thins them out. The Harmonics knob scales them, 0–200 % (100 % = these amounts, 0 % = a plain compressor) |
| A / B | two sets of settings to switch between, *Copy to B / A*; both are saved with the project. Bypass and Listen are not part of a slot |
| Undo / Redo | one step (up to 100) for each knob move, Ratio or Auto Gain click, typed value, threshold drag, A / B switch and copy. Moves of the same control less than 0.4 s apart count as one step (a run of mouse-wheel notches, two Ratio buttons one straight after the other). A step sets back the control it was about and nothing else, whatever the host has moved meanwhile; an A / B step sets them all, a copy step brings back what the other slot held and moves no control. Bypass, Listen and automation played by the host are not recorded |
| Listen | Off / Delta (output minus input: what the plug-in changes) / Harmonics (only the generated harmonics). For checking by ear: never saved, a project always opens with it Off |
| Bypass | button in the editor for the plug-in's bypass parameter (latency-compensated); while it is on, the gain reduction is drawn in grey |
| Display | the last 6 s of input level, output level and gain reduction (blue, hanging from the top edge, with a scale of its own at the right: to 24 dB, or to 48 or 96 dB while there is more than that in the picture); IN · GR · OUT meters, the GR bar with the same scale. The number above a meter and the thin mark on its bar are the highest value of the last 1.5 s; a level that has reached 0 dBFS is written white on red, bypassed or not |
| Simple / Full | the switch beside the gear: the six controls of the table at the top, large and with captions in Korean, or everything. It changes the window only, never the sound, the settings or the project. In Simple the button reads `Full (2)` when Knee, Attack, Release or Listen are not at their defaults and have an effect just now (not while bypassed; the first three not at Mix 0 %), and the bar at the bottom lists them while the mouse is on it; a Listen mode is marked in the header as well, one click on the mark ends it |
| Hints | the bar at the bottom explains in Korean what the mouse is over |
| UI Scale | 75 / 100 / 125 / 150 / 200 %, from the gear button, for every window; the size saved with a project does not depend on it. Nothing opens larger than the screen: the window gets smaller first, then the scale (the bar at the bottom says so); the project's size and the chosen scale stay saved |
| Themes | Sakura (white & pink, the default) or Dark (the look of Tamer), from the gear button. The last line of that menu is the version that is running |

Theme, UI Scale and Simple / Full belong to the computer, not to the project; every open window follows.

## How it works

1. Linked peak detector (the louder channel sets the gain for both), gain computer with a quadratic
   knee of adjustable width, attack / release smoothing of the gain reduction in dB.
2. The compressed signal, normalised by its peak envelope, goes through Chebyshev polynomials
   T2…T5 weighted 5 / 3 / 2 / 0.5 % × min(GR, 20 dB) / 12 dB (× the Harmonics knob), so a sine gets
   those harmonic amounts whatever its level. The generated part is DC-blocked.
   The peak envelope has a 100 ms release, so it sags between the peaks of a low note and the amounts drift:
   measured with a sine at 12 dB of gain reduction (release 500 ms), 2nd / 3rd / 4th / 5th are within 1 % of
   the figures at 1 kHz, +5 / +3 / −4 / −15 % off at 100 Hz and +8 / +4 / −12 / −27 % off at 50 Hz, where a
   6th harmonic of 0.44 % appears as well.
   For the same reason a little of the generated part still comes out after the input stops (measured at two settings:
   25 dB or more below the compressed signal, under −100 dBFS within 0.5 s); the plug-in reports a tail of 1 s.
3. All of it runs at 4x the sample rate (JUCE half-band FIR filters). What still folds back, measured at 8:1 with
   20 dB of gain reduction and Harmonics at 100 %: a harmonic that lands between 0.5 and 0.56 x the sample rate, in the
   first filter's transition band, comes back between 0.44 and 0.5 x, 30 dB or more below the fundamental (11.2 kHz at
   44.1 kHz: 21.7 kHz at −31 dB). A high steady tone also makes the peak envelope, which reads sample values, ripple:
   that adds components that are no harmonics, at most −56 dB in a sweep from 1 to 16 kHz (8 kHz at 44.1 kHz: 400 Hz at
   −59 dB, −53 dB with Harmonics at 200 %). The filters' latency is a multiple of 1/4 sample; it is topped up to a whole sample with a
   plain delay at the oversampled rate (no allpass), so the output lines up with the input exactly.
4. Auto Gain: the ratio of the K-weighted power of the (latency-aligned) input to that of the compressed signal, each
   averaged over 2 s, 0 to +24 dB. A ratio of two averages is decided by the loudest audio in them: in a test with
   speech-like noise (8 s at −48, 8 s at −14, then −48 dBFS; Threshold −30 dB, 4:1) it reaches 90 % of its +13.6 dB
   324 ms after the loud entrance and still holds 98 % of it 4 s, 47 % 15 s and 2 % 25 s after the loud part. Below
   −60 LUFS nothing is measured and the amount stays. It is not saved and starts at 0 dB after the host prepares or
   resets the plug-in. For a fixed amount, set Gain to the figure shown and switch Auto Gain off.
5. Mix cross-fades the latency-aligned input and the (auto-gained) compressed signal; Gain comes last.
6. Listen Delta subtracts the latency-aligned input (times Gain) from that output. Listen Harmonics leaves the
   compressed signal out inside the compressor, so only the generated part goes through the same Mix / Gain
   path; the Auto Gain measurement goes on with the whole compressed signal meanwhile.
7. An Inf or NaN sample in the input is treated as silence, and samples beyond ±32 (+30 dBFS) are limited
   to that before the compressor and the loudness measurement (the dry path is not limited).

`tests/check_hanami.py` measures the built plug-in in a host (`HanamiHost`): static curve, knee widths 0 / 12 / 24 dB,
ratios, harmonic amounts at 6 / 12 / 20 / 26 dB of gain reduction and at two input levels, aliasing,
attack / release, gain, bypass (bit for bit), transparency and latency, dry / wet mix, auto gain (also at Mix 50 %, and how its amount
rises and falls), stereo link, silence and extreme settings, host block sizes (64, 100 and random against 512), folders
with a Hangul name, text typed into a host's own field, units, sample rates, the plug-in state, the latency figure,
Inf / NaN / oversized input samples, a host reset between two renders (VST3: JUCE's VST3 hosting, which `HanamiHost`
uses, calls the plug-in's `reset()` and then prepares it again, so this does not show what `reset()` does on its
own; Audio Unit: JUCE's Audio Unit hosting has no reset of its own, so `HanamiHost` calls `AudioUnitReset`, which
JUCE's Audio Unit wrapper hands to the plug-in's `reset()` alone), the reported tail, the Harmonics amount
(0 / 50 / 100 / 200 %, aliasing at 200 %), Listen (Delta + input = output, harmonics only, Auto Gain going on meanwhile)
and, given a 1.1.1 build as a fourth argument, sample-for-sample equality with 1.1.1 at the default settings
and state exchange in both directions.
`HanamiUiShot` calls `reset()` directly (between two renders at five settings; right after Bypass is switched on,
while the audio runs and after it has stopped, on both sides of the half-second limit described under 1.2.0 with
blocks of 512 and of 32768 samples, and after an earlier reset with no audio since), renders the editor and runs
the interaction tests on a simulated clock (knobs, buttons, threshold line, Undo / Redo including the 0.4 s limit, copies and
a host that moves parameters meanwhile, A / B and telling the host about it, Listen, Bypass, value boxes ended with
Enter, Esc and a click elsewhere, numbers the way people type them, the wheel in whole notches and in small parts, the
other mouse buttons, keyboard focus, hints, menu, held peaks, audio that arrives in bursts, reductions beyond the scale, a
damaged or locked settings file, displays when the window opens, layout at the smallest and largest window and on small
screens, state, parameter values that are not numbers) without putting a window on the desktop. It operates the
two views (the switch, also while a value is typed or a knob is held; every control of Simple; the count on `Full`; UI Scale)
and measures them on the picture: the size of every text (em px) and its contrast against what is behind it, the traces, meters
and knobs against their background, and at seven window sizes and five scales that no text is cut off, shortened or covered;
`tests/check_install_bat.py` runs the Windows installer scripts on copies that install into a temp folder. CI runs
the measurements on macOS (VST3 and AU) and on Windows (VST3), `auval` on macOS, the UI test on both and the
installer test on Windows; a failure in any of them stops the release. The macOS build is checked for both
architectures, but the runner is an Intel Mac: the tests run its x86_64 half only. The VST3 measurements on both platforms
download the published 1.1.1 build and pass it as the fourth argument. For the Audio Unit, `HanamiHost` resets the
plug-in with `AudioUnitReset`, because JUCE's Audio Unit hosting does not pass `reset()` on to the plug-in.

## Changes in 1.3.0

New:

- Two views, switched beside the gear: Simple (the default) shows the graph, the meters and the six controls one turns every
  time, large and with captions; Full shows everything, arranged as before. The choice is kept per computer.
- Larger letters. At 100 % and in em px, what a text program calls "15 px": names and values had 11 px, they have 14 or more in
  Full and 18 and 20 or more in Simple; the smallest text went from 9.4 to 12.5 px (13 in Simple). The window has grown with them: a new
  one has 1060 x 688, the smallest 900 x 596, and a project saved smaller than that opens at 900 x 596.
- Easier to read, measured on the picture of the window: the lowest contrast of a text (greyed-out buttons aside) went from 3.1 : 1
  (Sakura) to 4.8 : 1, and the threshold line, the traces, the meter bars and the knobs, some of them at 1.2 : 1 before, all have
  3 : 1 or more in both themes.
- UI Scale 75 – 200 % in the gear menu. Nothing opens larger than the screen.
- A bar at the bottom explains in Korean what the mouse is over. It replaces the English tooltips.
- Shift, Ctrl or Cmd held while the wheel turns is fine movement too, a tenth of the way.
- The gain reduction is written once. The graph used to show the value of that moment and the meter the highest of the last
  1.5 s, two different numbers side by side. The meter's stays, large; its place in the graph no longer covers the newest second.
- Beyond 24 dB of gain reduction the scale of the curve and of the bar goes to 48 or 96 dB. Both used to stand still at 24.
- `(max)` beside the Auto Gain amount when 24 dB are not enough.

Fixed (reproduced on 1.2.1 or shown by a test that fails with its code):

- *Copy to B / A* was no Undo step: the settings it wrote over were gone, and Undo took back something else.
- `25` typed for Threshold became +6 dB, which switches the compressor off; it is −25 dB now. Full-width digits and signs are read,
  and only the first number in a text counts (`1/3` was 13).
- The numbers over the meters were not always the highest value of the last 1.5 s: when a peak ran out they fell to the level of
  that moment, whatever else had been higher in between.
- A touchpad, or a wheel without notches, moved a knob much further than a mouse wheel: each of its many small messages counted
  for at least one step of the value. The right and the middle button turned knobs and clicked buttons. Ctrl / Cmd + drag was fine on the knobs but not on
  the threshold line.
- Graph and meters fell to the floor between bursts of audio more than 250 ms apart (very large buffers).
- A level of exactly 0 dBFS was not marked red.
- A damaged settings file, or one another program held open at that moment, switched open windows to Sakura.
- Windows: with a settings file that cannot be written every change of the theme held the window up for a second.
- Auto Gain stood still while Listen was at Harmonics: the harmonics were too quiet, and after a change of Threshold meanwhile the
  output was too loud for a moment when Listen went back to Off.
- Bypass was off by the last bit in a few percent of the samples.
- The plug-in's one program had no name.
- `설치.bat` / `제거.bat`: an apostrophe in the folder's path no longer ends in "permission was not granted" without a prompt. From
  folders in which Windows cannot start a batch file as administrator (`&` or `^` in the path, `( , ; =` in a path without a blank, `@`
  in one with a blank) the scripts say so before the prompt, and what to do, instead of "in use". A path that is too long to
  copy from is refused before the installed version is touched.

The output is that of 1.2.1 bit for bit, except with Bypass on (now exactly the input) and with Listen at Harmonics while Auto
Gain is on. Parameters and saved projects are the same as before.

## Changes in 1.2.1

Fixed (each reproduced on 1.2.0 or shown by a test that fails there, except where noted):

- A value typed into a box was thrown away (new in 1.2.0: the box refreshed itself before the label had reported the
  text); where the box shows fewer digits than the parameter holds, the shown text became the value (Gain 3.14 dB,
  7 typed: 3.1 dB). The UI test ended typing in a way no keyboard does and did not notice; it now sends Enter, Esc and
  a lost focus.
- Enter clicked the last-clicked button again. Buttons no longer take the keyboard focus.
- Undo and Redo set every parameter back to the step's snapshot, also those the host had moved since, reported them to
  the host as edits, stalled while automation kept running, and lost Redo. A step now belongs to the control that was
  moved. A move that ends where it began is no step any more.
- A window opened after loud audio showed the peaks gathered since the last one was closed.
- The graph's input level could drop to the floor for a moment when the host hands over blocks in bursts (found by
  reading and in a model, not seen in a host): the three peaks are now published together at the end of the block.
- Copy, an A / B switch and its Undo / Redo did not tell a VST3 host that the saved state had changed. (JUCE 9.0.6 does
  not pass this on to an Audio Unit host.)
- Parameters handed VST3 hosts their unit twice, in the value text and in the units field. In a host's own text field
  Ratio took only the exact names (`8` became 1.5:1), and text without a number became 0. Gain read `-0.0 dB`.
- A parameter value that is not a number (a damaged state) made the whole output NaN and was saved again; it is now
  read as the default.
- `설치.bat` / `제거.bat` replaced or removed the rest of the bundle around a plug-in file that was in use; they now find
  that out first and touch nothing. A single file named `Hanami.vst3` in place of the bundle folder is handled.

New: Shift-drag (or Ctrl / Cmd) on the knobs moves them a tenth as far; the gear menu shows the version. The README and the manuals now
describe what Auto Gain and the oversampling really do (neither has changed).

The output is that of 1.2.0 and 1.1.1 bit for bit (126 renders of the measurement suite compared with 1.2.0 on Windows).

## Changes in 1.2.0

New: Harmonics amount knob, A / B slots, Undo / Redo, Listen (Delta / Harmonics), Bypass button, tooltips,
Shift-drag and double click on the threshold line, knob text that grows with the window.

Fixed (reproduced on 1.1.1 first and now covered by a test, except the last two):

- One Inf sample in the input left that channel's output NaN for good, also with Bypass on or Mix at 0 %;
  one NaN froze the Auto Gain amount; one huge finite sample (1e30) wrecked the output for seconds.
- `reset()` was not implemented: after a host reset the delay lines, the gain reduction and the Auto Gain amount
  carried on from the earlier audio. One case is handled apart: JUCE's Audio Unit wrapper also calls `reset()`
  when the host switches Bypass on through the Audio Unit's bypass property, whether or not audio is running,
  and clearing while it runs would replace the 20 ms bypass fade with a gap of one latency and an instant switch.
  So when audio has been processed since the last reset and Bypass is on but the output has not yet faded over
  to it, `reset()` is left to the next block: if that block comes at least half a second plus one block (of the
  size the host announced) after the previous one, the audio had stopped in between and everything is cleared
  before it; otherwise nothing is cleared. A host that stops for less than that, switches Bypass on, resets and
  plays again gets nothing cleared: the 20 ms bypass fade at the start of the new render begins from the earlier
  audio. Tested in-process, not in an Audio Unit host.
- The window size was saved but every window opened at the minimum size. A state loaded while the window is
  open no longer changes the size that is saved next.
- Value boxes: an emptied box or text without a number set the parameter to 0; `-6,5` was read as −65.
  A box being typed into was closed whenever the parameter moved.
- The threshold line jumped to the pointer when grabbed a few pixels off.
- The gear menu came up in JUCE's default colours and font; the Auto Gain tooltip never showed.
- Closing the window while a knob or the threshold line was held left the parameter gesture open.
- Automation of two or more parameters piled up undo actions without limit (the history is now the plug-in's
  own and only records moves of its controls).
- Auto Gain read `-0.0 dB`; Attack 0.15 ms read `0.2 ms`.
- An open window now follows a theme saved by another copy of the plug-in within a second (tested by rewriting
  the settings file; not tried in a host with the VST3 and the Audio Unit side by side).
- `설치.bat` reported `[OK] Installed` when the plug-in file was in use and had not been replaced; the
  elevated copy of the installer / uninstaller could ask for administrator rights again and again on a PC
  where the administrator test fails.
- Releases: both zips are attached by one job after both platforms pass, and the one-line macOS install is
  checked right after publishing (not yet run on GitHub at the time of writing).

Existing projects open unchanged: at Harmonics 100 % and Listen Off the output is the output of 1.1.1 sample
for sample, and states load in both directions. The minimum window height went from 520 to 556 px.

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
