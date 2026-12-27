#pragma once

#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

#include <juce_audio_processors/juce_audio_processors.h>

#include "HanamiLookAndFeel.h"
#include "PluginProcessor.h"

/** The right and the middle button of the mouse. JUCE's sliders and buttons take them for the left one; here they do nothing. */
inline bool isOtherMouseButton (const juce::MouseEvent& e) { return e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown(); }

/** Shift, Ctrl or Cmd is held: a tenth of the way, on the knobs (dragged or with the wheel) as on the threshold line. */
inline bool isFine (const juce::MouseEvent& e) { return e.mods.isShiftDown() || e.mods.isCtrlDown() || e.mods.isCommandDown(); }

/** A button that only the left button of the mouse clicks. */
class ClickButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    void mouseDown (const juce::MouseEvent& e) override { held = ! isOtherMouseButton (e); if (held) juce::TextButton::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (held) juce::TextButton::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override   { if (std::exchange (held, false)) juce::TextButton::mouseUp (e); }

private:
    bool held = false;
};

/** A knob that moves a tenth as far while Shift, Ctrl or Cmd is held (as the threshold line does), and as far as the wheel
    is turned in however many messages that arrives. */
class FineSlider : public juce::Slider
{
public:
    FineSlider()
    {
        // not JUCE's own Ctrl + drag: it hides the mouse and puts it back somewhere else, a jump for the code below
        setVelocityModeParameters (1.0, 1, 0.0, false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        held = ! isOtherMouseButton (e);
        if (! held)
            return;
        downPos = lastPos = fedPos = e.position;
        downProportion = valueToProportionOfLength (getValue());
        juce::Slider::mouseDown (e);
    }

    // juce::Slider works the value out from the distance to where the mouse went down. It is handed a position
    // that follows the mouse, by a tenth of each movement while Shift is down: pressing Shift or letting it go in
    // the middle of a drag changes the speed from there on, and the knob never jumps. What a drag went past the end
    // stop is dropped before a fine movement: at a tenth of the speed the way back over it would be ten times as long.
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! held)
            return;
        const auto step = e.position - lastPos;
        const bool fine = isFine (e);
        lastPos = e.position;
        if (fine)
        {
            const double range = getMouseDragSensitivity(), moved = (fedPos.x - downPos.x) + (downPos.y - fedPos.y);
            fedPos.y += (float) (moved - juce::jlimit (-downProportion * range, (1.0 - downProportion) * range, moved));
        }
        fedPos += step * (fine ? 0.1f : 1.0f);
        juce::Slider::mouseDrag (e.withNewPosition (fedPos));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (std::exchange (held, false))
            juce::Slider::mouseUp (e);
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! isOtherMouseButton (e))
            juce::Slider::mouseDoubleClick (e);
    }

    // juce::Slider moves by one step at least for every message of the wheel. A mouse sends one for a notch, a touchpad or
    // a wheel without notches dozens of small ones: the knob ran to its end. Here what is less than a step is kept
    // for the next message, so that the way is the same in however many parts it arrives. Only a notch is a step at
    // least: a Mac sends less than that for a mouse's wheel turned slowly (and marks what comes from a touchpad as smooth).
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (held || e.mods.isAnyMouseButtonDown())
            return;
        const float sideways = macWheel && e.mods.isShiftDown() ? wheel.deltaX : -wheel.deltaX;      // (a Mac makes "up" that with Shift held)
        const float delta = (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? sideways : wheel.deltaY) * (wheel.isReversed ? -1.0f : 1.0f);
        const bool notch = macWheel ? ! wheel.isSmooth : std::abs (delta) >= 0.23f;
        const bool twice = notch && e.eventTime == wheelTime;                           // Windows sometimes sends it twice
        wheelTime = e.eventTime;
        if (twice || delta == 0.0f)
            return;
        if (! juce::exactlyEqual (getValue(), wheelValue))                              // moved in another way since
            wheelPos = valueToProportionOfLength (getValue());
        wheelPos = juce::jlimit (0.0, 1.0, wheelPos + (isFine (e) ? 0.015 : 0.15) * delta);    // as far as juce::Slider goes, or a tenth
        const auto range = getNormalisableRange();
        double value = range.snapToLegalValue (proportionOfLengthToValue (wheelPos));
        if (notch && juce::exactlyEqual (value, getValue()))
        {
            value = range.snapToLegalValue (value + (delta > 0.0f ? getInterval() : -getInterval()));
            wheelPos = valueToProportionOfLength (value);
        }
        if (! juce::exactlyEqual (value, getValue()))
        {
            const ScopedDragNotification drag (*this);
            setValue (value, juce::sendNotificationSync);
        }
        wheelValue = getValue();
    }

    // whose wheel it is (the window test tries both)
   #if JUCE_MAC
    static inline bool macWheel = true;
   #else
    static inline bool macWheel = false;
   #endif

