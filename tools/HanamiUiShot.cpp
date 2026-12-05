// Renders the real Hanami editor (same sources as the plug-in) to PNG while feeding audio, and runs
// interaction tests on it, so the GUI can be checked without a DAW.
// The displays are driven with a simulated clock (HanamiAudioProcessorEditor::tick), not the 60 Hz timer, the
// processor's own millisecond clock (Undo steps, a reset() during the fade to Bypass) is replaced by fakeMs below
// wherever a check depends on it, and mouse-wheel events carry made-up times: no check depends on the wall clock
// or on how fast the machine is.
// (settle() is the one real wait: it lets a dismissed menu window close, and no check depends on how long that takes.)
// usage: HanamiUiShot out_prefix
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <iostream>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

// the processors' clock in these tests: it moves only when a test moves it
static uint32 fakeMs = 5000000;
static uint32 fakeClock() { return fakeMs; }

static void savePng (Component& c, const File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    png.writeImageToStream (img, os);
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
}

// Voice-like test signal: harmonic source with a gliding pitch, syllable envelope, louder phrases.
static AudioBuffer<float> makeSignal (double sr, double seconds)
{
    const int n = (int) (sr * seconds);
    AudioBuffer<float> b (2, n);
    double ph = 0.0;
    Random rng (7);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double f0 = 220.0 + 50.0 * std::sin (2.0 * MathConstants<double>::pi * 0.4 * t);
        ph += 2.0 * MathConstants<double>::pi * f0 / sr;
        double v = 0.0;
        for (int k = 1; k <= 12; ++k)
            v += std::sin (k * ph) / k;
        const double syl = 0.5 * (1.0 - std::cos (2.0 * MathConstants<double>::pi * std::fmod (t, 0.5) / 0.5));
        const double phrase = 0.35 + 0.65 * (0.5 + 0.5 * std::sin (2.0 * MathConstants<double>::pi * 0.25 * t));
        const float s = (float) (0.55 * v * syl * phrase) + 0.002f * (rng.nextFloat() - 0.5f);
        b.setSample (0, i, s);
        b.setSample (1, i, s * 0.9f);
    }
    return b;
}

// What a plug-in wrapper does when the host closes the window.
static void closeEditor (AudioProcessor& p, std::unique_ptr<AudioProcessorEditor>& ed)
{
    if (ed != nullptr)
        p.editorBeingDeleted (ed.get());
    ed.reset();
}

struct GestureCounter : AudioProcessorParameter::Listener
{
    int begun = 0, ended = 0;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begun : ended)++; }
};

