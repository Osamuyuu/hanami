#include "Params.h"

#include <cmath>
#include <memory>

namespace hanami
{

namespace
{
    using Range = juce::NormalisableRange<float>;
    using FloatAttr = juce::AudioParameterFloatAttributes;
    using ChoiceAttr = juce::AudioParameterChoiceAttributes;

    Range skewed (float lo, float hi, float centre, float step)
    {
        Range r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    }

    // "-0.0": a value that rounds to zero is written without the minus sign (Gain moves in 0.01 dB steps and shows one decimal)
    juce::String numberText (float v, int decimals)
    {
        const juce::String s (v, decimals);
        return s.startsWithChar ('-') && ! s.containsAnyOf ("123456789") ? s.substring (1) : s;
    }

    // The value text ends in its unit. The parameter gets no unit label besides: a host that prints the text and
    // the label (VST3: the units field) would show the unit twice. (JUCE's Audio Unit wrapper never reads the label.)
    FloatAttr fmt (const juce::String& unit, int decimals)
    {
        return FloatAttr().withStringFromValueFunction ([unit, decimals] (float v, int) { return numberText (v, decimals) + " " + unit; });
    }

    // Attack moves in 0.01 ms steps below 10 ms: show them (0.15 ms, not 0.2 ms)
    FloatAttr fmtAttack()
    {
        return fmt ("ms", 1).withStringFromValueFunction ([] (float v, int) { return numberText (v, v < 9.995f ? 2 : 1) + " ms"; });
    }

    // Text typed into a host's own field for the parameter (the plug-in's value boxes check the text themselves).
    // A parameter's text functions are made before the parameter is, so they reach it through a holder that is
    // filled in once it exists.

    // version hint: 1 = parameters of Hanami 1.0, 2 = added in 1.1, 3 = added in 1.2 (keeps the Audio Unit parameter order)
    void addFloat (juce::AudioProcessorValueTreeState::ParameterLayout& l, const juce::String& id,
                   const juce::String& name, Range range, float def, FloatAttr attr, int version = 1)
    {
        // the number in the text; text without a number leaves the value where it is (0 would be 0 dB of Threshold, 0 % of Mix)
        auto self = std::make_shared<juce::AudioParameterFloat*> (nullptr);
        attr = attr.withValueFromStringFunction ([self, def] (const juce::String& s)
        {
            float v = 0.0f;
            if (parseNumber (s, v))
                return v;
            return *self != nullptr ? (*self)->get() : def;
        });
        auto p = std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def, attr);
        *self = p.get();
        l.add (std::move (p));
    }

    // fromText (text, index now) -> index
    void addChoice (juce::AudioProcessorValueTreeState::ParameterLayout& l, const juce::String& id, const juce::String& name,
                    const juce::StringArray& names, int def, int (*fromText) (const juce::String&, int), ChoiceAttr attr, int version)
    {
        auto self = std::make_shared<juce::AudioParameterChoice*> (nullptr);
        attr = attr.withValueFromStringFunction ([self, def, fromText] (const juce::String& s)
        {
            return fromText (s, *self != nullptr ? (*self)->getIndex() : def);
        });
        auto p = std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, version }, name, names, def, attr);
        *self = p.get();
        l.add (std::move (p));
    }

    // One of the four names, or just the number in front ("8", "8 : 1", "8/1" -> 8:1): the nearest ratio, the lower
    // one when it is half way. Text without a number leaves the ratio where it is (JUCE's own lookup knows the exact
    // names only and takes everything else as the first one, 1.5:1).
    int ratioFromText (const juce::String& text, int indexNow)
    {
        const auto t = text.trim();
        const int named = ratioNames().indexOf (t, true);
        if (named >= 0)
            return named;
        float r = 0.0f;
        if (! parseNumber (t.upToFirstOccurrenceOf (":", false, false).upToFirstOccurrenceOf ("/", false, false), r))
            return indexNow;
        int best = 0;
        for (int i = 1; i < kNumRatios; ++i)
            if (std::abs (ratioForIndex (i) - r) < std::abs (ratioForIndex (best) - r))
                best = i;
        return best;
    }

    // One of the three names, upper or lower case; anything else leaves Listen where it is
    int listenFromText (const juce::String& text, int indexNow)
    {
        const int named = listenNames().indexOf (text.trim(), true);
        return named >= 0 ? named : indexNow;
    }
}

bool parseNumber (const juce::String& text, float& value)
{
    auto t = text.replaceCharacter ((juce::juce_wchar) 0x2212, '-')    // minus sign
                 .replaceCharacter ((juce::juce_wchar) 0x2013, '-');   // en dash
    if (t.containsChar (',') && ! t.containsChar ('.'))
        t = t.replaceCharacter (',', '.');                              // decimal comma
    t = t.retainCharacters ("-0123456789.");
    if (! t.containsAnyOf ("0123456789"))
        return false;
    value = t.getFloatValue();
    return true;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;

    addFloat (l, pid::thresh,  "Threshold", Range (kThreshMin, kThreshMax, 0.1f), -18.0f, fmt ("dB", 1));
    addChoice (l, pid::ratio, "Ratio", ratioNames(), 2, ratioFromText, ChoiceAttr(), 1);
    addFloat (l, pid::attack,  "Attack",  skewed (0.1f, 100.0f, 10.0f, 0.01f), 10.0f, fmtAttack());
    addFloat (l, pid::release, "Release", skewed (1.0f, 500.0f, 80.0f, 0.1f), 100.0f, fmt ("ms", 0));
    addFloat (l, pid::gain,    "Gain",    Range (-12.0f, 12.0f, 0.01f), 0.0f, fmt ("dB", 1));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::autogain, 1 }, "Auto Gain", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::bypass, 1 }, "Bypass", false));
    addFloat (l, pid::knee, "Knee", Range (0.0f, 24.0f, 0.1f), 6.0f, fmt ("dB", 1), 2);
    addFloat (l, pid::mix,  "Mix",  Range (0.0f, 100.0f, 0.1f), 100.0f, fmt ("%", 0), 2);
    addFloat (l, pid::harm, "Harmonics", Range (0.0f, 200.0f, 0.1f), 100.0f, fmt ("%", 0), 3);
    addChoice (l, pid::listen, "Listen", listenNames(), 0, listenFromText, ChoiceAttr().withAutomatable (false), 3);
    return l;
}

} // namespace hanami
