#pragma once

#include <array>

#include <juce_audio_processors/juce_audio_processors.h>

#include "HanamiLookAndFeel.h"
#include "PluginProcessor.h"

/** A knob that moves a tenth as far while Shift is held (as the threshold line does); Ctrl / Cmd does the same. */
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
        const auto step = e.position - lastPos;
        const bool fine = e.mods.isShiftDown() || e.mods.isCommandDown();
        lastPos = e.position;
        if (fine)
        {
            const double range = getMouseDragSensitivity(), moved = (fedPos.x - downPos.x) + (downPos.y - fedPos.y);
            fedPos.y += (float) (moved - juce::jlimit (-downProportion * range, (1.0 - downProportion) * range, moved));
        }
        fedPos += step * (fine ? 0.1f : 1.0f);
        juce::Slider::mouseDrag (e.withNewPosition (fedPos));
    }

private:
    juce::Point<float> downPos, lastPos, fedPos;     // the mouse (at the press, last), and the position juce::Slider gets
    double downProportion = 0.0;                     // where the knob was at the press
};

/** Rotary knob with an editable value box above and a name below. */
class HanamiKnob : public juce::Component
{
public:
    HanamiKnob (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& title);
    ~HanamiKnob() override;
    void resized() override;
    void applyThemeColours();
    juce::Slider& getSlider() noexcept { return slider; }
    juce::Label& getValueLabel() noexcept { return valueLabel; }
    juce::Label& getNameLabel() noexcept { return nameLabel; }

private:
    void refreshValue();
    void valueTyped();

    juce::RangedAudioParameter* param = nullptr;
    bool dragging = false;
    FineSlider slider;
    juce::Label valueLabel, nameLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

/** Settings (gear) button: opens the theme menu. */
class GearButton : public juce::Button
{
public:
    GearButton() : juce::Button ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

/** Scrolling history: input level (filled), output level (line), gain reduction hanging from the top,
    and the threshold line, which can be dragged. */
class GraphView : public juce::Component
{
public:
    explicit GraphView (HanamiAudioProcessor&);
    ~GraphView() override;

    void push (float inDb, float outDb, float grDb);
    void setBypassed (bool);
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

private:
    float yForDb (float db) const;
    float dbForY (float y) const;
    bool nearThreshold (juce::Point<float>) const;

    static constexpr int kHistory = 360;   // 6 s at 60 frames per second
    static constexpr float kTopDb = 6.0f, kBottomDb = -80.0f, kGrRangeDb = 24.0f;   // level axis = the threshold range

    HanamiAudioProcessor& proc;
    juce::RangedAudioParameter* threshP = nullptr;
    std::array<float, kHistory> inH {}, outH {}, grH {};
    int head = 0;
    juce::Rectangle<float> plot, threshBox;
    bool hoverThresh = false, dragging = false, bypassed = false;
    float dragDb = 0.0f, dragY = 0.0f;   // the value being dragged (unsnapped) and the last mouse position
};

/** IN (L/R), GR, OUT (L/R) meters. */
class MeterView : public juce::Component
{
public:
    void setValues (const float* inDb, const float* outDb, float grDb, bool stereo, float dtSeconds, double nowMs);
    void setBypassed (bool);
    void paint (juce::Graphics&) override;
    float testIn (int c) const noexcept { return in[c]; }   // UI test
    float getGr() const noexcept { return gr; }
    float testGr() const noexcept { return gr; }

private:
    float in[2] { -100.0f, -100.0f }, out[2] { -100.0f, -100.0f }, gr = 0.0f;
    float inHold = -100.0f, outHold = -100.0f, grHold = 0.0f;
    double holdUntil[3] {};
    bool stereo = true, bypassed = false;
};

/** "+0.0 dB" style text; a value that rounds to zero never shows a minus sign. */
juce::String signedDbText (float db);

class HanamiAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   private juce::Timer,
                                   private juce::ChangeListener
{
public:
    explicit HanamiAudioProcessorEditor (HanamiAudioProcessor&);
    ~HanamiAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Gear-button menu. Public so the UI test can build and answer it.
    juce::PopupMenu createSettingsMenu();
    void settingsMenuChosen (int result);
    // The gear button opens the menu as a window of its own. The UI test gives a parent component that is on no
    // screen: the menu is then that component's child, and nothing is shown on the desktop.
    void showSettingsMenu (juce::Component* parentForTesting = nullptr);

    static constexpr int kMinWidth = 820, kMinHeight = 556, kMaxWidth = 1600, kMaxHeight = 1036;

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
    juce::TooltipWindow& getTooltipWindow() noexcept { return tooltips; }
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

    HanamiAudioProcessor& proc;
    juce::SharedResourcePointer<hanami::ThemeManager> theme;   // before lnf: loads the saved theme first
    hanami::HanamiLookAndFeel lnf;

    GearButton gearButton;
    HanamiKnob threshKnob, kneeKnob, attackKnob, releaseKnob, harmKnob, mixKnob, gainKnob;
    std::array<HanamiKnob*, 7> knobs { &threshKnob, &kneeKnob, &attackKnob, &releaseKnob, &harmKnob, &mixKnob, &gainKnob };

    // compare row, under the header
    juce::TextButton slotButtons[2], copyButton, undoButton { "Undo" }, redoButton { "Redo" };
    juce::Label listenLabel;
    juce::TextButton listenButtons[3];
    juce::TextButton bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    juce::Rectangle<int> compareArea;
    juce::TextButton ratioButtons[hanami::kNumRatios];
    juce::Label ratioLabel;
    juce::TextButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;

    GraphView graph;
    MeterView meters;
    juce::TooltipWindow tooltips { this, 600 };
    juce::Rectangle<int> headerArea;
    int ticks = 0;
    double lastUpdateMs = 0.0, lastFreshMs = 0.0;
    juce::uint32 lastBlocks = 0;
    float lastIn = -120.0f, lastOut = -120.0f, lastGr = 0.0f;   // repeated on the graph between audio bursts

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HanamiAudioProcessorEditor)
};
