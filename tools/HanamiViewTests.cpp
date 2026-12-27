// The two views of the window (Simple and Full), operated and measured. Part of HanamiUiShot; the settings file is the
// temporary one that HanamiUiShot.cpp has set, and like there nothing is shown on the desktop and no check depends on
// the wall clock (but one: a settings file that cannot be written must not hold the window up).
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <utility>
#include <vector>

#if JUCE_WINDOWS
 #include <share.h>
#endif

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "TextProbe.h"

using namespace juce;
using hanami::ThemeId;
using hanami::ThemeManager;
using hanami::ViewId;

namespace
{
constexpr double kRate = 44100.0;
constexpr int kBlock = 512;
constexpr int kDefaultW = HanamiAudioProcessor::kDefaultUiWidth, kDefaultH = HanamiAudioProcessor::kDefaultUiHeight;

int fails = 0;

void say (const String& s) { std::cout << s.toStdString() << std::endl; }
void expect (const String& what, bool ok)
{
    if (! ok) ++fails;
    say (String (ok ? "  PASS " : "  FAIL ") + what);
}
void expectText (const String& what, const String& got, const String& want)
{
    expect (what + ": '" + got + "'" + (got == want ? String() : ", want '" + want + "'"), got == want);
}
void deliver (int ms = 20) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }

MouseEvent mouse (Component& c, Point<float> pos, Point<float> down, bool dragged, Time when = Time::getCurrentTime(), ModifierKeys mods = {})
{
    return MouseEvent (Desktop::getInstance().getMainMouseSource(), pos, mods, MouseInputSource::defaultPressure,
                       MouseInputSource::defaultOrientation, MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX,
                       MouseInputSource::defaultTiltY, &c, &c, when, down, when, 1, dragged);
}

std::unique_ptr<HanamiAudioProcessor> makeProcessor()
{
    auto p = std::make_unique<HanamiAudioProcessor>();
    p->setPlayConfigDetails (2, 2, kRate, kBlock);
    p->prepareToPlay (kRate, kBlock);
    return p;
}

void setP (HanamiAudioProcessor& p, const String& id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}
float getP (HanamiAudioProcessor& p, const String& id)
{
    auto* prm = p.apvts.getParameter (id);
    return prm->convertFrom0to1 (prm->getValue());
}

// an open plug-in window with a simulated clock
struct Window
{
    explicit Window (HanamiAudioProcessor& p) : proc (p) { open(); }
    ~Window() { close(); }

    void open()
    {
        ed.reset (proc.createEditorIfNeeded());
        view = &dynamic_cast<HanamiAudioProcessorEditor&> (*ed).getView();
        view->useManualClockForTesting();
    }
    void close()
    {
        if (ed != nullptr)
            proc.editorBeingDeleted (ed.get());
        ed.reset();
        view = nullptr;
    }
    void tick (int n = 1)
    {
        for (int i = 0; i < n; ++i)
            view->tick (ms += 1000.0 / 60.0);
    }
    // audio and window side by side, as in a host
    void play (const std::function<float (int)>& sample, double seconds)
    {
        AudioBuffer<float> buf (2, kBlock);
        MidiBuffer midi;
        double audio = ms;
        const int total = (int) (seconds * kRate);
        for (int pos = 0; pos + kBlock <= total; pos += kBlock)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                const float s = sample (pos + i);
                buf.setSample (0, i, s);
                buf.setSample (1, i, s * 0.9f);
            }
            proc.processBlock (buf, midi);
            audio += kBlock * 1000.0 / kRate;
            while (ms + 1000.0 / 60.0 <= audio)
                tick();
        }
    }
    void size (int w, int h, float scale = 1.0f) { ed->setSize (roundToInt ((float) w * scale), roundToInt ((float) h * scale)); }
    probe::Shot shoot() const { return probe::shoot (*ed, 1.0f, theme->getScale()); }

    HanamiAudioProcessor& proc;
    SharedResourcePointer<ThemeManager> theme;
    std::unique_ptr<AudioProcessorEditor> ed;
    MainView* view = nullptr;
    double ms = 1000.0;
};

std::function<float (int)> sine (float gain)
{
    return [gain] (int i) { return gain * (float) std::sin (2.0 * MathConstants<double>::pi * 220.0 * i / kRate); };
}
// syllables of a gliding, voice-like tone, for the pictures
std::function<float (int)> voice()
{
    auto phase = std::make_shared<double> (0.0);
    return [phase] (int i)
    {
        const double t = i / kRate, pi2 = 2.0 * MathConstants<double>::pi;
        *phase += pi2 * (220.0 + 50.0 * std::sin (pi2 * 0.4 * t)) / kRate;
        double v = 0.0;
        for (int k = 1; k <= 12; ++k)
            v += std::sin (k * *phase) / k;
        const double syllable = 0.5 * (1.0 - std::cos (pi2 * std::fmod (t, 0.5) / 0.5)), phrase = 0.35 + 0.65 * (0.5 + 0.5 * std::sin (pi2 * 0.25 * t));
        return (float) (0.55 * v * syllable * phrase);
    };
}

void savePng (Component& c, const String& path)
{
    const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    const File f (path);
    f.deleteFile();
    FileOutputStream os (f);
    expect ("wrote " + f.getFileName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")",
            os.openedOk() && PNGImageFormat().writeImageToStream (img, os));
}

String nameOf (ThemeId t) { return hanami::themeName (t); }
String nameOf (ViewId v) { return hanami::viewName (v); }

// Every layout has room for letters that are wider than Malgun Gothic's at the same size. (A Mac's window is measured in its
// own font, whose Korean letters are 5 % narrower.)
#if JUCE_MAC
constexpr float kWiderLetters = 1.0f;
#else
constexpr float kWiderLetters = 1.12f;
#endif

const char* knobIds[] = { "thresh", "knee", "attack", "release", "harm", "mix", "gain" };   // MainView::getKnob (0 .. 6)

//==============================================================================
struct HostEar : AudioProcessorListener
{
    void audioProcessorParameterChanged (AudioProcessor*, int, float) override { ++parameters; }
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails&) override { ++others; }
    int parameters = 0, others = 0;
};

struct Gestures : AudioProcessorParameter::Listener
{
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { open += starting ? 1 : -1; begun += starting ? 1 : 0; }
    int open = 0, begun = 0;
};

