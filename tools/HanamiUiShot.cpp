// Renders the real Hanami editor (same sources as the plug-in) to PNG while feeding audio, and runs
// interaction tests on it, so the GUI can be checked without a DAW.
// The displays are driven with a simulated clock (MainView::tick), not the 60 Hz timer, the
// processor's own millisecond clock (Undo steps, a reset() during the fade to Bypass) is replaced by fakeMs below
// wherever a check depends on it, and mouse-wheel events carry made-up times: no check depends on the wall clock
// or on how fast the machine is.
// (settle() is the one real wait: it runs the message loop so that a dismissed menu is deleted, and no check depends
// on how long that takes.) Nothing is shown on the desktop: the editors are never added to it, and the gear menu is
// opened inside a component of the test's own.
// usage: HanamiUiShot out_prefix
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> hanamiToolArguments();   // tools/HanamiHostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

int runViewTests (const String& prefix);          // tools/HanamiViewTests.cpp: the two views, Simple and Full

static StringArray commandLine ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    StringArray a;
   #if JUCE_WINDOWS
    for (const auto& s : hanamiToolArguments())
        a.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        a.add (String::fromUTF8 (argv[i]));
   #endif
    return a;
}

// not Inf, not NaN: by bit pattern, as the plug-in tests it (no compiler option can optimise that away)
static bool isNumber (float v)
{
    uint32 u;
    std::memcpy (&u, &v, sizeof (u));
    return (u & 0x7f800000u) != 0x7f800000u;
}

// the processors' clock in these tests: it moves only when a test moves it
static uint32 fakeMs = 5000000;
static uint32 fakeClock() { return fakeMs; }

static int picturesNotWritten = 0;
static void savePng (Component& c, const File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    const bool written = os.openedOk() && png.writeImageToStream (img, os);
    os.flush();
    if (! written || os.getStatus().failed())
    {
        ++picturesNotWritten;
        say ("CANNOT WRITE " + f.getFullPathName());
        return;
    }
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

// what the window holds (the editor itself only scales it)
static MainView* viewOf (const std::unique_ptr<AudioProcessorEditor>& ed)
{
    return &dynamic_cast<HanamiAudioProcessorEditor&> (*ed).getView();
}

struct GestureCounter : AudioProcessorParameter::Listener
{
    int begun = 0, ended = 0;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begun : ended)++; }
};

static int coreTests();   // at the end of this file

