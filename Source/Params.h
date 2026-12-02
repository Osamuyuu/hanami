#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace hanami
{

namespace pid
{
    inline const juce::String thresh   { "thresh" };
    inline const juce::String ratio    { "ratio" };
    inline const juce::String attack   { "attack" };
    inline const juce::String release  { "release" };
    inline const juce::String gain     { "gain" };
    inline const juce::String autogain { "autogain" };
    inline const juce::String bypass   { "bypass" };
    inline const juce::String knee     { "knee" };     // added in 1.1
    inline const juce::String mix      { "mix" };      // added in 1.1
}

/** Ratio buttons: 1.5:1, 2:1, 4:1, 8:1 (parameter index 0..3). */
constexpr int kNumRatios = 4;
inline float ratioForIndex (int i) noexcept
{
    constexpr float r[kNumRatios] = { 1.5f, 2.0f, 4.0f, 8.0f };
    return r[juce::jlimit (0, kNumRatios - 1, i)];
}
inline juce::StringArray ratioNames() { return { "1.5:1", "2:1", "4:1", "8:1" }; }

constexpr float kThreshMin = -80.0f, kThreshMax = 6.0f;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace hanami
