#include "Params.h"

namespace hanami
{

namespace
{
    using Range = juce::NormalisableRange<float>;
    using FloatAttr = juce::AudioParameterFloatAttributes;

    Range skewed (float lo, float hi, float centre, float step)
    {
        Range r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    }

    FloatAttr fmt (const juce::String& unit, int decimals)
    {
        return FloatAttr()
            .withLabel (unit)
            .withStringFromValueFunction ([unit, decimals] (float v, int) { return juce::String (v, decimals) + " " + unit; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("-0123456789.").getFloatValue(); });
    }

    // version hint: 1 = parameters of Hanami 1.0, 2 = added in 1.1 (keeps the Audio Unit parameter order)
    void addFloat (juce::AudioProcessorValueTreeState::ParameterLayout& l, const juce::String& id,
                   const juce::String& name, Range range, float def, FloatAttr attr, int version = 1)
    {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def, attr));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;

    addFloat (l, pid::thresh,  "Threshold", Range (kThreshMin, kThreshMax, 0.1f), -18.0f, fmt ("dB", 1));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { pid::ratio, 1 }, "Ratio", ratioNames(), 2));
    addFloat (l, pid::attack,  "Attack",  skewed (0.1f, 100.0f, 10.0f, 0.01f), 10.0f, fmt ("ms", 1));
    addFloat (l, pid::release, "Release", skewed (1.0f, 500.0f, 80.0f, 0.1f), 100.0f, fmt ("ms", 0));
    addFloat (l, pid::gain,    "Gain",    Range (-12.0f, 12.0f, 0.01f), 0.0f, fmt ("dB", 1));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::autogain, 1 }, "Auto Gain", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::bypass, 1 }, "Bypass", false));
    addFloat (l, pid::knee, "Knee", Range (0.0f, 24.0f, 0.1f), 6.0f, fmt ("dB", 1), 2);
    addFloat (l, pid::mix,  "Mix",  Range (0.0f, 100.0f, 0.1f), 100.0f, fmt ("%", 0), 2);
    return l;
}

} // namespace hanami