int main (int argc, char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    const auto args = commandLine (argc, argv);
    if (args.size() < 2) { say ("usage: HanamiUiShot out_prefix"); return 1; }
    const String prefix (args[1]);

    // the theme choice the test saves goes to a temp file, never to the user's real settings
    say ("real theme settings file (not touched): " + hanami::ThemeManager::getSettingsFile().getFullPathName());
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("HanamiUiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    hanami::ThemeManager::setSettingsFileForTesting (testRoot.getChildFile ("Hanami.settings"));
    // nothing here depends on the screen of the machine (one that builds has a small one, or none)
    HanamiAudioProcessorEditor::setWorkAreaForTesting ({ 0, 0, 8000, 8000 });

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

    fails += coreTests();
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

    say ("the two views:");
    fails += runViewTests (prefix);
    testRoot.getChildFile ("Hanami.settings").deleteFile();
    SharedResourcePointer<hanami::ThemeManager> theme;
    theme->setView (hanami::ViewId::Full);     // from here on everything is tested in the Full view

    auto proc = std::make_unique<HanamiAudioProcessor>();
    proc->setClockForTesting (fakeClock);
    proc->setPlayConfigDetails (2, 2, sr, block);
    proc->prepareToPlay (sr, block);
    say ("latency: " + String (proc->getLatencySamples()) + " samples");

    std::unique_ptr<AudioProcessorEditor> ed (proc->createEditorIfNeeded());
    const int usualW = HanamiAudioProcessor::kDefaultUiWidth, usualH = HanamiAudioProcessor::kDefaultUiHeight;
    check ("a new window opens at " + String (usualW) + " x " + String (usualH), (float) (ed->getWidth() * 10000 + ed->getHeight()), (float) (usualW * 10000 + usualH), 0.0f);
    auto* hed = viewOf (ed);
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
    // Type into a knob's value box and end it the way the keyboard does. (Label::hideEditor (false) is not that:
    // it takes the text after it has told the editor's owner that the box closes, Enter and a lost focus before.
    // Hanami 1.2.0 threw every typed value away, and this test, which ended with hideEditor (false), did not see it.)
    enum class End { enter, focusLost, escape };
    auto deliver = [] { MessageManager::getInstance()->runDispatchLoopUntil (20); };   // the text editor posts these keys as messages to itself
    auto typeInto = [&] (HanamiKnob& k, const String& typed, End end = End::enter)
    {
        auto& box = k.getValueLabel();
        box.showEditor();
        if (auto* te = box.getCurrentTextEditor())
        {
            te->setText (typed, false);
            if (end == End::focusLost)
                te->focusLost (Component::focusChangedByMouseClick);
            else
                te->keyPressed (KeyPress (end == End::enter ? KeyPress::returnKey : KeyPress::escapeKey));
        }
        deliver();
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
        for (auto* ch : hed->getChildren())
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
        // the host carries out what Redo would do: Redo has nothing left, and leaves no empty step behind that would
        // take back the host's next move
        {
            typeInto (hed->getKnob (6), "5");
            proc->undo();
            check1 ("Gain typed, Undo: Redo is there", proc->canRedo());
            setP ("gain", 5.0f);
            check1 ("  the host sets the same Gain: nothing to redo", ! proc->canRedo());
            proc->redo();
            setP ("gain", 8.0f);
            check1 ("  ... Redo all the same, then the host moves Gain on: nothing to undo", ! proc->canUndo());
            proc->undo();
            check ("  ... Gain stays where the host put it", get ("gain"), 8.0f, 0.001f);
            setP ("gain", 0.0f);
            fakeMs += 1000;
        }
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

        // A step belongs to the control that was moved: Undo and Redo leave alone what the host moves meanwhile
        // (automation, a controller), go on to the earlier steps while it keeps moving, and send the host nothing
        // about a control nobody touched.
        {
            GestureCounter onThresh;
            proc->apvts.getParameter ("thresh")->addListener (&onThresh);
            fakeMs += 1000;
            typeInto (hed->getHarmKnob(), "130");
            setP ("thresh", -20.0f);
            setP ("gain", 4.0f);
            fakeMs += 1000;
            dragKnob (hed->getKneeKnob(), 25.0f);
            const float kneeMoved = get ("knee");
            setP ("thresh", -24.0f);
            setP ("gain", 2.0f);
            hed->getUndoButton().onClick();
            check ("host moves Threshold and Gain after a Knee drag, Undo: Knee back", get ("knee"), 6.0f, 0.001f);
            check ("  ... Threshold stays where the host put it", get ("thresh"), -24.0f, 0.001f);
            check ("  ... and so does Gain", get ("gain"), 2.0f, 0.001f);
            check ("  ... nothing is sent to the host about Threshold (gestures)", (float) (onThresh.begun + onThresh.ended), 0.0f, 0.0f);
            setP ("gain", 3.0f);
            check1 ("the host keeps moving Gain: Redo stays offered", proc->canRedo());
            hed->getUndoButton().onClick();
            check ("  ... and the next Undo reaches the step before: Harmonics back to 100 %", get ("harm"), 100.0f, 0.001f);
            check ("  ... Threshold and Gain still as the host left them", get ("thresh") * 10.0f + get ("gain"), -237.0f, 0.001f);
            check1 ("  ... nothing left to undo, and the button says so", ! proc->canUndo() && ! hed->getUndoButton().isEnabled());
            setP ("thresh", -21.0f);
            check1 ("a host move alone gives Undo nothing to do", ! proc->canUndo());
            hed->getRedoButton().onClick();
            setP ("gain", 1.0f);
            hed->getRedoButton().onClick();
            check ("Redo x2 with a host move in between: Harmonics 130 %, Knee as dragged", get ("harm") * 100.0f + get ("knee"), 13000.0f + kneeMoved, 0.01f);
            check ("  ... Threshold and Gain as the host left them", get ("thresh") * 10.0f + get ("gain"), -209.0f, 0.001f);
            check ("  ... still nothing sent about Threshold (gestures)", (float) (onThresh.begun + onThresh.ended), 0.0f, 0.0f);

            // a click that changes nothing (the ratio button that is lit already) is no step, also not later, once
            // the host has moved that control; and it does not cost the Redo steps
            hed->getUndoButton().onClick();
            fakeMs += 1000;
            hed->getRatioButton (2).onClick();
            check1 ("the lit ratio button clicked after an Undo: Redo stays offered", hed->getRedoButton().isEnabled());
            setP ("ratio", 0.0f);
            hed->getUndoButton().onClick();
            check ("  ... the host moves the ratio, Undo: Harmonics back, the ratio left alone", get ("ratio") * 1000.0f + get ("harm"), 100.0f, 0.001f);
            setP ("ratio", 2.0f);
            check1 ("  ... nothing left to undo", ! proc->canUndo());

            // wheel notches there and back again are no step; the next notch is one of its own, not part of an older step
            fakeMs += 1000;
            hed->getRatioButton (3).onClick();
            fakeMs += 1000;
            hed->getRatioButton (1).onClick();
            fakeMs += 100;
            hed->getRatioButton (3).onClick();
            fakeMs += 100;
            hed->getRatioButton (0).onClick();
            proc->undo();
            check ("4:1 -> 8:1, pause, 2:1 and straight back, then 1.5:1; one Undo: 8:1", get ("ratio"), 3.0f, 0.0f);
            proc->undo();
            check ("  ... the second: 4:1", get ("ratio"), 2.0f, 0.0f);
            check1 ("  ... nothing left to undo", ! proc->canUndo());
            fakeMs += 1000;
            proc->apvts.getParameter ("thresh")->removeListener (&onThresh);
        }
        setP ("thresh", -30.0f);
        setP ("gain", 0.0f);

        // Shift held: a knob moves a tenth as far, from the moment Shift goes down until it is let go, without a jump
        say ("Shift + drag on a knob:");
        {
            auto& sl = hed->getThreshKnob().getSlider();
            const auto c = sl.getLocalBounds().getCentre().toFloat();
            auto* prm = proc->apvts.getParameter ("thresh");
            const float v0 = prm->getValue();
            GestureCounter g;
            prm->addListener (&g);
            const ModifierKeys plain, shift (ModifierKeys::shiftModifier);
            auto down = [&] (ModifierKeys m) { sl.mouseDown (mouse (sl, c, c, false, m)); };
            auto drag = [&] (float up, ModifierKeys m) { sl.mouseDrag (mouse (sl, c + Point<float> (0.0f, -up), c, true, m)); return prm->getValue() - v0; };
            auto let = [&] (float up, ModifierKeys m) { sl.mouseUp (mouse (sl, c + Point<float> (0.0f, -up), c, true, m)); };
            const float tol = 0.002f;   // Threshold moves in 0.1 dB steps (0.0012 of the travel)

            down (plain);
            check ("a plain 40 px drag moves 40/250 of the travel", drag (40.0f, plain), 0.160f, tol);
            let (40.0f, plain);
            proc->undo();
            fakeMs += 1000;
            down (shift);
            check ("the same with Shift: a tenth of it", drag (40.0f, shift), 0.016f, tol);
            let (40.0f, shift);
            proc->undo();
            fakeMs += 1000;
            g.begun = g.ended = 0;
            const int steps = proc->getHistorySizeForTesting();
            down (plain);
            check ("one drag: 20 px plain", drag (20.0f, plain), 0.080f, tol);
            check ("  ... 20 px more with Shift", drag (40.0f, shift), 0.088f, tol);
            check ("  ... Shift let go, mouse not moved: no jump", drag (40.0f, plain), 0.088f, tol);
            check ("  ... 10 px more without Shift", drag (50.0f, plain), 0.128f, tol);
            check ("  ... Shift pressed again, mouse not moved: no jump", drag (50.0f, shift), 0.128f, tol);
            let (50.0f, shift);
            check ("  ... one gesture (begun * 10 + ended)", (float) (g.begun * 10 + g.ended), 11.0f, 0.0f);
            check ("  ... one undo step (the Redo step of the drag before is gone)", (float) (proc->getHistorySizeForTesting() - steps), 0.0f, 0.0f);
            proc->undo();
            check ("  ... Undo takes it back", get ("thresh"), -30.0f, 0.001f);
            fakeMs += 1000;
            // far past the end stop, then Shift: the knob comes back at once, not after ten times the way past it
            down (plain);
            drag (500.0f, plain);
            check ("a drag far past the end: at the end", prm->getValue(), 1.0f, 0.0f);
            check ("  ... with Shift 40 px back: a tenth of 40 px below the end", drag (460.0f, shift) + v0, 1.0f - 0.016f, tol);
            let (460.0f, shift);
            proc->undo();
            fakeMs += 1000;
            // Ctrl (Cmd): the same as Shift, not JUCE's own mode, which moves the mouse when it ends
            const ModifierKeys ctrl (ModifierKeys::commandModifier);
            down (plain);
            check ("Ctrl in the middle of a drag: 20 px plain", drag (20.0f, plain), 0.080f, tol);
            check ("  ... 20 px more with Ctrl", drag (40.0f, ctrl), 0.088f, tol);
            check ("  ... Ctrl let go: no jump", drag (40.0f, plain), 0.088f, tol);
            let (40.0f, plain);
            proc->undo();
            check ("  ... Undo takes it back", get ("thresh"), -30.0f, 0.001f);
            prm->removeListener (&g);
            fakeMs += 1000;
        }

        // Bypass is not a setting: Undo leaves it alone
        setP ("bypass", 1.0f);
        dragKnob (hed->getKneeKnob(), 25.0f);
        proc->undo();
        check ("Undo with Bypass on: Knee back, Bypass still on", get ("knee") + get ("bypass"), 7.0f, 0.001f);
        setP ("bypass", 0.0f);
    }

    // The A / B slots are saved with the project but are no parameters: the host must be told when they change, or it
    // may close the project without offering to save. A processor of its own, listened to the way a wrapper does.
    say ("telling the host about A / B:");
    {
        struct HostSide : AudioProcessorListener
        {
            int stateChanged = 0;
            void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
            void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { stateChanged += d.nonParameterStateChanged ? 1 : 0; }
        } host;
        HanamiAudioProcessor p;
        p.setClockForTesting (fakeClock);
        p.addListener (&host);
        auto stateNow = [&] { MemoryBlock mb; p.getStateInformation (mb); return mb; };
        // (told, state changed): each action changes what is saved, and none of them moves a parameter
        auto told = [&] (const String& what, const std::function<void()>& action)
        {
            const int before = host.stateChanged;
            const auto s0 = stateNow();
            action();
            check1 (what + " changes what is saved", stateNow() != s0);
            check1 ("  ... and the host is told (" + String (host.stateChanged - before) + "x)", host.stateChanged > before);
        };
        told ("switch to the empty slot B", [&] { p.setActiveSlot (1); });
        told ("Undo of that switch", [&] { p.undo(); });
        told ("Redo of it", [&] { p.redo(); });
        auto* gain = p.apvts.getParameter ("gain");
        gain->setValueNotifyingHost (gain->convertTo0to1 (3.0f));   // B differs from A now
        told ("Copy to A", [&] { p.copyActiveSlotToOther(); });
        const int before = host.stateChanged;
        gain->beginChangeGesture();
        gain->setValueNotifyingHost (gain->convertTo0to1 (5.0f));
        gain->endChangeGesture();
        p.undo();
        check ("a knob move and its Undo are parameter edits: nothing extra is sent", (float) (host.stateChanged - before), 0.0f, 0.0f);
        check ("  (the Undo did take the move back)", gain->convertFrom0to1 (gain->getValue()), 3.0f, 0.001f);
        p.removeListener (&host);
    }

    // ---------------------------------------------------------------- Bypass button
    say ("Bypass / Listen / A-B:");
    {
        runAudio (2.0);
        // a point just inside the top of the GR meter bar: the gain-reduction colour, fainter while bypassed
        auto& mv = hed->getMeters();
        auto grPixel = [&]
        {
            const auto img = mv.createComponentSnapshot (mv.getLocalBounds(), true, 1.0f);
            return img.getPixelAt (roundToInt (mv.testBar (1).getCentreX()), roundToInt (mv.testBar (1).getY()) + 5);
        };
        check1 ("GR meter bar is drawn in the gain-reduction colour", mv.getGr() > 3.0f && sameColour (grPixel(), hanami::pal().grBar));
        press (hed->getBypassButton());
        check ("Bypass button switches the parameter on", get ("bypass"), 1.0f, 0.0f);
        ticks (1);
        check1 ("bypassed: the GR meter bar is drawn in grey", mv.getGr() > 3.0f && sameColour (grPixel(), hanami::pal().grOff));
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
        if (te != nullptr)
            te->keyPressed (KeyPress (KeyPress::escapeKey));
        deliver();
        check1 ("... Esc closes it", box.getCurrentTextEditor() == nullptr);
        checkText ("... and it shows the current value once it is closed", box.getText(), "-25.0 dB");

        setP ("mix", 80.0f);
        typeInto (hed->getMixKnob(), "");
        check ("Mix 80 %: box emptied and left -> still 80 %", get ("mix"), 80.0f, 0.001f);
        checkText ("  the box shows the value again", hed->getMixKnob().getValueLabel().getText(), "80 %");
        typeInto (hed->getMixKnob(), "abc");
        check ("letters typed -> still 80 %", get ("mix"), 80.0f, 0.001f);
        typeInto (hed->getMixKnob(), "55");
        check ("55 typed -> 55 %", get ("mix"), 55.0f, 0.001f);
        typeInto (hed->getMixKnob(), "45", End::focusLost);
        check ("45 typed, then a click elsewhere -> 45 %", get ("mix"), 45.0f, 0.001f);
        checkText ("  the box shows it", hed->getMixKnob().getValueLabel().getText(), "45 %");
        typeInto (hed->getMixKnob(), "20", End::escape);
        check ("20 typed, then Esc -> still 45 %", get ("mix"), 45.0f, 0.001f);
        checkText ("  the box shows 45 % again", hed->getMixKnob().getValueLabel().getText(), "45 %");
        setP ("mix", 100.0f);
        // Gain moves in finer steps than its box shows: the shown text must never become the value
        setP ("gain", 3.14f);
        typeInto (hed->getKnob (6), "7");
        check ("Gain 3.14 dB, 7 typed -> 7 dB", get ("gain"), 7.0f, 0.001f);
        setP ("gain", 3.14f);
        typeInto (hed->getKnob (6), "7", End::escape);
        check ("Gain 3.14 dB, 7 typed, Esc -> still 3.14 dB", get ("gain"), 3.14f, 0.001f);
        setP ("gain", 0.0f);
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

    // ---------------------------------------------------------------- parameter texts as a host is given them
    // A host that has a field of its own for a parameter converts the typed text with the parameter's
    // getValueForText() (VST3: getParamValueByString), which moves nothing. A processor of its own: nothing here
    // touches the window under test.
    say ("parameter texts:");
    {
        HanamiAudioProcessor tp;
        auto param = [&] (const char* id) { return tp.apvts.getParameter (id); };
        auto set = [&] (const char* id, float v) { param (id)->setValueNotifyingHost (param (id)->convertTo0to1 (v)); };
        auto typedValue = [&] (const char* id, const String& typed) { return param (id)->convertFrom0to1 (param (id)->getValueForText (typed)); };
        auto typedName = [&] (const char* id, const String& typed) { return param (id)->getText (param (id)->getValueForText (typed), 100); };

        set ("ratio", 1.0f);   // 2:1, so that "left where it is" is neither the default (4:1) nor the first ratio (1.5:1)
        for (const auto* t : { "8", "8:1 ", " 8 : 1", "8/1", "8:1" })
            checkText (String ("Ratio typed as \"") + t + "\"", typedName ("ratio", t), "8:1");
        checkText ("Ratio typed as \"1.5\"", typedName ("ratio", "1.5"), "1.5:1");
        checkText ("Ratio typed as \"4:1\"", typedName ("ratio", "4:1"), "4:1");
        checkText ("Ratio typed as \"3\" (half way between 2 and 4): the lower one", typedName ("ratio", "3"), "2:1");
        checkText ("Ratio typed as \"6.5\": the nearest, 8:1", typedName ("ratio", "6.5"), "8:1");
        set ("ratio", 3.0f);
        checkText ("Ratio at 8:1, \"abc\" typed: stays 8:1", typedName ("ratio", "abc"), "8:1");
        checkText ("Ratio at 8:1, nothing typed: stays 8:1", typedName ("ratio", ""), "8:1");
        check ("  ... and none of this moved the parameter (index)", param ("ratio")->convertFrom0to1 (param ("ratio")->getValue()), 3.0f, 0.0f);

        set ("listen", 2.0f);
        checkText ("Listen typed as \"delta\"", typedName ("listen", "delta"), "Delta");
        set ("listen", 1.0f);
        checkText ("Listen typed as \" HARMONICS \"", typedName ("listen", " HARMONICS "), "Harmonics");
        checkText ("Listen on Delta, \"x\" typed: stays Delta", typedName ("listen", "x"), "Delta");

        set ("thresh", -30.0f);
        for (const auto* t : { "abc", "", "dB", "-" })
            check (String ("Threshold at -30 dB, \"") + t + "\" typed (no number): stays -30 dB", typedValue ("thresh", t), -30.0f, 0.001f);
        check ("Threshold typed as \"-18\"", typedValue ("thresh", "-18"), -18.0f, 0.001f);
        check ("Threshold typed as \"-6,5\" (decimal comma)", typedValue ("thresh", "-6,5"), -6.5f, 0.001f);
        check ("Threshold typed as \"-12.5 dB\" (with its unit)", typedValue ("thresh", "-12.5 dB"), -12.5f, 0.001f);
        set ("mix", 80.0f);
        check ("Mix at 80 %, nothing typed: stays 80 %", typedValue ("mix", ""), 80.0f, 0.001f);
        check ("Mix typed as \"55 %\"", typedValue ("mix", "55 %"), 55.0f, 0.001f);

        // a value that rounds to zero is written without a minus sign
        auto gainText = [&] (float v) { set ("gain", v); return param ("gain")->getCurrentValueAsText(); };
        checkText ("Gain -0.03 dB", gainText (-0.03f), "0.0 dB");
        checkText ("Gain -0.04 dB", gainText (-0.04f), "0.0 dB");
        checkText ("Gain -0.06 dB still shows its sign", gainText (-0.06f), "-0.1 dB");
        checkText ("Gain 0.04 dB", gainText (0.04f), "0.0 dB");
        checkText ("Gain -12 dB", gainText (-12.0f), "-12.0 dB");

        // The value text ends in the unit. A parameter that also hands the host a unit label (VST3: the units
        // field) is printed as "-18.0 dB dB" by a host that shows both.
        int seen = 0, twice = 0;
        String which;
        for (auto* p : tp.getParameters())
        {
            ++seen;
            const auto label = p->getLabel();
            bool both = false;
            for (float v : { 0.0f, 0.5f, 1.0f })
                both = both || (label.isNotEmpty() && p->getText (v, 100).trimEnd().endsWith (label));
            if (both)
            {
                ++twice;
                which << " " << p->getName (100);
            }
        }
        check ("all eleven parameters looked at", (float) seen, 11.0f, 0.0f);
        check ("parameters that report their unit twice (value text and unit label):" + which, (float) twice, 0.0f, 0.0f);
    }

    // ---------------------------------------------------------------- hints, menu
    say ("hints / menu:");
    {
        // whatever the mouse is over has a sentence of its own in the bar at the bottom
        int without = 0, controls = 0;
        String which;
        for (auto* c : hed->getChildren())
        {
            if (! c->isVisible() || c == &hed->getHintLabel() || c == &hed->getVersionLabel())
                continue;
            ++controls;
            if (hed->hintFor (c) == hed->hintFor (nullptr) || hed->hintFor (c).isEmpty())
            {
                ++without;
                which << " " << c->getName();
            }
        }
        check ("everything in the window has a hint of its own (without:" + which + ", of " + String (controls) + ")", (float) without, 0.0f, 0.0f);
        checkText ("a part of a control shows the control's hint", hed->hintFor (&hed->getKneeKnob().getValueLabel()), hed->hintFor (&hed->getKneeKnob()));
        check1 ("with the mouse nowhere the bar shows a sentence too", hed->hintFor (nullptr).isNotEmpty() && hed->getHintLabel().getText() == hed->hintFor (nullptr));
        {
            auto& gv = hed->getGraph();
            const auto away = hed->hintFor (&gv);
            const Point<float> on { gv.testPlot().getCentreX(), gv.testYForDb (get ("thresh")) };
            gv.mouseMove (mouse (gv, on, on, false));
            check1 ("the threshold line has a hint of its own in the graph", hed->hintFor (&gv) != away && hed->hintFor (&gv).contains ("Threshold"));
            gv.mouseExit (mouse (gv, on, on, false));
            checkText ("  ... until the mouse leaves it", hed->hintFor (&gv), away);
        }

        // The gear menu is not a child of the editor: it must come up with the plug-in's colours, not JUCE's.
        // Opened the way the gear button does it, the menu (and its shadow) would be real windows on the desktop
        // of whoever runs this test. So it is opened inside a component that is on no screen and has JUCE's
        // default look: only the menu's own look can give it the theme's colours there.
        {
            Component stage;
            stage.setSize (ed->getWidth(), ed->getHeight());
            const int before = Desktop::getInstance().getNumComponents();
            hed->showSettingsMenu (&stage);
            int menus = 0, themed = 0;
            for (auto* c : stage.getChildren())
            {
                if (c->getName() != "menu")
                    continue;
                ++menus;
                themed += sameColour (c->findColour (PopupMenu::backgroundColourId), hanami::pal().popupBg) ? 1 : 0;
            }
            check ("gear menu opens (menus inside the test's own parent component)", (float) menus, 1.0f, 0.0f);
            check1 ("gear menu opens in the theme's colours (" + String (themed) + " of " + String (menus) + " menus)", menus > 0 && themed == menus);
            check ("  ... and put no window on the desktop (windows more than before)",
                   (float) (Desktop::getInstance().getNumComponents() - before), 0.0f, 0.0f);
            PopupMenu::dismissAllActiveMenus();
            settle();
            check ("  ... the dismissed menu is gone from its parent (children left)", (float) stage.getNumChildComponents(), 0.0f, 0.0f);
        }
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
        hed = viewOf (ed);
        hed->useManualClockForTesting();
    }

    // A clicked button must not keep the keyboard: juce::Button answers Enter with another click.
    {
        int buttons = 0, wanting = 0;
        for (auto* c : hed->getChildren())
            if (auto* b = dynamic_cast<Button*> (c))
            {
                ++buttons;
                wanting += b->getWantsKeyboardFocus() ? 1 : 0;
            }
        check ("buttons in the window (gear, Simple, Full, LISTEN mark, A, B, Copy, Undo, Redo, three Listen, Bypass, four Ratio, Auto Gain)", (float) buttons, 18.0f, 0.0f);
        check ("  ... that want the keyboard focus", (float) wanting, 0.0f, 0.0f);
        check1 ("  ... and none is where the focus goes when the window gets it",
                dynamic_cast<Button*> (KeyboardFocusTraverser().getDefaultComponent (ed.get())) == nullptr);
    }

    // What came in while no window was open is not "the last 1.5 s": a new window starts its displays from now.
    // A processor and window of their own.
    {
        HanamiAudioProcessor p;
        p.setPlayConfigDetails (2, 2, sr, block);
        p.apvts.getParameter ("thresh")->setValueNotifyingHost (p.apvts.getParameter ("thresh")->convertTo0to1 (-30.0f));
        p.apvts.getParameter ("ratio")->setValueNotifyingHost (1.0f);   // 8:1
        p.prepareToPlay (sr, block);
        AudioBuffer<float> buf (2, block);
        MidiBuffer m;
        int pos = 0;
        auto tone = [&] (float level, double seconds)
        {
            for (int k = 0; k < jmax (1, (int) (seconds * sr) / block); ++k)
            {
                for (int i = 0; i < block; ++i, ++pos)
                    for (int c = 0; c < 2; ++c)
                        buf.setSample (c, i, level * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * pos / sr));
                p.processBlock (buf, m);
            }
        };
        tone (0.9f, 1.0);
        tone (0.01f, 0.5);
        std::unique_ptr<AudioProcessorEditor> e2 (p.createEditorIfNeeded());
        auto* h2 = viewOf (e2);
        h2->useManualClockForTesting();
        h2->tick (1000.0);
        check1 ("opened after loud audio, nothing new yet: IN meter and graph at the floor (" + String (h2->getMeters().testIn (0), 1) + " / "
                    + String (h2->getGraph().testLatestIn(), 1) + " dB)",
                h2->getMeters().testIn (0) <= -90.0f && h2->getGraph().testLatestIn() <= -90.0f);
        check ("  ... GR meter", h2->getMeters().testGr(), 0.0f, 0.0f);
        tone (0.01f, 0.0);
        h2->tick (1017.0);
        check ("  ... with the next block IN shows the level now (dB)", h2->getMeters().testIn (0), -40.0f, 1.0f);
        check ("  ... the graph too (dB)", h2->getGraph().testLatestIn(), -40.0f, 1.0f);
        check1 ("  ... GR below 0.5 dB", h2->getMeters().testGr() < 0.5f);
        closeEditor (p, e2);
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
                smallestFont = jmin (smallestFont, font.getHeightInPoints());
                for (const auto& t : b == &hed->getCopyButton() ? StringArray { "Copy to A", "Copy to B" } : StringArray { b->getButtonText() })
                    tooNarrow += glyphWidth (font, t) > (float) (b->getWidth() - 8) ? 1 : 0;
            }
            else if (auto* l = dynamic_cast<Label*> (row[i]))
            {
                smallestFont = jmin (smallestFont, l->getFont().getHeightInPoints());
                tooNarrow += glyphWidth (l->getFont(), l->getText()) > (float) (l->getWidth() - 10) ? 1 : 0;
            }
            if (i > 0)
                overlapping += row[i]->getX() < row[i - 1]->getRight() ? 1 : 0;
        }
        overlapping += row.getLast()->getRight() > ed->getWidth() - 8 || row.getFirst()->getX() < 8 ? 1 : 0;
        check (label + ": compare-row buttons narrower than their text", (float) tooNarrow, 0.0f, 0.0f);
        check (label + ": compare-row buttons overlapping or outside the window", (float) overlapping, 0.0f, 0.0f);
        check1 (label + ": compare-row text at least 14 em px (" + String (smallestFont, 1) + ")", smallestFont >= 14.0f);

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
            cut += vl.getFont().getHeightInPoints() < 14.0f || nl.getFont().getHeightInPoints() < 14.0f ? 1 : 0;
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
    check1 ("1400 x 896: knob text grows with the window (" + String (hed->getKnob (0).getNameLabel().getFont().getHeightInPoints(), 1) + " em px)",
            hed->getKnob (0).getNameLabel().getFont().getHeightInPoints() > 16.0f);
    savePng (*ed, File (prefix + "_sakura_large.png"));
    ed->setSize (HanamiAudioProcessorEditor::kMaxWidth, HanamiAudioProcessorEditor::kMaxHeight);
    layoutChecks ("largest window");
    ed->setSize (usualW, usualH);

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
        ed->setSize (usualW, usualH);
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
        {
            const auto& item = it.getItem();
            s << (item.isSeparator ? "-" : item.isSectionHeader ? "#" : item.isEnabled ? "" : "(off)") << item.text << (item.isTicked ? "*" : "") << "|";
        }
        checkText ("menu: Theme / Sakura (ticked) / Dark, UI Scale (100 % ticked), then the version, which cannot be chosen", s,
                   "#Theme|Sakura*|Dark|#UI Scale|75 %|100 %*|125 %|150 %|200 %|-|(off)Hanami " JucePlugin_VersionString "|");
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
    ed->setSize (usualW, usualH);
    hed = viewOf (ed);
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

    // A parameter value that is not a number: from a damaged state, or from a host that sends NaN. It is read as
    // the parameter's default, and a state never loads it. (Mix as NaN made every output sample NaN, also with
    // Bypass on, and was saved again as "nan".) Processors of their own.
    say ("values that are not numbers:");
    {
        const char* knobIds[] = { "thresh", "knee", "attack", "release", "harm", "mix", "gain" };
        auto xmlOf = [] (const MemoryBlock& mb) { return AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()); };
        auto load = [] (HanamiAudioProcessor& p, const XmlElement& state)
        {
            MemoryBlock mb;
            AudioProcessor::copyXmlToBinary (state, mb);
            p.setStateInformation (mb.getData(), (int) mb.getSize());
        };
        // "nan" / "inf" anywhere in the state a processor writes (no element or attribute name holds either)
        auto savesNotANumber = [&] (HanamiAudioProcessor& p)
        {
            MemoryBlock mb;
            p.getStateInformation (mb);
            const auto xml = xmlOf (mb);
            const auto text = xml != nullptr ? xml->toString() : String ("nan");
            return text.containsIgnoreCase ("nan") || text.containsIgnoreCase ("inf");
        };
        auto valueOf = [] (HanamiAudioProcessor& p, const char* id) { auto* prm = p.apvts.getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
        auto defaultOf = [] (HanamiAudioProcessor& p, const char* id) { auto* prm = p.apvts.getParameter (id); return prm->convertFrom0to1 (prm->getDefaultValue()); };
        // half a second of a sine through the processor: true when every sample that comes out is a number and
        // its second half is not silence (a gain that has gone to nothing takes 20 ms to fade)
        auto rendersSound = [&] (HanamiAudioProcessor& p)
        {
            AudioBuffer<float> buf (2, block);
            MidiBuffer m;
            int notNumbers = 0;
            float peak = 0.0f;
            const int blocks = (int) (0.5 * sr) / block;
            for (int k = 0; k < blocks; ++k)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, 0.5f * (float) std::sin (0.06 * (k * block + i)));
                p.processBlock (buf, m);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                    {
                        if (! isNumber (buf.getSample (c, i)))
                            ++notNumbers;
                        else if (k >= blocks / 2)
                            peak = jmax (peak, std::abs (buf.getSample (c, i)));
                    }
            }
            return notNumbers == 0 && peak > 0.05f;
        };
        auto prepared = [&]
        {
            auto p = std::make_unique<HanamiAudioProcessor>();
            p->setPlayConfigDetails (2, 2, sr, block);
            p->prepareToPlay (sr, block);
            return p;
        };

        // a state none of whose seven knob values is at its default, slot B used (a copy of A)
        HanamiAudioProcessor src;
        const float srcValues[] = { -30.0f, 12.0f, 3.0f, 250.0f, 150.0f, 63.0f, 3.0f };
        for (int i = 0; i < 7; ++i)
            src.apvts.getParameter (knobIds[i])->setValueNotifyingHost (src.apvts.getParameter (knobIds[i])->convertTo0to1 (srcValues[i]));
        src.setActiveSlot (1);
        src.setActiveSlot (0);
        MemoryBlock good;
        src.getStateInformation (good);
        check1 ("the state the cases start from holds no \"nan\" (the test can tell)", ! savesNotANumber (src));

        // (a) "nan" as a parameter's value in the state: each knob in turn, then three at once
        int wrongValue = 0, badSound = 0, savedAgain = 0, cases = 0;
        auto stateCase = [&] (const StringArray& ids)
        {
            auto xml = xmlOf (good);
            int changed = 0;
            if (xml != nullptr)
                if (auto* st = xml->getChildByName (src.apvts.state.getType()))
                    for (auto* e : st->getChildIterator())
                        if (ids.contains (e->getStringAttribute ("id")))
                        {
                            e->setAttribute ("value", "nan");
                            ++changed;
                        }
            if (changed != ids.size())
                return;   // the state was not built: the count of cases below shows it
            ++cases;
            auto p = prepared();
            load (*p, *xml);
            bool asWanted = true;
            for (int i = 0; i < 7; ++i)
            {
                const float want = ids.contains (knobIds[i]) ? defaultOf (*p, knobIds[i]) : srcValues[i];
                asWanted = asWanted && std::abs (valueOf (*p, knobIds[i]) - want) < 1.0e-3f;
            }
            wrongValue += asWanted ? 0 : 1;
            badSound += rendersSound (*p) ? 0 : 1;
            savedAgain += savesNotANumber (*p) ? 1 : 0;
        };
        for (const auto* id : knobIds)
            stateCase ({ id });
        stateCase ({ "mix", "gain", "thresh" });
        check ("states with \"nan\" as a knob's value: eight built (each knob, then Mix + Gain + Threshold)", (float) cases, 8.0f, 0.0f);
        check ("  ... that did not load that knob at its default and the others as saved", (float) wrongValue, 0.0f, 0.0f);
        check ("  ... after which a sine does not come out as sound (a sample that is not a number, or silence)", (float) badSound, 0.0f, 0.0f);
        check ("  ... that are saved again with \"nan\" in them", (float) savedAgain, 0.0f, 0.0f);

        // (b) "nan" only in the slot that is not active: it must not be saved again, and switching to that slot
        // must set the knob (a comparison with NaN is never true: the switch used to leave Mix where it was)
        {
            auto xml = xmlOf (good);
            int changed = 0;
            if (xml != nullptr)
                if (auto* compare = xml->getChildByName ("Compare"))
                    for (auto* slot : compare->getChildWithTagNameIterator ("Slot"))
                        if (slot->getIntAttribute ("index", -1) == 1 && slot->hasAttribute ("mix"))
                        {
                            slot->setAttribute ("mix", "nan");
                            ++changed;
                        }
            check ("state with Mix \"nan\" in slot B only: built", (float) changed, 1.0f, 0.0f);
            auto p = prepared();
            if (xml != nullptr)
                load (*p, *xml);
            check ("  ... loads on A with A's Mix (63 %)", (float) p->getActiveSlot() * 1000.0f + valueOf (*p, "mix"), 63.0f, 1.0e-3f);
            check1 ("  ... is saved again without \"nan\"", ! savesNotANumber (*p));
            p->setActiveSlot (1);
            check ("  ... a switch to B sets Mix to its default, 100 %", valueOf (*p, "mix"), 100.0f, 1.0e-3f);
            check ("  ... and B's other knobs as saved (Threshold -30 dB)", valueOf (*p, "thresh"), -30.0f, 1.0e-3f);
            check1 ("  ... a sine comes out as sound", rendersSound (*p));
        }

        // (c) a host that sends NaN as a parameter's value while the plug-in runs: each knob in turn
        {
            int bad = 0;
            for (const auto* id : knobIds)
            {
                auto p = prepared();
                (void) rendersSound (*p);
                p->apvts.getParameter (id)->setValueNotifyingHost (std::numeric_limits<float>::quiet_NaN());
                bad += rendersSound (*p) ? 0 : 1;
                p->reset();   // the values are read again from the parameters here
                bad += rendersSound (*p) ? 0 : 1;
            }
            check ("NaN sent as the value of each knob in turn: renders that are not sound (not a number, or silence), of 14", (float) bad, 0.0f, 0.0f);
        }
    }

    check ("pictures that could not be written", (float) picturesNotWritten, 0.0f, 0.0f);
    // nothing this test opened (editors, menu, value boxes) may be a window on the desktop of whoever runs it
    check ("no window left on the desktop at the end (count)", (float) Desktop::getInstance().getNumComponents(), 0.0f, 0.0f);

    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    closeEditor (*proc, ed);
    proc.reset();
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}

