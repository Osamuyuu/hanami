// What a window really shows, measured: every text that is drawn (string, height, colour, place) with the contrast
// against the picture behind it, texts that run into each other, texts that are cut off or painted over, and what
// asks to be redrawn. Used by the window test; not part of the plug-in.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <vector>

namespace probe
{

inline double luminance (juce::Colour c)
{
    auto lin = [] (float v) { return v <= 0.04045f ? (double) v / 12.92 : std::pow (((double) v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin (c.getFloatRed()) + 0.7152 * lin (c.getFloatGreen()) + 0.0722 * lin (c.getFloatBlue());
}

/** WCAG contrast ratio of two opaque colours, 1 .. 21. */
inline double contrast (juce::Colour a, juce::Colour b)
{
    const double la = luminance (a), lb = luminance (b);
    return (std::max (la, lb) + 0.05) / (std::min (la, lb) + 0.05);
}

struct Text
{
    juce::String text;
    float height = 0.0f;                  // of the font in em px (what a text program calls "15 px"; JUCE's own height is
                                          // ascent + descent, 1.33 em in Malgun Gothic), at 100 %
    bool bold = false;
    juce::Colour colour;                  // with its opacity
    juce::Rectangle<float> box;           // the letters' ink, in pixels of the picture
    juce::Rectangle<float> clip;          // what may be drawn on there
    float baseline = 0.0f;
    bool covered = false, partlyCovered = false;      // by something opaque drawn later
    double contrast = 0.0;                // against what is behind it (the worst twentieth of the box left out)
    double seen = 0.0;                    // the strongest contrast its letters reach in the finished picture
    juce::Colour behind;

    bool isCut (float scale) const
    {
        const float slack = 0.75f * scale;
        return box.getX() < clip.getX() - slack || box.getRight() > clip.getRight() + slack
            || box.getY() < clip.getY() - slack || box.getBottom() > clip.getBottom() + slack;
    }
};

/** Glyph numbers back to letters. */
class Letters
{
public:
    juce::juce_wchar find (const juce::Font& f, int glyph)
    {
        const auto face = f.getTypefacePtr();
        auto& m = maps[face.get()];
        if (m.empty())
        {
            const int ranges[][2] = { { 0x20, 0x24f }, { 0x2010, 0x2044 }, { 0x2190, 0x21ff }, { 0x2200, 0x22ff }, { 0x25a0, 0x25ff },
                                      { 0x3131, 0x318e }, { 0xac00, 0xd7a3 } };
            for (auto& r : ranges)
                for (int c = r[0]; c <= r[1]; ++c)
                    if (const auto g = face->getNominalGlyphForCodepoint ((juce::juce_wchar) c))
                        if (*g != 0)
                            m.emplace ((int) *g, (juce::juce_wchar) c);
            keep.push_back (face);
        }
        if (const auto it = m.find (glyph); it != m.end())
            return it->second;

        // a font may have a second shape of a character for Korean text: the characters once more, as they come out within a word
        for (auto [from, to] : { std::pair { 0x20, 0x7e }, std::pair { 0x2010, 0x2044 } })
            for (int c = from; c <= to; ++c)
                for (const juce::juce_wchar beside : { (juce::juce_wchar) 'a', (juce::juce_wchar) 0xac00 })
                    if (face->getNominalGlyphForCodepoint ((juce::juce_wchar) c).value_or (0) != 0)
                    {
                        const auto word = juce::String::charToString (beside);
                        juce::GlyphArrangement line;
                        line.addLineOfText (f, word + juce::String::charToString ((juce::juce_wchar) c) + word, 0.0f, 0.0f);
                        if (line.getNumGlyphs() == 3)
                            m.emplace (line.getGlyph (1).getGlyphIndex(), (juce::juce_wchar) c);
                    }
        return m.emplace (glyph, (juce::juce_wchar) '?').first->second;
    }

private:
    std::map<const juce::Typeface*, std::unordered_map<int, juce::juce_wchar>> maps;
    std::vector<juce::Typeface::Ptr> keep;
};

/** Draws like JUCE's software renderer and writes down every text on the way; or leaves the texts out. */
class Recorder final : public juce::LowLevelGraphicsSoftwareRenderer
{
    using Base = juce::LowLevelGraphicsSoftwareRenderer;

public:
    Recorder (const juce::Image& image, std::vector<Text>* list) : Base (image), out (list) { stack.push_back ({}); }

    void setOrigin (juce::Point<int> o) override
    {
        now().t = juce::AffineTransform::translation (o.toFloat()).followedBy (now().t);
        Base::setOrigin (o);
    }
    void addTransform (const juce::AffineTransform& t) override
    {
        now().t = t.followedBy (now().t);
        Base::addTransform (t);
    }
    void saveState() override    { const auto s = now(); stack.push_back (s); Base::saveState(); }
    void restoreState() override { if (stack.size() > 1) stack.pop_back(); Base::restoreState(); }
    void beginTransparencyLayer (float opacity) override
    {
        auto s = now();
        s.alpha *= opacity;
        stack.push_back (s);
        Base::beginTransparencyLayer (opacity);
    }
    void endTransparencyLayer() override { if (stack.size() > 1) stack.pop_back(); Base::endTransparencyLayer(); }
    void setFill (const juce::FillType& f) override { now().fill = f; Base::setFill (f); }
    void setOpacity (float o) override              { now().fill.setOpacity (o); Base::setOpacity (o); }

    void fillRect (const juce::Rectangle<int>& r, bool replace) override { cover (r.toFloat()); Base::fillRect (r, replace); }
    void fillRect (const juce::Rectangle<float>& r) override             { cover (r); Base::fillRect (r); }
    void fillPath (const juce::Path& p, const juce::AffineTransform& t) override
    {
        if (out != nullptr && isOpaque())
        {
            const auto all = t.followedBy (now().t);
            const auto area = p.getBounds().transformedBy (all).getIntersection (deviceClip());
            for (auto& x : *out)
            {
                if (x.covered || ! area.intersects (x.box))
                    continue;
                int in = 0;
                for (auto c : { x.box.getCentre(), x.box.getTopLeft(), x.box.getTopRight(), x.box.getBottomLeft(), x.box.getBottomRight() })
                    in += deviceClip().contains (c) && p.contains (c.transformedBy (all.inverted())) ? 1 : 0;
                x.covered = in == 5;
                x.partlyCovered = x.partlyCovered || (in > 0 && in < 5);
            }
        }
        Base::fillPath (p, t);
    }

    void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions, const juce::AffineTransform& t) override
    {
        if (out == nullptr)
            return;                                 // the picture without its texts
        Base::drawGlyphs (glyphs, positions, t);

        const auto& font = getFont();
        const auto face = font.getTypefacePtr();
        const auto all = t.followedBy (now().t);
        const float em = font.getHeightInPoints();
        Text x;
        bool any = false;
        for (size_t i = 0; i < glyphs.size(); ++i)
        {
            x.text << juce::String::charToString (letters().find (font, glyphs[i]));
            const auto ink = face->getGlyphBounds (glyphs[i]);
            if (ink.isEmpty())
                continue;
            const float wide = em * font.getHorizontalScale();
            const auto placed = juce::Rectangle<float> (ink.getX() * wide + positions[i].x, ink.getY() * em + positions[i].y, ink.getWidth() * wide, ink.getHeight() * em)
                                    .transformedBy (all);
            x.box = any ? x.box.getUnion (placed) : placed;
            any = true;
        }
        const auto start = positions.empty() ? juce::Point<float>() : positions[0].transformedBy (all);
        if (! any)
        {
            // the blank between two words of a line in two fonts is drawn by itself
            if (! out->empty() && std::abs (out->back().baseline - start.y) < 0.5f && std::abs (start.x - out->back().box.getRight()) < em * 0.47f)
                out->back().text << x.text;
            return;
        }
        x.height = em * std::abs (all.getDeterminant() > 0.0f ? std::sqrt (all.getDeterminant()) : 1.0f);
        x.bold = font.isBold();
        x.colour = now().fill.colour.withMultipliedAlpha (now().alpha);
        x.clip = deviceClip();
        x.baseline = start.y;
        // one line in two fonts (a character the interface font does not have) is one text
        if (! out->empty())
        {
            auto& last = out->back();
            if (std::abs (last.baseline - x.baseline) < 0.5f && last.colour == x.colour && last.clip == x.clip
                && x.box.getX() >= last.box.getX() && x.box.getX() - last.box.getRight() < x.height * 0.47f && std::abs (last.height - x.height) < 0.1f)
            {
                last.text << x.text;
                last.box = last.box.getUnion (x.box);
                return;
            }
        }
        out->push_back (x);
    }

private:
    struct State
    {
        juce::AffineTransform t;
        juce::FillType fill { juce::Colours::black };
        float alpha = 1.0f;
    };

    State& now() { return stack.back(); }
    juce::Rectangle<float> deviceClip() { return getClipBounds().toFloat().transformedBy (now().t); }
    bool isOpaque() { return now().fill.isColour() && now().fill.colour.getFloatAlpha() * now().alpha > 0.85f; }
    void cover (juce::Rectangle<float> r)
    {
        if (out == nullptr || ! isOpaque())
            return;
        const auto area = r.transformedBy (now().t).getIntersection (deviceClip());
        for (auto& x : *out)
        {
            if (x.covered || ! area.intersects (x.box))
                continue;
            if (area.contains (x.box))
                x.covered = true;
            else if (const auto common = area.getIntersection (x.box); common.getWidth() > 1.5f && common.getHeight() > 1.5f)
                x.partlyCovered = true;
        }
    }
    static Letters& letters() { static Letters l; return l; }

    std::vector<State> stack;
    std::vector<Text>* out;
};

struct Shot
{
    juce::Image full, back;                 // the window, and the same without its texts
    std::vector<Text> texts;                // that can be seen (what is wholly painted over is left out)
    float scale = 1.0f;

    /** The texts whose ink lies in an area of the window (in the window's own coordinates). */
    std::vector<const Text*> in (juce::Rectangle<float> area) const
    {
        std::vector<const Text*> v;
        for (auto& t : texts)
            if ((area * scale).contains (t.box.getCentre()))
                v.push_back (&t);
        return v;
    }
    const Text* find (const juce::String& s) const
    {
        for (auto& t : texts)
            if (t.text.trim() == s)
                return &t;
        return nullptr;
    }
    bool has (const juce::String& part) const
    {
        for (auto& t : texts)
            if (t.text.contains (part))
                return true;
        return false;
    }
};

/** Draws a component twice, with and without its texts, and measures the texts. uiScale: the zoom the component itself
    applies; the heights are given without it. */
inline Shot shoot (juce::Component& c, float scale = 1.0f, float uiScale = 1.0f)
{
    Shot s;
    s.scale = scale;
    const int w = juce::roundToInt ((float) c.getWidth() * scale), h = juce::roundToInt ((float) c.getHeight() * scale);
    std::vector<Text> all;
    for (int pass = 0; pass < 2; ++pass)
    {
        juce::Image im (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            Recorder r (im, pass == 0 ? &all : nullptr);
            juce::Graphics g (r);
            if (scale != 1.0f)
                g.addTransform (juce::AffineTransform::scale (scale));
            c.paintEntireComponent (g, true);
        }
        (pass == 0 ? s.full : s.back) = im;
    }

    const juce::Image::BitmapData full (s.full, juce::Image::BitmapData::readOnly), back (s.back, juce::Image::BitmapData::readOnly);
    for (auto& t : all)
    {
        if (t.covered)
            continue;
        t.height /= scale * uiScale;
        const auto area = t.box.getIntersection (t.clip).getSmallestIntegerContainer().getIntersection (s.full.getBounds());
        if (area.isEmpty())
            continue;
        std::vector<std::pair<double, juce::uint32>> ratio;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
            {
                const auto b = back.getPixelColour (x, y).withAlpha (1.0f);
                ratio.push_back ({ contrast (b.overlaidWith (t.colour), b), b.getARGB() });
                t.seen = std::max (t.seen, contrast (full.getPixelColour (x, y).withAlpha (1.0f), b));
            }
        std::sort (ratio.begin(), ratio.end());
        const auto& low = ratio[ratio.size() / 20];
        t.contrast = low.first;
        t.behind = juce::Colour (low.second);
        s.texts.push_back (t);
    }
    return s;
}

inline juce::String describe (const Text& t, float scale = 1.0f)
{
    return "\"" + t.text + "\" " + juce::String (t.height, 1) + " em px" + (t.bold ? " bold" : "") + "  #" + t.colour.toDisplayString (t.colour.getAlpha() != 255) + " on #"
         + t.behind.toDisplayString (false) + " = " + juce::String (t.contrast, 2) + ":1  at " + juce::String (juce::roundToInt (t.box.getX() / scale)) + ","
         + juce::String (juce::roundToInt (t.box.getY() / scale)) + " " + juce::String (juce::roundToInt (t.box.getWidth() / scale)) + "x"
         + juce::String (juce::roundToInt (t.box.getHeight() / scale));
}

/** Texts that run into each other, are cut off, end in dots, or have something drawn over a part of them. */
inline juce::StringArray collisions (const Shot& s)
{
    juce::StringArray bad;
    for (size_t i = 0; i < s.texts.size(); ++i)
    {
        const auto& a = s.texts[i];
        if (a.isCut (s.scale))      bad.add ("cut off: " + describe (a, s.scale));
        if (a.partlyCovered)        bad.add ("painted over: " + describe (a, s.scale));
        if (a.text.endsWith ("...") || a.text.endsWithChar ((juce::juce_wchar) 0x2026)) bad.add ("shortened: " + describe (a, s.scale));
        for (size_t k = i + 1; k < s.texts.size(); ++k)
        {
            const auto common = a.box.getIntersection (s.texts[k].box);
            if (common.getWidth() > s.scale && common.getHeight() > s.scale)
                bad.add ("over each other: " + describe (a, s.scale) + "  /  " + describe (s.texts[k], s.scale));
        }
    }
    return bad;
}

/** Notes what a component and its children ask to have redrawn. */
class RepaintLog final : public juce::CachedComponentImage
{
public:
    explicit RepaintLog (juce::Component& c) : comp (c) {}
    void paint (juce::Graphics& g) override                       { comp.paintEntireComponent (g, false); }
    bool invalidateAll() override                                 { areas.push_back (comp.getLocalBounds()); return true; }
    bool invalidate (const juce::Rectangle<int>& a) override      { areas.push_back (a); return true; }
    void releaseResources() override {}

    std::vector<juce::Rectangle<int>> areas;

private:
    juce::Component& comp;
};

} // namespace probe
