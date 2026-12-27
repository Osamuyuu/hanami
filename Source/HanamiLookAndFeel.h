#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "HanamiTheme.h"

namespace hanami
{

/** A system font that has Hangul glyphs. */
inline juce::String uiTypefaceName()
{
   #if JUCE_MAC || JUCE_IOS
    return "Apple SD Gothic Neo";
   #else
    return "Malgun Gothic";
   #endif
}

/** A font by the size of its letters in em px: what a text program calls "15 px". (JUCE's own font height is ascent +
    descent, 1.33 em in Malgun Gothic and something else in the Mac's font: one number would give letters of two sizes.) */
juce::Font uiFont (float em, bool bold = false);

/** The same font with its capitals and digits as far down in the line as Malgun Gothic has them; size and height of the line
    stay. A Mac's font has them higher: in buttons and value boxes they stood 2 to 3 px above the middle. */
juce::FontOptions withCapitalsCentred (const juce::FontOptions&, juce::Rectangle<float> capital);

/** Where an H of the font is drawn, in em: the baseline is 0, above it is negative. */
juce::Rectangle<float> capitalOf (const juce::FontOptions&);

/** Letters as much wider as another system's are, for the window test. */
void setFontStretchForTesting (float);

/** How wide a line of text is. */
inline float textWidth (const juce::Font& font, const juce::String& text) { return juce::GlyphArrangement::getStringWidth (font, text); }

/** The letters on every button that has no size of its own (em px). */
constexpr float kButtonFont = 14.0f;

/** Korean text (the source files are UTF-8 without a BOM). */
inline juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }

/** Five-petal cherry blossom (each petal notched at the tip), centred on (cx, cy). */
juce::Path makeBlossom (float cx, float cy, float radius, float rotation = 0.0f);

/** One loose petal, pointing along `angle` (radians). */
juce::Path makePetal (float cx, float cy, float length, float angle);

class HanamiLookAndFeel : public juce::LookAndFeel_V4
{
public:
    HanamiLookAndFeel();

    /** Re-colours everything drawn through this look-and-feel (call sendLookAndFeelChange() afterwards). */
    void applyPalette (const Palette&);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getLabelFont (juce::Label&) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
};

} // namespace hanami
