#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "HanamiDsp.h"
#include "Params.h"

class HanamiAudioProcessor : public juce::AudioProcessor,
                             private juce::AudioProcessorParameter::Listener
{
public:
    HanamiAudioProcessor();
    ~HanamiAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // the harmonic shaper follows the signal's peak with a 100 ms release, so a little of it still comes out
    // after the input has stopped (tests/check_hanami.py, section 10, measures how long)
    double getTailLengthSeconds() const override { return 1.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }   // (hosts list it)
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Undo / Redo and the A / B slots (message thread). Both work on the sound settings only: Bypass and
    // Listen are monitoring switches and are left alone. An undo step is taken whenever a control starts
    // being moved (parameter gesture), so automation played by the host never adds to the history. A step
    // belongs to the control that was moved: Undo and Redo set that one only and leave alone what the host has
    // moved meanwhile. An A / B switch is a step of its own that sets every control; Copy to B / A is one that
    // changes what the other slot holds and moves no control.
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    int getActiveSlot() const;
    void setActiveSlot (int slot);      // 0 = A, 1 = B; an empty slot starts as a copy of the current settings
    void copyActiveSlotToOther();       // no step if the other slot holds the same already
    int getHistorySizeForTesting() const;
    // Tests only: replaces the millisecond clock that tells one move of a control from the next (Undo) and
    // running audio from stopped audio (reset() during the fade to Bypass). Set it before the processor is used.
    void setClockForTesting (juce::uint32 (*clock)()) noexcept { testClock = clock; }

    // for the editor: peaks / largest gain reduction since the editor last read them
    std::atomic<float> inPeak[2] {}, outPeak[2] {}, grPeak { 0.0f };
    std::atomic<float> autoGainDb { 0.0f };   // current auto-gain amount (estimated even while it is off)
    static constexpr float kAutoGainMaxDb = 24.0f;   // the most it can be
    std::atomic<bool> autoGainAtMax { false };       // the match would need more than that: the output stays quieter than the input
    std::atomic<juce::uint32> blockCount { 0 };   // bumped after every block: the editor only moves its displays on new audio
    static constexpr int kDefaultUiWidth = 1060, kDefaultUiHeight = 688;     // of a new window, in pixels at 100 %
    int uiWidth = kDefaultUiWidth, uiHeight = kDefaultUiHeight;

private:
    struct Settings
    {
        std::vector<float> values;   // normalised, in the order of compareParams
        std::vector<float> other;    // what the other slot holds (empty = never used)
        int slot = 0;
        int param = -1;              // as an undo step: the one control it is about (index into compareParams), -1 = all (A / B switch),
                                     // kCopyStep = none, but what the other slot holds (Copy to B / A)
        bool sameAs (const Settings&) const noexcept;       // slot and values
        bool nothingToDo (const Settings& now) const noexcept;   // applying this step to these settings would change nothing
    };

    static constexpr int kCopyStep = -2;

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int parameterIndex, bool gestureIsStarting) override;
    Settings captureSettings() const;
    void applySettings (const Settings&);
    void markUndoStep (int param);
    void slotStateChanged();
    juce::uint32 nowMs() const noexcept;
    void clearHistory();

    std::vector<juce::RangedAudioParameter*> compareParams;   // every parameter except Bypass and Listen
    juce::CriticalSection compareLock;                        // the host may save the state from another thread
    std::vector<Settings> undoStack, redoStack;                // Redo steps last until a control is moved or a slot chosen
    std::vector<float> slotValues[2];                          // empty = never used
    int activeSlot = 0;
    bool applying = false;
    int lastGestureParam = -1;                                 // the control moved last (index into compareParams), -1 = the next move is a new step
    float gestureStartValue = 0.0f;
    juce::uint32 lastGestureEndMs = 0;
    juce::uint32 (*testClock)() = nullptr;

    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
        double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void reset() noexcept { z1 = z2 = 0.0; }
    };

    float processChunk (juce::AudioBuffer<float>&, int start, int n, int nCh) noexcept;
    void resetState();
    void resetAutoGain() noexcept;
    void updateAutoGain() noexcept;

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampling;
    hanami::Compressor comp;
    double sr = 44100.0;
    int numCh = 2, maxBlock = 512, latency = 0;

    // The oversampling filters' latency is a multiple of 1/4 sample: top it up to a whole sample with a plain
    // delay at the oversampled rate (JUCE's own integer-latency option uses an allpass that bends the phase).
    juce::AudioBuffer<float> osDelay;
    int osDelayLen = 0, osDelayPos = 0;

    juce::AudioBuffer<float> dryRing, dryNow;   // the input delayed by the oversampling latency
    juce::AudioBuffer<float> wholeNow;          // the compressed signal as it is without Listen (filled only while agWhole needs it)
    int dryPos = 0;
    juce::SmoothedValue<float> sGain, sBypass, sAuto, sMix, sDelta, sSolo;
    std::atomic<bool> bypassSettled { false };   // the output is the bypassed input in full (the fade to Bypass is over)
    std::atomic<bool> audioSeen { false };       // a block has been processed since the last full reset
    std::atomic<bool> resetPending { false };    // a reset() left to the next block (see reset())
    std::atomic<juce::uint32> lastBlockMs { 0 }; // when the last block ended (nowMs())
    juce::uint32 stoppedAfterMs = 500;           // a pause this long or longer between two blocks: the audio had stopped
    int agWhole = 0;   // samples left during which the auto gain measures wholeNow instead of the output (Listen: Harmonics)

    // auto gain: slow K-weighted loudness match of the output to the dry input (same as Tamer)
    Biquad shelfD[2], hpD[2], shelfW[2], hpW[2];
    double accD = 0.0, accW = 0.0, pD = 0.0, pW = 0.0, agGain = 1.0, agStep = 0.0, agTgtDb = 0.0, agA = 0.0;
    int agCount = 0;
    bool agValid = false;

    std::atomic<float>* rawThresh = nullptr;
    std::atomic<float>* rawRatio = nullptr;
    std::atomic<float>* rawAttack = nullptr;
    std::atomic<float>* rawRelease = nullptr;
    std::atomic<float>* rawGain = nullptr;
    std::atomic<float>* rawAuto = nullptr;
    std::atomic<float>* rawBypass = nullptr;
    std::atomic<float>* rawKnee = nullptr;
    std::atomic<float>* rawMix = nullptr;
    std::atomic<float>* rawHarm = nullptr;
    std::atomic<float>* rawListen = nullptr;
    // the seven knobs' defaults: what a value that is not a number is read as (numberOr in the .cpp)
    float defThresh = 0.0f, defKnee = 0.0f, defAttack = 0.0f, defRelease = 0.0f, defHarm = 0.0f, defMix = 0.0f, defGain = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HanamiAudioProcessor)
};