void testSwitch()
{
    say ("Simple | Full:");
    const auto file = ThemeManager::getSettingsFile();
    file.deleteFile();                                  // (nobody holds the ThemeManager now: the next one starts without a file)
    SharedResourcePointer<ThemeManager> theme;
    auto proc = makeProcessor();
    expect ("nothing saved: Simple", ThemeManager::loadSavedView() == ViewId::Simple && theme->getView() == ViewId::Simple);
    {
        Window w (*proc);
        auto shows = [] (MainView& v, ViewId id)
        {
            const bool simple = id == ViewId::Simple;
            return v.getShownView() == id && v.getKneeKnob().isVisible() != simple && v.getKnob (2).isVisible() != simple
                && v.getSlotButton (0).isVisible() != simple && v.getCopyButton().isVisible() != simple && v.getListenButton (1).isVisible() != simple
                && v.getAutoGainLabel().isVisible() == simple && v.getThreshKnob().getCaptionLabel().isVisible() == simple
                && v.getSimpleButton().getToggleState() == simple && v.getFullButton().getToggleState() != simple
                && v.getThreshKnob().isVisible() && v.getUndoButton().isVisible() && v.getBypassButton().isVisible() && v.getGearButton().isVisible();
        };
        expect ("a new window shows Simple", shows (*w.view, ViewId::Simple));

        HostEar ear;
        proc->addListener (&ear);
        MemoryBlock before, after;
        proc->getStateInformation (before);
        const auto size = w.ed->getBounds();
        const auto simpleAt = w.view->getSimpleButton().getBounds(), fullAt = w.view->getFullButton().getBounds(), gearAt = w.view->getGearButton().getBounds();
        expect ("the switch stands directly left of the settings button", fullAt.getX() == simpleAt.getRight() && gearAt.getX() - fullAt.getRight() <= 12);
        w.view->getFullButton().onClick();
        expect ("one click on Full: shown at once", shows (*w.view, ViewId::Full));
        expect ("  ... and saved", ThemeManager::loadSavedView() == ViewId::Full);
        expect ("  ... the window has kept its size, the switch and the settings button their places",
                w.ed->getBounds() == size && w.view->getSimpleButton().getBounds() == simpleAt && w.view->getFullButton().getBounds() == fullAt
                    && w.view->getGearButton().getBounds() == gearAt);
        w.tick (3);
        proc->getStateInformation (after);
        expect ("  ... no parameter, no Undo step, nothing for the host to save, the session is the same",
                ear.parameters == 0 && ear.others == 0 && ! proc->canUndo() && before == after);
        proc->removeListener (&ear);

        auto proc2 = makeProcessor();
        Window w2 (*proc2);
        expect ("a window opened now shows Full", shows (*w2.view, ViewId::Full));
        w2.view->getSimpleButton().onClick();
        expect ("Simple picked there: the first window follows at once", shows (*w.view, ViewId::Simple) && shows (*w2.view, ViewId::Simple));

        // another copy of the plug-in that does not share this one's memory reaches this window through the file
        file.replaceWithText (file.loadFileAsString().replace ("Simple", "Full"));
        w.tick (61);
        expect ("Full written into the file by another copy: the open windows follow within a second", shows (*w.view, ViewId::Full) && shows (*w2.view, ViewId::Full));

        // a file that cannot be read just now (damaged, half written, held by another program) changes nothing on the screen
        theme->setTheme (ThemeId::Dark);
        theme->setScale (1.5f);
        const auto good = file.loadFileAsString();
        const auto large = w.ed->getBounds();
        auto asBefore = [&]
        {
            return hanami::currentTheme() == ThemeId::Dark && theme->getScale() == 1.5f && w.ed->getBounds() == large && shows (*w.view, ViewId::Full) && shows (*w2.view, ViewId::Full);
        };
        struct Damage { const char* what; String text; };
        for (const auto& damage : { Damage { "not a settings file", "not a settings file" }, Damage { "empty", {} }, Damage { "half written", good.substring (0, good.length() / 2) } })
        {
            file.replaceWithText (damage.text);
            w.tick (61);
            expect (String ("settings file ") + damage.what + ": the window stays Dark, 150 %, Full", asBefore());
        }
        w.view->getSimpleButton().onClick();
        expect ("  ... and the next click saves everything again", ThemeManager::loadSavedView() == ViewId::Simple && ThemeManager::loadSaved() == ThemeId::Dark && ThemeManager::loadSavedScale() == 1.5f);
        w.view->getFullButton().onClick();
       #if JUCE_WINDOWS
        file.replaceWithText (good.replace ("Dark", "Sakura"));
        if (auto* held = _wfsopen (file.getFullPathName().toWideCharPointer(), L"rb", _SH_DENYRW))
        {
            w.tick (61);
            expect ("settings file held by another program: the window stays Dark, 150 %, Full", asBefore());
            std::fclose (held);
        }
        else
            expect ("settings file held by the test", false);
        w.tick (61);
        expect ("  ... let go again: what it says counts within a second", hanami::currentTheme() == ThemeId::Sakura && theme->getScale() == 1.5f && shows (*w.view, ViewId::Full));
       #endif
        file.replaceWithText (good.replace ("1.5", "nan"));
        w.tick (61);
        expect ("\"nan\" is no scale: 100 %", ThemeManager::loadSavedScale() == 1.0f && theme->getScale() == 1.0f && w.ed->getBounds() == size);
        theme->setScale (1.0f);

        theme->setTheme (ThemeId::Dark);
        theme->setScale (1.25f);
        theme->setView (ViewId::Simple);
        expect ("theme, scale and view are kept side by side", ThemeManager::loadSaved() == ThemeId::Dark && ThemeManager::loadSavedScale() == 1.25f
                                                                   && ThemeManager::loadSavedView() == ViewId::Simple);
        theme->setTheme (ThemeId::Sakura);
        theme->setScale (1.0f);

        // a file that cannot be written: the choice holds while the plug-in is loaded, and nothing stands still
        // (macOS replaces such a file all the same: there the choice is saved)
        const auto kept = file.loadFileAsString();
        file.setReadOnly (true);
        const double t0 = Time::getMillisecondCounterHiRes();
        w.view->getFullButton().onClick();
        theme->setTheme (ThemeId::Dark);
        const double took = Time::getMillisecondCounterHiRes() - t0;
        w.tick (61);
        expect ("read-only settings file: view and theme change all the same", shows (*w.view, ViewId::Full) && hanami::currentTheme() == ThemeId::Dark);
        expect ("  ... without a wait (" + String (took, 1) + " ms for both)", took < 250.0);
        file.setReadOnly (false);
       #if JUCE_WINDOWS
        expect ("  ... the file is as it was", file.loadFileAsString() == kept);
       #endif
        theme->setTheme (ThemeId::Sakura);
    }

    // switched in the middle of something
    {
        Window w (*proc);
        theme->setView (ViewId::Full);
        auto& box = w.view->getKnob (2).getValueLabel();
        box.showEditor();
        if (auto* te = box.getCurrentTextEditor())
            te->setText ("3", false);
        w.view->getSimpleButton().onClick();
        deliver();
        expect ("switched while a value is typed: the value counts (Attack " + String (getP (*proc, "attack"), 2) + " ms), the box is closed",
                std::abs (getP (*proc, "attack") - 3.0f) < 0.01f && ! box.isBeingEdited() && w.view->getShownView() == ViewId::Simple);
        setP (*proc, "attack", 10.0f);

        theme->setView (ViewId::Full);
        Gestures knee, line;
        proc->apvts.getParameter ("knee")->addListener (&knee);
        proc->apvts.getParameter ("thresh")->addListener (&line);
        auto& sl = w.view->getKneeKnob().getSlider();
        const auto c = sl.getLocalBounds().getCentre().toFloat();
        sl.mouseDown (mouse (sl, c, c, false));
        sl.mouseDrag (mouse (sl, c + Point<float> (0.0f, -30.0f), c, true));
        theme->setView (ViewId::Simple);
        w.tick (3);
        expect ("switched while a knob is held: the view waits", w.view->getShownView() == ViewId::Full && knee.open == 1);
        sl.mouseUp (mouse (sl, c + Point<float> (0.0f, -30.0f), c, true));
        w.tick();
        expect ("  ... and changes once it is let go, the gesture has ended", w.view->getShownView() == ViewId::Simple && knee.open == 0 && knee.begun == 1);
        setP (*proc, "knee", 6.0f);

        auto& gv = w.view->getGraph();
        const Point<float> on { gv.testPlot().getCentreX(), gv.testYForDb (getP (*proc, "thresh")) };
        gv.mouseDown (mouse (gv, on, on, false));
        gv.mouseDrag (mouse (gv, on.translated (0.0f, 10.0f), on, true));
        theme->setView (ViewId::Full);
        w.tick (3);
        const bool waited = w.view->getShownView() == ViewId::Simple;
        gv.mouseUp (mouse (gv, on.translated (0.0f, 10.0f), on, true));
        w.tick();
        expect ("the same with the threshold line held", waited && w.view->getShownView() == ViewId::Full && line.open == 0 && line.begun == 1);
        proc->apvts.getParameter ("knee")->removeListener (&knee);
        proc->apvts.getParameter ("thresh")->removeListener (&line);
        setP (*proc, "thresh", -18.0f);

        Component stage;
        stage.setSize (w.ed->getWidth(), w.ed->getHeight());
        w.view->showSettingsMenu (&stage);
        for (int i = 0; i < 40; ++i)
            theme->setView (i % 2 == 0 ? ViewId::Simple : ViewId::Full);
        w.tick (2);
        expect ("switched 40 times with the settings menu open", w.view->getShownView() == ViewId::Full);
        w.close();
        deliver (60);
        expect ("window closed with the menu open: the menu is gone", stage.getNumChildComponents() == 0);
        for (int i = 0; i < 20; ++i)
        {
            Window quick (*proc);
            (i % 2 == 0 ? quick.view->getSimpleButton() : quick.view->getFullButton()).onClick();
        }
        deliver();
        expect ("window closed right after a click on the switch, 20 times", ThemeManager::loadSavedView() == ViewId::Full);
        w.open();
    }
}

//==============================================================================
void testSimpleControls()
{
    say ("the controls of Simple:");
    SharedResourcePointer<ThemeManager> theme;
    theme->setView (ViewId::Simple);
    auto proc = makeProcessor();
    Window w (*proc);
    auto& v = *w.view;
    Time when (Time::getCurrentTime());

    struct Item { HanamiKnob& k; const char* id; const char* typed; float value; };
    const Item items[] = { { v.getThreshKnob(), "thresh", "-24.5", -24.5f }, { v.getHarmKnob(), "harm", "150", 150.0f },
                           { v.getMixKnob(), "mix", "40", 40.0f }, { v.getKnob (6), "gain", "-3", -3.0f } };
    for (const auto& it : items)
    {
        auto& sl = it.k.getSlider();
        const auto name = it.k.getNameLabel().getText();
        const float def = getP (*proc, it.id);
        const auto c = sl.getLocalBounds().getCentre().toFloat();
        sl.mouseDown (mouse (sl, c, c, false));
        sl.mouseDrag (mouse (sl, c.translated (0.0f, 40.0f), c, true));
        sl.mouseUp (mouse (sl, c.translated (0.0f, 40.0f), c, true));
        const float dragged = getP (*proc, it.id);
        when += RelativeTime::milliseconds (50);
        MouseWheelDetails wheel;
        wheel.deltaX = 0.0f; wheel.deltaY = -0.3f; wheel.isReversed = wheel.isSmooth = wheel.isInertial = false;
        sl.mouseWheelMove (mouse (sl, c, c, false, when), wheel);
        const float wheeled = getP (*proc, it.id);
        sl.mouseDoubleClick (mouse (sl, c, c, false));
        const float back = getP (*proc, it.id);
        auto& box = it.k.getValueLabel();
        box.showEditor();
        if (auto* te = box.getCurrentTextEditor())
        {
            te->setText (it.typed, false);
            te->keyPressed (KeyPress (KeyPress::returnKey));
        }
        deliver();
        const float typed = getP (*proc, it.id);
        setP (*proc, it.id, def + (String (it.id) == "mix" ? -25.0f : 5.0f));     // from the host
        w.tick();
        const auto shown = box.getText();
        expect (name + ": drag " + String (def, 1) + " -> " + String (dragged, 1) + ", wheel -> " + String (wheeled, 1) + ", double click -> " + String (back, 1)
                    + ", typed " + it.typed + " -> " + String (typed, 1) + ", moved by the host -> '" + shown + "'",
                dragged < def && wheeled < dragged && back == def && std::abs (typed - it.value) < 0.01f
                    && shown == proc->apvts.getParameter (it.id)->getCurrentValueAsText()
                    && std::abs ((float) sl.getValue() - getP (*proc, it.id)) < 0.06f);
        setP (*proc, it.id, def);
    }
    bool ratios = true;
    for (int i : { 0, 3, 1, 2 })
    {
        v.getRatioButton (i).onClick();
        ratios = ratios && roundToInt (getP (*proc, "ratio")) == i && v.getRatioButton (i).getToggleState();
    }
    setP (*proc, "ratio", 3.0f);
    w.tick();
    expect ("Ratio: each button, and the host's 8:1 is lit", ratios && v.getRatioButton (3).getToggleState() && ! v.getRatioButton (2).getToggleState());
    setP (*proc, "ratio", 2.0f);
    v.getAutoGainButton().setToggleState (true, sendNotificationSync);
    const bool on = getP (*proc, "autogain") > 0.5f;
    setP (*proc, "autogain", 0.0f);
    w.tick();
    expect ("Auto Gain: the button switches it, and follows the host", on && ! v.getAutoGainButton().getToggleState());
    v.getThreshKnob().getSlider().setValue (-40.0, sendNotificationSync);
    v.getBypassButton().setToggleState (true, sendNotificationSync);
    expect ("Bypass in the header", getP (*proc, "bypass") > 0.5f);
    v.getBypassButton().setToggleState (false, sendNotificationSync);
}

