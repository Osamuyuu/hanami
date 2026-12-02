// Renders the real Hanami editor (same sources as the plug-in) to PNG while feeding audio, and runs
// interaction tests on it, so the GUI can be checked without a DAW.
// usage: HanamiUiShot out_prefix
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <iostream>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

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

    auto proc = std::make_unique<HanamiAudioProcessor>();
    proc->setPlayConfigDetails (2, 2, sr, block);
    proc->prepareToPlay (sr, block);
    say ("latency: " + String (proc->getLatencySamples()) + " samples");

    std::unique_ptr<AudioProcessorEditor> ed (proc->createEditor());
    ed->setSize (920, 560);

    auto runAudio = [&] (double seconds)
    {
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int total = jmin (len, (int) (seconds * sr));
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = jmin (block, total - pos);
            buf.setSize (2, n, false, false, true);
            for (int c = 0; c < 2; ++c)
                buf.copyFrom (c, 0, signal, c, pos, n);
            proc->processBlock (buf, midi);
            MessageManager::getInstance()->runDispatchLoopUntil (n * 1000 / (int) sr);   // let the editor timer run in step
        }
    };
    auto settle = [] { MessageManager::getInstance()->runDispatchLoopUntil (120); };
    auto setP = [&] (const String& id, float v)
    {
        auto* p = proc->apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    };
    auto get = [&] (const String& id) { auto* p = proc->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };

    int fails = 0;
    auto check = [&] (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + String (got, 3) + ", want " + String (want, 3));
    };
    auto check1 = [&] (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); };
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

    // a compressing setting, then pictures
    setP ("thresh", -30.0f);
    setP ("ratio", 2.0f);    // 4:1
    setP ("attack", 5.0f);
    setP ("release", 120.0f);
    runAudio (6.0);
    savePng (*ed, File (prefix + "_sakura.png"));

    auto* hed = dynamic_cast<HanamiAudioProcessorEditor*> (ed.get());
    say ("interaction tests:");
    check1 ("Sakura when nothing is saved", hanami::currentTheme() == hanami::ThemeId::Sakura && drawnIn (*ed, hanami::ThemeId::Sakura));
    check1 ("gain reduction reaches the harmonics view", hed->getHarmonics().getGainReduction() > 0.5f);

    // ratio buttons
    for (int i : { 0, 3, 1, 2 })
    {
        hed->getRatioButton (i).triggerClick();
        settle();
        check ("ratio button " + hanami::ratioNames()[i], get ("ratio"), (float) i, 0.0f);
        bool only = true;
        for (int k = 0; k < hanami::kNumRatios; ++k)
            only = only && hed->getRatioButton (k).getToggleState() == (k == i);
        check1 ("  only that button lit", only);
    }
    // a ratio change from automation shows on the buttons
    setP ("ratio", 3.0f);
    settle();
    check1 ("automation 8:1 lights the 8:1 button", hed->getRatioButton (3).getToggleState() && ! hed->getRatioButton (2).getToggleState());
    setP ("ratio", 2.0f);
    settle();

    // drag the threshold line in the graph
    {
        auto& gv = hed->getGraph();
        auto src = Desktop::getInstance().getMainMouseSource();
        auto mk = [&] (Point<float> pos, Point<float> down, bool dragged)
        {
            return MouseEvent (src, pos, {}, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                               MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                               &gv, &gv, Time::getCurrentTime(), down, Time::getCurrentTime(), 1, dragged);
        };
        const Point<float> a { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) };
        const Point<float> b { gv.testPlot().getCentreX(), gv.testYForDb (-42.0f) };
        proc->undoManager.beginNewTransaction();
        gv.mouseDown (mk (a, a, false));
        for (int s = 1; s <= 8; ++s)
            gv.mouseDrag (mk (a + (b - a) * ((float) s / 8.0f), a, true));
        gv.mouseUp (mk (b, a, true));
        settle();
        check ("threshold drag -30 -> -42 dB", get ("thresh"), -42.0f, 0.7f);
        proc->undoManager.undo();
        settle();
        check ("undo threshold", get ("thresh"), -30.0f, 0.05f);
    }

    // auto gain
    hed->getAutoGainButton().triggerClick();
    settle();
    check ("Auto Gain button switches the parameter on", get ("autogain"), 1.0f, 0.0f);
    runAudio (4.0);
    savePng (*ed, File (prefix + "_sakura_autogain.png"));
    hed->getAutoGainButton().triggerClick();
    settle();
    check ("... and off", get ("autogain"), 0.0f, 0.0f);

    // a knob value box being typed into keeps a visible edge (white on white otherwise)
    {
        Label* valueBox = nullptr;
        for (auto* c : ed->getChildren())
            if (auto* k = dynamic_cast<HanamiKnob*> (c))
                for (auto* kc : k->getChildren())
                    if (auto* l = dynamic_cast<Label*> (kc); l != nullptr && l->isEditableOnDoubleClick() && valueBox == nullptr)
                        valueBox = l;
        check1 ("knob value box found", valueBox != nullptr);
        if (valueBox != nullptr)
        {
            valueBox->showEditor();
            settle();
            auto* te = valueBox->getCurrentTextEditor();
            check1 ("value box opens an editor with a visible edge",
                    te != nullptr && ! te->findColour (TextEditor::outlineColourId).isTransparent());
            valueBox->hideEditor (true);
            settle();
        }
    }

    // a DAW that hands over audio in bursts (large buffer: 4 x 512 samples at once, then ~46 ms of nothing):
    // a steady, compressed tone must give steady meters, graph and harmonics, not a display that drops between bursts
    {
        setP ("thresh", -30.0f);
        setP ("ratio", 2.0f);
        const int n = (int) (sr * 4.0);
        AudioBuffer<float> tone (2, n);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                tone.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * i / sr));
        std::vector<float> inSeen, grSeen, harmSeen, graphSeen;
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int burstMs = (int) (4.0 * block * 1000.0 / sr);
        int pos = 0, burst = 0;
        while (pos + 4 * block <= n)
        {
            for (int b = 0; b < 4; ++b, pos += block)
            {
                for (int c = 0; c < 2; ++c)
                    buf.copyFrom (c, 0, tone, c, pos, block);
                proc->processBlock (buf, midi);
            }
            for (int k = 0; k < 6; ++k)
            {
                MessageManager::getInstance()->runDispatchLoopUntil (burstMs / 6);
                if (burst >= 30)
                {
                    inSeen.push_back (hed->getMeters().testIn (0));
                    grSeen.push_back (hed->getMeters().testGr());
                    harmSeen.push_back (hed->getHarmonics().getGainReduction());
                    graphSeen.push_back (hed->getGraph().testLatestIn());
                }
            }
            ++burst;
        }
        auto range = [] (const std::vector<float>& v) { return *std::max_element (v.begin(), v.end()) - *std::min_element (v.begin(), v.end()); };
        auto span = [] (const std::vector<float>& v) { return String (*std::min_element (v.begin(), v.end()), 2) + " .. " + String (*std::max_element (v.begin(), v.end()), 2); };
        say ("    IN " + span (inSeen) + " | GR " + span (grSeen) + " | harmonics GR " + span (harmSeen) + " | graph IN " + span (graphSeen));
        check ("bursty host: IN meter holds still (range dB)", range (inSeen), 0.0f, 0.2f);
        check ("bursty host: GR meter holds still (range dB)", range (grSeen), 0.0f, 0.2f);
        check ("bursty host: harmonics view holds still (range dB of GR)", range (harmSeen), 0.0f, 0.2f);
        check ("bursty host: graph has no drop-outs (range dB)", range (graphSeen), 0.0f, 0.2f);
        setP ("thresh", -30.0f);
    }

    // sizes
    ed->setSize (820, 520);
    settle();
    savePng (*ed, File (prefix + "_sakura_min.png"));
    ed->setSize (1400, 860);
    settle();
    savePng (*ed, File (prefix + "_sakura_large.png"));
    ed->setSize (920, 560);
    settle();

    // theme: Dark from the gear menu, saved, restored on reopen, back to Sakura
    {
        const auto m = hed->createSettingsMenu();
        String s;
        for (PopupMenu::MenuItemIterator it (m); it.next();)
            s << (it.getItem().isSectionHeader ? "#" : "") << it.getItem().text << (it.getItem().isTicked ? "*" : "") << "|";
        say ("    menu: " + s);
        check1 ("menu Theme / Sakura (ticked) / Dark", s == "#Theme|Sakura*|Dark|");
    }
    hed->settingsMenuChosen (2);
    settle();
    check1 ("Dark applied", drawnIn (*ed, hanami::ThemeId::Dark));
    check1 ("Dark saved", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Dark);
    runAudio (6.0);
    savePng (*ed, File (prefix + "_dark.png"));

    ed.reset();
    ed.reset (proc->createEditor());
    ed->setSize (920, 560);
    settle();
    hed = dynamic_cast<HanamiAudioProcessorEditor*> (ed.get());
    check1 ("reopened window comes up Dark", hanami::currentTheme() == hanami::ThemeId::Dark && drawnIn (*ed, hanami::ThemeId::Dark));
    hed->settingsMenuChosen (1);
    settle();
    check1 ("back to Sakura", drawnIn (*ed, hanami::ThemeId::Sakura));
    check1 ("Sakura saved", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Sakura);
    testRoot.getChildFile ("Hanami.settings").replaceWithText ("not a settings file");
    check1 ("damaged settings file -> Sakura", hanami::ThemeManager::loadSaved() == hanami::ThemeId::Sakura);

    // the plug-in state round trip keeps every parameter
    {
        setP ("thresh", -27.5f);
        setP ("ratio", 1.0f);
        setP ("attack", 0.3f);
        setP ("release", 333.0f);
        setP ("gain", -4.5f);
        MemoryBlock mb;
        proc->getStateInformation (mb);
        auto proc2 = std::make_unique<HanamiAudioProcessor>();
        proc2->setStateInformation (mb.getData(), (int) mb.getSize());
        int mism = 0;
        for (auto* id : { "thresh", "ratio", "attack", "release", "gain", "autogain", "bypass" })
        {
            auto* a = proc->apvts.getParameter (id);
            auto* b = proc2->apvts.getParameter (id);
            if (std::abs (a->getValue() - b->getValue()) > 1.0e-6f)
                ++mism;
        }
        check ("state round trip mismatches", (float) mism, 0.0f, 0.0f);
    }

    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    ed.reset();
    proc.reset();
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}
