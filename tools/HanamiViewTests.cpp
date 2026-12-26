// The two views of the window (Simple and Full), operated and measured. Part of HanamiUiShot; the settings file is the
// temporary one that HanamiUiShot.cpp has set, and like there nothing is shown on the desktop and no check depends on
// the wall clock (but one: a settings file that cannot be written must not hold the window up).
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <iostream>
#include <vector>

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

MouseEvent mouse (Component& c, Point<float> pos, Point<float> down, bool dragged, Time when = Time::getCurrentTime())
{
    return MouseEvent (Desktop::getInstance().getMainMouseSource(), pos, {}, MouseInputSource::defaultPressure,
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
    SharedResourcePointer<ThemeManager> theme;
    auto proc = makeProcessor();
    file.deleteFile();
    theme->syncWithFile();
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
        file.replaceWithText ("not a settings file");
        w.tick (61);
        expect ("damaged file: Simple", ThemeManager::loadSavedView() == ViewId::Simple && shows (*w.view, ViewId::Simple));
        w.view->getFullButton().onClick();
        expect ("  ... and the next click saves again", ThemeManager::loadSavedView() == ViewId::Full && shows (*w.view, ViewId::Full));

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
        expect ("Listen " + hanami::listenNames()[mode] + " is marked in Simple: " + v.getListenMark().getButtonText(),
                v.getListenMark().isVisible() && v.getListenMark().getButtonText().startsWith ("LISTEN: " + hanami::listenNames()[mode].toUpperCase()));
    }
    v.getListenMark().onClick();
    w.tick();
    expect ("one click on the mark: Listen Off, the mark is gone", getP (*proc, "listen") == 0.0f && ! v.getListenMark().isVisible());
}

//==============================================================================
// Text and shapes, measured on the picture of the window.
struct Worst
{
    float height = 1000.0f;
    double contrast = 1000.0, greyed = 1000.0;      // greyed: a button that cannot be clicked just now
    String smallest, faintest, faintestGreyed;
};
String nameOf (ThemeId t) { return hanami::themeName (t); }
String nameOf (ViewId v) { return hanami::viewName (v); }