//==============================================================================
void testHiddenSettings()
{
    say ("nothing is hidden silently:");
    SharedResourcePointer<ThemeManager> theme;
    theme->setView (ViewId::Simple);
    auto proc = makeProcessor();
    Window w (*proc);
    auto& v = *w.view;
    auto label = [&] { w.tick(); return v.getFullButton().getButtonText(); };
    auto hint = [&] { return v.hintFor (&v.getFullButton()); };
    const auto plain = hint();
    expectText ("everything at its default", label(), "Full");
    struct One { const char* id; float value; const char* text; };
    const One ones[] = { { "knee", 12.0f, "Knee 12.0 dB" }, { "attack", 1.0f, "Attack 1.00 ms" }, { "release", 250.0f, "Release 250 ms" }, { "listen", 1.0f, "Listen Delta" } };
    for (const auto& o : ones)
    {
        const float def = getP (*proc, o.id);
        setP (*proc, o.id, o.value);
        expectText (String (o.id) + " changed", label(), "Full (1)");
        expect ("  its hint says so: " + hint(), hint().startsWith (hanami::ko (u8"Full에서 바꾼 설정 1개: ")) && hint().endsWith (proc->apvts.getParameter (o.id)->getCurrentValueAsText()));
        setP (*proc, o.id, def);
        expect ("  back at its default: gone", label() == "Full" && hint() == plain);
    }
    for (const auto& o : ones)
        setP (*proc, o.id, o.value);
    expectText ("all four", label(), "Full (4)");
    expect ("  hint: " + hint(), v.hiddenSettings().size() == 4);
    expect ("the shown settings do not count", [&]
            {
                setP (*proc, "thresh", -40.0f); setP (*proc, "harm", 0.0f); setP (*proc, "gain", 3.0f); setP (*proc, "ratio", 3.0f);
                return label() == "Full (4)";
            }());
    setP (*proc, "mix", 0.0f);
    expectText ("Mix 0 %: Knee, Attack and Release are not in the sound, Listen is", label(), "Full (1)");
    setP (*proc, "mix", 100.0f);
    setP (*proc, "bypass", 1.0f);
    expectText ("bypassed: none of them is", label(), "Full");
    setP (*proc, "bypass", 0.0f);
    setP (*proc, "attack", 10.004f);
    expectText ("a value that reads like the default is the default (Attack 10.004 ms)", label(), "Full (3)");
    theme->setView (ViewId::Full);
    expectText ("in Full the button is just Full", label(), "Full");
    expect ("  and there is no LISTEN mark: the buttons are there", ! v.getListenMark().isVisible());
    theme->setView (ViewId::Simple);

    // the mark for a listening mode
    for (int mode : { 1, 2 })
    {
        setP (*proc, "listen", (float) mode);
        w.tick();
        expectText ("Listen " + hanami::listenNames()[mode] + " is marked in Simple", v.getListenMark().isVisible() ? v.getListenMark().getButtonText() : String ("(no mark)"),
                    "LISTEN: " + hanami::listenNames()[mode].toUpperCase() + hanami::ko (u8" \u2014 누르면 끕니다"));
        for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
        {
            theme->setTheme (id);
            const auto shot = w.shoot();
            const auto* t = shot.find (v.getListenMark().getButtonText());
            expect ("  " + nameOf (id) + ": white, bold, on red: " + (t != nullptr ? probe::describe (*t) : String ("not found")),
                    t != nullptr && t->bold && t->colour == Colours::white && t->behind.getRed() > 150 && t->behind.getGreen() < 80 && t->behind.getBlue() < 110);
        }
        theme->setTheme (ThemeId::Sakura);
    }
    v.getListenMark().onClick();
    w.tick();
    expect ("one click on the mark: Listen Off, the mark is gone", getP (*proc, "listen") == 0.0f && ! v.getListenMark().isVisible());
}

//==============================================================================
// The mouse, the wheel and the displays: what was found wrong here or in one of the sister plug-ins.
MouseWheelDetails wheelBy (float delta, bool smooth = false)
{
    MouseWheelDetails d;
    d.deltaX = 0.0f;
    d.deltaY = delta;
    d.isSmooth = smooth;
    d.isReversed = d.isInertial = false;
    return d;
}
constexpr float kNotch = 0.5f * 120.0f / 256.0f;        // one notch of a mouse wheel, as JUCE hands it on from Windows

void testMouse()
{
    say ("mouse and wheel:");
    SharedResourcePointer<ThemeManager> theme;
    theme->setView (ViewId::Full);
    auto proc = makeProcessor();
    Window w (*proc);
    auto& v = *w.view;
    auto normal = [&] (const String& id) { return proc->apvts.getParameter (id)->getValue(); };
    auto toDefault = [&] (const String& id) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->getDefaultValue()); };
    auto centreOf = [] (Component& c) { return c.getLocalBounds().getCentre().toFloat(); };
    const auto now = Time::getCurrentTime();

    // three notches in three messages, in 40 parts each and in 120 (a touchpad, a wheel without notches): the same way.
    // The gaps are 0 .. 3 ms: several messages can carry the same time. (A Mac marks the parts as smooth.)
    int64 when = 5000;
    const bool ownWheel = FineSlider::macWheel;
    for (const bool mac : { false, true })
    for (int i = 0; i < 7; ++i)
    {
        FineSlider::macWheel = mac;
        auto& sl = v.getKnob (i).getSlider();
        const auto c = centreOf (sl);
        float end[3] {};
        String said;
        for (int n = 0; n < 3; ++n)
        {
            const int parts = n == 0 ? 1 : n == 1 ? 40 : 120;
            toDefault (knobIds[i]);
            when += 5000;
            for (int k = 0; k < 3 * parts; ++k)
                sl.mouseWheelMove (mouse (sl, c, c, false, Time (when += (n == 0 ? 60 : k % 4))), wheelBy (-kNotch / (float) parts, mac && n > 0));
            end[n] = normal (knobIds[i]);
            said << (n == 0 ? "" : n == 1 ? ", in 40 parts " : ", in 120 ") << proc->apvts.getParameter (knobIds[i])->getCurrentValueAsText();
        }
        const float def = proc->apvts.getParameter (knobIds[i])->getDefaultValue();
        expect (String (mac ? "a Mac's wheel, " : "") + v.getKnob (i).getNameLabel().getText() + ": three notches of the wheel " + said,
                end[0] < def - 0.05f && std::abs (end[1] - end[0]) < 0.006f && std::abs (end[2] - end[0]) < 0.006f);
        if (mac)
        {
            // a mouse's wheel turned slowly sends less than a step of the value for a notch there: a step it is all the same
            toDefault (knobIds[i]);
            when += 5000;
            int moves = 0;
            for (int k = 0; k < 10; ++k)
            {
                const double before = sl.getValue();
                sl.mouseWheelMove (mouse (sl, c, c, false, Time (when += 60)), wheelBy (-1.0f / 256.0f));
                moves += sl.getValue() < before ? 1 : 0;
            }
            expect ("  ... turned slowly, ten notches: " + String (moves) + " moved it, to " + proc->apvts.getParameter (knobIds[i])->getCurrentValueAsText(),
                    moves == 10 && def - normal (knobIds[i]) < 0.15f);
            // with Shift held (a tenth of the way) a Mac turns the wheel sideways
            toDefault (knobIds[i]);
            when += 5000;
            auto sideways = wheelBy (0.0f);
            sideways.deltaX = -kNotch;
            for (int k = 0; k < 30; ++k)
                sl.mouseWheelMove (mouse (sl, c, c, false, Time (when += 60), ModifierKeys (ModifierKeys::shiftModifier)), sideways);
            expect ("  ... with Shift held, thirty notches down: " + proc->apvts.getParameter (knobIds[i])->getCurrentValueAsText(), std::abs (normal (knobIds[i]) - end[0]) < 0.025f);
        }
        toDefault (knobIds[i]);
    }
    FineSlider::macWheel = ownWheel;

    // the wheel turned while a knob is held
    {
        auto& sl = v.getThreshKnob().getSlider();
        const auto c = centreOf (sl);
        const ModifierKeys left (ModifierKeys::leftButtonModifier);
        Gestures g;
        proc->apvts.getParameter ("thresh")->addListener (&g);
        sl.mouseDown (mouse (sl, c, c, false, now, left));
        sl.mouseDrag (mouse (sl, c.translated (0.0f, -40.0f), c, true, now, left));
        const float held = getP (*proc, "thresh");
        for (int k = 0; k < 2; ++k)
            sl.mouseWheelMove (mouse (sl, c, c, true, Time (when += 60), left), wheelBy (-kNotch));
        const float after = getP (*proc, "thresh");
        const bool one = g.begun == 1 && g.open == 1;
        sl.mouseDrag (mouse (sl, c.translated (0.0f, -41.0f), c, true, now, left));
        const float on = getP (*proc, "thresh");
        sl.mouseUp (mouse (sl, c.translated (0.0f, -41.0f), c, true, now, left));
        expect ("the wheel turned while a knob is held does nothing (" + String (held, 1) + ", " + String (after, 1) + ", one pixel on " + String (on, 1) + "), one gesture",
                after == held && one && std::abs (on - held) < 0.5f && g.begun == 1 && g.open == 0);
        proc->apvts.getParameter ("thresh")->removeListener (&g);
        toDefault ("thresh");
    }

    // the right and the middle button change nothing: every control, pressed, dragged and double-clicked
    {
        int menus = 0;
        v.getGearButton().onClick = [&menus] { ++menus; };       // (the menu would be a window on the desktop)
        auto state = [&]
        {
            String s;
            for (auto* p : proc->getParameters())
                s << p->getValue() << " ";
            return s << proc->getActiveSlot() << (proc->canUndo() ? " undo " : " ") << nameOf (hanami::currentTheme()) << (int) theme->getView() << " " << menus;
        };
        auto use = [&] (Component& c, ModifierKeys m)
        {
            auto p = centreOf (c);
            if (&c == &v.getGraph())
                p = { v.getGraph().testPlot().getCentreX(), v.getGraph().testYForDb (getP (*proc, "thresh")) };
            const auto q = p.translated (0.0f, 24.0f);
            c.mouseDown (mouse (c, p, p, false, now, m));
            if (dynamic_cast<Button*> (&c) == nullptr)
                c.mouseDrag (mouse (c, q, p, true, now, m));
            c.mouseUp (mouse (c, q, p, true, now, m));
        };
        std::vector<std::pair<String, Component*>> all;
        for (int i = 0; i < 7; ++i)
            all.push_back ({ v.getKnob (i).getNameLabel().getText(), &v.getKnob (i).getSlider() });
        all.push_back ({ "the threshold line", &v.getGraph() });
        for (auto* c : v.getChildren())
            if (auto* b = dynamic_cast<Button*> (c))
                all.push_back ({ b->getButtonText() + (b == &v.getGearButton() ? "the settings button" : ""), b });
        StringArray moved, dead;
        for (const auto button : { ModifierKeys::rightButtonModifier, ModifierKeys::middleButtonModifier })
            for (auto& [name, c] : all)
            {
                setP (*proc, "thresh", -30.0f);          // (away from the defaults: a double click would show)
                setP (*proc, "gain", 3.0f);
                setP (*proc, "listen", 1.0f);
                theme->setView (ViewId::Full);
                const auto before = state();
                use (*c, ModifierKeys (button));
                const auto p = c == &v.getGraph() ? Point<float> (v.getGraph().testPlot().getCentreX(), v.getGraph().testYForDb (getP (*proc, "thresh"))) : centreOf (*c);
                c->mouseDoubleClick (mouse (*c, p, p, false, now, ModifierKeys (button)));
                if (state() != before)
                    moved.addIfNotAlreadyThere (name);
            }
        expect ("the right and the middle button change nothing on " + String ((int) all.size()) + " controls" + (moved.isEmpty() ? String() : ", but do on: " + moved.joinIntoString (", ")),
                all.size() == 26 && moved.isEmpty());
        // the same movements with the left button do change something: the check above sees a change when there is one
        for (auto& [name, c] : all)
        {
            theme->setView (name == "Full" ? ViewId::Simple : ViewId::Full);
            setP (*proc, "thresh", -30.0f);
            setP (*proc, "listen", name == "Off" ? 1.0f : 0.0f);
            if (name == "A")    proc->setActiveSlot (1);
            if (name == "B")    proc->setActiveSlot (0);
            if (name == "Undo") { v.getRatioButton (0).onClick(); setP (*proc, "ratio", 0.0f); w.tick(); }
            if (name == "Redo") { v.getRatioButton (3).onClick(); proc->undo(); w.tick(); }
            if (name.startsWith ("Copy"))
                continue;                                // (changes the other slot only)
            if (c == static_cast<Component*> (&v.getListenMark()))
            {
                theme->setView (ViewId::Simple);
                setP (*proc, "listen", 1.0f);
                w.tick();
            }
            if (name == "4:1")
                setP (*proc, "ratio", 0.0f);
            const auto before = state();
            use (*c, ModifierKeys (ModifierKeys::leftButtonModifier));
            if (state() == before)
                dead.add (name);
        }
        expect ("  ... with the left button every one of them does something" + (dead.isEmpty() ? String() : ", but not: " + dead.joinIntoString (", ")), dead.isEmpty());
        for (auto* p : proc->getParameters())
            p->setValueNotifyingHost (p->getDefaultValue());
        proc->setActiveSlot (0);
    }

    // Shift, Ctrl and Cmd: a tenth of the way, on every knob and on the line
    theme->setView (ViewId::Full);
    struct Key { const char* name; int flags; };
    const Key keys[] = { { "Shift", ModifierKeys::shiftModifier }, { "Ctrl", ModifierKeys::ctrlModifier }, { "Cmd", ModifierKeys::commandModifier } };
    for (const auto& key : keys)
    {
        const ModifierKeys m (key.flags | ModifierKeys::leftButtonModifier);
        StringArray wrong;
        for (int i = 0; i < 7; ++i)
        {
            auto& sl = v.getKnob (i).getSlider();
            const auto c = centreOf (sl);
            toDefault (knobIds[i]);
            const float from = normal (knobIds[i]);
            sl.mouseDown (mouse (sl, c, c, false, now, m));
            sl.mouseDrag (mouse (sl, c.translated (0.0f, 50.0f), c, true, now, m));
            sl.mouseUp (mouse (sl, c.translated (0.0f, 50.0f), c, true, now, m));
            if (std::abs (from - normal (knobIds[i]) - 0.02f) > 0.006f)          // 50 px are a fifth of the way
                wrong.add (v.getKnob (i).getNameLabel().getText() + " " + String (from - normal (knobIds[i]), 3));
            toDefault (knobIds[i]);
        }
        // with the wheel ten notches go as far as one without the key
        for (int i = 0; i < 7; ++i)
        {
            auto& sl = v.getKnob (i).getSlider();
            const auto c = centreOf (sl);
            float end[2] {};
            for (int n = 0; n < 2; ++n)
            {
                toDefault (knobIds[i]);
                when += 5000;
                for (int k = 0; k < (n == 0 ? 1 : 10); ++k)
                    sl.mouseWheelMove (mouse (sl, c, c, false, Time (when += 60), ModifierKeys (n == 0 ? 0 : key.flags)), wheelBy (-kNotch));
                end[n] = normal (knobIds[i]);
            }
            const float def = proc->apvts.getParameter (knobIds[i])->getDefaultValue();
            if (end[0] > def - 0.03f || std::abs (end[1] - end[0]) > 0.012f)
                wrong.add (v.getKnob (i).getNameLabel().getText() + " with the wheel (" + String (def - end[0], 3) + ", ten with the key " + String (def - end[1], 3) + ")");
            toDefault (knobIds[i]);
        }
        auto& gv = v.getGraph();
        setP (*proc, "thresh", -30.0f);
        const float pxPerDb = gv.testPlot().getHeight() / 86.0f;
        const Point<float> on { gv.testPlot().getCentreX(), gv.testYForDb (-30.0f) };
        gv.mouseDown (mouse (gv, on, on, false, now, m));
        gv.mouseDrag (mouse (gv, on.translated (0.0f, 40.0f), on, true, now, m));
        gv.mouseUp (mouse (gv, on.translated (0.0f, 40.0f), on, true, now, m));
        const float moved = -30.0f - getP (*proc, "thresh");
        if (std::abs (moved - 4.0f / pxPerDb) > 0.1f)
            wrong.add ("the threshold line " + String (moved, 1) + " dB instead of " + String (4.0f / pxPerDb, 1));
        expect (String (key.name) + " held: a tenth of the way, on every knob and on the line" + (wrong.isEmpty() ? String() : ", but not: " + wrong.joinIntoString (", ")), wrong.isEmpty());
        toDefault ("thresh");
    }

    // a value being typed stays in the middle of its box
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        auto& box = v.getThreshKnob().getValueLabel();
        box.showEditor();
        const auto shot = w.shoot();
        const auto area = v.getLocalArea (&box, box.getLocalBounds()).toFloat();
        const auto typed = shot.in (area);
        const float off = typed.empty() ? 1000.0f : typed[0]->box.getCentreX() - area.getCentreX();
        expect (nameOf (view) + ": a value being typed stays in the middle of its box (off by " + String (off, 1) + " px)", typed.size() == 1 && std::abs (off) < 4.0f);
        box.hideEditor (true);
        deliver();
    }
}

