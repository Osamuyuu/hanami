#include "HanamiLookAndFeel.h"

namespace hanami
{

juce::Path makePetal (float cx, float cy, float length, float angle)
{
    // petal along +y from the base at (0, 0) to the notched tip at (0, length)
    const float w = length * 0.42f;
    juce::Path p;
    p.startNewSubPath (0.0f, 0.0f);
    p.cubicTo (-w, length * 0.25f, -w * 0.95f, length * 0.85f, -length * 0.14f, length);
    p.lineTo (0.0f, length * 0.86f);                     // the notch
    p.lineTo (length * 0.14f, length);
    p.cubicTo (w * 0.95f, length * 0.85f, w, length * 0.25f, 0.0f, 0.0f);
    p.closeSubPath();
    p.applyTransform (juce::AffineTransform::rotation (angle).translated (cx, cy));
    return p;
}

juce::Path makeBlossom (float cx, float cy, float radius, float rotation)
{
    juce::Path p;
    for (int k = 0; k < 5; ++k)
    {
        const float a = rotation + (float) k * juce::MathConstants<float>::twoPi / 5.0f;
        p.addPath (makePetal (cx, cy, radius, a + juce::MathConstants<float>::pi));
    }
    return p;
}

HanamiLookAndFeel::HanamiLookAndFeel()
{
    setDefaultSansSerifTypefaceName (uiTypefaceName());
    applyPalette (pal());
}

void HanamiLookAndFeel::applyPalette (const Palette& p)
{
    // start from JUCE's matching scheme so anything not themed below fits the background
    setColourScheme (p.light ? getLightColourScheme() : getDarkColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, p.bg);
    setColour (juce::Label::textColourId, p.text);
    setColour (juce::TextButton::buttonColourId, p.field);
    setColour (juce::TextButton::buttonOnColourId, p.buttonOn);
    setColour (juce::TextButton::textColourOffId, p.text);
    setColour (juce::TextButton::textColourOnId, p.buttonOnText);
    setColour (juce::PopupMenu::backgroundColourId, p.popupBg);
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::headerTextColourId, p.textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.popupHighlight);
    setColour (juce::PopupMenu::highlightedTextColourId, p.popupHighlightText);
    setColour (juce::TextEditor::backgroundColourId, p.editorBg);
    setColour (juce::TextEditor::textColourId, p.text);
    setColour (juce::TextEditor::outlineColourId, p.line);
    setColour (juce::TextEditor::focusedOutlineColourId, p.accent);
    setColour (juce::TextEditor::highlightColourId, p.accent.withAlpha (0.3f));
    setColour (juce::TextEditor::highlightedTextColourId, p.text);
    setColour (juce::CaretComponent::caretColourId, p.text);
    setColour (juce::Label::textWhenEditingColourId, p.text);
    setColour (juce::Label::backgroundWhenEditingColourId, p.editorBg);
    setColour (juce::Label::outlineWhenEditingColourId, p.accent);
    setColour (juce::Slider::thumbColourId, p.accent);
    setColour (juce::Slider::trackColourId, p.accent);
    setColour (juce::Slider::backgroundColourId, p.knobTrack);
    setColour (juce::TooltipWindow::backgroundColourId, p.popupBg);
    setColour (juce::TooltipWindow::textColourId, p.text);
    setColour (juce::TooltipWindow::outlineColourId, p.line);
}

void HanamiLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                          float startAngle, float endAngle, juce::Slider& slider)
{
    const auto& p = pal();
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX(), cy = bounds.getCentreY();
    const float arcR = radius - 3.0f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool bipolar = slider.getProperties()["bipolar"];
    const float stroke = juce::jlimit (3.0f, 6.0f, radius * 0.11f);

    juce::Path track;
    track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (p.knobTrack);
    g.strokePath (track, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (cx, cy, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (slider.isEnabled() ? p.accent : p.textDim);
        g.strokePath (value, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float bodyR = radius - stroke - 5.0f;
    if (bodyR > 2.0f)
    {
        if (! p.knobShadow.isTransparent())
        {
            g.setColour (p.knobShadow);
            g.fillEllipse (cx - bodyR - 1.0f, cy - bodyR + 1.0f, (bodyR + 1.0f) * 2.0f, (bodyR + 1.0f) * 2.0f);
        }
        g.setGradientFill (juce::ColourGradient (p.knobTop, cx, cy - bodyR, p.knobBottom, cx, cy + bodyR, false));
        g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (p.knobRim);
        g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        juce::Path pointer;
        const float pw = juce::jlimit (2.5f, 4.0f, bodyR * 0.09f);
        pointer.addRoundedRectangle (-pw * 0.5f, -bodyR + 4.0f, pw, bodyR * 0.42f, pw * 0.5f);
        g.setColour (p.knobPointer);
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (cx, cy));
    }
}

void HanamiLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgColour,
                                              bool over, bool down)
{
    const auto& p = pal();
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = bgColour;
    if (p.light)
    {
        if (down)       c = c.interpolatedWith (p.accent, 0.28f);
        else if (over)  c = c.interpolatedWith (p.accent, 0.14f);
    }
    else
    {
        if (down)       c = c.brighter (0.15f);
        else if (over)  c = c.brighter (0.07f);
    }
    const float corner = juce::jmin (r.getHeight() * 0.5f, 10.0f);   // pill shaped
    g.setColour (c);
    g.fillRoundedRectangle (r, corner);
    g.setColour (p.line);
    g.drawRoundedRectangle (r, corner, 1.0f);
}

// JUCE squeezes button text sideways (down to 70 %) when it thinks it might not fit; draw it at its true width
void HanamiLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, false);
}

juce::Font HanamiLookAndFeel::getTextButtonFont (juce::TextButton&, int h) { return uiFont (juce::jmin (16.0f, (float) h * 0.55f), true); }
juce::Font HanamiLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeight(), l.getFont().isBold()); }
juce::Font HanamiLookAndFeel::getPopupMenuFont() { return uiFont (16.0f); }

// Tooltips in the plug-in's own font at 15 px (JUCE's are 13 px), wrapped at 420 px.
namespace
{
    juce::TextLayout tooltipLayout (const juce::String& text, juce::Colour colour)
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::centredLeft);
        s.append (text, uiFont (15.0f), colour);
        juce::TextLayout layout;
        layout.createLayout (s, 420.0f);
        return layout;
    }
}

juce::Rectangle<int> HanamiLookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                                          juce::Rectangle<int> parentArea)
{
    const auto layout = tooltipLayout (tipText, juce::Colours::black);
    const int w = (int) std::ceil (layout.getWidth()) + 20, h = (int) std::ceil (layout.getHeight()) + 12;
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void HanamiLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f);
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (findColour (juce::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
    tooltipLayout (text, findColour (juce::TooltipWindow::textColourId)).draw (g, r.reduced (10.0f, 6.0f));
}

} // namespace hanami