private:
    juce::Point<float> downPos, lastPos, fedPos;     // the mouse (at the press, last), and the position juce::Slider gets
    double downProportion = 0.0;                     // where the knob was at the press
    bool held = false;
    juce::Time wheelTime;
    double wheelPos = 0.0, wheelValue = std::numeric_limits<double>::quiet_NaN();   // where the wheel is (not rounded to a step), and the value it has set last
};

/** The rows every control of the Simple view shares, so that values, names and captions stand in line. */
struct SimpleRows
{
    int value = 0, knob = 0, name = 0, caption = 0;   // heights, from top to bottom
    float text = 1.0f;                                // size of the text; 1 in the smallest window
    int total() const noexcept { return value + knob + name + caption; }
};

/** Rotary knob with an editable value box above and a name below; in the Simple view larger, with a line in Korean
    below the name. */
class HanamiKnob : public juce::Component
{
public:
    HanamiKnob (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& title, const juce::String& caption = {});
    ~HanamiKnob() override;
    void resized() override;
    void setRows (const SimpleRows&);                 // Simple; rows without height: the look of the Full view
    bool isHeld() const noexcept { return dragging; }
    void finishTyping() { valueLabel.hideEditor (false); }   // what has been typed counts
    void applyThemeColours();
    juce::Slider& getSlider() noexcept { return slider; }
    juce::Label& getValueLabel() noexcept { return valueLabel; }
    juce::Label& getNameLabel() noexcept { return nameLabel; }
    juce::Label& getCaptionLabel() noexcept { return captionLabel; }

private:
    void refreshValue();
    void valueTyped();

    juce::RangedAudioParameter* param = nullptr;
    bool dragging = false;
    SimpleRows rows;
    FineSlider slider;
    juce::Label valueLabel, nameLabel, captionLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

/** Settings (gear) button: opens the menu with theme, UI scale and version. */
class GearButton : public ClickButton
{
public:
    GearButton() : ClickButton ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

/** Scrolling history: input level (filled), output level (line), gain reduction hanging from the top (with a scale of
    its own on the right: 24 dB, or 48 or 96 while there is more than that in the picture), and the threshold line,
    which can be dragged. */
class GraphView : public juce::Component
{
public:
    explicit GraphView (HanamiAudioProcessor&);
    ~GraphView() override;

    void push (float inDb, float outDb, float grDb);
    void setBypassed (bool);
    void setLook (bool simple, float text);   // Simple: larger text, the traces' names in Korean too; text: grows with the window
    bool onThreshold() const noexcept { return hoverThresh || dragging; }   // the mouse is on the line, or holds it
    bool isHeld() const noexcept { return dragging; }
    float getGrRange() const noexcept { return grRange; }     // what the scale of the gain reduction goes to
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    // geometry hooks for the UI test
    float testYForDb (float db) const { return yForDb (db); }
    juce::Rectangle<float> testPlot() const { return plot; }
    juce::Rectangle<float> testThreshBox() const { return threshBox; }
    float testLatestIn() const { return inH[(size_t) ((head - 1 + kHistory) % kHistory)]; }
    float testLatestOut() const { return outH[(size_t) ((head - 1 + kHistory) % kHistory)]; }
    float testLatestGr() const { return grH[(size_t) ((head - 1 + kHistory) % kHistory)]; }
    float testYForGr (float db) const { return yForGr (db); }

private:
    float yForDb (float db) const;
    float dbForY (float y) const;
    float yForGr (float db) const;
    bool nearThreshold (juce::Point<float>) const;

    static constexpr int kHistory = 360;   // 6 s at 60 frames per second
    static constexpr float kTopDb = 6.0f, kBottomDb = -80.0f;   // level axis = the threshold range

    HanamiAudioProcessor& proc;
    juce::RangedAudioParameter* threshP = nullptr;
    std::array<float, kHistory> inH {}, outH {}, grH {};
    int head = 0;
    float grRange = 24.0f;
    juce::Rectangle<float> plot, threshBox;
    bool hoverThresh = false, dragging = false, bypassed = false, simple = false;
    float textScale = 1.0f;
    float dragDb = 0.0f, dragY = 0.0f;   // the value being dragged (unsnapped) and the last mouse position
};

/** The highest of the values that came in during the last 1.5 s. */
class PeakHold
{
public:
    explicit PeakHold (float start) : top (start) {}
    void push (float v, double nowMs)
    {
        while (n > 0 && at (n - 1).value <= v)          // what is older and not higher can never be the highest again
            --n;
        if (n == kSize)                                 // (not at 60 updates a second)
            dropFirst();
        at (n++) = { v, nowMs };
        while (at (0).ms < nowMs - 1500.0)
            dropFirst();
        top = at (0).value;
    }
    float get() const noexcept { return top; }

private:
    struct Entry { float value = 0.0f; double ms = 0.0; };
    static constexpr int kSize = 256;
    Entry& at (int i) { return entries[(size_t) ((first + i) % kSize)]; }
    void dropFirst() { first = (first + 1) % kSize; --n; }