void testDisplays()
{
    say ("displays:");
    SharedResourcePointer<ThemeManager> theme;
    theme->setView (ViewId::Full);

    // the numbers over the meters: the highest value of the last 1.5 s, not one moment's
    {
        auto feed = [] (MeterView& m, double ms, float in, float out, float gr)
        {
            const float i2[] = { in, in - 3.0f }, o2[] = { out - 2.0f, out };
            m.setValues (i2, o2, gr, true, 1.0f / 60.0f, ms);
        };
        MeterView exact;
        for (int i = 0; i <= 97; ++i)
            feed (exact, 1000.0 + i * 1000.0 / 60.0, i == 1 ? 0.0f : i == 85 ? -3.0f : -40.0f, i == 1 ? -1.0f : i == 85 ? -4.0f : -40.0f, i == 1 ? 12.0f : i == 85 ? 9.0f : 0.0f);
        expect ("0 dBFS at 0.02 s, -3 dBFS at 1.42 s, otherwise -40: at 1.62 s IN says " + String (exact.testHold (0), 1) + " (-3), OUT " + String (exact.testHold (2), 1)
                    + " (-4), GR " + String (exact.testHold (1), 1) + " (9)",
                exact.testHold (0) == -3.0f && exact.testHold (2) == -4.0f && exact.testHold (1) == 9.0f);
        MeterView m;
        Random rnd (7);
        struct Update { double ms; float v[3]; };
        std::vector<Update> past;
        double ms = 1000.0;
        int wrong = 0, looked = 0;
        for (int i = 0; i < 4000; ++i)
        {
            ms += 8.0 + 40.0 * rnd.nextDouble() * rnd.nextDouble();
            const Update u { ms, { -50.0f * rnd.nextFloat(), -50.0f * rnd.nextFloat(), 20.0f * rnd.nextFloat() } };
            past.push_back (u);
            feed (m, ms, u.v[0], u.v[1], u.v[2]);
            float top[3] { -200.0f, -200.0f, -200.0f };
            for (size_t k = past.size(); k-- > 0 && past[k].ms >= ms - 1500.0;)
                for (int c = 0; c < 3; ++c)
                    top[c] = jmax (top[c], past[k].v[c]);
            ++looked;
            wrong += m.testHold (0) != top[0] || m.testHold (2) != top[1] || m.testHold (1) != top[2] ? 1 : 0;
        }
        expect ("changing levels: not the highest value of the last 1.5 s in " + String (wrong) + " of " + String (looked) + " updates", wrong == 0);
    }

    // audio in bursts far apart (two blocks of 8192 at 44.1 kHz: 372 ms), then the audio stops; the blocks of a burst arrive
    // together, or two updates of the window apart
    for (const int apart : { 0, 2 })
    {
        auto p = std::make_unique<HanamiAudioProcessor>();
        p->setPlayConfigDetails (2, 2, kRate, 8192);
        p->prepareToPlay (kRate, 8192);
        setP (*p, "thresh", -30.0f);
        Window w (*p);
        auto& v = *w.view;
        AudioBuffer<float> buf (2, 8192);
        MidiBuffer midi;
        double audio = w.ms;
        int pos = 0, dips = 0, seen = 0;
        float low[3] { 100.0f, 100.0f, 100.0f }, high[3] { -200.0f, -200.0f, -200.0f };
        for (int burst = 0; burst < 27; ++burst)
        {
            auto look = [&]
            {
                w.tick();
                if (burst < 3)
                    return;
                const float now[] = { v.getMeters().testIn (0), v.getGraph().testLatestIn(), v.getGraph().testLatestGr() };
                ++seen;
                dips += now[1] < -20.0f ? 1 : 0;
                for (int k = 0; k < 3; ++k) { low[k] = jmin (low[k], now[k]); high[k] = jmax (high[k], now[k]); }
            };
            for (int b = 0; b < 2; ++b)
            {
                for (int i = 0; i < 8192; ++i, ++pos)
                    for (int c = 0; c < 2; ++c)
                        buf.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * pos / kRate));
                p->processBlock (buf, midi);
                for (int t = 0; b == 0 && t < apart; ++t)
                    look();
            }
            audio += 2 * 8192 * 1000.0 / kRate;
            while (w.ms + 1000.0 / 60.0 <= audio)
                look();
        }
        expect ("a steady tone in bursts 372 ms apart, " + String (apart == 0 ? "all at once" : "each over three updates") + ": IN bar " + String (low[0], 1) + " .. " + String (high[0], 1) + ", IN trace " + String (low[1], 1) + " .. " + String (high[1], 1)
                    + ", GR trace " + String (low[2], 1) + " .. " + String (high[2], 1) + " dB; at the floor " + String (100 * dips / jmax (1, seen)) + " % of the time",
                high[0] - low[0] < 0.3f && high[1] - low[1] < 0.3f && high[2] - low[2] < 0.3f);
        w.tick (150);
        expect ("  ... and they fall once the audio stops: after 2.5 s IN bar " + String (v.getMeters().testIn (0), 1) + ", IN trace " + String (v.getGraph().testLatestIn(), 1),
                v.getMeters().testIn (0) < -40.0f && v.getGraph().testLatestIn() < -100.0f);
    }

    // samples that are numbers and no sound (1e38, something broken in front of the plug-in): the meters come back from them
    {
        auto after = [&] (bool broken)
        {
            auto p = makeProcessor();
            setP (*p, "thresh", -30.0f);
            Window w (*p);
            if (broken)
                w.play ([] (int) { return 1.0e38f; }, 0.2);
            w.play (sine (0.125f), 4.0);
            auto& m = w.view->getMeters();
            return std::array<float, 6> { m.testIn (0), m.testGr(), m.testOut (0), m.testHold (0), m.testHold (1), m.testHold (2) };
        };
        const auto a = after (false), b = after (true);
        String said;
        bool same = true;
        for (size_t k = 0; k < a.size(); ++k)
        {
            said << (k == 0 ? "bars " : k == 3 ? " dB, numbers " : ", ") << String (b[k], 1) << " (" << String (a[k], 1) << ")";
            same = same && std::abs (a[k] - b[k]) < 0.2f;
        }
        expect ("samples of 1e38 for 0.2 s, then four seconds of a tone at -18 dBFS: " + said, same);
    }

    // a reduction beyond 24 dB still has a place on the scale, and the scale says which
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        auto p = makeProcessor();
        setP (*p, "ratio", 3.0f);
        Window w (*p);
        auto& v = *w.view;
        auto& gv = v.getGraph();
        auto labels = [&]
        {
            std::vector<std::pair<float, float>> found;          // dB, y in the graph
            const auto at = gv.getBounds().toFloat();
            const auto shot = w.shoot();
            for (const auto* t : shot.in (at.withLeft (at.getX() + gv.testPlot().getRight() + 1.0f)))
                if (t->text.trim().containsOnly ("-0123456789"))
                    found.push_back ({ -t->text.getFloatValue(), t->box.getCentreY() - at.getY() });
            return found;
        };
        for (const float thresh : { -24.0f, -50.0f, -80.0f })
        {
            setP (*p, "thresh", thresh);
            w.play (sine (0.9f), 7.0);
            const float gr = gv.testLatestGr();
            const auto scale = labels();
            float deepest = 0.0f, off = 0.0f;
            for (const auto& [db, y] : scale)
            {
                deepest = jmax (deepest, db);
                off = jmax (off, std::abs (y - gv.testYForGr (db)));
            }
            const auto bar = v.getMeters().testBar (1);
            const auto im = v.getMeters().createComponentSnapshot (v.getMeters().getLocalBounds(), true, 1.0f, SoftwareImageType());
            const int x = roundToInt (bar.getCentreX());
            int filled = 0;
            for (int y = roundToInt (bar.getY()) + 1; y < roundToInt (bar.getBottom()) - 1; ++y)
                filled += im.getPixelAt (x, y) != hanami::pal().meterWell ? 1 : 0;
            const float inBar = deepest * (float) filled / jmax (1.0f, bar.getHeight() - 2.0f);
            expect (nameOf (view) + ": " + String (gr, 1) + " dB of reduction: the scale goes to " + String (deepest, 0) + ", " + String ((int) scale.size())
                        + " figures at their places (off by " + String (off, 1) + " px), the bar shows " + String (inBar, 1),
                    scale.size() == 4 && deepest >= gr && deepest <= jmax (24.0f, 2.0f * gr) && off < 2.0f && std::abs (inBar - gr) < 0.04f * deepest);
        }
        setP (*p, "thresh", 6.0f);
        w.play (sine (0.1f), 7.0);
        const auto scale = labels();
        expect (nameOf (view) + ": 6 s after the last deep reduction the scale is back at 24", scale.size() == 4 && std::abs (scale.back().first) + std::abs (scale.front().first) == 30.0f);
    }

    // a level that reaches 0 dBFS stands on red, bypassed or not
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        for (const bool bypassed : { false, true })
        {
            auto p = makeProcessor();
            setP (*p, "thresh", 6.0f);
            setP (*p, "bypass", bypassed ? 1.0f : 0.0f);
            Window w (*p);
            auto& mv = w.view->getMeters();
            auto red = [&] (int col)
            {
                const auto im = mv.createComponentSnapshot (mv.getLocalBounds(), true, 1.0f, SoftwareImageType());
                int n = 0;
                for (int y = 0; y < roundToInt (mv.testBar (0).getY()) - 2; ++y)
                    for (int x = col == 0 ? 0 : im.getWidth() / 2; x < (col == 0 ? im.getWidth() / 2 : im.getWidth()); ++x)
                        n += im.getPixelAt (x, y).withAlpha (1.0f) == hanami::pal().over ? 1 : 0;
                return n;
            };
            auto square = [] (float level) { return [level] (int i) { return (i / 100) % 2 == 0 ? level : -level; }; };
            w.play (square (1.0f), 0.5);
            const int in = red (0), out = red (2);
            const float held = mv.testHold (0), heldOut = mv.testHold (2);
            w.play (square (0.98f), 2.5);
            expect (nameOf (view) + (bypassed ? ", bypassed" : "") + ": IN " + String (held, 2) + (bypassed ? ", OUT " + String (heldOut, 2) : String())
                        + " dBFS stands on red (" + String (in) + (bypassed ? ", " + String (out) : String()) + " px), -0.2 dBFS does not (" + String (red (0)) + ")",
                    in > 100 && (! bypassed || out > 100) && red (0) == 0);
        }
    }

    // Auto Gain at its limit says so, and there is room for it
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        auto p = makeProcessor();
        Window w (*p);
        w.size (HanamiAudioProcessorEditor::kMinWidth, HanamiAudioProcessorEditor::kMinHeight);
        p->autoGainDb.store (24.0f);
        p->autoGainAtMax.store (true);
        w.tick();
        expectText (nameOf (view) + ": Auto Gain at its limit", w.view->getAutoGainValue().getText(), "+24.0 dB (max)");
        const auto bad = probe::collisions (w.shoot());
        expect ("  ... fits its place in the smallest window " + bad.joinIntoString (" / "), bad.isEmpty() && w.shoot().has ("(max)"));
        p->autoGainAtMax.store (false);
        w.tick();
        expectText ("  ... 24 dB without the limit", w.view->getAutoGainValue().getText(), "+24.0 dB");
    }

    // Copy: Undo can take it back, and is lit in the same moment
    {
        auto p = makeProcessor(), q = makeProcessor();
        p->setActiveSlot (1);
        setP (*p, "thresh", -40.0f);
        MemoryBlock mb;
        p->getStateInformation (mb);
        q->setStateInformation (mb.getData(), (int) mb.getSize());       // two different slots and an empty history
        Window w (*q);
        w.tick();
        const bool dark = ! w.view->getUndoButton().isEnabled();
        w.view->getCopyButton().onClick();
        expect ("Copy: the Undo button is lit at once", dark && w.view->getUndoButton().isEnabled());
        const auto hint = w.view->hintFor (&w.view->getCopyButton());
        expect ("  ... and the hint says that Undo takes it back: " + hint, hint.contains ("Undo"));
    }
}

