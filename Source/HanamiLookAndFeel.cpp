#include "HanamiLookAndFeel.h"

namespace hanami
{

namespace { float fontStretch = 1.0f; }
void setFontStretchForTesting (float stretch) { fontStretch = stretch; }

juce::Rectangle<float> capitalOf (const juce::FontOptions& options)
{
    const auto face = juce::Font (options).getTypefacePtr();
    juce::Path capital;
    if (const auto glyph = face != nullptr ? face->getNominalGlyphForCodepoint ('H') : std::nullopt)
        face->getOutlineForGlyph ((int) *glyph, capital);
    return capital.getBounds();
}

juce::FontOptions withCapitalsCentred (const juce::FontOptions& options, juce::Rectangle<float> capital)
{
    if (capital.isEmpty())
        return options;
    constexpr float below = 0.064f;         // the middle of Malgun Gothic's H, under the middle of the line; all this in em
    const juce::Font f (options);
    // the middle of the letter where it is drawn, not half its height: the capitals of Apple SD Gothic Neo stand above the baseline
    const float line = f.getHeight() / f.getHeightInPoints(), ascent = 0.5f * line - capital.getCentreY() + below;
    return options.withAscentOverride (ascent).withDescentOverride (line - ascent);
}

juce::Font uiFont (float em, bool bold)
{
    auto plain = [] (bool b) { return juce::FontOptions (uiTypefaceName(), 15.0f, b ? juce::Font::bold : juce::Font::plain); };
   #if JUCE_MAC
    auto centred = [&plain] (bool b) { return withCapitalsCentred (plain (b), capitalOf (plain (b))); };
    static const juce::FontOptions options[] { centred (false), centred (true) };
    const juce::Font f (options[bold ? 1 : 0].withPointHeight (em));
   #else
    const juce::Font f (plain (bold).withPointHeight (em));
   #endif
    return juce::exactlyEqual (fontStretch, 1.0f) ? f : f.withHorizontalScale (fontStretch);
}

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
    setColour (juce::TextEditor::outlineColourId, p.outline);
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
        g.setColour (! slider.isEnabled() ? p.textDim : slider.getProperties()["threshold"] ? p.thresh : p.accent);   // the colour of its line in the graph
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
        const float pw = juce::jlimit (3.5f, 6.0f, bodyR * 0.10f);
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
    // two halves of one button (Simple | Full): round corners at the outer ends only
    const bool left = ! b.isConnectedOnLeft(), right = ! b.isConnectedOnRight();
    juce::Path shape;
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), corner, corner, left, right, left, right);
    g.setColour (c);
    g.fillPath (shape);
    g.setColour (b.getToggleState() ? p.buttonOnLine : p.outline);
    g.strokePath (shape, juce::PathStrokeType (1.0f));
}

// JUCE squeezes button text sideways (down to 70 %) when it thinks it might not fit; draw it at its true width
void HanamiLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.62f));
    g.drawText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, false);
}

juce::Font HanamiLookAndFeel::getTextButtonFont (juce::TextButton& b, int)
{
    // a button that shows a value (Ratio) or stands beside the large knobs of the Simple view has a size of its own
    const float own = b.getProperties()["fontSize"];
    return uiFont (own > 0.0f ? own : kButtonFont, true);
}
juce::Font HanamiLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeightInPoints(), l.getFont().isBold()); }
juce::Font HanamiLookAndFeel::getPopupMenuFont() { return uiFont (15.5f); }     // (JUCE draws the lines of a menu a little smaller)

// As JUCE does it, but a value box has the round corners of the buttons beside it.
void HanamiLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    const auto box = label.getLocalBounds().toFloat().reduced (0.5f);
    const float corner = juce::jmin (6.0f, box.getHeight() * 0.25f), alpha = label.isEnabled() ? 1.0f : 0.5f;
    g.setColour (label.findColour (juce::Label::backgroundColourId));
    g.fillRoundedRectangle (box, corner);
    if (! label.isBeingEdited())
    {
        const auto font = getLabelFont (label);
        const auto area = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());
        g.setColour (label.findColour (juce::Label::textColourId).withMultipliedAlpha (alpha));
        g.setFont (font);
        g.drawFittedText (label.getText(), area, label.getJustificationType(),
                          juce::jmax (1, (int) ((float) area.getHeight() / font.getHeight())), label.getMinimumHorizontalScale());
    }
    g.setColour (label.findColour (juce::Label::outlineColourId).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (box, corner, 1.0f);
}

// JUCE writes a line that cannot be chosen (the version) at half strength: too faint to read. Here it is dimmed text.
void HanamiLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                           bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                           const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour)
{
    const auto dim = pal().textDim;
    LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, true, isHighlighted && isActive, isTicked, hasSubMenu, text,
                                       shortcutKeyText, icon, isActive ? textColour : &dim);
}

} // namespace hanami