enum class Kind { name, value, caption, scale, other };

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
    if ((c == &v.getGraph() || c == &v.getMeters()) && t.text.trim().containsOnly ("-+0123456789.inf"))
        return Kind::scale;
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
        const float need = kind == Kind::name    ? (simple ? 18.0f : 14.0f)
                         : kind == Kind::value   ? (simple ? 20.0f : 14.0f)
                         : kind == Kind::caption ? 15.0f
                         : kind == Kind::scale   ? (simple ? 14.0f : 13.0f)
                                                 : (simple ? 14.0f : 13.0f);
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
        expect ("the instrument: finds a text cut off, one shortened, two on top of each other and one painted over, reads 15 px and 4.48:1",
                found.contains ("cut off: \"cut at the end") && found.contains ("shortened: \"") && found.contains ("over each other: \"one")
                    && found.contains ("painted over: \"under a bar") && grey != nullptr && std::abs (grey->height - 15.0f) < 0.01f
                    && std::abs (grey->contrast - 4.48) < 0.02 && ! found.contains ("grey"));
        if (! found.contains ("cut off") || ! found.contains ("shortened"))
            say (found);
    }

    auto proc = makeProcessor();
    setP (*proc, "thresh", -30.0f);
    Window w (*proc);
    auto& v = *w.view;
    struct Size { int w, h; };
    const Size smallest { HanamiAudioProcessorEditor::kMinWidth, HanamiAudioProcessorEditor::kMinHeight },
               largest { HanamiAudioProcessorEditor::kMaxWidth, HanamiAudioProcessorEditor::kMaxHeight };
    auto everythingOn = [&] (bool on)
    {
        setP (*proc, "knee", on ? 24.0f : 6.0f);
        setP (*proc, "attack", on ? 100.0f : 10.0f);
        setP (*proc, "release", on ? 500.0f : 100.0f);
        setP (*proc, "listen", on ? 2.0f : 0.0f);
        setP (*proc, "autogain", on ? 1.0f : 0.0f);
        setP (*proc, "gain", on ? -12.0f : 0.0f);
        setP (*proc, "harm", on ? 200.0f : 100.0f);
        w.tick();
    };

    for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
        for (const auto view : { ViewId::Simple, ViewId::Full })
        {
            theme->setTheme (id);
            theme->setView (view);
            const auto what = nameOf (view) + ", " + nameOf (id);
            Worst worst;
            w.size (920, 596);
            v.getThreshKnob().getSlider().setValue (-30.0, sendNotificationSync);      // (one Undo step: the button is on)
            w.play (sine (0.25f), 7.0);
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
            say ("  SMALLEST TEXT " + what + ": " + String (worst.height, 1) + " px (" + worst.smallest + "), LOWEST CONTRAST " + String (worst.contrast, 2) + ":1 (" + worst.faintest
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
            if (t.height < 14.0f || t.contrast < 4.5)
                bad.add (probe::describe (t));
        expect ("settings menu, " + nameOf (id) + ": " + String ((int) shot.texts.size()) + " texts of 14 px or more, 4.5:1 or more " + bad.joinIntoString (" / "),
                shot.texts.size() >= 9 && bad.isEmpty());
        PopupMenu::dismissAllActiveMenus();
        deliver (60);
    }
    theme->setTheme (ThemeId::Sakura);

    say ("every size and scale:");
    const Size sizes[] = { smallest, { 920, 596 }, { 1400, 896 }, largest, { smallest.w, largest.h }, { largest.w, smallest.h } };
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        theme->setView (view);
        for (const bool on : { false, true })
        {
            everythingOn (on);
            for (const auto& s : sizes)
            {
                w.size (s.w, s.h);
                w.play (sine (on ? 1.6f : 0.25f), 0.1);
                expectClean (w, nameOf (view) + " " + String (s.w) + " x " + String (s.h) + (on ? ", everything on" : ""));
            }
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
        auto all = [&]
        {
            measure (v.hintFor (nullptr));
            for (auto* c : v.getChildren())
                if (c->isVisible() && c != &v.getHintLabel() && c != &v.getVersionLabel())
                {
                    measure (v.hintFor (c));
                    without += v.hintFor (c).isEmpty() || v.hintFor (c) == v.hintFor (nullptr) ? 1 : 0;
                }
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
        expect ("  the longest fits the smallest window (" + String (widest, 0) + " of " + String (room, 0) + " px): " + longest, widest <= room);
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
                    + String (b.ed->getHeight()) + ", and it is saved", is (a, 920, 596) && is (b, 1000, 700) && ThemeManager::loadSavedScale() == s);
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
                is (a, 920, 596) && xml->getIntAttribute ("uiW") == 920 && xml->getIntAttribute ("uiH") == 596);
        // dragged at the corner to a size in real pixels, then to another scale and back
        a.ed->setSize (roundToInt (1003.0f * s), roundToInt (651.0f * s));
        const auto dragged = a.ed->getBounds();
        theme->setScale (s == 1.0f ? 1.5f : 1.0f);
        theme->setScale (s);
        expect ("  another scale and back: the same size", a.ed->getBounds() == dragged);
        a.ed->setSize (roundToInt (920.0f * s), roundToInt (596.0f * s));
    }
    // a host that draws its windows larger (a screen at 150 %): its factor goes on top, and the project's size knows neither
    a.ed->setScaleFactor (1.5f);
    for (const float s : { 1.25f, 1.0f })
    {
        theme->setScale (s);
        const auto seen = a.ed->getBoundsInParent();
        expect ("a host that draws at 150 %, UI Scale " + String (roundToInt (s * 100.0f)) + " %: " + String (seen.getWidth()) + " x " + String (seen.getHeight())
                    + " on the screen, inside " + String (a.view->getWidth()) + " x " + String (a.view->getHeight()),
                std::abs ((float) seen.getWidth() - 920.0f * s * 1.5f) <= 1.0f && std::abs ((float) seen.getHeight() - 596.0f * s * 1.5f) <= 1.0f
                    && a.view->getWidth() == 920 && a.view->getHeight() == 596 && proc->uiWidth == 920 && proc->uiHeight == 596);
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
        w.size (920, 596);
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
        w.size (920, 596);
        savePng (*w.ed, prefix + "_simple_" + name + "_count.png");
        for (const auto* p : { "knee", "attack", "listen" })
            proc->apvts.getParameter (p)->setValueNotifyingHost (proc->apvts.getParameter (p)->getDefaultValue());
        w.size (1400, 896);
        w.tick();
        savePng (*w.ed, prefix + "_simple_" + name + "_large.png");
        theme->setView (ViewId::Full);
        savePng (*w.ed, prefix + "_full_" + name + "_large.png");
        w.size (920, 596);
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
    testLook();
    testScale();
    testRest();
    SharedResourcePointer<ThemeManager>()->setView (ViewId::Full);
    return fails;
}