//==============================================================================
// Nothing opens larger than the screen. The screen is given by the test: what this machine has does not matter.
void testScreen()
{
    say ("small screens:");
    SharedResourcePointer<ThemeManager> theme;
    using Editor = HanamiAudioProcessorEditor;
    const Rectangle<int> large (0, 0, 8000, 8000);
    struct Case { int w, h; float scale; int storedW, storedH; };
    const Case cases[] = { { 1920, 1040, 1.0f, kDefaultW, kDefaultH }, { 1920, 1040, 1.5f, kDefaultW, kDefaultH }, { 1920, 1040, 2.0f, kDefaultW, kDefaultH }, { 1366, 728, 1.0f, kDefaultW, kDefaultH },
                           { 1366, 728, 2.0f, kDefaultW, kDefaultH }, { 1024, 560, 1.0f, kDefaultW, kDefaultH }, { 2560, 1400, 2.0f, kDefaultW, kDefaultH }, { 1280, 680, 0.75f, 1600, 1036 },
                           { 3840, 2080, 2.0f, 1600, 1036 }, { 1920, 1040, 1.25f, 1500, 900 } };
    for (const auto& c : cases)
    {
        auto proc = makeProcessor();
        proc->uiWidth = c.storedW;
        proc->uiHeight = c.storedH;
        theme->setScale (c.scale);
        Editor::setWorkAreaForTesting ({ 0, 0, c.w, c.h });
        Window w (*proc);
        const int width = w.ed->getWidth(), height = w.ed->getHeight();
        const float used = (float) width / (float) jmax (1, w.view->getWidth());
        const int wantW = roundToInt ((float) c.storedW * c.scale), wantH = roundToInt ((float) c.storedH * c.scale);
        const bool fits = wantW <= c.w && wantH <= c.h - 80;
        const auto what = String (c.w) + " x " + String (c.h) + ", UI Scale " + String (roundToInt (c.scale * 100.0f)) + " %, stored " + String (c.storedW) + " x " + String (c.storedH) + ": ";
        expect (what + String (width) + " x " + String (height) + " at " + String (roundToInt (used * 100.0f)) + " %",
                fits ? width == wantW && height == wantH
                     : width <= c.w && height <= c.h - 80 && w.view->getWidth() >= Editor::kMinWidth && w.view->getHeight() >= Editor::kMinHeight
                           // the scale gives way only when the smallest window does not fit
                           && (used > c.scale - 0.01f || (float) Editor::kMinWidth * c.scale > (float) c.w || (float) Editor::kMinHeight * c.scale > (float) (c.h - 80))
                           // and no more is given away than has to be
                           && (width > c.w - 4 || height > c.h - 84 || w.view->getWidth() >= c.storedW - 1));
        const auto bad = probe::collisions (probe::shoot (*w.ed, 1.0f, used));
        expect ("  ... everything in its place " + bad.joinIntoString (" / "), bad.isEmpty());
        w.tick (3);
        // a chosen scale that does not fit: the bar at the bottom says so for a while
        {
            auto& bar = w.view->getHintLabel();
            const auto said = bar.getText(), chosen = String (roundToInt (c.scale * 100.0f)) + " %";
            const float saidScale = said.upToFirstOccurrenceOf ("%", false, false).retainCharacters ("0123456789").getFloatValue();
            const float width12 = kWiderLetters * hanami::textWidth (bar.getFont(), said);
            w.tick (400);
            if (used < c.scale - 0.004f)
                expect ("  ... the bar says so: " + said, std::abs (saidScale - 100.0f * used) < 1.0f && said.contains (chosen) && width12 <= (float) bar.getWidth() && bar.getText() != said
                                                              && bar.getText() == w.view->hintFor (nullptr));
            else
                expect ("  ... nothing to say about that", said == w.view->hintFor (nullptr) && bar.getText() == said);
        }
        w.close();
        w.open();
        MemoryBlock mb;
        proc->getStateInformation (mb);
        const auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        expect ("  ... opened again the same; the project keeps its size, the settings their scale",
                w.ed->getWidth() == width && w.ed->getHeight() == height && xml->getIntAttribute ("uiW") == c.storedW && xml->getIntAttribute ("uiH") == c.storedH
                    && theme->getScale() == c.scale && ThemeManager::loadSavedScale() == c.scale);
        w.close();
        Editor::setWorkAreaForTesting (large);
        w.open();
        expect ("  ... on a large screen it has its own size again", w.ed->getWidth() == wantW && w.ed->getHeight() == wantH);
    }
    // pulled at the corner on the small screen: that is a choice
    {
        auto proc = makeProcessor();
        theme->setScale (1.0f);
        Editor::setWorkAreaForTesting ({ 0, 0, 1366, 728 });
        Window w (*proc);
        const int height = w.ed->getHeight();
        w.ed->setSize (1000, height);
        expect ("pulled narrower on the small screen: the width is stored, the height stays the project's (" + String (proc->uiWidth) + " x " + String (proc->uiHeight) + ")",
                proc->uiWidth == 1000 && proc->uiHeight == kDefaultH);
        w.ed->setSize (1000, 620);
        expect ("  ... then the height too (" + String (proc->uiWidth) + " x " + String (proc->uiHeight) + ")", proc->uiWidth == 1000 && proc->uiHeight == 620);
        // another scale picked in the open window
        theme->setScale (2.0f);
        w.tick();
        expect ("200 % picked there: " + String (w.ed->getWidth()) + " x " + String (w.ed->getHeight()) + ", inside the screen, and the bar says why",
                w.ed->getWidth() <= 1366 && w.ed->getHeight() <= 648 && w.view->getHintLabel().getText().contains ("200 %"));
        theme->setScale (1.0f);
        w.tick();
        expect ("  ... and back to 100 %: 1000 x 620, nothing more to say",
                w.ed->getWidth() == 1000 && w.ed->getHeight() == 620 && w.view->getHintLabel().getText() == w.view->hintFor (nullptr));
    }
    Editor::setWorkAreaForTesting (large);
    theme->setScale (1.0f);
}