    std::array<Entry, kSize> entries;                   // falling values, the oldest and highest first
    int first = 0, n = 0;
    float top;
};

/** IN (L/R), GR, OUT (L/R) meters. The number above each is the highest value of the last 1.5 s, and so is the thin
    mark on the bar; the gain reduction is shown as a number here only, in the largest type of the display. Its bar has
    the scale of the graph's curve. */
class MeterView : public juce::Component
{
public:
    void setValues (const float* inDb, const float* outDb, float grDb, bool stereo, float dtSeconds, double nowMs);
    void setGrRange (float dB) { if (! juce::exactlyEqual (std::exchange (grRange, dB), dB)) repaint(); }
    void setBypassed (bool);
    void setLook (bool simple, float text);   // Simple: the gain reduction as a headline over the bars
    void paint (juce::Graphics&) override;
    float testIn (int c) const noexcept { return in[c]; }   // UI test
    float testOut (int c) const noexcept { return out[c]; }
    float getGr() const noexcept { return gr; }
    float testGr() const noexcept { return gr; }
    juce::Rectangle<float> testBar (int col) const { return bars[col]; }   // IN left, GR, OUT left, as painted last
    float testHold (int col) const noexcept { return col == 0 ? inHold.get() : col == 1 ? grHold.get() : outHold.get(); }

private:
    static constexpr float kTopDb = 6.0f, kBottomDb = -60.0f;    // the scale of IN and OUT