int main (int argc, char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    if (argc < 2) { say ("usage: HanamiUiShot out_prefix"); return 1; }
    const String prefix (argv[1]);

    // the theme choice the test saves goes to a temp file, never to the user's real settings
    say ("real theme settings file (not touched): " + hanami::ThemeManager::getSettingsFile().getFullPathName());
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("HanamiUiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    hanami::ThemeManager::setSettingsFileForTesting (testRoot.getChildFile ("Hanami.settings"));

    const double sr = 44100.0;
    const int block = 512;
    auto signal = makeSignal (sr, 6.0);
    const int len = signal.getNumSamples();

    int fails = 0;
    // (a value that would print as 0.000 but is not 0 is printed in full)
    auto num = [] (float v) { return v != 0.0f && std::abs (v) < 5.0e-4f ? String (v, 2, true) : String (v, 3); };
    auto check = [&] (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + num (got) + ", want " + num (want));
    };
    auto check1 = [&] (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); };
    auto checkText = [&] (const String& what, const String& got, const String& want)
    {
        const bool ok = got == want;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": '" + got + "'" + (ok ? String() : ", want '" + want + "'"));
    };

    say ("processor tests:");
    // processBlock before prepareToPlay must come straight back (and leave the audio alone)
    {
        HanamiAudioProcessor raw;
        AudioBuffer<float> buf (2, 300);
        for (int i = 0; i < 300; ++i)
            for (int c = 0; c < 2; ++c)
                buf.setSample (c, i, 0.25f);
        MidiBuffer m;
        raw.processBlock (buf, m);
        check ("processBlock before prepareToPlay returns, audio untouched", buf.getMagnitude (0, 300), 0.25f, 0.0f);
    }
    // reset() (what a host calls between two renders without prepareToPlay): nothing of the earlier audio is left.
    // (JUCE's VST3 hosting prepares the plug-in again right after its reset(), so check_hanami's VST3 "--reset" runs
    // do not show what reset() does on its own; its Audio Unit run resets through AudioUnitReset, but only on macOS.
    // This is the test of reset() on every platform.)
    {
        struct Setting { const char* name; const char* id; float value; const char* id2; float value2; };
        const Setting settings[] = { { "Mix 50 %, Auto Gain", "mix", 0.5f, "autogain", 1.0f },
                                     { "Bypass", "bypass", 1.0f, "mix", 1.0f },
                                     { "Listen Delta", "listen", 0.5f, "mix", 1.0f },
                                     { "Listen Harmonics", "listen", 1.0f, "mix", 0.7f },
                                     { "Harmonics 200 %, Bypass", "harm", 1.0f, "bypass", 1.0f } };
        for (const auto& st : settings)
        {
            auto make = [&]
            {
                auto p = std::make_unique<HanamiAudioProcessor>();
                p->setPlayConfigDetails (2, 2, sr, block);
                p->apvts.getParameter ("thresh")->setValueNotifyingHost (0.3f);
                p->apvts.getParameter (st.id)->setValueNotifyingHost (st.value);
                p->apvts.getParameter (st.id2)->setValueNotifyingHost (st.value2);
                p->prepareToPlay (sr, block);
                return p;
            };
            auto used = make(), fresh = make();
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            for (int k = 0; k < 200; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, 0.8f * (float) std::sin (0.1 * (k * block + i)));
                used->processBlock (buf, m);
            }
            check1 (String (st.name) + ": the earlier audio came out (the test has something to forget)", buf.getMagnitude (0, block) > 1.0e-4f);
            used->reset();
            AudioBuffer<float> a (2, block), b (2, block);
            a.clear();
            b.clear();
            used->processBlock (a, m);
            fresh->processBlock (b, m);
            check (String (st.name) + ": silence after reset(): nothing left of the earlier audio (peak)", a.getMagnitude (0, block), 0.0f, 0.0f);
            float diff = 0.0f;
            for (int k = 0; k < 40; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                    {
                        const float v = 0.5f * (float) std::sin (0.07 * (k * block + i));
                        a.setSample (c, i, v);
                        b.setSample (c, i, v);
                    }
                used->processBlock (a, m);
                fresh->processBlock (b, m);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        diff = jmax (diff, std::abs (a.getSample (c, i) - b.getSample (c, i)));
            }
            check (String (st.name) + ": after reset() the same audio gives the output of a new instance (max difference)", diff, 0.0f, 0.0f);
            check (String (st.name) + ": auto gain starts again after reset()", used->autoGainDb.load() - fresh->autoGainDb.load(), 0.0f, 0.0f);
        }
    }
    // reset() while the audio is running, right after Bypass was switched on. (JUCE's Audio Unit wrapper does
    // this when the host bypasses the plug-in through the Audio Unit's bypass property.) The switch has to stay
    // the 20 ms cross-fade it is without the reset(): no gap, no jump.
    {
        auto make = [&]
        {
            auto p = std::make_unique<HanamiAudioProcessor>();
            p->setPlayConfigDetails (2, 2, sr, block);
            p->apvts.getParameter ("thresh")->setValueNotifyingHost (0.3f);
            p->apvts.getParameter ("autogain")->setValueNotifyingHost (1.0f);
            p->setClockForTesting (fakeClock);
            p->prepareToPlay (sr, block);
            return p;
        };
        auto withReset = make(), without = make();
        const int lat = withReset->getLatencySamples();
        AudioBuffer<float> a (2, block), b (2, block);
        MidiBuffer m;
        auto feed = [&] (int k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                {
                    const float v = 0.8f * (float) std::sin (0.1 * (k * block + i));
                    a.setSample (c, i, v);
                    b.setSample (c, i, v);
                }
            fakeMs += 12;   // the blocks come in real time (512 samples = 11.6 ms)
            withReset->processBlock (a, m);
            without->processBlock (b, m);
        };
        float steadyJump = 0.0f, last = 0.0f;
        for (int k = 0; k < 400; ++k)
        {
            feed (k);
            if (k >= 300)
                for (int i = 0; i < block; ++i)
                {
                    if (k > 300 || i > 0)
                        steadyJump = jmax (steadyJump, std::abs (a.getSample (0, i) - last));
                    last = a.getSample (0, i);
                }
        }
        const float agBefore = withReset->autoGainDb.load();
        withReset->apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
        without->apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
        withReset->reset();
        float diff = 0.0f, jump = 0.0f, headPeak = 0.0f, dryErr = 0.0f;
        for (int k = 400; k < 406; ++k)
        {
            feed (k);
            for (int i = 0; i < block; ++i)
            {
                const int pos = (k - 400) * block + i;
                diff = jmax (diff, std::abs (a.getSample (0, i) - b.getSample (0, i)), std::abs (a.getSample (1, i) - b.getSample (1, i)));
                jump = jmax (jump, std::abs (a.getSample (0, i) - last));
                last = a.getSample (0, i);
                if (pos < lat)
                    headPeak = jmax (headPeak, std::abs (a.getSample (0, i)));
                if (k == 405)
                    dryErr = jmax (dryErr, std::abs (a.getSample (0, i) - 0.8f * (float) std::sin (0.1 * (k * block + i - lat))));
            }
        }
        check1 ("Bypass on + reset() while playing: no gap in the first " + String (lat) + " samples (peak " + String (headPeak, 3) + ")", headPeak > 0.05f);
        check1 ("  ... no jump: largest step " + String (jump, 4) + " against " + String (steadyJump, 4) + " before the switch, input sine "
                    + String (0.8f * 0.1f, 4), jump <= jmax (steadyJump, 0.8f * 0.1f) * 1.05f);
        check ("  ... the same output as the switch without reset() (max difference)", diff, 0.0f, 0.0f);
        check ("  ... 60 ms later the output is the input, delayed by the latency (max error)", dryErr, 0.0f, 1.0e-6f);
        check ("  ... the Auto Gain amount is kept (dB)", withReset->autoGainDb.load() - agBefore, 0.0f, 0.2f);
        check1 ("  ... (the Auto Gain amount was not 0 dB: " + String (agBefore, 2) + " dB)", agBefore > 0.5f);
    }
    // The same reset() (Bypass on, its fade not finished) also comes while the audio is stopped: JUCE's Audio Unit
    // wrapper sends it whenever the host switches the bypass property on, and a host may switch Bypass on between
    // two renders and reset before the next one. The next block tells the two apart. If it comes less than half a
    // second more than one block (of the size given to prepareToPlay) after the last block, the audio has carried
    // on: nothing is cleared, the output is that of the same switch without reset(). If it comes later, the audio
    // had stopped: everything is cleared before that block, silence gives silence, and then the output is that of
    // a new instance with Bypass on. If no block has been processed since an earlier reset(), there is nothing to
    // keep: the reset() is carried out at once, whenever the next block comes.
    {
        struct Case { const char* name; int blk; uint32 resetAfterMs, nextBlockAfterMs; bool cleared; bool hostResetFirst = false; };
        const Case cases[] = {
            { "audio stopped, Bypass on + reset() at once, next render 2 s later", 512, 0, 2000, true },
            { "audio stopped for 60 s, Bypass on + reset() just before the next render", 512, 60000, 60000, true },
            { "Bypass on + reset(), next block 0.6 s after the last (blocks of 512)", 512, 0, 600, true },
            { "Bypass on + reset(), next block 0.4 s after the last (blocks of 512): a late block", 512, 0, 400, false },
            { "Bypass on + reset(), blocks of 32768 (0.74 s), next block 1.0 s after the last", 32768, 0, 1000, false },
            { "Bypass on + reset(), blocks of 32768 (0.74 s), next block 1.3 s after the last", 32768, 0, 1300, true },
            { "host reset() with Bypass off, then Bypass on + reset(), next block 0.1 s after the last", 512, 0, 100, true, true } };
        for (const auto& cs : cases)
        {
            const int blk = cs.blk;
            const uint32 blkMs = (uint32) std::ceil (1000.0 * blk / sr);
            auto make = [&] (bool bypassOn)
            {
                auto p = std::make_unique<HanamiAudioProcessor>();
                p->setPlayConfigDetails (2, 2, sr, blk);
                p->apvts.getParameter ("thresh")->setValueNotifyingHost (0.3f);
                p->apvts.getParameter ("autogain")->setValueNotifyingHost (1.0f);
                p->apvts.getParameter ("bypass")->setValueNotifyingHost (bypassOn ? 1.0f : 0.0f);
                p->setClockForTesting (fakeClock);
                p->prepareToPlay (sr, blk);
                return p;
            };
            // ref: a new instance with Bypass on (cleared), or a twin that gets the same switch without reset()
            auto used = make (false), ref = make (cs.cleared);
            const String name (cs.name);
            const int lat = used->getLatencySamples();
            AudioBuffer<float> a (2, blk), b (2, blk);
            MidiBuffer m;
            auto sine = [&] (AudioBuffer<float>& buf, int k, float amp, double w)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < blk; ++i)
                        buf.setSample (c, i, amp * (float) std::sin (w * ((double) k * blk + i)));
            };
            float diff = 0.0f;
            auto compare = [&]
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < blk; ++i)
                        diff = jmax (diff, std::abs (a.getSample (c, i) - b.getSample (c, i)));
            };
            const int nIn = (int) std::ceil (2.3 * sr / blk);   // long enough for Auto Gain to rise
            for (int k = 0; k < nIn; ++k)
            {
                fakeMs += blkMs;   // the blocks come in real time
                sine (a, k, 0.8f, 0.1);
                used->processBlock (a, m);
                if (! cs.cleared)
                {
                    sine (b, k, 0.8f, 0.1);
                    ref->processBlock (b, m);
                }
            }
            const float agBefore = used->autoGainDb.load();
            check1 (name + ": the earlier audio came out, Auto Gain had risen (" + String (agBefore, 1) + " dB)",
                    a.getMagnitude (0, blk) > 1.0e-4f && agBefore > 0.5f);
            fakeMs += cs.resetAfterMs;
            if (cs.hostResetFirst)
                used->reset();   // Bypass still off: carried out at once, nothing processed since
            used->apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
            used->reset();
            if (! cs.cleared)
                ref->apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
            fakeMs += cs.nextBlockAfterMs - cs.resetAfterMs;
            if (cs.cleared)
            {
                // (After the host's first reset() silence would come out as silence whatever the second one does:
                // there the audio goes in straight away, and the first 20 ms show whether the fade was skipped.)
                if (! cs.hostResetFirst)
                {
                    const int nSilent = (lat + (int) std::ceil (0.02 * sr)) / blk + 1;   // past the latency and the 20 ms fade
                    float peak = 0.0f;
                    for (int k = 0; k < nSilent; ++k)
                    {
                        a.clear();
                        b.clear();
                        used->processBlock (a, m);
                        ref->processBlock (b, m);   // the new instance gets the same silence
                        peak = jmax (peak, a.getMagnitude (0, blk));   // (start, length): both channels
                        fakeMs += blkMs;
                    }
                    check (name + ": silence in gives silence out (peak)", peak, 0.0f, 0.0f);
                    // (silence is below the loudness gate: an Auto Gain amount that was not cleared is still there)
                    check ("  ... the Auto Gain amount is that of the new instance (dB)", used->autoGainDb.load() - ref->autoGainDb.load(), 0.0f, 0.0f);
                }
                for (int k = 0; k < (int) std::ceil (0.5 * sr / blk); ++k)
                {
                    sine (a, k, 0.5f, 0.07);
                    sine (b, k, 0.5f, 0.07);
                    used->processBlock (a, m);
                    ref->processBlock (b, m);
                    compare();
                    fakeMs += blkMs;
                }
                if (cs.hostResetFirst)
                    check (name + ": cleared at once, from the first block the output of a new instance with Bypass on (max difference)", diff, 0.0f, 0.0f);
                else
                    check ("  ... then the output of a new instance with Bypass on (max difference)", diff, 0.0f, 0.0f);
            }
            else
            {
                for (int k = nIn; k < nIn + (int) std::ceil (0.1 * sr / blk) + 1; ++k)   // past the latency and the 20 ms fade
                {
                    sine (a, k, 0.8f, 0.1);
                    sine (b, k, 0.8f, 0.1);
                    used->processBlock (a, m);
                    ref->processBlock (b, m);
                    compare();
                    fakeMs += blkMs;
                }
                check (name + ": nothing cleared, the output of the switch without reset() (max difference)", diff, 0.0f, 0.0f);
                check ("  ... and its Auto Gain amount (dB)", used->autoGainDb.load() - ref->autoGainDb.load(), 0.0f, 0.0f);
            }
        }
    }

    auto proc = std::make_unique<HanamiAudioProcessor>();
    proc->setClockForTesting (fakeClock);
    proc->setPlayConfigDetails (2, 2, sr, block);
    proc->prepareToPlay (sr, block);
    say ("latency: " + String (proc->getLatencySamples()) + " samples");

    std::unique_ptr<AudioProcessorEditor> ed (proc->createEditorIfNeeded());
    check ("a new window opens at 920 x 596", (float) (ed->getWidth() * 1000 + ed->getHeight()), 920596.0f, 0.0f);
    auto* hed = dynamic_cast<HanamiAudioProcessorEditor*> (ed.get());
    hed->useManualClockForTesting();

    // simulated clock: one editor tick per 1/60 s of audio
    double simMs = 1000.0;
    auto ticks = [&] (int n)
    {
        for (int k = 0; k < n; ++k)
        {
            simMs += 1000.0 / 60.0;
            hed->tick (simMs);
        }
    };
    auto runAudio = [&] (double seconds)
    {
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int total = jmin (len, (int) (seconds * sr));
        double audioMs = simMs;
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = jmin (block, total - pos);
            buf.setSize (2, n, false, false, true);
            for (int c = 0; c < 2; ++c)
                buf.copyFrom (c, 0, signal, c, pos, n);
            proc->processBlock (buf, midi);
            audioMs += n * 1000.0 / sr;
            while (simMs + 1000.0 / 60.0 <= audioMs)
                ticks (1);
        }
    };
    auto settle = [] { MessageManager::getInstance()->runDispatchLoopUntil (60); };   // only to let a menu window close
    // a click on a toggle button, delivered synchronously (triggerClick() would go through the message queue)
    auto press = [] (Button& b) { b.setToggleState (! b.getToggleState(), sendNotificationSync); };
    auto setP = [&] (const String& id, float v)
    {
        auto* p = proc->apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    };
    auto get = [&] (const String& id) { auto* p = proc->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };
    auto text = [&] (const String& id) { return proc->apvts.getParameter (id)->getCurrentValueAsText(); };
    auto sameColour = [] (Colour a, Colour b)
    {
        return std::abs ((int) a.getRed() - (int) b.getRed()) <= 1 && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= 1
            && std::abs ((int) a.getBlue() - (int) b.getBlue()) <= 1;
    };
    auto drawnIn = [&] (Component& c, hanami::ThemeId id)
    {
        const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
        return sameColour (img.getPixelAt (6, 50), hanami::paletteFor (id).bar)                  // header
            && sameColour (img.getPixelAt (4, c.getHeight() / 2), hanami::paletteFor (id).bg);   // body margin
    };
    auto src = Desktop::getInstance().getMainMouseSource();
    auto mouse = [&] (Component& c, Point<float> pos, Point<float> down, bool dragged, ModifierKeys mods = {},
                      Time when = Time::getCurrentTime())
    {
        return MouseEvent (src, pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                           MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                           &c, &c, when, down, when, 1, dragged);
    };
    // turn a knob the way the mouse does (press, drag up, release): one parameter gesture
    auto dragKnob = [&] (HanamiKnob& k, float pixelsUp)
    {
        auto& sl = k.getSlider();
        const auto c = sl.getLocalBounds().getCentre().toFloat();
        sl.mouseDown (mouse (sl, c, c, false));
        sl.mouseDrag (mouse (sl, c + Point<float> (0.0f, -pixelsUp), c, true));
        sl.mouseUp (mouse (sl, c + Point<float> (0.0f, -pixelsUp), c, true));
    };
    auto typeInto = [&] (HanamiKnob& k, const String& typed)
    {
        auto& box = k.getValueLabel();
        box.showEditor();
        if (auto* te = box.getCurrentTextEditor())
            te->setText (typed, false);
        box.hideEditor (false);   // what Enter or clicking elsewhere does
    };
    auto glyphWidth = [] (const Font& f, const String& s) { return GlyphArrangement::getStringWidth (f, s); };

    // a compressing setting, then pictures
    setP ("thresh", -30.0f);
    setP ("ratio", 2.0f);    // 4:1
    setP ("attack", 5.0f);
    setP ("release", 120.0f);
    runAudio (6.0);
    savePng (*ed, File (prefix + "_sakura.png"));

    say ("interaction tests:");
    check1 ("Sakura when nothing is saved", hanami::currentTheme() == hanami::ThemeId::Sakura && drawnIn (*ed, hanami::ThemeId::Sakura));
    check1 ("gain reduction shows on the GR meter", hed->getMeters().getGr() > 0.5f);

    // the Knee, Mix and Harmonics knobs drive their parameters
    hed->getKneeKnob().getSlider().setValue (12.0, sendNotificationSync);
    hed->getMixKnob().getSlider().setValue (40.0, sendNotificationSync);
    hed->getHarmKnob().getSlider().setValue (150.0, sendNotificationSync);
    check ("Knee knob -> parameter", get ("knee"), 12.0f, 0.05f);
    check ("Mix knob -> parameter", get ("mix"), 40.0f, 0.05f);
    check ("Harmonics knob -> parameter", get ("harm"), 150.0f, 0.05f);
    hed->getKneeKnob().getSlider().setValue (6.0, sendNotificationSync);
    hed->getMixKnob().getSlider().setValue (100.0, sendNotificationSync);
    hed->getHarmKnob().getSlider().setValue (100.0, sendNotificationSync);
    {
        int knobs = 0;
        for (auto* ch : ed->getChildren())
            knobs += dynamic_cast<HanamiKnob*> (ch) != nullptr ? 1 : 0;
        check ("seven knobs (Threshold, Knee, Attack, Release, Harmonics, Mix, Gain)", (float) knobs, 7.0f, 0.0f);
    }

    // ratio buttons
    for (int i : { 0, 3, 1, 2 })
    {
        hed->getRatioButton (i).onClick();
        check ("ratio button " + hanami::ratioNames()[i], get ("ratio"), (float) i, 0.0f);
        bool only = true;
        for (int k = 0; k < hanami::kNumRatios; ++k)
            only = only && hed->getRatioButton (k).getToggleState() == (k == i);
        check1 ("  only that button lit", only);
    }
    // a ratio change from automation shows on the buttons
    setP ("ratio", 3.0f);
    ticks (1);
    check1 ("automation 8:1 lights the 8:1 button", hed->getRatioButton (3).getToggleState() && ! hed->getRatioButton (2).getToggleState());
    setP ("ratio", 2.0f);
    ticks (1);

    // ---------------------------------------------------------------- threshold line
    say ("threshold line:");
    {
        auto& gv = hed->getGraph();
        const Point<float> a { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) };
        const Point<float> b { gv.testPlot().getCentreX(), gv.testYForDb (-42.0f) };
        gv.mouseDown (mouse (gv, a, a, false));
        for (int s = 1; s <= 8; ++s)
            gv.mouseDrag (mouse (gv, a + (b - a) * ((float) s / 8.0f), a, true));
        gv.mouseUp (mouse (gv, b, a, true));
        check ("threshold drag -30 -> -42 dB", get ("thresh"), -42.0f, 0.7f);
        proc->undo();   // straight away: no message loop in between
        check ("Undo right after the drag brings back -30 dB", get ("thresh"), -30.0f, 0.05f);
        proc->redo();
        check ("Redo brings back the dragged value", get ("thresh"), -42.0f, 0.7f);
        proc->undo();

        // grabbed a few pixels off the line: it must not jump to the pointer
        const float pxPerDb = gv.testPlot().getHeight() / 86.0f;
        const Point<float> off { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) + 6.0f };
        gv.mouseDown (mouse (gv, off, off, false));
        gv.mouseDrag (mouse (gv, off + Point<float> (0.0f, 1.0f), off, true));
        gv.mouseUp (mouse (gv, off + Point<float> (0.0f, 1.0f), off, true));
        check ("grabbed 6 px below the line and moved 1 px: moves by 1 px worth, no jump (dB)", get ("thresh"), -30.0f - 1.0f / pxPerDb, 0.06f);
        setP ("thresh", -30.0f);
        const Point<float> on { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) };
        gv.mouseDown (mouse (gv, on, on, false, ModifierKeys::shiftModifier));
        gv.mouseDrag (mouse (gv, on + Point<float> (0.0f, 20.0f), on, true, ModifierKeys::shiftModifier));
        gv.mouseUp (mouse (gv, on + Point<float> (0.0f, 20.0f), on, true, ModifierKeys::shiftModifier));
        check ("Shift + drag 20 px moves a tenth as far (dB)", get ("thresh"), -30.0f - 2.0f / pxPerDb, 0.06f);
        const Point<float> now { gv.testPlot().getCentreX(), gv.testYForDb (get ("thresh")) };
        gv.mouseDoubleClick (mouse (gv, now, now, false));
        check ("double click on the line -> default -18 dB", get ("thresh"), -18.0f, 0.01f);
        setP ("thresh", -30.0f);
    }

    // the threshold readout stays inside the graph at both ends of the range (and so does the GR readout)
    for (float t : { 6.0f, -80.0f })
    {
        setP ("thresh", t);
        auto& gv = hed->getGraph();
        (void) gv.createComponentSnapshot (gv.getLocalBounds(), true, 1.0f);   // paints it
        check1 ("threshold readout inside the graph at " + String (t, 0) + " dB", gv.testPlot().contains (gv.testThreshBox()));
    }
    setP ("thresh", -30.0f);

    // ---------------------------------------------------------------- Undo / Redo
    say ("Undo / Redo:");
    {
        // Every way of changing a setting is one step, and Undo works immediately after it. A different
        // control (Harmonics, typed) is moved first each time: one Undo must then take back the later move
        // only. (Starting from a state that is already in the history would pass whether or not the move
        // itself was recorded.)
        auto oneStep = [&] (const String& what, const String& id, const std::function<void()>& move)
        {
            typeInto (hed->getHarmKnob(), "130");
            const float before = get (id);
            const int steps = proc->getHistorySizeForTesting();
            move();
            const float after = get (id);
            check1 (what + " changes the value (" + String (before, 2) + " -> " + String (after, 2) + ")", std::abs (after - before) > 1.0e-3f);
            check (what + " adds one undo step", (float) (proc->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            proc->undo();
            check ("  Undo takes back that move", get (id), before, 0.001f);
            check ("  ... and not the move before it (Harmonics still 130 %)", get ("harm"), 130.0f, 0.001f);
            proc->redo();
            check ("  Redo brings it back", get (id), after, 0.001f);
            proc->undo();
            proc->undo();
            check ("  second Undo: Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);
        };
        oneStep ("Threshold knob dragged with the mouse", "thresh", [&] { dragKnob (hed->getThreshKnob(), 30.0f); });
        oneStep ("ratio button 1.5:1", "ratio", [&] { hed->getRatioButton (0).onClick(); });
        oneStep ("Auto Gain button", "autogain", [&] { press (hed->getAutoGainButton()); });
        oneStep ("typing 17.5 into the Knee box", "knee", [&] { typeInto (hed->getKneeKnob(), "17.5"); });
        // mouse wheel: there is no mouse-down, the step comes from the parameter gesture. JUCE's slider ignores a
        // wheel event that carries the same time as the one before it (it takes it for a duplicate), and the wall
        // clock can read the same millisecond for many events in a row here: each notch gets a time of its own.
        int64 wheelEventMs = 1000;
        auto wheelMix = [&]
        {
            auto& sl = hed->getMixKnob().getSlider();
            const auto c = sl.getLocalBounds().getCentre().toFloat();
            MouseWheelDetails wheel;
            wheel.deltaX = 0.0f;
            wheel.deltaY = -0.5f;
            wheel.isReversed = false;
            wheel.isSmooth = false;
            wheel.isInertial = false;
            wheelEventMs += 10;
            sl.mouseWheelMove (mouse (sl, c, c, false, {}, Time (wheelEventMs)), wheel);
        };
        oneStep ("mouse wheel on the Mix knob", "mix", wheelMix);
        oneStep ("threshold line dragged in the graph", "thresh", [&]
        {
            auto& gv = hed->getGraph();
            const Point<float> a { gv.testPlot().getCentreX(), gv.testYForDb (get ("thresh")) };
            const Point<float> b = a + Point<float> (0.0f, 30.0f);
            gv.mouseDown (mouse (gv, a, a, false));
            gv.mouseDrag (mouse (gv, b, a, true));
            gv.mouseUp (mouse (gv, b, a, true));
        });

        // Moves of one control less than 0.4 s apart are one step, 0.4 s or more apart they are two. The time
        // runs from the end of one move to the start of the next, on the processor's clock (fakeMs here).
        fakeMs += 1000;
        {
            typeInto (hed->getHarmKnob(), "130");
            int steps = proc->getHistorySizeForTesting();
            hed->getRatioButton (1).onClick();
            fakeMs += 399;
            hed->getRatioButton (3).onClick();
            check ("two ratio buttons 0.399 s apart add one undo step", (float) (proc->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            proc->undo();
            check ("  one Undo: back to 4:1, Harmonics still 130 %", get ("ratio") * 1000.0f + get ("harm"), 2130.0f, 0.001f);
            proc->undo();
            check ("  Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);

            fakeMs += 1000;
            typeInto (hed->getHarmKnob(), "130");
            steps = proc->getHistorySizeForTesting();
            hed->getRatioButton (1).onClick();
            fakeMs += 400;
            hed->getRatioButton (3).onClick();
            check ("two ratio buttons 0.4 s apart add two undo steps", (float) (proc->getHistorySizeForTesting() - steps), 2.0f, 0.0f);
            proc->undo();
            check ("  first Undo: back to the first button (2:1), Harmonics still 130 %", get ("ratio") * 1000.0f + get ("harm"), 1130.0f, 0.001f);
            proc->undo();
            check ("  second Undo: back to 4:1", get ("ratio"), 2.0f, 0.001f);
            proc->undo();
            check ("  Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);

            // a run of mouse-wheel notches on one knob, 0.1 s apart, then one more after a pause
            fakeMs += 1000;
            typeInto (hed->getHarmKnob(), "130");
            steps = proc->getHistorySizeForTesting();
            const float mix0 = get ("mix");
            for (int k = 0; k < 4; ++k)
            {
                wheelMix();
                fakeMs += 100;
            }
            const float mix4 = get ("mix");
            check1 ("four wheel notches move Mix (" + String (mix0, 1) + " -> " + String (mix4, 1) + ")", std::abs (mix4 - mix0) > 1.0e-3f);
            check ("four wheel notches 0.1 s apart add one undo step", (float) (proc->getHistorySizeForTesting() - steps), 1.0f, 0.0f);
            fakeMs += 300;   // 0.4 s since the last notch
            wheelMix();
            check ("a notch 0.4 s later adds a second step", (float) (proc->getHistorySizeForTesting() - steps), 2.0f, 0.0f);
            proc->undo();
            check ("  first Undo: Mix as after the four notches", get ("mix"), mix4, 0.001f);
            proc->undo();
            check ("  second Undo: Mix as before them, Harmonics still 130 %", get ("mix") * 1000.0f + get ("harm"), mix0 * 1000.0f + 130.0f, 0.01f);
            proc->undo();
            check ("  Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);
            fakeMs += 1000;
        }

        // several steps, then all the way back and forward again
        hed->getRatioButton (3).onClick();
        dragKnob (hed->getKneeKnob(), 25.0f);
        const float knee1 = get ("knee");
        typeInto (hed->getHarmKnob(), "150");
        ticks (1);
        check1 ("Undo button enabled after changes, Redo not", hed->getUndoButton().isEnabled() && ! hed->getRedoButton().isEnabled());
        hed->getUndoButton().onClick();
        check ("Undo button: Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);
        check ("  ... Knee still changed", get ("knee"), knee1, 0.001f);
        hed->getUndoButton().onClick();
        check ("Undo button: Knee back", get ("knee"), 6.0f, 0.001f);
        hed->getUndoButton().onClick();
        check ("Undo button: ratio back to 4:1", get ("ratio"), 2.0f, 0.0f);
        ticks (1);
        check1 ("Redo button enabled after undoing", hed->getRedoButton().isEnabled());
        hed->getRedoButton().onClick();
        hed->getRedoButton().onClick();
        hed->getRedoButton().onClick();
        check ("Redo x3: ratio 8:1", get ("ratio"), 3.0f, 0.0f);
        check ("Redo x3: Knee", get ("knee"), knee1, 0.001f);
        check ("Redo x3: Harmonics 150 %", get ("harm"), 150.0f, 0.001f);
        // a new change after an Undo drops the Redo steps
        hed->getUndoButton().onClick();
        hed->getRatioButton (1).onClick();
        ticks (1);
        check1 ("a new change after Undo: nothing left to redo", ! hed->getRedoButton().isEnabled());
        proc->redo();
        check ("  ... and Redo leaves it alone", get ("ratio"), 1.0f, 0.0f);
        while (proc->canUndo())
            proc->undo();
        check ("undone to the start: ratio / knee / harmonics", get ("ratio") * 10000.0f + get ("knee") * 100.0f + get ("harm") / 100.0f,
               2.0f * 10000.0f + 600.0f + 1.0f, 0.01f);

        // automation (the host moving parameters, no control touched) adds nothing to the history
        const int before = proc->getHistorySizeForTesting();
        for (int k = 0; k < 300; ++k)
        {
            setP ("thresh", -20.0f - (float) (k % 7));
            setP ("gain", (float) (k % 5));
        }
        check ("600 automation moves on two parameters add no undo steps", (float) (proc->getHistorySizeForTesting() - before), 0.0f, 0.0f);
        setP ("thresh", -30.0f);
        setP ("gain", 0.0f);

        // Bypass is not a setting: Undo leaves it alone
        setP ("bypass", 1.0f);
        dragKnob (hed->getKneeKnob(), 25.0f);
        proc->undo();
        check ("Undo with Bypass on: Knee back, Bypass still on", get ("knee") + get ("bypass"), 7.0f, 0.001f);
        setP ("bypass", 0.0f);
    }

    // ---------------------------------------------------------------- Bypass button
    say ("Bypass / Listen / A-B:");
    {
        runAudio (2.0);
        // a point just inside the top of the GR meter bar: the gain-reduction colour, fainter while bypassed
        auto& mv = hed->getMeters();
        auto grPixel = [&] { return mv.createComponentSnapshot (mv.getLocalBounds(), true, 1.0f).getPixelAt (mv.getWidth() / 2, 36); };
        check1 ("GR meter bar is drawn in the gain-reduction colour", mv.getGr() > 3.0f && sameColour (grPixel(), hanami::pal().gr));
        press (hed->getBypassButton());
        check ("Bypass button switches the parameter on", get ("bypass"), 1.0f, 0.0f);
        ticks (1);
        check1 ("bypassed: the GR meter bar is drawn fainter", mv.getGr() > 3.0f && ! sameColour (grPixel(), hanami::pal().gr));
        check1 ("bypassed: the button is lit", hed->getBypassButton().getToggleState());
        savePng (*ed, File (prefix + "_sakura_bypass.png"));
        press (hed->getBypassButton());
        check ("... and off", get ("bypass"), 0.0f, 0.0f);
        setP ("bypass", 1.0f);   // the host's own bypass button
        check1 ("host bypass lights the button", hed->getBypassButton().getToggleState());
        setP ("bypass", 0.0f);
        check1 ("  ... and unlights it", ! hed->getBypassButton().getToggleState());
        ticks (1);

        // Listen
        for (int i : { 1, 2, 0 })
        {
            hed->getListenButton (i).onClick();
            check ("Listen button " + hanami::listenNames()[i], get ("listen"), (float) i, 0.0f);
            bool only = true;
            for (int k = 0; k < 3; ++k)
                only = only && hed->getListenButton (k).getToggleState() == (k == i);
            check1 ("  only that button lit", only);
        }
        check1 ("Listen changes are not undo steps", ! proc->canUndo());

        // A / B
        setP ("thresh", -30.0f);
        setP ("knee", 6.0f);
        check ("starts on A", (float) proc->getActiveSlot(), 0.0f, 0.0f);
        hed->getSlotButton (1).onClick();
        check ("B selected", (float) proc->getActiveSlot(), 1.0f, 0.0f);
        check ("B starts as a copy: Threshold unchanged", get ("thresh"), -30.0f, 0.001f);
        check1 ("B button lit, A not", hed->getSlotButton (1).getToggleState() && ! hed->getSlotButton (0).getToggleState());
        checkText ("copy button names the other slot", hed->getCopyButton().getButtonText(), "Copy to A");
        setP ("thresh", -12.0f);
        setP ("knee", 18.0f);
        setP ("bypass", 1.0f);
        hed->getListenButton (1).onClick();
        hed->getSlotButton (0).onClick();
        check ("back on A: Threshold -30", get ("thresh"), -30.0f, 0.001f);
        check ("back on A: Knee 6", get ("knee"), 6.0f, 0.001f);
        check ("A / B leaves Bypass and Listen alone", get ("bypass") * 10.0f + get ("listen"), 11.0f, 0.0f);
        hed->getSlotButton (1).onClick();
        check ("on B again: Threshold -12", get ("thresh"), -12.0f, 0.001f);
        check ("on B again: Knee 18", get ("knee"), 18.0f, 0.001f);
        proc->undo();
        check ("one Undo takes the switch back: on A, Threshold -30", (float) proc->getActiveSlot() * 1000.0f + get ("thresh"), -30.0f, 0.001f);
        proc->redo();
        check ("Redo: on B, Threshold -12", (float) proc->getActiveSlot() * 1000.0f + get ("thresh"), 988.0f, 0.001f);
        setP ("bypass", 0.0f);
        hed->getListenButton (0).onClick();

        // copy B to A
        hed->getCopyButton().onClick();
        hed->getSlotButton (0).onClick();
        check ("after Copy to A, A holds B's Threshold", get ("thresh"), -12.0f, 0.001f);
        check ("  ... and Knee", get ("knee"), 18.0f, 0.001f);
        setP ("thresh", -24.0f);   // A = -24 / 18, B = -12 / 18
        hed->getSlotButton (1).onClick();
        setP ("harm", 150.0f);
        ticks (1);

        // the slots are part of the plug-in state
        MemoryBlock mb;
        proc->getStateInformation (mb);
        auto proc2 = std::make_unique<HanamiAudioProcessor>();
        proc2->setStateInformation (mb.getData(), (int) mb.getSize());
        auto get2 = [&] (const char* id) { auto* p = proc2->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };
        check ("state: opens on B", (float) proc2->getActiveSlot(), 1.0f, 0.0f);
        check ("state: B's settings (Threshold -12, Harmonics 150)", get2 ("thresh") * 1000.0f + get2 ("harm"), -12000.0f + 150.0f, 0.01f);
        check1 ("state: a loaded project has no undo history", ! proc2->canUndo() && ! proc2->canRedo());
        proc2->setActiveSlot (0);
        check ("state: A comes back with its own settings (Threshold -24, Harmonics 100)", get2 ("thresh") * 1000.0f + get2 ("harm"), -24000.0f + 100.0f, 0.01f);

        // a 1.1.1 state has no slots: the settings load, A is selected, B starts as a copy
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        check1 ("the state has a Compare element", xml != nullptr && xml->getChildByName ("Compare") != nullptr);
        if (xml != nullptr)
            xml->removeChildElement (xml->getChildByName ("Compare"), true);
        MemoryBlock plain;
        if (xml != nullptr)
            AudioProcessor::copyXmlToBinary (*xml, plain);
        proc2->setStateInformation (plain.getData(), (int) plain.getSize());
        check ("state without slots: settings load, A selected", (float) proc2->getActiveSlot() * 1.0e6f + get2 ("thresh"), -12.0f, 0.001f);
        proc2->setActiveSlot (1);
        check ("  ... B starts as a copy", get2 ("thresh"), -12.0f, 0.001f);

        hed->getSlotButton (0).onClick();
        setP ("harm", 100.0f);
        setP ("thresh", -30.0f);
        setP ("knee", 6.0f);
    }

    // auto gain
    press (hed->getAutoGainButton());
    runAudio (4.0);
    savePng (*ed, File (prefix + "_sakura_autogain.png"));
    press (hed->getAutoGainButton());
    check ("Auto Gain off again", get ("autogain"), 0.0f, 0.0f);
    checkText ("auto gain of -0.01 dB is written without a minus sign", signedDbText (-0.01f), "+0.0 dB");
    checkText ("  -0.06 dB still shows its sign", signedDbText (-0.06f), "-0.1 dB");
    {
        proc->autoGainDb.store (-0.01f);
        ticks (1);
        checkText ("  the label under the Auto Gain button", hed->getAutoGainValue().getText(), "+0.0 dB");
        proc->autoGainDb.store (0.0f);
    }

    // ---------------------------------------------------------------- value boxes
    say ("value boxes:");
    {
        auto& box = hed->getThreshKnob().getValueLabel();
        box.showEditor();
        auto* te = box.getCurrentTextEditor();
        check1 ("value box opens an editor with a visible edge",
                te != nullptr && ! te->findColour (TextEditor::outlineColourId).isTransparent());
        // a parameter moving (automation) while a value is being typed must not close the box
        setP ("thresh", -25.0f);
        ticks (1);
        check1 ("the box stays open while the parameter moves", box.getCurrentTextEditor() != nullptr);
        box.hideEditor (true);
        checkText ("... and shows the current value once it is closed", box.getText(), "-25.0 dB");

        setP ("mix", 80.0f);
        typeInto (hed->getMixKnob(), "");
        check ("Mix 80 %: box emptied and left -> still 80 %", get ("mix"), 80.0f, 0.001f);
        checkText ("  the box shows the value again", hed->getMixKnob().getValueLabel().getText(), "80 %");
        typeInto (hed->getMixKnob(), "abc");
        check ("letters typed -> still 80 %", get ("mix"), 80.0f, 0.001f);
        typeInto (hed->getMixKnob(), "55");
        check ("55 typed -> 55 %", get ("mix"), 55.0f, 0.001f);
        setP ("mix", 100.0f);
        typeInto (hed->getThreshKnob(), "-6,5");
        check ("Threshold \"-6,5\" (decimal comma) -> -6.5 dB", get ("thresh"), -6.5f, 0.001f);
        typeInto (hed->getThreshKnob(), String (CharPointer_UTF8 ("\xe2\x88\x92" "18")));
        check ("Threshold with a typographic minus -> -18 dB", get ("thresh"), -18.0f, 0.001f);
        typeInto (hed->getThreshKnob(), "-200");
        check ("Threshold -200 -> the lowest value, -80 dB", get ("thresh"), -80.0f, 0.001f);
        setP ("thresh", -30.0f);

        setP ("attack", 0.15f);
        checkText ("Attack 0.15 ms is shown with its hundredths", text ("attack"), "0.15 ms");
        setP ("attack", 25.0f);
        checkText ("Attack 25 ms", text ("attack"), "25.0 ms");
        setP ("mix", 99.5f);
        setP ("release", 1.5f);
        checkText ("Mix 99.5 %", text ("mix"), "99.5 %");
        checkText ("Release 1.5 ms", text ("release"), "1.5 ms");
        setP ("attack", 5.0f);
        setP ("mix", 100.0f);
        setP ("release", 120.0f);
    }

    // ---------------------------------------------------------------- tooltips, menu
    say ("tooltips / menu:");
    {
        int tipWindows = 0;
        for (auto* c : ed->getChildren())
            tipWindows += dynamic_cast<TooltipWindow*> (c) != nullptr ? 1 : 0;
        check ("the editor has a tooltip window", (float) tipWindows, 1.0f, 0.0f);
        Array<Component*> withTips { &hed->getAutoGainButton(), &hed->getSlotButton (0), &hed->getSlotButton (1), &hed->getCopyButton(),
                                     &hed->getUndoButton(), &hed->getRedoButton(), &hed->getListenButton (0), &hed->getListenButton (1),
                                     &hed->getListenButton (2), &hed->getBypassButton(), &hed->getHarmKnob().getSlider() };
        // The text is read from each component's TooltipClient. TooltipWindow::getTipFor() is not used: it returns
        // an empty string whenever the process is not the foreground app (JUCE 9 WindowingHelpers), which is the
        // case for this test on the macOS CI runner.
        const auto tipOf = [] (Component& c)
        {
            auto* client = dynamic_cast<TooltipClient*> (&c);
            return client != nullptr ? client->getTooltip() : String();
        };
        int missing = 0;
        for (auto* c : withTips)
            missing += tipOf (*c).isEmpty() ? 1 : 0;
        check ("Auto Gain, compare-row buttons and the Harmonics knob have a tooltip (missing)", (float) missing, 0.0f, 0.0f);
        hed->getTooltipWindow().displayTip ({ ed->getScreenX() + 300, ed->getScreenY() + 60 }, tipOf (hed->getListenButton (1)));
        check1 ("a displayed tooltip is drawn in the theme's colours",
                sameColour (hed->getTooltipWindow().findColour (TooltipWindow::backgroundColourId), hanami::pal().popupBg));
        savePng (*ed, File (prefix + "_sakura_tooltip.png"));
        hed->getTooltipWindow().hideTip();

        // the gear menu is a window of its own: it must come up with the plug-in's colours, not JUCE's
        const int before = Desktop::getInstance().getNumComponents();
        hed->showSettingsMenu();
        int menus = 0, themed = 0;
        for (int i = before; i < Desktop::getInstance().getNumComponents(); ++i)
        {
            if (Desktop::getInstance().getComponent (i)->getName() != "menu")   // (the other new window is its shadow)
                continue;
            ++menus;
            themed += sameColour (Desktop::getInstance().getComponent (i)->findColour (PopupMenu::backgroundColourId), hanami::pal().popupBg) ? 1 : 0;
        }
        check1 ("gear menu opens in the theme's colours (" + String (themed) + " of " + String (menus) + " menu windows)", menus > 0 && themed == menus);
        PopupMenu::dismissAllActiveMenus();
        settle();
    }

    // ---------------------------------------------------------------- closing the window in the middle of a drag
    {
        GestureCounter line, knob;
        proc->apvts.getParameter ("thresh")->addListener (&line);
        proc->apvts.getParameter ("knee")->addListener (&knob);
        auto& gv = hed->getGraph();
        const Point<float> a { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) };
        gv.mouseDown (mouse (gv, a, a, false));
        auto& sl = hed->getKneeKnob().getSlider();
        const auto c = sl.getLocalBounds().getCentre().toFloat();
        sl.mouseDown (mouse (sl, c, c, false));
        sl.mouseDrag (mouse (sl, c + Point<float> (0.0f, -20.0f), c, true));
        closeEditor (*proc, ed);
        check ("window closed with the threshold line held: gesture ended (begun - ended)", (float) (line.begun - line.ended), 0.0f, 0.0f);
        check ("window closed with a knob held: gesture ended (begun - ended)", (float) (knob.begun - knob.ended), 0.0f, 0.0f);
        check1 ("  (both gestures had begun)", line.begun == 1 && knob.begun == 1);
        proc->apvts.getParameter ("thresh")->removeListener (&line);
        proc->apvts.getParameter ("knee")->removeListener (&knob);
        setP ("knee", 6.0f);
        setP ("thresh", -30.0f);
        ed.reset (proc->createEditorIfNeeded());
        hed = dynamic_cast<HanamiAudioProcessorEditor*> (ed.get());
        hed->useManualClockForTesting();
    }

    // a DAW that hands over audio in bursts (large buffer: 4 x 512 samples at once, then ~46 ms of nothing):
    // a steady, compressed tone must give steady meters and graph, not a display that drops between bursts
    {
        setP ("thresh", -30.0f);
        setP ("ratio", 2.0f);
        const int n = (int) (sr * 4.0);
        AudioBuffer<float> tone (2, n);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                tone.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * i / sr));
        std::vector<float> inSeen, grSeen, graphSeen;
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        int pos = 0, burst = 0;
        while (pos + 4 * block <= n)
        {
            for (int b = 0; b < 4; ++b, pos += block)
            {
                for (int c = 0; c < 2; ++c)
                    buf.copyFrom (c, 0, tone, c, pos, block);
                proc->processBlock (buf, midi);
            }
            for (int k = 0; k < 3; ++k)   // 46 ms = about three frames
            {
                ticks (1);
                if (burst >= 30)
                {
                    inSeen.push_back (hed->getMeters().testIn (0));
                    grSeen.push_back (hed->getMeters().testGr());
                    graphSeen.push_back (hed->getGraph().testLatestIn());
                }
            }
            ++burst;
        }
        auto range = [] (const std::vector<float>& v) { return *std::max_element (v.begin(), v.end()) - *std::min_element (v.begin(), v.end()); };
        auto span = [] (const std::vector<float>& v) { return String (*std::min_element (v.begin(), v.end()), 2) + " .. " + String (*std::max_element (v.begin(), v.end()), 2); };
        say ("    IN " + span (inSeen) + " | GR " + span (grSeen) + " | graph IN " + span (graphSeen));
        check ("bursty host: IN meter holds still (range dB)", range (inSeen), 0.0f, 0.2f);
        check ("bursty host: GR meter holds still (range dB)", range (grSeen), 0.0f, 0.2f);
        check ("bursty host: graph has no drop-outs (range dB)", range (graphSeen), 0.0f, 0.2f);
        const float held = hed->getMeters().testIn (0);
        ticks (60);   // a second without audio: now the meters do fall
        check1 ("the meters fall once the audio has stopped", hed->getMeters().testIn (0) < held - 10.0f);
    }

    // ---------------------------------------------------------------- sizes: nothing cut off, nothing overlapping
    say ("layout:");
    auto layoutChecks = [&] (const String& label)
    {
        // compare row: every button at least as wide as its text, in order, inside the window
        Array<Component*> row { &hed->getSlotButton (0), &hed->getSlotButton (1), &hed->getCopyButton(), &hed->getUndoButton(),
                                &hed->getRedoButton(), &hed->getListenLabel(), &hed->getListenButton (0), &hed->getListenButton (1),
                                &hed->getListenButton (2), &hed->getBypassButton() };
        int tooNarrow = 0, overlapping = 0;
        float smallestFont = 100.0f;
        for (int i = 0; i < row.size(); ++i)
        {
            if (auto* b = dynamic_cast<TextButton*> (row[i]))
            {
                const auto font = b->getLookAndFeel().getTextButtonFont (*b, b->getHeight());
                smallestFont = jmin (smallestFont, font.getHeight());
                for (const auto& t : b == &hed->getCopyButton() ? StringArray { "Copy to A", "Copy to B" } : StringArray { b->getButtonText() })
                    tooNarrow += glyphWidth (font, t) > (float) (b->getWidth() - 8) ? 1 : 0;
            }
            else if (auto* l = dynamic_cast<Label*> (row[i]))
            {
                smallestFont = jmin (smallestFont, l->getFont().getHeight());
                tooNarrow += glyphWidth (l->getFont(), l->getText()) > (float) (l->getWidth() - 10) ? 1 : 0;
            }
            if (i > 0)
                overlapping += row[i]->getX() < row[i - 1]->getRight() ? 1 : 0;
        }
        overlapping += row.getLast()->getRight() > ed->getWidth() - 8 || row.getFirst()->getX() < 8 ? 1 : 0;
        check (label + ": compare-row buttons narrower than their text", (float) tooNarrow, 0.0f, 0.0f);
        check (label + ": compare-row buttons overlapping or outside the window", (float) overlapping, 0.0f, 0.0f);
        check1 (label + ": compare-row text at least 15 px (" + String (smallestFont, 1) + ")", smallestFont >= 15.0f);

        // knobs: the longest value and the name fit their boxes at the font in use; the group hangs together
        int cut = 0, loose = 0;
        float tightest = 1000.0f;
        const char* ids[] = { "thresh", "knee", "attack", "release", "harm", "mix", "gain" };
        for (int i = 0; i < 7; ++i)
        {
            auto& k = hed->getKnob (i);
            auto* p = proc->apvts.getParameter (ids[i]);
            auto& vl = k.getValueLabel();
            auto& nl = k.getNameLabel();
            float widest = 0.0f;
            for (float v : { 0.0f, 1.0f })
                widest = jmax (widest, glyphWidth (vl.getFont(), p->getText (v, 100)));
            if (String (ids[i]) == "gain")
                widest = jmax (widest, glyphWidth (vl.getFont(), "-12.0 dB"));
            const float room = (float) vl.getWidth() - 10.0f - widest;   // the label keeps 5 px each side
            tightest = jmin (tightest, room, (float) nl.getWidth() - 10.0f - glyphWidth (nl.getFont(), nl.getText()));
            cut += room < 0.0f || glyphWidth (nl.getFont(), nl.getText()) > (float) nl.getWidth() - 10.0f ? 1 : 0;
            cut += vl.getFont().getHeight() < 15.0f || nl.getFont().getHeight() < 15.0f ? 1 : 0;
            loose += k.getSlider().getY() - vl.getBottom() > 8 || nl.getY() - k.getSlider().getBottom() > 8 ? 1 : 0;
            loose += vl.getY() < 0 || nl.getBottom() > k.getHeight() ? 1 : 0;
        }
        check (label + ": knob values / names that do not fit (tightest spare room " + String (tightest, 1) + " px)", (float) cut, 0.0f, 0.0f);
        check (label + ": knobs whose value box or name sits more than 8 px away", (float) loose, 0.0f, 0.0f);
    };
    ed->setSize (HanamiAudioProcessorEditor::kMinWidth, HanamiAudioProcessorEditor::kMinHeight);
    check ("smallest window", (float) (ed->getWidth() * 10000 + ed->getHeight()),
           (float) (HanamiAudioProcessorEditor::kMinWidth * 10000 + HanamiAudioProcessorEditor::kMinHeight), 0.0f);
    layoutChecks ("smallest window");
    savePng (*ed, File (prefix + "_sakura_min.png"));
    ed->setSize (1400, 896);
    layoutChecks ("1400 x 896");
    check1 ("1400 x 896: knob text grows with the window (" + String (hed->getKnob (0).getNameLabel().getFont().getHeight(), 1) + " px)",
            hed->getKnob (0).getNameLabel().getFont().getHeight() > 18.0f);
    savePng (*ed, File (prefix + "_sakura_large.png"));
    ed->setSize (HanamiAudioProcessorEditor::kMaxWidth, HanamiAudioProcessorEditor::kMaxHeight);
    layoutChecks ("largest window");
    ed->setSize (920, 596);

    // a host preset loaded while the window is open must not leave the saved size out of step with the window
    {
        ed->setSize (1200, 800);
        MemoryBlock mb;
        proc->getStateInformation (mb);
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        check ("the window size is in the state", (float) (xml->getIntAttribute ("uiW") * 10000 + xml->getIntAttribute ("uiH")), 12000800.0f, 0.0f);
        xml->setAttribute ("uiW", 900);
        xml->setAttribute ("uiH", 600);
        MemoryBlock other;
        AudioProcessor::copyXmlToBinary (*xml, other);
        proc->setStateInformation (other.getData(), (int) other.getSize());
        MemoryBlock again;
        proc->getStateInformation (again);
        auto x2 = AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize());
        check ("state loaded with the window open: the size saved next is the window's",
               (float) (x2->getIntAttribute ("uiW") * 10000 + x2->getIntAttribute ("uiH")), (float) (ed->getWidth() * 10000 + ed->getHeight()), 0.0f);
        // with no window open the size comes from the state, and a 1.1.1 size below the new minimum is raised
        auto closed = std::make_unique<HanamiAudioProcessor>();
        xml->setAttribute ("uiW", 820);
        xml->setAttribute ("uiH", 520);
        MemoryBlock old;
        AudioProcessor::copyXmlToBinary (*xml, old);
        closed->setStateInformation (old.getData(), (int) old.getSize());
        std::unique_ptr<AudioProcessorEditor> e2 (closed->createEditorIfNeeded());
        check ("a project saved at 820 x 520 (the 1.1.1 minimum) opens at the new minimum", (float) (e2->getWidth() * 10000 + e2->getHeight()),
               (float) (HanamiAudioProcessorEditor::kMinWidth * 10000 + HanamiAudioProcessorEditor::kMinHeight), 0.0f);
        xml->setAttribute ("uiW", 1300);
        xml->setAttribute ("uiH", 850);
        MemoryBlock big;
        AudioProcessor::copyXmlToBinary (*xml, big);
        closeEditor (*closed, e2);
        closed->setStateInformation (big.getData(), (int) big.getSize());
        e2.reset (closed->createEditorIfNeeded());
        check ("window size round trip (1300 x 850)", (float) (e2->getWidth() * 10000 + e2->getHeight()), 13000850.0f, 0.0f);
        closeEditor (*closed, e2);
        ed->setSize (920, 596);
    }

    // the picture of the new controls: B selected, Harmonics at 150 %, Listen on Delta
    {
        hed->getSlotButton (1).onClick();
        setP ("harm", 150.0f);
        hed->getListenButton (1).onClick();
        runAudio (6.0);
        savePng (*ed, File (prefix + "_sakura_compare.png"));
        hed->getListenButton (0).onClick();
        setP ("harm", 100.0f);
        hed->getSlotButton (0).onClick();
    }

    // theme: Dark from the gear menu, saved, restored on reopen, back to Sakura
    say ("theme:");
    {
        const auto m = hed->createSettingsMenu();
        String s;
        for (PopupMenu::MenuItemIterator it (m); it.next();)
            s << (it.getItem().isSectionHeader ? "#" : "") << it.getItem().text << (it.getItem().isTicked ? "*" : "") << "|";
        say ("    menu: " + s);
        check1 ("menu Theme / Sakura (ticked) / Dark", s == "#Theme|Sakura*|Dark|");
    }
    hed->settingsMenuChosen (2);
    check1 ("Dark applied", drawnIn (*ed, hanami::ThemeId::Dark));
    check1 ("Dark saved", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Dark);
    runAudio (6.0);
    savePng (*ed, File (prefix + "_dark.png"));
    hed->getSlotButton (1).onClick();
    setP ("harm", 150.0f);
    hed->getListenButton (2).onClick();
    setP ("bypass", 1.0f);
    ticks (1);
    savePng (*ed, File (prefix + "_dark_compare.png"));
    setP ("bypass", 0.0f);
    hed->getListenButton (0).onClick();
    setP ("harm", 100.0f);
    hed->getSlotButton (0).onClick();

    closeEditor (*proc, ed);
    ed.reset (proc->createEditorIfNeeded());
    ed->setSize (920, 596);
    hed = dynamic_cast<HanamiAudioProcessorEditor*> (ed.get());
    hed->useManualClockForTesting();
    check1 ("reopened window comes up Dark", hanami::currentTheme() == hanami::ThemeId::Dark && drawnIn (*ed, hanami::ThemeId::Dark));
    hed->settingsMenuChosen (1);
    check1 ("back to Sakura", drawnIn (*ed, hanami::ThemeId::Sakura));
    check1 ("Sakura saved", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Sakura);
    // a theme picked in another copy of the plug-in that does not share this one's memory (VST3 and AU in one
    // host) only reaches this window through the settings file: write the file the way that copy would
    {
        const auto file = hanami::ThemeManager::getSettingsFile();
        file.replaceWithText (file.loadFileAsString().replace ("Sakura", "Dark"));
        check1 ("settings file now says Dark, the window is still Sakura",
                hanami::ThemeManager::loadSaved() == hanami::ThemeId::Dark && hanami::currentTheme() == hanami::ThemeId::Sakura);
        ticks (61);
        check1 ("within a second the open window follows the file", hanami::currentTheme() == hanami::ThemeId::Dark && drawnIn (*ed, hanami::ThemeId::Dark));
        hed->settingsMenuChosen (1);
    }
    testRoot.getChildFile ("Hanami.settings").replaceWithText ("not a settings file");
    check1 ("damaged settings file -> Sakura", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Sakura);

    // the plug-in state round trip keeps every parameter
    say ("state:");
    {
        setP ("thresh", -27.5f);
        setP ("ratio", 1.0f);
        setP ("attack", 0.3f);
        setP ("release", 333.0f);
        setP ("gain", -4.5f);
        setP ("knee", 13.7f);
        setP ("mix", 63.0f);
        setP ("harm", 137.0f);
        setP ("autogain", 1.0f);
        setP ("bypass", 1.0f);
        setP ("listen", 2.0f);
        MemoryBlock mb;
        proc->getStateInformation (mb);
        auto proc2 = std::make_unique<HanamiAudioProcessor>();
        proc2->setStateInformation (mb.getData(), (int) mb.getSize());
        int mism = 0, count = 0;
        for (auto* p : proc->getParameters())
        {
            auto* rp = dynamic_cast<RangedAudioParameter*> (p);
            if (rp->paramID == "listen")
                continue;
            ++count;
            if (std::abs (rp->getValue() - proc2->apvts.getParameter (rp->paramID)->getValue()) > 1.0e-6f)
                ++mism;
        }
        check ("state round trip covers ten parameters (all but Listen)", (float) count, 10.0f, 0.0f);
        check ("state round trip mismatches (Auto Gain and Bypass on)", (float) mism, 0.0f, 0.0f);
        auto get2 = [&] (const char* id) { auto* p = proc2->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };
        check ("  Auto Gain and Bypass came back on", get2 ("autogain") + get2 ("bypass"), 2.0f, 0.0f);
        check ("Listen is not saved: opens Off", get2 ("listen"), 0.0f, 0.0f);
        // loading into an instance that is listening to the harmonics switches that off too
        proc->setStateInformation (mb.getData(), (int) mb.getSize());
        check ("loading a state switches Listen off", get ("listen"), 0.0f, 0.0f);

        // a 1.0 state (no Knee, no Mix, no Harmonics) loads them at their defaults, whatever the instance had before
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        int removed = 0;
        if (xml != nullptr)
            if (auto* st = xml->getChildByName (proc->apvts.state.getType()))
                for (auto* id : { "knee", "mix", "harm", "listen" })
                    for (auto* e = st->getFirstChildElement(); e != nullptr; e = e->getNextElement())
                        if (e->getStringAttribute ("id") == id)
                        {
                            st->removeChildElement (e, true);
                            ++removed;
                            break;
                        }
        check ("1.0 state built (Knee, Mix, Harmonics, Listen removed)", (float) removed, 4.0f, 0.0f);
        MemoryBlock old;
        if (xml != nullptr)
            AudioProcessor::copyXmlToBinary (*xml, old);
        proc2->setStateInformation (old.getData(), (int) old.getSize());   // proc2 still has Knee 13.7, Mix 63, Harmonics 137
        check ("1.0 state: Knee back to 6 dB", get2 ("knee"), 6.0f, 1.0e-4f);
        check ("1.0 state: Mix back to 100 %", get2 ("mix"), 100.0f, 1.0e-4f);
        check ("1.0 state: Harmonics at 100 %", get2 ("harm"), 100.0f, 1.0e-4f);
        check ("1.0 state: the other settings load", get2 ("thresh"), -27.5f, 1.0e-3f);
    }

    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    closeEditor (*proc, ed);
    proc.reset();
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}