//==============================================================================
// Checks of the processor alone, without a window. Returns how many of them failed.
static int coreTests()
{
    int fails = 0;
    auto check1 = [&] (const String& what, bool ok, const String& detail = {})
    {
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + (detail.isEmpty() ? String() : ": " + detail));
    };
    auto checkText = [&] (const String& what, const String& got, const String& want)
    {
        check1 (what, got == want, "'" + got + "'" + (got == want ? String() : ", want '" + want + "'"));
    };

    // ---------------------------------------------------------------- Copy to B / A
    // Which slot is active and what each of the two holds (Threshold / Gain; "-" = never used), read from the state
    auto slots = [] (HanamiAudioProcessor& p)
    {
        MemoryBlock mb;
        p.getStateInformation (mb);
        const auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        const auto* compare = xml != nullptr ? xml->getChildByName ("Compare") : nullptr;
        if (compare == nullptr)
            return String ("no slots in the state");
        String held[2] { "-", "-" };
        for (auto* slot : compare->getChildWithTagNameIterator ("Slot"))
            held[slot->getIntAttribute ("index") & 1] = String (slot->getDoubleAttribute ("thresh"), 1) + "/" + String (slot->getDoubleAttribute ("gain"), 1);
        return String (compare->getIntAttribute ("active") == 0 ? "on A" : "on B") + ", A " + held[0] + ", B " + held[1];
    };
    // a control moved by hand (a gesture), more than 0.4 s before whatever comes next
    auto move = [] (HanamiAudioProcessor& p, const char* id, float v, uint32 pauseMs = 1000)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
        prm->endChangeGesture();
        fakeMs += pauseMs;
    };
    struct HostSide : AudioProcessorListener
    {
        int stateChanged = 0;
        void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
        void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { stateChanged += d.nonParameterStateChanged ? 1 : 0; }
    };

    say ("Copy to B / A is an Undo step:");
    {
        HanamiAudioProcessor p;
        HostSide host;
        p.setClockForTesting (fakeClock);
        p.addListener (&host);
        move (p, "thresh", -20.0f);
        move (p, "gain", -3.0f);
        p.setActiveSlot (1);
        move (p, "thresh", -40.0f);
        move (p, "gain", 5.0f);
        p.setActiveSlot (0);
        checkText ("two different slots", slots (p), "on A, A -20.0/-3.0, B -40.0/5.0");
        const int steps = p.getHistorySizeForTesting();
        p.copyActiveSlotToOther();
        checkText ("Copy to B", slots (p), "on A, A -20.0/-3.0, B -20.0/-3.0");
        check1 ("  ... adds one step", p.getHistorySizeForTesting() - steps == 1, String (p.getHistorySizeForTesting() - steps));
        int told = host.stateChanged;
        p.undo();
        checkText ("  ... Undo brings back what B held and leaves A alone", slots (p), "on A, A -20.0/-3.0, B -40.0/5.0");
        check1 ("  ... and tells the host that the saved state has changed", host.stateChanged > told);
        told = host.stateChanged;
        p.redo();
        checkText ("  ... Redo copies again", slots (p), "on A, A -20.0/-3.0, B -20.0/-3.0");
        check1 ("  ... and tells the host", host.stateChanged > told);
        told = host.stateChanged;
        const int size = p.getHistorySizeForTesting();
        p.copyActiveSlotToOther();
        check1 ("Copy once more, both slots the same: no step, nothing to tell the host",
                p.getHistorySizeForTesting() == size && host.stateChanged == told);

        // the copy leaves the active slot as it was: the step after it must not take its place in the history
        p.setActiveSlot (1);
        p.undo();
        checkText ("switch to B straight after the copy, then Undo: on A again, B still the copy", slots (p), "on A, A -20.0/-3.0, B -20.0/-3.0");
        p.undo();
        checkText ("  ... the second Undo: the copy", slots (p), "on A, A -20.0/-3.0, B -40.0/5.0");
        p.undo();
        checkText ("  ... the third: the switch before the copy", slots (p), "on B, A -20.0/-3.0, B -40.0/5.0");
        p.redo();
        p.redo();
        p.redo();
        checkText ("  ... Redo x3", slots (p), "on B, A -20.0/-3.0, B -20.0/-3.0");
        p.undo();
        p.undo();
        move (p, "gain", 1.0f);
        check1 ("a new move after the copy was undone: nothing left to redo", ! p.canRedo());

        // a control moved just before and just after the copy: three steps, not one
        move (p, "thresh", -21.0f, 50);
        p.copyActiveSlotToOther();
        fakeMs += 50;
        move (p, "thresh", -22.0f);
        checkText ("Threshold, Copy, Threshold within 0.1 s", slots (p), "on A, A -22.0/1.0, B -21.0/1.0");
        p.undo();
        checkText ("  ... first Undo: the second move", slots (p), "on A, A -21.0/1.0, B -21.0/1.0");
        p.undo();
        checkText ("  ... second: the copy", slots (p), "on A, A -21.0/1.0, B -40.0/5.0");
        p.undo();
        checkText ("  ... third: the first move", slots (p), "on A, A -20.0/1.0, B -40.0/5.0");

        // the host's automation goes on after the copy: the step is about the other slot only
        p.copyActiveSlotToOther();
        auto* thresh = p.apvts.getParameter ("thresh");
        thresh->setValueNotifyingHost (thresh->convertTo0to1 (-25.0f));
        p.undo();
        checkText ("the host moves Threshold after the copy, Undo: B back, Threshold where the host put it", slots (p), "on A, A -25.0/1.0, B -40.0/5.0");
        p.redo();
        checkText ("  ... Redo: B as the copy had left it", slots (p), "on A, A -25.0/1.0, B -20.0/1.0");
        p.removeListener (&host);
    }
    {
        // a slot that was never used starts as a copy of the other one when it is first chosen: Undo of a copy into it
        // makes it such a slot again
        HanamiAudioProcessor p;
        p.setClockForTesting (fakeClock);
        move (p, "thresh", -20.0f);
        p.copyActiveSlotToOther();
        checkText ("Copy into a slot never used", slots (p), "on A, A -20.0/0.0, B -20.0/0.0");
        p.undo();
        checkText ("  ... Undo: never used again", slots (p), "on A, A -20.0/0.0, B -");
        move (p, "thresh", -30.0f);
        p.setActiveSlot (1);
        checkText ("  ... and it starts as a copy of A as it is now", slots (p), "on B, A -30.0/0.0, B -30.0/0.0");
    }
    {
        // Random moves, switches, copies, Undo and Redo against a model of what each of them is about
        struct Step { int kind; int slot; float before[2], after[2]; bool usedBefore; };   // kind 0 = move, 1 = switch away from slot, 2 = copy into slot
        int wrong = 0, actions = 0, copiesUndone = 0;
        String firstWrong;
        Random rng (2026);
        for (int run = 0; run < 60; ++run)
        {
            HanamiAudioProcessor p;
            p.setClockForTesting (fakeClock);
            float held[2][2] { { -18.0f, 0.0f }, { 0.0f, 0.0f } };   // slot: Threshold, Gain
            bool used[2] { true, false };
            int active = 0;
            std::vector<Step> past, future;
            String done;
            for (int k = 0; k < 40; ++k)
            {
                const int what = rng.nextInt (8);
                auto& now = held[active];
                auto& other = held[1 - active];
                const bool same = used[1 - active] && now[0] == other[0] && now[1] == other[1];
                if (what <= 1)
                {
                    // few values, so that the same ones come up again and again
                    const int id = rng.nextInt (2);
                    const float v = id == 0 ? -10.0f * (float) (1 + rng.nextInt (3)) : 2.0f * (float) rng.nextInt (3);
                    done << (id == 0 ? " t" : " g") << v;
                    if (now[id] != v)
                    {
                        Step s { 0, active, { now[0], now[1] }, { now[0], now[1] }, true };
                        s.after[id] = v;
                        past.push_back (s);
                        future.clear();
                        now[id] = v;
                    }
                    move (p, id == 0 ? "thresh" : "gain", v);
                }
                else if (what == 2)
                {
                    done << " switch";
                    past.push_back ({ 1, active, {}, {}, true });
                    future.clear();
                    if (! used[1 - active])
                    {
                        used[1 - active] = true;
                        other[0] = now[0];
                        other[1] = now[1];
                    }
                    active = 1 - active;
                    p.setActiveSlot (active);
                }
                else if (what <= 4)
                {
                    done << " copy";
                    if (! same)
                    {
                        past.push_back ({ 2, 1 - active, { other[0], other[1] }, { now[0], now[1] }, used[1 - active] });
                        future.clear();
                        used[1 - active] = true;
                        other[0] = now[0];
                        other[1] = now[1];
                    }
                    p.copyActiveSlotToOther();
                }
                else if (what <= 6)
                {
                    done << " undo";
                    if (! past.empty())
                    {
                        const auto s = past.back();
                        past.pop_back();
                        future.push_back (s);
                        if (s.kind == 1)
                            active = s.slot;
                        else
                            std::copy (s.before, s.before + 2, held[s.slot]);
                        if (s.kind == 2)
                        {
                            used[s.slot] = s.usedBefore;
                            ++copiesUndone;
                        }
                    }
                    p.undo();
                }
                else
                {
                    done << " redo";
                    if (! future.empty())
                    {
                        const auto s = future.back();
                        future.pop_back();
                        past.push_back (s);
                        if (s.kind == 1)
                            active = 1 - s.slot;
                        else
                            std::copy (s.after, s.after + 2, held[s.slot]);
                        if (s.kind == 2)
                            used[s.slot] = true;
                    }
                    p.redo();
                }
                ++actions;
                auto text = [&] (int s) { return used[s] ? String (held[s][0], 1) + "/" + String (held[s][1], 1) : String ("-"); };
                const auto want = String (active == 0 ? "on A" : "on B") + ", A " + text (0) + ", B " + text (1);
                const auto got = slots (p);
                if (got != want || p.canUndo() != ! past.empty() || p.canRedo() != ! future.empty())
                {
                    ++wrong;
                    if (firstWrong.isEmpty())
                        firstWrong = "after" + done + ": " + got + (p.canUndo() ? " undo" : "") + (p.canRedo() ? " redo" : "")
                                       + ", want " + want + (past.empty() ? "" : " undo") + (future.empty() ? "" : " redo");
                    break;
                }
            }
        }
        check1 ("60 random sequences of moves, switches, copies, Undo and Redo end where a model does (" + String (actions) + " actions, "
                    + String (copiesUndone) + " copies undone)", wrong == 0 && copiesUndone > 50, wrong == 0 ? String() : String (wrong) + " do not; the first " + firstWrong);
    }

    // ---------------------------------------------------------------- typed numbers
    // The value boxes and a host's own text field go through the same function of the parameter.
    say ("numbers the way people type them:");
    {
        HanamiAudioProcessor p;
        struct Typed { const char* id; const char* text; const char* shown; };
        const Typed typed[] = {
            // read as before
            { "thresh", "-18", "-18.0 dB" }, { "thresh", "- 18", "-18.0 dB" }, { "thresh", "-18.0 dB", "-18.0 dB" }, { "thresh", "4", "4.0 dB" },
            { "thresh", "6", "6.0 dB" }, { "thresh", "-6,5", "-6.5 dB" }, { "thresh", "-200", "-80.0 dB" }, { "gain", "+4", "4.0 dB" },
            { "gain", "25", "12.0 dB" }, { "gain", ".5", "0.5 dB" }, { "gain", "-.5", "-0.5 dB" }, { "gain", "-,5", "-0.5 dB" }, { "mix", "5.", "5 %" },
            { "mix", "50%", "50 %" }, { "attack", "0.15", "0.15 ms" }, { "release", "0012", "12 ms" }, { "release", "1200", "500 ms" },
            // Threshold: 25 is meant as -25 (there is nothing above +6 dB); a plus sign says otherwise
            { "thresh", "25", "-25.0 dB" }, { "thresh", "25 dB", "-25.0 dB" }, { "thresh", "6,5", "-6.5 dB" }, { "thresh", "200", "-80.0 dB" },
            { "thresh", "+25", "6.0 dB" }, { "thresh", "\xef\xbc\x8b" "25", "6.0 dB" },
            // full-width digits, signs, comma, point, percent sign; minus sign, en dash, em dash, full-width hyphen
            { "thresh", "\xef\xbc\x8d" "18", "-18.0 dB" }, { "thresh", "\xef\xbc\x8d\xef\xbc\x91\xef\xbc\x98", "-18.0 dB" },
            { "thresh", "\xe2\x88\x92" "18", "-18.0 dB" }, { "thresh", "\xe2\x80\x93" "18", "-18.0 dB" }, { "thresh", "\xe2\x80\x94" "18", "-18.0 dB" },
            { "gain", "4\xef\xbc\x8c" "5", "4.5 dB" }, { "gain", "4\xef\xbc\x8e" "5", "4.5 dB" }, { "mix", "\xef\xbc\x96\xef\xbc\x90\xef\xbc\x85", "60 %" },
            // a decimal comma, also with three digits after it: no control here reaches 1000
            { "gain", "3,5", "3.5 dB" }, { "attack", "0,250", "0.25 ms" }, { "release", "2,500", "2.5 ms" },
            // thousands, where nothing else can be meant
            { "release", "1,200.5", "500 ms" }, { "release", "1 200", "500 ms" },
            // the first number only, never two of them in one
            { "mix", "1/3", "1 %" }, { "mix", "12 34", "12 %" }, { "mix", "10-20", "10 %" }, { "gain", "3.5.7", "3.5 dB" }, { "harm", "50 % (100 %)", "50 %" },
            { "thresh", "-10 -20", "-10.0 dB" }, { "ratio", "4:1", "4:1" }, { "ratio", "8\xef\xbc\x9a" "1", "8:1" }, { "ratio", "1,5:1", "1.5:1" },
            // no number: the value stays where it is
            { "thresh", "\xef\xbc\x8d", "-30.0 dB" }, { "thresh", ".", "-30.0 dB" }, { "mix", "\xec\x8b\xad", "80 %" }, { "gain", "nan", "2.0 dB" } };
        struct Start { const char* id; float value; };
        const Start start[] = { { "thresh", -30.0f }, { "mix", 80.0f }, { "gain", 2.0f }, { "ratio", 1.0f } };
        for (const auto& s : start)
            p.apvts.getParameter (s.id)->setValueNotifyingHost (p.apvts.getParameter (s.id)->convertTo0to1 (s.value));
        for (const auto& t : typed)
        {
            auto* prm = p.apvts.getParameter (t.id);
            checkText (prm->getName (100) + " \"" + String::fromUTF8 (t.text) + "\"", prm->getText (prm->getValueForText (String::fromUTF8 (t.text)), 100), t.shown);
        }
        // pasted by accident: a long text must not hold up the window
        const auto t0 = Time::getMillisecondCounterHiRes();
        auto* gain = p.apvts.getParameter ("gain");
        const float v = gain->convertFrom0to1 (gain->getValueForText (String::repeatedString ("x ", 500000) + "3"));
        check1 ("a million characters before the number: read in less than a second", std::abs (v - 3.0f) < 0.001f && Time::getMillisecondCounterHiRes() - t0 < 1000.0,
                String (v, 1) + " dB");
    }

    // ---------------------------------------------------------------- program name
    {
        HanamiAudioProcessor p;
        checkText ("the one program has a name (hosts list it)", String (p.getNumPrograms()) + " " + p.getProgramName (0), "1 Default");
    }

    // ---------------------------------------------------------------- Auto Gain under Listen Harmonics
    // It goes on measuring the compressed signal that is not heard: on before the start of the audio, while the Threshold
    // moves and when Listen goes back to Off, its amount is that of a twin that never listened.
    say ("Auto Gain under Listen Harmonics:");
    {
        const double sr = 48000.0;
        const int block = 480;
        auto make = [&] (float listen)
        {
            auto p = std::make_unique<HanamiAudioProcessor>();
            p->setPlayConfigDetails (2, 2, sr, block);
            struct Start { const char* id; float value; };
            const Start start[] = { { "thresh", -40.0f }, { "ratio", 2.0f }, { "attack", 5.0f }, { "release", 120.0f }, { "autogain", 1.0f }, { "listen", listen } };
            for (const auto& s : start)
                p->apvts.getParameter (s.id)->setValueNotifyingHost (p->apvts.getParameter (s.id)->convertTo0to1 (s.value));
            p->prepareToPlay (sr, block);
            return p;
        };
        auto plain = make (0.0f), solo = make (2.0f);
        const auto signal = makeSignal (sr, 9.0);
        AudioBuffer<float> a (2, block), b (2, block);
        MidiBuffer m;
        float apart = 0.0f, after = 0.0f, plainPeak = 0.0f, amount = 0.0f, lowest = 100.0f;
        int apartAt = 0;
        const int perSecond = (int) sr / block;
        for (int k = 0; k < 9 * perSecond; ++k)
        {
            for (int c = 0; c < 2; ++c)
            {
                a.copyFrom (c, 0, signal, c, k * block, block);
                b.copyFrom (c, 0, signal, c, k * block, block);
            }
            if (k == 4 * perSecond)
                for (auto* p : { plain.get(), solo.get() })
                    p->apvts.getParameter ("thresh")->setValueNotifyingHost (p->apvts.getParameter ("thresh")->convertTo0to1 (-10.0f));
            if (k == 7 * perSecond)
                solo->apvts.getParameter ("listen")->setValueNotifyingHost (0.0f);
            plain->processBlock (a, m);
            solo->processBlock (b, m);
            const float d = std::abs (plain->autoGainDb.load() - solo->autoGainDb.load());
            if (d > apart)
            {
                apart = d;
                apartAt = k;
            }
            if (k == 4 * perSecond - 1)
                amount = plain->autoGainDb.load();
            if (k > 4 * perSecond)
                lowest = jmin (lowest, plain->autoGainDb.load());
            if (k >= 7 * perSecond + 5)   // 50 ms after Off: past the 20 ms fade and the latency
                for (int i = 0; i < block; ++i)
                {
                    after = jmax (after, std::abs (a.getSample (0, i) - b.getSample (0, i)));
                    plainPeak = jmax (plainPeak, std::abs (a.getSample (0, i)));
                }
        }
        // (the whole signal is measured half a millisecond early: that shows for some 10 ms where the amount moves fast)
        check1 ("the amount is never more than 0.5 dB from that of a twin with Listen Off", apart < 0.5f, String (apart, 3) + " dB at " + String ((double) apartAt / perSecond, 2) + " s");
        check1 ("  (which goes up to " + String (amount, 1) + " dB and falls when the Threshold is raised, to " + String (lowest, 1) + " dB)", amount > 10.0f && lowest < amount - 6.0f);
        check1 ("  ... and with Listen back at Off so is the output", after < 0.012f * plainPeak, String (Decibels::gainToDecibels (after / plainPeak), 1) + " dB");
    }

    // ---------------------------------------------------------------- Auto Gain at its limit
    // What the window needs to say so: true only while the match would take more than Auto Gain gives.
    {
        const double sr = 48000.0;
        const int block = 480;
        HanamiAudioProcessor p;
        p.setPlayConfigDetails (2, 2, sr, block);
        auto set = [&p] (const char* id, float v) { p.apvts.getParameter (id)->setValueNotifyingHost (p.apvts.getParameter (id)->convertTo0to1 (v)); };
        auto play = [&] (float peak)
        {
            AudioBuffer<float> b (2, block);
            MidiBuffer m;
            for (int k = 0; k < 1000; ++k)   // 10 s
            {
                for (int i = 0; i < block; ++i)
                    for (int c = 0; c < 2; ++c)
                        b.setSample (c, i, peak * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * (k * block + i) / sr));
                p.processBlock (b, m);
            }
        };
        auto checkAmount = [&] (const String& what, float want, bool atMax)
        {
            const float db = p.autoGainDb.load();
            check1 (what, std::abs (db - want) < 0.2f && p.autoGainAtMax.load() == atMax, String (db, 1) + (p.autoGainAtMax.load() ? " dB (max)" : " dB"));
        };
        set ("ratio", 3.0f);
        set ("harm", 0.0f);
        set ("attack", 0.1f);
        set ("release", 500.0f);
        set ("thresh", -20.0f);
        p.prepareToPlay (sr, block);
        play (0.5f);
        checkAmount ("Auto Gain, a sine at -6 dBFS, 8:1, Threshold -20 dB", 12.2f, false);   // (20 - 6.02) * 7 / 8
        set ("thresh", -70.0f);
        play (0.5f);
        checkAmount ("  ... Threshold -70 dB: 56 dB would be needed, 24 is all there is", HanamiAudioProcessor::kAutoGainMaxDb, true);
        set ("thresh", -30.0f);
        play (0.5f);
        checkAmount ("  ... Threshold -30 dB: no longer at the limit", 21.0f, false);
        set ("thresh", -70.0f);
        play (0.5f);
        p.reset();
        play (0.0f);
        check1 ("  ... and not after a reset", ! p.autoGainAtMax.load());
    }
    return fails;
}