    float in[2] { -100.0f, -100.0f }, out[2] { -100.0f, -100.0f }, gr = 0.0f;
    PeakHold inHold { -100.0f }, outHold { -100.0f }, grHold { 0.0f };
    float grRange = 24.0f;
    juce::Rectangle<float> bars[3];
    bool stereo = true, bypassed = false, simple = false;
    float textScale = 1.0f;
};

/** "+0.0 dB" style text; a value that rounds to zero never shows a minus sign. */
juce::String signedDbText (float db);

/** Everything inside the plug-in window, in one of two views: Simple (the controls one turns every time, large and
    explained) or Full (all of them). The editor (below) scales it as a whole for the UI Scale setting. */
class MainView : public juce::Component,
                 private juce::Timer,
                 private juce::ChangeListener
{
public:
    MainView (HanamiAudioProcessor&, hanami::HanamiLookAndFeel&);
    ~MainView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Gear-button menu. Public so the UI test can build and answer it.
    juce::PopupMenu createSettingsMenu();
    void settingsMenuChosen (int result);
    // The gear button opens the menu as a window of its own. The UI test gives a parent component that is on no
    // screen: the menu is then that component's child, and nothing is shown on the desktop.
    void showSettingsMenu (juce::Component* parentForTesting = nullptr);

    /** What the bar at the bottom says about a component of this window (nullptr: the mouse is nowhere). */
    juce::String hintFor (juce::Component*) const;

    std::function<void (float)> onScaleChanged;
    void setShownScale (float chosen, float used);   // the editor: a chosen scale the screen has no room for is said in the bar

    hanami::ViewId getShownView() const noexcept { return shown; }
    /** What only the Full view shows, is not at its default and does something to the sound just now. */
    juce::StringArray hiddenSettings() const;

    // test hooks
    GraphView& getGraph() noexcept { return graph; }
    HanamiKnob& getKnob (int i) noexcept { return *knobs[(size_t) i]; }   // Threshold, Knee, Attack, Release, Harmonics, Mix, Gain
    HanamiKnob& getThreshKnob() noexcept { return threshKnob; }
    HanamiKnob& getKneeKnob() noexcept { return kneeKnob; }
    HanamiKnob& getHarmKnob() noexcept { return harmKnob; }
    HanamiKnob& getMixKnob() noexcept { return mixKnob; }
    MeterView& getMeters() noexcept { return meters; }
    juce::TextButton& getRatioButton (int i) noexcept { return ratioButtons[i]; }
    juce::TextButton& getAutoGainButton() noexcept { return autoGainButton; }
    juce::Label& getAutoGainValue() noexcept { return autoGainValue; }
    juce::TextButton& getSlotButton (int i) noexcept { return slotButtons[i]; }
    juce::TextButton& getCopyButton() noexcept { return copyButton; }
    juce::TextButton& getUndoButton() noexcept { return undoButton; }
    juce::TextButton& getRedoButton() noexcept { return redoButton; }
    juce::TextButton& getListenButton (int i) noexcept { return listenButtons[i]; }
    juce::TextButton& getBypassButton() noexcept { return bypassButton; }
    juce::Label& getListenLabel() noexcept { return listenLabel; }
    GearButton& getGearButton() noexcept { return gearButton; }
    juce::Label& getHintLabel() noexcept { return hintLabel; }
    juce::Label& getVersionLabel() noexcept { return versionLabel; }
    juce::TextButton& getSimpleButton() noexcept { return simpleButton; }
    juce::TextButton& getFullButton() noexcept { return fullButton; }
    juce::TextButton& getListenMark() noexcept { return listenMark; }
    juce::Label& getRatioLabel() noexcept { return ratioLabel; }
    juce::Label& getRatioCaption() noexcept { return ratioCaption; }
    juce::Label& getAutoGainCaption() noexcept { return autoGainCaption; }
    juce::Label& getAutoGainLabel() noexcept { return autoGainLabel; }
    /** The UI test drives the displays itself, with its own clock, instead of the 60 Hz timer (no waiting, and
        nothing depends on how fast the machine is). */
    void useManualClockForTesting() { stopTimer(); }
    void tick (double nowMs);

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void applyThemeColours();
    void setRatio (int index);
    void setListen (int index);
    void syncButtons();
    void followView();
    void placeListenMark (int listen);
    void refreshHint();
    juce::String notice;                                        // stands in the bar at the bottom for a while, whatever the mouse is over
    double noticeUntilMs = 0.0;
    void layoutSimple (juce::Rectangle<int>);
    void layoutFull (juce::Rectangle<int>);
    int titleRight() const;

    HanamiAudioProcessor& proc;
    hanami::HanamiLookAndFeel& lnf;
    juce::SharedResourcePointer<hanami::ThemeManager> theme;

    GearButton gearButton;
    ClickButton simpleButton { "Simple" }, fullButton { "Full" };        // the two halves of the view switch
    hanami::ViewId shown = hanami::ViewId::Simple;
    ClickButton listenMark;                                     // Simple: lit while Listen is not Off
    HanamiKnob threshKnob, kneeKnob, attackKnob, releaseKnob, harmKnob, mixKnob, gainKnob;
    std::array<HanamiKnob*, 7> knobs { &threshKnob, &kneeKnob, &attackKnob, &releaseKnob, &harmKnob, &mixKnob, &gainKnob };

    // compare row, under the header
    ClickButton slotButtons[2], copyButton, undoButton { "Undo" }, redoButton { "Redo" };
    juce::Label listenLabel;
    ClickButton listenButtons[3];
    ClickButton bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    juce::Rectangle<int> compareArea;
    ClickButton ratioButtons[hanami::kNumRatios];
    juce::Label ratioLabel, ratioCaption;
    ClickButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue, autoGainLabel, autoGainCaption;  // the label and the captions: Simple only
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;

    GraphView graph;
    MeterView meters;
    juce::Label hintLabel, versionLabel;                        // the bar at the bottom
    juce::Rectangle<int> headerArea, hintArea;
    juce::Range<int> headerGap;                                 // between the title and the first button
    float lastScale = 1.0f;
    int ticks = 0;
    double lastUpdateMs = 0.0, lastFreshMs = 0.0;
    double patienceMs = 250.0;                                  // how long the displays wait for the next audio before they fall
    juce::uint32 lastBlocks = 0;
    float lastIn = -120.0f, lastOut = -120.0f, lastGr = 0.0f;   // repeated on the graph between audio bursts

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};

/** The plug-in window: holds the view and scales it. The window size is kept in unscaled pixels, so a project opens at
    its size whatever the scale. On a screen that is too small for it the window opens smaller, and at a smaller scale if even
    the smallest window does not fit; the project's size and the chosen scale stay what they are. */
class HanamiAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit HanamiAudioProcessorEditor (HanamiAudioProcessor&);
    ~HanamiAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    MainView& getView() noexcept { return view; }
    /** The part of the screen a window may use. The tests give one: what the machine has does not matter to them. */
    static void setWorkAreaForTesting (juce::Rectangle<int>);

    static constexpr int kMinWidth = 900, kMinHeight = 596, kMaxWidth = 1600, kMaxHeight = 1036;   // at 100 %

private:
    void applyScale (float);
    juce::Rectangle<int> workArea() const;

    HanamiAudioProcessor& proc;
    juce::SharedResourcePointer<hanami::ThemeManager> theme;   // before lnf: loads the saved theme first
    hanami::HanamiLookAndFeel lnf;
    MainView view;
    float scale = 1.0f;                 // in use: the chosen one, or less on a small screen
    juce::Point<int> given;             // the size the window has got from this class, in real pixels
    bool placing = true;                // it is getting it just now: nothing the user has chosen

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HanamiAudioProcessorEditor)
};