//==============================================================================
// Text and shapes, measured on the picture of the window.
struct Worst
{
    float height = 1000.0f;                         // em px
    double contrast = 1000.0, greyed = 1000.0;      // greyed: a button that cannot be clicked just now
    String smallest, faintest, faintestGreyed;
};
enum class Kind { name, value, caption, other };

// The pass marks for letters, in em px at 100 %: what a text program calls "15 px". (JUCE's own font height is ascent +
// descent, 1.33 times that with Malgun Gothic: not the measure used here.)
float neededFor (Kind kind, bool simple)
{
    return kind == Kind::name    ? (simple ? 18.0f : 14.0f)
         : kind == Kind::value   ? (simple ? 20.0f : 14.0f)
         : kind == Kind::caption ? 15.0f                         // and the bar at the bottom
                                 : (simple ? 13.0f : 12.5f);     // figures at scales, buttons, everything else
}

Kind kindOf (MainView& v, const probe::Text& t, float uiScale, bool& enabled)
{
    auto* c = v.getComponentAt ((t.box.getCentre() / uiScale).toInt());
    enabled = c == nullptr || c->isEnabled();
    auto within = [c] (Component& p) { return c == &p || p.isParentOf (c); };
    for (int i = 0; i < 7; ++i)
    {
        auto& k = v.getKnob (i);
        if (within (k.getNameLabel()))    return Kind::name;
        if (within (k.getValueLabel()))   return Kind::value;
        if (within (k.getCaptionLabel())) return Kind::caption;
    }
    for (int i = 0; i < hanami::kNumRatios; ++i)
        if (c == &v.getRatioButton (i))
            return Kind::value;
    if (c == &v.getRatioLabel() || c == &v.getAutoGainLabel())
        return Kind::name;
    if (c == &v.getAutoGainValue())
        return Kind::value;
    if (c == &v.getRatioCaption() || c == &v.getAutoGainCaption() || c == &v.getHintLabel())
        return Kind::caption;
    return Kind::other;
}

void measureTexts (Window& w, const String& state, Worst& worst)
{
    const auto shot = w.shoot();
    const bool simple = w.view->getShownView() == ViewId::Simple;
    StringArray bad;
    int n = 0;
    for (const auto& t : shot.texts)
    {
        bool enabled = true;
        const auto kind = kindOf (*w.view, t, w.theme->getScale(), enabled);
        const float need = neededFor (kind, simple);
        const bool bold = ! simple || (kind != Kind::name && kind != Kind::value) || t.bold;
        ++n;
        if (t.height < need - 0.01f || ! bold || t.contrast < (enabled ? 4.5 : 3.0))
            bad.add (probe::describe (t));
        if (t.height < worst.height)      { worst.height = t.height; worst.smallest = t.text; }
        if (enabled && t.contrast < worst.contrast)  { worst.contrast = t.contrast; worst.faintest = t.text; }
        if (! enabled && t.contrast < worst.greyed)  { worst.greyed = t.contrast; worst.faintestGreyed = t.text; }
    }
    expect (state + ": " + String (n) + " texts, all large enough and with enough contrast", n >= 25 && bad.isEmpty());
    for (const auto& b : bad)
        say ("       " + b);
}

// a horizontal line in the picture: its contrast against what is above and below it, and how thick it is
struct LineInk { double contrast = 0.0, thickness = 0.0; };
LineInk lineAt (const Image& im, int x, float y)
{
    const int centre = roundToInt (y);
    auto px = [&] (int yy) { return im.getPixelAt (x, yy).withAlpha (1.0f); };
    int best = centre;
    double most = 0.0;
    const auto above = px (centre - 7), below = px (centre + 7);
    for (int yy = centre - 2; yy <= centre + 2; ++yy)
        if (const double c = jmin (probe::contrast (px (yy), above), probe::contrast (px (yy), below)); c > most)
        {
            most = c;
            best = yy;
        }
    LineInk ink { most, 0.0 };
    const auto line = px (best);
    auto distance = [] (Colour a, Colour b) { return std::abs (a.getFloatRed() - b.getFloatRed()) + std::abs (a.getFloatGreen() - b.getFloatGreen()) + std::abs (a.getFloatBlue() - b.getFloatBlue()); };
    for (int yy = best - 4; yy <= best + 4; ++yy)
        ink.thickness += jlimit (0.0, 1.0, (double) distance (px (yy), yy < best ? above : below) / jmax (0.01, (double) distance (line, yy < best ? above : below)));
    return ink;
}

void measureShapes (Window& w, const String& state)
{
    auto& v = *w.view;
    const auto im = w.ed->createComponentSnapshot (w.ed->getLocalBounds(), true, 1.0f, SoftwareImageType());
    auto px = [&im] (Point<float> p) { return im.getPixelAt (roundToInt (p.x), roundToInt (p.y)).withAlpha (1.0f); };
    auto& gv = v.getGraph();
    auto& mv = v.getMeters();

    // the traces lie level (a steady tone): each one against the picture above and below it
    const auto at = gv.getPosition().toFloat();
    const int x = roundToInt (at.x + gv.testPlot().getX() + gv.testPlot().getWidth() * 0.62f);
    struct Line { const char* name; float y; };
    const Line lines[] = { { "IN", gv.testYForDb (gv.testLatestIn()) }, { "OUT", gv.testYForDb (gv.testLatestOut()) },
                           { "GR", gv.testYForGr (gv.testLatestGr()) }, { "threshold", gv.testYForDb (getP (w.proc, "thresh")) } };
    String said;
    bool ok = true;
    for (const auto& l : lines)
    {
        const auto ink = lineAt (im, x, at.y + l.y);
        said << l.name << " " << String (ink.contrast, 1) << ":1 " << String (ink.thickness, 1) << " px, ";
        ok = ok && ink.contrast >= 3.0 && ink.thickness >= 1.9;
    }
    // meter bars against their wells
    for (int col = 0; col < 3; ++col)
    {
        const auto bar = mv.testBar (col).translated ((float) mv.getX(), (float) mv.getY());
        const auto top = px ({ bar.getCentreX(), bar.getY() + 4.0f }), bottom = px ({ bar.getCentreX(), bar.getBottom() - 4.0f });
        const double c = probe::contrast (top, bottom);
        said << "meter " << (col == 0 ? "IN " : col == 1 ? "GR " : "OUT ") << String (c, 1) << ":1, ";
        ok = ok && c >= 3.0;
    }
    // knobs: the pointer against the body, the arc against its track
    double pointer = 100.0, arc = 100.0;
    for (int i = 0; i < 7; ++i)
    {
        auto& sl = v.getKnob (i).getSlider();
        if (! v.getKnob (i).isVisible())
            continue;
        const auto centre = v.getLocalArea (&sl, sl.getLocalBounds()).toFloat().getCentre();
        const float radius = (float) jmin (sl.getWidth(), sl.getHeight()) * 0.5f - 3.0f;
        const float bodyR = radius - jlimit (3.0f, 6.0f, radius * 0.11f) - 5.0f;
        const float start = MathConstants<float>::pi * 1.25f, range = MathConstants<float>::pi * 1.5f;
        const float pos = (float) sl.valueToProportionOfLength (sl.getValue()), angle = start + pos * range;
        auto on = [&] (float r, float a) { return px (centre.getPointOnCircumference (r, a)); };
        pointer = jmin (pointer, probe::contrast (on (bodyR - 4.0f - bodyR * 0.21f, angle), on (bodyR - 4.0f - bodyR * 0.21f, angle + 0.6f)));
        const bool bipolar = sl.getProperties()["bipolar"];
        if (pos > 0.12f && pos < 0.88f && ! bipolar)
            arc = jmin (arc, probe::contrast (on (radius - 3.0f, angle - 0.25f), on (radius - 3.0f, angle + 0.25f)));
    }
    said << "pointers " << String (pointer, 1) << ":1, arcs " << String (arc, 1) << ":1";
    expect (state + ": " + said, ok && pointer >= 3.0 && arc >= 3.0);
}

