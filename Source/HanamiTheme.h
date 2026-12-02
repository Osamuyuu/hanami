#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace hanami
{

enum class ThemeId { Sakura = 0, Dark = 1 };

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = true;

    juce::Colour bg, bar, field, line, text, textDim, title, accent, accentText;
    juce::Colour knobTrack, knobTop, knobBottom, knobRim, knobPointer, knobShadow;
    juce::Colour buttonOn, buttonOnText, bypassOn;
    juce::Colour popupBg, popupHighlight, popupHighlightText, editorBg;
    juce::Colour thresh, threshText;
    juce::Colour gr, grFill;               // gain reduction line / fill
    juce::Colour inTop, inBottom;           // input level fill (gradient)
    juce::Colour outLine;                   // output level line
    juce::Colour meterWell, meterLow, meterHigh, meterClip;
    juce::Colour harm, harmMax;             // harmonic bars: now / possible at 20 dB
    juce::Colour petal, petalCentre;        // decoration and the title flower
    juce::Colour readoutBg, readoutLine;
};

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;

/** The theme in effect for every Hanami editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** The saved theme choice, shared by all open editors through juce::SharedResourcePointer.
    Sakura unless Dark was picked. Saved in %APPDATA%\Hanami\Hanami.settings
    (macOS: ~/Library/Application Support/Hanami/Hanami.settings). */
class ThemeManager : public juce::ChangeBroadcaster
{
public:
    ThemeManager();

    void setTheme (ThemeId);

    static ThemeId loadSaved();
    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace hanami
