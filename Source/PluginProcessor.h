#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "HanamiDsp.h"
#include "Params.h"

class HanamiAudioProcessor : public juce::AudioProcessor
{
public:
    HanamiAudioProcessor();
    ~HanamiAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;

    // for the editor: peaks / largest gain reduction since the editor last read them
    std::atomic<float> inPeak[2] {}, outPeak[2] {}, grPeak { 0.0f };
    std::atomic<float> autoGainDb { 0.0f };   // current auto-gain amount (estimated even while it is off)
    std::atomic<juce::uint32> blockCount { 0 };   // bumped after every block: the editor only moves its displays on new audio
    int uiWidth = 920, uiHeight = 560;

private:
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

    void processChunk (juce::AudioBuffer<float>&, int start, int n, int nCh) noexcept;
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
    int dryPos = 0;
    juce::SmoothedValue<float> sGain, sBypass, sAuto, sMix;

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HanamiAudioProcessor)
};