void expectClean (Window& w, const String& state)
{
    const auto bad = probe::collisions (w.shoot());
    expect (state + ": no text cut off, shortened, painted over or on another one", bad.isEmpty());
    for (int i = 0; i < jmin (8, bad.size()); ++i)
        say ("       " + bad[i]);
}

void testLook()
{
    say ("measured on the picture:");
    SharedResourcePointer<ThemeManager> theme;
    // the instrument itself: it has to find what is wrong
    {
        struct Bad : Component
        {
            void paint (Graphics& g) override
            {
                g.fillAll (Colours::white);
                g.setColour (Colours::black);
                g.setFont (hanami::uiFont (15.0f));
                g.drawText ("too long", Rectangle<int> (100, 10, 40, 20), Justification::centredLeft, true);
                g.drawText ("one", Rectangle<int> (10, 40, 60, 20), Justification::centredLeft, false);
                g.drawText ("two", Rectangle<int> (14, 42, 60, 20), Justification::centredLeft, false);
                g.setColour (Colour (0xff777777));
                g.drawText ("grey", Rectangle<int> (100, 40, 60, 20), Justification::centredLeft, false);
                g.setColour (Colours::black);
                g.drawText ("under a bar", Rectangle<int> (10, 70, 120, 20), Justification::centredLeft, false);
                g.fillRect (20, 70, 12, 20);
                g.reduceClipRegion (10, 10, 50, 20);
                g.drawText ("cut at the end", Rectangle<int> (10, 10, 150, 20), Justification::centredLeft, false);
            }
        };
        Bad b;
        b.setSize (200, 100);
        const auto shot = probe::shoot (b);
        const auto found = probe::collisions (shot).joinIntoString ("\n");
        const auto* grey = shot.find ("grey");
        expect ("the instrument: finds a text cut off, one shortened, two on top of each other and one painted over, reads 15 em px and 4.48:1",
                found.contains ("cut off: \"cut at the end") && found.contains ("shortened: \"") && found.contains ("over each other: \"one")
                    && found.contains ("painted over: \"under a bar") && grey != nullptr && std::abs (grey->height - 15.0f) < 0.01f
                    && std::abs (grey->contrast - 4.48) < 0.02 && ! found.contains ("grey"));
        if (! found.contains ("cut off") || ! found.contains ("shortened"))
            say (found);
    }

    // Letters and digits stand in the middle of a line, on a Mac too, whose font has them higher in it. (Here Arial stands in for that font.)
    {
        // the middle of what is drawn of "H0" under the middle of its box, in em (lift: by how much the letters stand over the baseline)
        auto belowMiddle = [] (const Font& f, float lift = 0.0f)
        {
            Image im (Image::RGB, 300, 200, true, SoftwareImageType());
            {
                Graphics g (im);
                g.fillAll (Colours::white);
                g.setColour (Colours::black);
                g.setFont (f);
                g.addTransform (AffineTransform::translation (0.0f, -lift * f.getHeightInPoints()));
                g.drawText ("H0", 0, 0, 300, 200, Justification::centred, false);
            }
            int top = 200, bottom = 0;
            for (int y = 0; y < 200; ++y)
                for (int x = 0; x < 300; ++x)
                    if (im.getPixelAt (x, y).getBrightness() < 0.5f)
                    {
                        top = jmin (top, y);
                        bottom = jmax (bottom, y + 1);
                    }
            return (0.5f * (float) (top + bottom) - 100.0f) / f.getHeightInPoints();
        };
        for (const bool bold : { false, true })
        {
            const auto options = FontOptions ("Arial", 100.0f, bold ? Font::bold : Font::plain);
            const auto capital = hanami::capitalOf (options);
            const Font raw (options), centred (hanami::withCapitalsCentred (options, capital)), own = hanami::uiFont (100.0f, bold);
            const float a = belowMiddle (raw), b = belowMiddle (centred), c = belowMiddle (own);
            expect (String (bold ? "bold" : "plain") + ": capitals and digits under the middle of the line by " + String (c, 3) + " em, another font's by " + String (a, 3) + ", centred "
                        + String (b, 3) + " (height " + String (centred.getHeightInPoints() - raw.getHeightInPoints(), 3) + ", width " + String (hanami::textWidth (centred, "HANAMI") - hanami::textWidth (raw, "HANAMI"), 3) + ")",
                    std::abs (c - 0.067f) < 0.02f && a < 0.03f && std::abs (b - c) < 0.02f && std::abs (centred.getHeightInPoints() - raw.getHeightInPoints()) < 0.01f
                        && std::abs (centred.getHeight() - raw.getHeight()) < 0.01f && std::abs (hanami::textWidth (centred, "HANAMI") - hanami::textWidth (raw, "HANAMI")) < 0.1f);
            // the capitals of the Mac's font (Apple SD Gothic Neo) stand about 0.04 em over the baseline
            for (const float lift : { 0.04f, -0.04f })
            {
                const float d = belowMiddle (Font (hanami::withCapitalsCentred (options, capital.translated (0.0f, -lift))), lift);
                expect ("  ... capitals that stand " + String (lift, 2) + " em over the baseline end at the same place: " + String (d, 3), std::abs (d - b) < 0.012f);
            }
        }
    }

    auto proc = makeProcessor();
    setP (*proc, "thresh", -30.0f);
    Window w (*proc);
    auto& v = *w.view;
    struct Size { int w, h; };
    const Size smallest { HanamiAudioProcessorEditor::kMinWidth, HanamiAudioProcessorEditor::kMinHeight },
               largest { HanamiAudioProcessorEditor::kMaxWidth, HanamiAudioProcessorEditor::kMaxHeight }, usual { kDefaultW, kDefaultH };
    auto everything = [] (Window& win, bool on)
    {
        setP (win.proc, "knee", on ? 24.0f : 6.0f);
        setP (win.proc, "attack", on ? 100.0f : 10.0f);
        setP (win.proc, "release", on ? 500.0f : 100.0f);
        setP (win.proc, "listen", on ? 2.0f : 0.0f);
        setP (win.proc, "autogain", on ? 1.0f : 0.0f);
        setP (win.proc, "gain", on ? -12.0f : 0.0f);
        setP (win.proc, "harm", on ? 200.0f : 100.0f);
        win.tick();
    };
    auto everythingOn = [&] (bool on) { everything (w, on); };

    for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
        for (const auto view : { ViewId::Simple, ViewId::Full })
        {
            theme->setTheme (id);
            theme->setView (view);
            const auto what = nameOf (view) + ", " + nameOf (id);
            Worst worst;
            w.size (usual.w, usual.h);
            v.getThreshKnob().getSlider().setValue (-30.0, sendNotificationSync);      // (one Undo step: the button is on)
            w.play (sine (0.15f), 7.0);
            measureTexts (w, what, worst);
            measureShapes (w, what);
            setP (*proc, "bypass", 1.0f);
            everythingOn (true);
            w.play (sine (1.6f), 1.0);
            measureTexts (w, what + ", bypassed, Listen Harmonics, above 0 dBFS", worst);
            {
                const auto im = w.ed->createComponentSnapshot (w.ed->getLocalBounds(), true, 1.0f, SoftwareImageType());
                int red = 0;
                const auto area = v.getMeters().getBounds();
                for (int y = area.getY(); y < area.getBottom(); ++y)
                    for (int x = area.getX(); x < area.getRight(); ++x)
                        red += im.getPixelAt (x, y).withAlpha (1.0f) == hanami::pal().over ? 1 : 0;
                expect (what + ": above 0 dBFS the number stands on red (" + String (red) + " px)", red > 300);
            }
            setP (*proc, "bypass", 0.0f);
            everythingOn (false);
            w.size (smallest.w, smallest.h);
            w.play (sine (0.25f), 0.2);
            measureTexts (w, what + ", smallest window", worst);
            say ("  SMALLEST TEXT " + what + ": " + String (worst.height, 1) + " em px (" + worst.smallest + "), LOWEST CONTRAST " + String (worst.contrast, 2) + ":1 (" + worst.faintest
                 + "), greyed out " + String (worst.greyed, 2) + ":1 (" + worst.faintestGreyed + ")");
        }
    theme->setTheme (ThemeId::Sakura);

    // the settings menu
    for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
    {
        theme->setTheme (id);
        Component stage;
        stage.setSize (w.ed->getWidth(), w.ed->getHeight());
        v.showSettingsMenu (&stage);
        const auto shot = probe::shoot (stage);
        StringArray bad;
        for (const auto& t : shot.texts)
            if (t.height < 13.0f || t.contrast < 4.5)
                bad.add (probe::describe (t));
        expect ("settings menu, " + nameOf (id) + ": " + String ((int) shot.texts.size()) + " texts of 13 em px or more, 4.5:1 or more " + bad.joinIntoString (" / "),
                shot.texts.size() >= 9 && bad.isEmpty());
        PopupMenu::dismissAllActiveMenus();
        deliver (60);
    }
    theme->setTheme (ThemeId::Sakura);

    say ("every size and scale:");
    const Size sizes[] = { smallest, { 920, 596 }, usual, { 1400, 896 }, largest, { smallest.w, largest.h }, { largest.w, smallest.h } };
    auto atEverySize = [&] (Window& win, const String& what)
    {
        for (const bool on : { false, true })
        {
            everything (win, on);
            for (const auto& s : sizes)
            {
                win.size (s.w, s.h);
                win.play (sine (on ? 1.6f : 0.25f), 0.1);
                if (on)
                {
                    win.proc.autoGainDb.store (24.0f);         // the longest text it can have
                    win.proc.autoGainAtMax.store (true);
                    win.tick();
                }
                expectClean (win, what + " " + String (s.w) + " x " + String (s.h) + (on ? ", everything on" : ""));
            }
        }
    };
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        atEverySize (w, nameOf (view));
        {
            // the same with the wider letters of a Mac
            hanami::setFontStretchForTesting (kWiderLetters);
            auto other = makeProcessor();
            setP (*other, "thresh", -80.0f);
            Window wide (*other);
            atEverySize (wide, nameOf (view) + ", letters " + String (kWiderLetters, 2) + " times as wide,");
            hanami::setFontStretchForTesting (1.0f);
        }
        for (const float scale : { 0.75f, 1.25f, 1.5f, 2.0f })
        {
            w.size (smallest.w, smallest.h, theme->getScale());
            theme->setScale (scale);
            expectClean (w, nameOf (view) + " " + String (smallest.w) + " x " + String (smallest.h) + ", UI Scale " + String (roundToInt (scale * 100.0f)) + " %");
        }
        theme->setScale (1.0f);
        everythingOn (false);
    }

    say ("the bar at the bottom:");
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        w.size (smallest.w, smallest.h);
        float widest = 0.0f;
        String longest;
        int without = 0;
        auto measure = [&] (const String& text)
        {
            const float width = GlyphArrangement::getStringWidth (v.getHintLabel().getFont(), text);
            if (width > widest) { widest = width; longest = text; }
        };
        std::function<void (Component&)> below = [&] (Component& parent)
        {
            for (auto* c : parent.getChildren())
                if (c->isVisible() && c != &v.getHintLabel() && c != &v.getVersionLabel())
                {
                    measure (v.hintFor (c));
                    without += v.hintFor (c).isEmpty() || v.hintFor (c) == v.hintFor (nullptr) ? 1 : 0;
                    below (*c);
                }
        };
        auto all = [&]
        {
            measure (v.hintFor (nullptr));
            below (v);
        };
        everythingOn (true);
        all();
        auto& gv = v.getGraph();
        const Point<float> on { gv.testPlot().getCentreX(), gv.testYForDb (getP (*proc, "thresh")) };
        gv.mouseMove (mouse (gv, on, on, false));
        measure (v.hintFor (&gv));
        gv.mouseExit (mouse (gv, on, on, false));
        everythingOn (false);
        all();
        theme->setTheme (ThemeId::Dark);
        all();
        theme->setTheme (ThemeId::Sakura);
        const float room = (float) v.getHintLabel().getWidth() - 10.0f;
        expect (nameOf (view) + ": everything has a hint of its own (without: " + String (without) + ")", without == 0);
        expect ("  the longest fits the smallest window, in letters " + String (kWiderLetters, 2) + " times as wide (" + String (widest * kWiderLetters, 0) + " of " + String (room, 0) + " px): " + longest,
                widest * kWiderLetters <= room);
    }
}

