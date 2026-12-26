#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace hanami
{

enum class ThemeId { Sakura = 0, Dark = 1 };

/** The steps of the gear menu's "UI Scale". */
constexpr float kScales[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = true;

    juce::Colour bg, bar, field, line, text, textDim, title, accent, accentText;
    juce::Colour outline;                   // the edge of buttons and value boxes (line: separators and grid)
    juce::Colour knobTrack, knobTop, knobBottom, knobRim, knobPointer, knobShadow;
    juce::Colour buttonOn, buttonOnText, buttonOnLine;
    juce::Colour warnOn, warnOnText;        // Bypass and Listen while they are on: what is heard is not the mix
    juce::Colour popupBg, popupHighlight, popupHighlightText, editorBg;
    juce::Colour thresh, threshHalo, threshText;
    juce::Colour gr, grBar, grFill, grText; // gain reduction: line / meter bar / fill under the line / numbers
    juce::Colour grOff, grOffFill;          // the same while bypassed: worked out, but not heard
    juce::Colour inTop, inBottom, inLine;   // input level: fill (gradient) and its edge
    juce::Colour outLine;                   // output level line
    juce::Colour meterWell, meterLow, meterHigh;
    juce::Colour over, overText;            // a level above 0 dBFS
    juce::Colour petal, petalCentre, flowerEye;   // loose petals (transparent = none), the title flower, its centre
    juce::Colour readoutBg, readoutLine;
};

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;

/** The theme in effect for every Hanami editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** The choices that belong to this computer and not to a project: theme and UI scale. Shared by all open editors
    through juce::SharedResourcePointer. Sakura unless Dark was picked, 100 % unless another scale was. Saved in
    %APPDATA%\Hanami\Hanami.settings (macOS: ~/Library/Application Support/Hanami/Hanami.settings). */
class ThemeManager : public juce::ChangeBroadcaster
{
public:
    ThemeManager();

    void setTheme (ThemeId);
    void setScale (float);                 // one of kScales
    float getScale() const noexcept { return scale; }
    /** Picks up what another copy of the plug-in has saved (cheap: looks at the file's time and size first). */
    void syncWithFile();

    static ThemeId loadSaved();
    static float loadSavedScale();
    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    void save (const char* key, const juce::var& value);
    void noteFile();
    float scale = 1.0f;
    juce::int64 fileTime = 0, fileSize = -1;

    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace hanami
