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
    juce::Font getPopupMenuFont() override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
};

} // namespace hanami