//==============================================================================
void testScale()
{
    say ("UI Scale:");
    SharedResourcePointer<ThemeManager> theme;
    theme->setView (ViewId::Simple);
    auto proc = makeProcessor(), proc2 = makeProcessor();
    Window a (*proc), b (*proc2);
    b.size (1000, 700);
    int item = 10;
    for (const float s : hanami::kScales)
    {
        a.view->settingsMenuChosen (item++);
        const auto percent = String (roundToInt (s * 100.0f)) + " %: ";
        auto is = [s] (Window& w, int width, int height) { return w.ed->getWidth() == roundToInt (width * s) && w.ed->getHeight() == roundToInt (height * s); };
        expect (percent + "both windows have that size, " + String (a.ed->getWidth()) + " x " + String (a.ed->getHeight()) + " and " + String (b.ed->getWidth()) + " x "
                    + String (b.ed->getHeight()) + ", and it is saved", is (a, kDefaultW, kDefaultH) && is (b, 1000, 700) && ThemeManager::loadSavedScale() == s);
        auto* limits = a.ed->getConstrainer();
        expect ("  smallest and largest size go with it", limits != nullptr && limits->getMinimumWidth() == roundToInt (HanamiAudioProcessorEditor::kMinWidth * s)
                                                              && limits->getMaximumHeight() == roundToInt (HanamiAudioProcessorEditor::kMaxHeight * s));
        for (int i = 0; i < 5; ++i)
        {
            a.close();
            a.open();
        }
        MemoryBlock mb;
        proc->getStateInformation (mb);
        const auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        expect ("  opened again five times: the same size, saved as " + xml->getStringAttribute ("uiW") + " x " + xml->getStringAttribute ("uiH"),
                is (a, kDefaultW, kDefaultH) && xml->getIntAttribute ("uiW") == kDefaultW && xml->getIntAttribute ("uiH") == kDefaultH);
        // dragged at the corner to a size in real pixels, then to another scale and back
        a.ed->setSize (roundToInt (1003.0f * s), roundToInt (651.0f * s));
        const auto dragged = a.ed->getBounds();
        theme->setScale (s == 1.0f ? 1.5f : 1.0f);
        theme->setScale (s);
        expect ("  another scale and back: the same size", a.ed->getBounds() == dragged);
        a.ed->setSize (roundToInt ((float) kDefaultW * s), roundToInt ((float) kDefaultH * s));
    }
    // a host that draws its windows larger (a screen at 150 %): its factor goes on top, and the project's size knows neither
    a.ed->setScaleFactor (1.5f);
    for (const float s : { 1.25f, 1.0f })
    {
        theme->setScale (s);
        const auto seen = a.ed->getBoundsInParent();
        expect ("a host that draws at 150 %, UI Scale " + String (roundToInt (s * 100.0f)) + " %: " + String (seen.getWidth()) + " x " + String (seen.getHeight())
                    + " on the screen, inside " + String (a.view->getWidth()) + " x " + String (a.view->getHeight()),
                std::abs ((float) seen.getWidth() - (float) kDefaultW * s * 1.5f) <= 1.0f && std::abs ((float) seen.getHeight() - (float) kDefaultH * s * 1.5f) <= 1.0f
                    && a.view->getWidth() == kDefaultW && a.view->getHeight() == kDefaultH && proc->uiWidth == kDefaultW && proc->uiHeight == kDefaultH);
    }
    theme->setScale (1.0f);
}

//==============================================================================
void testRest()
{
    say ("at rest:");
    SharedResourcePointer<ThemeManager> theme;
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        auto proc = makeProcessor();
        Window w (*proc);
        w.play (sine (0.25f), 1.0);
        w.tick (400);
        auto* log = new probe::RepaintLog (*w.view);
        w.view->setCachedComponentImage (log);          // (the view owns it, and asks to be drawn once)
        log->areas.clear();
        w.tick (120);
        int other = 0;
        for (const auto& r : log->areas)
            other += w.view->getGraph().getBounds().contains (r) || w.view->getMeters().getBounds().contains (r) ? 0 : 1;
        expect (nameOf (view) + ": in two seconds only the graph and the meters are drawn again, as ever (other areas: " + String (other) + ")", other == 0);
        w.view->setCachedComponentImage (nullptr);
    }
}

//==============================================================================
void takePictures (const String& prefix)
{
    say ("pictures:");
    SharedResourcePointer<ThemeManager> theme;
    auto proc = makeProcessor();
    setP (*proc, "thresh", -30.0f);
    Window w (*proc);
    for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
    {
        const auto name = nameOf (id).toLowerCase();
        theme->setTheme (id);
        theme->setView (ViewId::Simple);
        w.size (kDefaultW, kDefaultH);
        w.play (voice(), 6.6);
        savePng (*w.ed, prefix + "_simple_" + name + ".png");
        theme->setView (ViewId::Full);
        w.tick();
        savePng (*w.ed, prefix + "_full_" + name + ".png");
        theme->setScale (2.0f);
        savePng (*w.ed, prefix + "_full_" + name + "_200.png");
        theme->setView (ViewId::Simple);
        w.tick();
        savePng (*w.ed, prefix + "_simple_" + name + "_200.png");
        theme->setScale (1.0f);
        w.size (HanamiAudioProcessorEditor::kMinWidth, HanamiAudioProcessorEditor::kMinHeight);
        w.tick();
        savePng (*w.ed, prefix + "_simple_" + name + "_min.png");
        theme->setView (ViewId::Full);
        savePng (*w.ed, prefix + "_full_" + name + "_min.png");
        // something that only Full shows is changed, and Listen is on; the bar at the bottom as with the mouse on "Full (3)"
        theme->setView (ViewId::Simple);
        setP (*proc, "knee", 12.0f);
        setP (*proc, "attack", 1.0f);
        setP (*proc, "listen", 1.0f);
        w.tick();
        w.view->getHintLabel().setText (w.view->hintFor (&w.view->getFullButton()), dontSendNotification);
        savePng (*w.ed, prefix + "_simple_" + name + "_count_min.png");
        w.size (kDefaultW, kDefaultH);
        savePng (*w.ed, prefix + "_simple_" + name + "_count.png");
        for (const auto* p : { "knee", "attack", "listen" })
            proc->apvts.getParameter (p)->setValueNotifyingHost (proc->apvts.getParameter (p)->getDefaultValue());
        w.size (1400, 896);
        w.tick();
        savePng (*w.ed, prefix + "_simple_" + name + "_large.png");
        theme->setView (ViewId::Full);
        savePng (*w.ed, prefix + "_full_" + name + "_large.png");
        w.size (kDefaultW, kDefaultH);
        // louder than full scale; bypassed
        theme->setView (ViewId::Simple);
        w.play ([v = voice()] (int i) { return 2.0f * v (i); }, 6.6);
        savePng (*w.ed, prefix + "_simple_" + name + "_over.png");
        setP (*proc, "bypass", 1.0f);
        w.play (voice(), 2.0);
        savePng (*w.ed, prefix + "_simple_" + name + "_bypass.png");
        setP (*proc, "bypass", 0.0f);
        // the settings menu, over the window
        {
            ImageComponent under;
            under.setImage (w.ed->createComponentSnapshot (w.ed->getLocalBounds(), true, 1.0f));
            Component stage;
            stage.setSize (w.ed->getWidth(), w.ed->getHeight());
            under.setBounds (stage.getLocalBounds());
            stage.addAndMakeVisible (under);
            w.view->showSettingsMenu (&stage);
            savePng (stage, prefix + "_simple_" + name + "_menu.png");
            PopupMenu::dismissAllActiveMenus();
            deliver (60);
        }
    }
    // the tools for comparing: slot B, Harmonics at 150 %, Listen on Delta
    theme->setTheme (ThemeId::Sakura);
    theme->setView (ViewId::Full);
    w.view->getSlotButton (1).onClick();
    setP (*proc, "harm", 150.0f);
    w.view->getListenButton (1).onClick();
    w.play (voice(), 6.6);
    theme->setScale (2.0f);
    savePng (*w.ed, prefix + "_full_sakura_compare_200.png");
    theme->setScale (1.0f);
}
} // namespace

/** Returns the number of failed checks. Leaves Sakura, 100 % and Full behind. */
int runViewTests (const String& prefix)
{
    fails = 0;
    takePictures (prefix);
    testSwitch();
    testSimpleControls();
    testHiddenSettings();
    testMouse();
    testDisplays();
    testLook();
    testScale();
    testScreen();
    testRest();
    SharedResourcePointer<ThemeManager>()->setView (ViewId::Full);
    return fails;
}
