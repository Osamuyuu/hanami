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

inline juce::Font uiFont (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (uiTypefaceName(), height, bold ? juce::Font::bold : juce::Font::plain));
}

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
