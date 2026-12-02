#pragma once

#include <array>

#include <juce_audio_processors/juce_audio_processors.h>

#include "HanamiLookAndFeel.h"
#include "PluginProcessor.h"

/** Rotary knob with an editable value box above and a name below. */
class HanamiKnob : public juce::Component
{
public:
    HanamiKnob (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& title);
    void resized() override;
    void applyThemeColours();
    juce::Slider& getSlider() noexcept { return slider; }

private:
    void refreshValue();

    juce::RangedAudioParameter* param = nullptr;
    juce::Slider slider;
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

    void push (float inDb, float outDb, float grDb);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    // geometry hooks for the UI test
    float testYForDb (float db) const { return yForDb (db); }
    juce::Rectangle<float> testPlot() const { return plot; }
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
    juce::Rectangle<float> plot;
    bool hoverThresh = false, dragging = false;
};

/** IN (L/R), GR, OUT (L/R) meters. */
class MeterView : public juce::Component
{
public:
    void setValues (const float* inDb, const float* outDb, float grDb, bool stereo, float dtSeconds);
    void paint (juce::Graphics&) override;
    float testIn (int c) const noexcept { return in[c]; }   // UI test
    float getGr() const noexcept { return gr; }
    float testGr() const noexcept { return gr; }

private:
    float in[2] { -100.0f, -100.0f }, out[2] { -100.0f, -100.0f }, gr = 0.0f;
    float inHold = -100.0f, outHold = -100.0f, grHold = 0.0f;
    double holdUntil[3] {};
    bool stereo = true;
};

/** The harmonics being added right now (they follow the gain reduction). */
class HarmonicsView : public juce::Component
{
public:
    void setGainReduction (float grDb);
    void paint (juce::Graphics&) override;
    float getGainReduction() const noexcept { return gr; }

private:
    float gr = 0.0f;
};

class HanamiAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   private juce::Timer,
                                   private juce::ChangeListener
{
public:
    explicit HanamiAudioProcessorEditor (HanamiAudioProcessor&);
    ~HanamiAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    // Gear-button menu. Public so the UI test can build and answer it without opening a window.
    juce::PopupMenu createSettingsMenu() const;
    void settingsMenuChosen (int result);

    // test hooks
    GraphView& getGraph() noexcept { return graph; }
    HarmonicsView& getHarmonics() noexcept { return harmonics; }
    MeterView& getMeters() noexcept { return meters; }
    juce::TextButton& getRatioButton (int i) noexcept { return ratioButtons[i]; }
    juce::TextButton& getAutoGainButton() noexcept { return autoGainButton; }

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void applyThemeColours();
    void showSettingsMenu();
    void setRatio (int index);
    void syncRatioButtons();

    HanamiAudioProcessor& proc;
    juce::SharedResourcePointer<hanami::ThemeManager> theme;   // before lnf: loads the saved theme first
    hanami::HanamiLookAndFeel lnf;

    GearButton gearButton;
    HanamiKnob threshKnob, attackKnob, releaseKnob, gainKnob;
    juce::TextButton ratioButtons[hanami::kNumRatios];
    juce::Label ratioLabel;
    juce::TextButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;

    GraphView graph;
    MeterView meters;
    HarmonicsView harmonics;
    juce::Rectangle<int> headerArea;
    double lastUpdateMs = 0.0, lastFreshMs = 0.0;
    juce::uint32 lastBlocks = 0;
    float lastIn = -120.0f, lastOut = -120.0f, lastGr = 0.0f;   // repeated on the graph between audio bursts

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HanamiAudioProcessorEditor)
};
