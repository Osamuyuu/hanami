#include "PluginEditor.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>

#include "Params.h"

using namespace hanami;

namespace
{
    float toDb (float gain) { return gain > 1.0e-6f ? 20.0f * std::log10 (gain) : -120.0f; }

    juce::Path makeGear (float cx, float cy, float outerR)
    {
        juce::Path gear;
        const int teeth = 8;
        const float innerR = outerR * 0.74f, holeR = outerR * 0.36f;
        const float step = juce::MathConstants<float>::twoPi / (float) teeth;
        auto at = [cx, cy] (float r, float a) { return juce::Point<float> (cx + r * std::sin (a), cy - r * std::cos (a)); };
        for (int k = 0; k < teeth; ++k)
        {
            const float a = (float) k * step;
            const auto p0 = at (innerR, a - step * 0.30f);
            if (k == 0) gear.startNewSubPath (p0);
            else        gear.lineTo (p0);
            gear.lineTo (at (outerR, a - step * 0.17f));
            gear.lineTo (at (outerR, a + step * 0.17f));
            gear.lineTo (at (innerR, a + step * 0.30f));
        }
        gear.closeSubPath();
        gear.addEllipse (cx - holeR, cy - holeR, holeR * 2.0f, holeR * 2.0f);
        gear.setUsingNonZeroWinding (false);
        return gear;
    }

    /** A small box behind text drawn over the graph, so the traces never run through it. */
    void readoutBox (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const auto& p = pal();
        g.setColour (p.readoutBg);
        g.fillRoundedRectangle (r, 5.0f);
        if (! p.readoutLine.isTransparent())
        {
            g.setColour (p.readoutLine);
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        }
    }

    /** The text the bar at the bottom shows while the mouse is over the component. */
    void setHint (juce::Component& c, const juce::String& hint) { c.getProperties().set ("hint", hint); }

    constexpr int kHeaderHeight = 56, kHintHeight = 34;      // the bars at the top and at the bottom
    constexpr int kButtonHeight = 34;
    constexpr float kTitleFont = 22.0f, kSubtitleFont = 13.0f;
    constexpr int kMenuScaleBase = 10;   // the gear menu's item numbers for kScales

    void panel (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const auto& p = pal();
        g.setColour (p.field);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (p.line);
        g.drawRoundedRectangle (r, 8.0f, 1.0f);
    }
}

//==============================================================================
HanamiKnob::HanamiKnob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& title,
                        const juce::String& caption)
{
    param = state.getParameter (paramID);

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramID, slider);
    slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    slider.onValueChange = [this] { refreshValue(); };
    slider.onDragStart = [this] { dragging = true; };
    slider.onDragEnd = [this] { dragging = false; };

    valueLabel.setJustificationType (juce::Justification::centred);
    valueLabel.setMinimumHorizontalScale (1.0f);   // never squeezed sideways
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this] { valueTyped(); };
    valueLabel.onEditorShow = [this]               // a value being typed stands where it stood
    {
        if (auto* box = valueLabel.getCurrentTextEditor())
        {
            box->setJustification (juce::Justification::centred);
            box->setIndents (0, 0);
        }
    };
    // The value may have moved while the box was open: show it, but only once the label has finished. On Enter and
    // when the focus is lost juce::Label closes the box first and reports the typed text (onTextChange) after
    // that: a refresh in between would put the old value back, and valueTyped() would read that.
    valueLabel.onEditorHide = [this]
    {
        juce::Component::SafePointer<HanamiKnob> safe (this);
        juce::MessageManager::callAsync ([safe]
                                         {
                                             if (safe != nullptr)
                                                 safe->refreshValue();
                                         });
    };
    addAndMakeVisible (valueLabel);

    nameLabel.setText (title, juce::dontSendNotification);
    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (nameLabel);

    captionLabel.setText (caption, juce::dontSendNotification);
    captionLabel.setJustificationType (juce::Justification::centred);
    captionLabel.setMinimumHorizontalScale (1.0f);
    captionLabel.setBorderSize (juce::BorderSize<int> (0));
    addChildComponent (captionLabel);

    applyThemeColours();
    refreshValue();
}

HanamiKnob::~HanamiKnob()
{
    // the window was closed while the knob was held: finish the gesture, or the host keeps the parameter "touched"
    if (dragging)
        param->endChangeGesture();
}

void HanamiKnob::refreshValue()
{
    if (valueLabel.isBeingEdited())   // setText() would close the box and throw away what is being typed
        return;
    valueLabel.setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

void HanamiKnob::valueTyped()
{
    // an empty box or text without a number (clicking away to cancel) leaves the value alone
    float typed = 0.0f;
    const auto text = valueLabel.getText();
    if (parseNumber (text, typed))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->getValueForText (text));
        param->endChangeGesture();
    }
    refreshValue();
}

void HanamiKnob::applyThemeColours()
{
    valueLabel.setColour (juce::Label::backgroundColourId, pal().field);
    valueLabel.setColour (juce::Label::outlineColourId, pal().outline);
    valueLabel.setColour (juce::TextEditor::outlineColourId, pal().outline);
    captionLabel.setColour (juce::Label::textColourId, pal().textDim);
}

void HanamiKnob::setRows (const SimpleRows& newRows)
{
    rows = newRows;
    captionLabel.setVisible (rows.knob > 0);
    resized();
}

void HanamiKnob::resized()
{
    auto r = getLocalBounds();
    if (rows.knob > 0)
    {
        valueLabel.setFont (uiFont (20.0f * rows.text, true));
        nameLabel.setFont (uiFont (18.0f * rows.text, true));
        captionLabel.setFont (uiFont (15.0f * rows.text));
        const auto box = r.removeFromTop (rows.value).withTrimmedBottom (4);
        valueLabel.setBounds (box.withSizeKeepingCentre (juce::jmin (r.getWidth(), juce::roundToInt (112.0f * rows.text)), box.getHeight()));
        captionLabel.setBounds (r.removeFromBottom (rows.caption));
        nameLabel.setBounds (r.removeFromBottom (rows.name));
        // the ring is open at the bottom, nothing is drawn there: that part reaches into the row of the names
        const int d = juce::jmin (r.getWidth(), r.getHeight() + rows.knob / 14);
        slider.setBounds (r.getX() + (r.getWidth() - d) / 2, r.getY(), d, d);
        return;
    }

    // value box, knob and name stay together as one group in the middle of the cell, and the text grows
    // with the knob (14 em px in the smallest window, up to 19.6)
    const float scale = juce::jlimit (1.0f, 1.4f, (float) juce::jmin (r.getWidth(), r.getHeight() - 54) / 110.0f);
    const int valueH = juce::roundToInt (29.0f * scale), nameH = juce::roundToInt (24.0f * scale);
    const int d = juce::jmax (20, juce::jmin (r.getWidth() - 4, r.getHeight() - valueH - nameH));
    const auto font = uiFont (14.0f * scale, true);
    valueLabel.setFont (font);
    nameLabel.setFont (font);

    auto group = r.withSizeKeepingCentre (r.getWidth(), valueH + d + nameH);
    valueLabel.setBounds (group.removeFromTop (valueH).withSizeKeepingCentre (juce::jmin (r.getWidth() - 8, juce::roundToInt (94.0f * scale)), valueH - 2));
    nameLabel.setBounds (group.removeFromBottom (nameH));
    slider.setBounds (group.withSizeKeepingCentre (d, d));
}

//==============================================================================
void GearButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    getLookAndFeel().drawButtonBackground (g, *this, findColour (juce::TextButton::buttonColourId), over, down);
    const auto r = getLocalBounds().toFloat();
    g.setColour (over || down ? pal().text : pal().textDim);
    g.fillPath (makeGear (r.getCentreX(), r.getCentreY(), juce::jmin (r.getWidth(), r.getHeight()) * 0.31f));
}

//==============================================================================
GraphView::GraphView (HanamiAudioProcessor& p) : proc (p)
{
    threshP = proc.apvts.getParameter (pid::thresh);
    inH.fill (-120.0f);
    outH.fill (-120.0f);
    grH.fill (0.0f);
}

GraphView::~GraphView()
{
    if (dragging)   // the window was closed with the threshold line held
        threshP->endChangeGesture();
}

void GraphView::setBypassed (bool b)
{
    if (bypassed != b)
    {
        bypassed = b;
        repaint();
    }
}

void GraphView::setLook (bool isSimple, float text)
{
    simple = isSimple;
    textScale = text;
    resized();
    repaint();
}

void GraphView::push (float inDb, float outDb, float grDb)
{
    inH[(size_t) head] = inDb;
    outH[(size_t) head] = outDb;
    grH[(size_t) head] = grDb;
    head = (head + 1) % kHistory;
    // more than the scale has room for, somewhere in the picture: the next larger scale, until it has scrolled out
    const float most = *std::max_element (grH.begin(), grH.end());
    grRange = most > 48.0f ? 96.0f : most > 24.0f ? 48.0f : 24.0f;
    repaint();
}

void GraphView::resized()
{
    // left: the level scale, right: the scale of the gain reduction, below: what the traces are
    const float side = 38.0f * textScale;
    plot = getLocalBounds().toFloat().reduced (1.0f).withTrimmedLeft (side).withTrimmedRight (side)
                                     .withTrimmedTop (12.0f).withTrimmedBottom (20.0f * textScale + 10.0f);
}

float GraphView::yForDb (float db) const
{
    return plot.getY() + (kTopDb - juce::jlimit (kBottomDb, kTopDb, db)) / (kTopDb - kBottomDb) * plot.getHeight();
}

float GraphView::dbForY (float y) const
{
    return kTopDb - (y - plot.getY()) / plot.getHeight() * (kTopDb - kBottomDb);
}

// The gain reduction hangs from the top edge: its scale takes 45 % of the height.
float GraphView::yForGr (float db) const
{
    return plot.getY() + juce::jlimit (0.0f, grRange, db) / grRange * 0.45f * plot.getHeight();
}

bool GraphView::nearThreshold (juce::Point<float> pt) const
{
    const float t = threshP->convertFrom0to1 (threshP->getValue());
    return plot.contains (pt) && std::abs (pt.y - yForDb (t)) < 7.0f;
}

void GraphView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    panel (g, bounds);

    // bypassed: the compressor still runs (so switching back is seamless) but is not heard: its trace turns grey
    const auto grLine = bypassed ? p.grOff : p.gr, grFill = bypassed ? p.grOffFill : p.grFill;
    const auto axisFont = uiFont ((simple ? 13.0f : 12.5f) * textScale);
    const float axisH = axisFont.getHeight();
    g.setFont (axisFont);
    for (int db : { 0, -12, -24, -36, -48, -60, -72 })
    {
        const float y = yForDb ((float) db);
        g.setColour (p.line.withAlpha (0.7f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (p.textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (0.0f, y - axisH * 0.5f, plot.getX() - 6.0f, axisH),
                    juce::Justification::centredRight, false);
    }
    // the gain reduction is drawn to another scale than the levels: it stands on the right, in the colour of the trace
    for (int quarter = 1; quarter <= 4; ++quarter)
    {
        const float db = grRange * 0.25f * (float) quarter, y = yForGr (db);
        g.setColour (grLine);
        g.fillRect (juce::Rectangle<float> (plot.getRight(), y - 1.0f, 4.0f, 2.0f));
        g.setColour (bypassed ? p.textDim : p.grText);
        g.drawText (juce::String (juce::roundToInt (-db)), juce::Rectangle<float> (plot.getRight() + 7.0f, y - axisH * 0.5f, 30.0f * textScale, axisH),
                    juce::Justification::centredLeft, false);
    }

    g.saveState();
    g.reduceClipRegion (plot.toNearestInt().expanded (0, 1));   // a trace at the very edge keeps its thickness

    const float dx = plot.getWidth() / (float) (kHistory - 1);
    auto idxAt = [this] (int k) { return (size_t) ((head + k) % kHistory); };
    auto trace = [&] (auto yAt)
    {
        juce::Path line;
        for (int k = 0; k < kHistory; ++k)
        {
            const float x = plot.getX() + (float) k * dx;
            if (k == 0) line.startNewSubPath (x, yAt (idxAt (k)));
            else        line.lineTo (x, yAt (idxAt (k)));
        }
        return line;
    };
    // the area between a trace and one edge of the plot
    auto areaTo = [this] (juce::Path line, float edge)
    {
        line.lineTo (plot.getRight(), edge);
        line.lineTo (plot.getX(), edge);
        line.closeSubPath();
        return line;
    };
    const auto in = trace ([this] (size_t i) { return yForDb (inH[i]); });
    const auto out = trace ([this] (size_t i) { return yForDb (outH[i]); });
    const auto gr = trace ([this] (size_t i) { return yForGr (grH[i]); });
    const juce::PathStrokeType stroke (2.0f);

    // the areas first, then the lines on top of them
    g.setGradientFill (juce::ColourGradient (p.inTop, 0.0f, plot.getY(), p.inBottom, 0.0f, plot.getBottom(), false));
    g.fillPath (areaTo (in, plot.getBottom()));
    g.setColour (grFill);
    g.fillPath (areaTo (gr, plot.getY()));
    g.setColour (p.inLine);
    g.strokePath (in, stroke);
    g.setColour (p.outLine);
    g.strokePath (out, stroke);
    // threshold, with a halo so that it stands out from whatever it crosses
    const float t = threshP->convertFrom0to1 (threshP->getValue());
    {
        const float y = yForDb (t), w = hoverThresh || dragging ? 3.0f : 2.0f;
        g.setColour (p.threshHalo);
        g.drawLine (plot.getX(), y, plot.getRight(), y, w + 3.0f);
        g.setColour (p.thresh);
        g.drawLine (plot.getX(), y, plot.getRight(), y, w);
        g.fillRoundedRectangle (plot.getX() + 10.0f, y - 4.0f, 40.0f, 8.0f, 4.0f);
    }
    g.setColour (grLine);
    g.strokePath (gr, juce::PathStrokeType (2.4f));
    // threshold readout, above the line (below it when the line is at the very top)
    {
        const float y = yForDb (t);
        const auto font = uiFont ((simple ? 14.0f : 13.5f) * textScale, true);
        const auto text = "Threshold " + juce::String (t, 1) + " dB";
        const float h = 24.0f * textScale;
        auto box = juce::Rectangle<float> (plot.getX() + 56.0f, y - h - 5.0f, textWidth (font, text) + 16.0f, h);
        if (box.getY() < plot.getY() + 2.0f)
            box.setY (y + 5.0f);
        threshBox = box;
        readoutBox (g, box);
        g.setFont (font);
        g.setColour (p.threshText);
        g.drawText (text, box, juce::Justification::centred, false);
    }
    g.restoreState();

    // what the traces are, each with a small piece of itself
    {
        const auto font = axisFont;
        const float y = plot.getBottom() + 5.0f, h = 20.0f * textScale;
        float x = plot.getX();
        g.setFont (font);
        auto item = [&] (const juce::String& name, juce::Colour line, juce::Colour fill, bool hangs)
        {
            const juce::Rectangle<float> r (x, y + h * 0.5f - 5.0f, 20.0f, 10.0f);
            g.setColour (fill);
            g.fillRect (r);
            g.setColour (line);
            g.fillRect (fill.isTransparent() ? r.withSizeKeepingCentre (20.0f, 2.0f) : hangs ? r.withTop (r.getBottom() - 2.0f) : r.withHeight (2.0f));
            const float w = textWidth (font, name) + 2.0f;
            g.setColour (p.textDim);
            g.drawText (name, juce::Rectangle<float> (r.getRight() + 6.0f, y, w, h), juce::Justification::centredLeft, false);
            x = r.getRight() + 6.0f + w + 18.0f;
        };
        auto name = [this] (const char* english, const char* korean) { return simple ? english + (" " + ko (korean)) : juce::String (english); };
        item (name ("IN", u8"입력"), p.inLine, p.inTop, false);
        item (name ("OUT", u8"출력"), p.outLine, juce::Colours::transparentBlack, false);
        item (name ("GR", u8"누른 양"), grLine, grFill, true);
        g.drawText (ko (u8"최근 6초"), juce::Rectangle<float> (x, y, plot.getRight() - x, h), juce::Justification::centredRight, false);
    }
}

void GraphView::mouseMove (const juce::MouseEvent& e)
{
    const bool h = nearThreshold (e.position);
    if (h != hoverThresh)
    {
        hoverThresh = h;
        repaint();
    }
    setMouseCursor (h ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void GraphView::mouseExit (const juce::MouseEvent&)
{
    hoverThresh = false;
    repaint();
}

void GraphView::mouseDown (const juce::MouseEvent& e)
{
    if (nearThreshold (e.position) && ! isOtherMouseButton (e))
    {
        dragging = true;
        dragDb = threshP->convertFrom0to1 (threshP->getValue());
        dragY = e.position.y;
        threshP->beginChangeGesture();
    }
}

// The line moves by as much as the mouse does from where it was grabbed (it does not jump to the pointer);
// with Shift, Ctrl or Cmd held it moves a tenth as far.
void GraphView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float moved = dbForY (e.position.y) - dbForY (dragY);
    dragY = e.position.y;
    dragDb = juce::jlimit (kThreshMin, kThreshMax, dragDb + moved * (isFine (e) ? 0.1f : 1.0f));
    threshP->setValueNotifyingHost (threshP->convertTo0to1 (dragDb));
}

void GraphView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (nearThreshold (e.position) && ! isOtherMouseButton (e))
    {
        threshP->beginChangeGesture();
        threshP->setValueNotifyingHost (threshP->getDefaultValue());
        threshP->endChangeGesture();
    }
}

void GraphView::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
        threshP->endChangeGesture();
    dragging = false;
}

//==============================================================================
juce::String signedDbText (float db)
{
    const float r = std::round (db * 10.0f) / 10.0f;
    return (r >= 0.0f ? "+" : "") + juce::String (r == 0.0f ? 0.0f : r, 1) + " dB";
}

void MeterView::setBypassed (bool b)
{
    if (bypassed != b)
    {
        bypassed = b;
        repaint();
    }
}

void MeterView::setLook (bool isSimple, float text)
{
    simple = isSimple;
    textScale = text;
    repaint();
}

void MeterView::setValues (const float* inDb, const float* outDb, float grDb, bool isStereo, float dt, double now)
{
    // the bars fall from the end of their scale, however far past it a peak was (a broken sample of 1e38 is +760 dB)
    stereo = isStereo;
    for (int c = 0; c < 2; ++c)
    {
        in[c] = juce::jmin (kTopDb, juce::jmax (inDb[c], in[c] - 24.0f * dt));
        out[c] = juce::jmin (kTopDb, juce::jmax (outDb[c], out[c] - 24.0f * dt));
    }
    gr = juce::jmin (96.0f, juce::jmax (grDb, gr - 40.0f * dt));

    // numbers on top: highest value of the last 1.5 s
    inHold.push (juce::jmax (inDb[0], stereo ? inDb[1] : -120.0f), now);
    outHold.push (juce::jmax (outDb[0], stereo ? outDb[1] : -120.0f), now);
    grHold.push (grDb, now);
    repaint();
}

void MeterView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    panel (g, bounds);

    const float k = textScale;
    auto r = bounds.reduced (10.0f, 8.0f);
    const float grTop = grHold.get();
    const auto grText = grTop >= 0.05f ? "-" + juce::String (grTop, 1) : juce::String ("0.0");
    const auto grColour = bypassed ? p.textDim : p.grText;
    if (simple)
    {
        // what the plug-in is doing right now is the first thing to see
        const auto head = r.removeFromTop (62.0f * k);
        g.setFont (uiFont (15.0f * k));
        g.setColour (p.textDim);
        g.drawText (ko (u8"누른 양 (GR)"), head.withHeight (21.0f * k), juce::Justification::centred, false);
        const auto large = uiFont (32.0f * k, true), unit = uiFont (17.0f * k, true);
        const float w = textWidth (large, grText), unitW = textWidth (unit, "dB");
        const int x = juce::roundToInt (head.getCentreX() - (w + 5.0f + unitW) * 0.5f), base = juce::roundToInt (head.getBottom() - 10.0f * k);
        g.setColour (grColour);
        g.setFont (large);
        g.drawSingleLineText (grText, x, base);
        g.setFont (unit);
        g.drawSingleLineText ("dB", x + juce::roundToInt (w + 5.0f), base);
    }
    auto top = r.removeFromTop ((simple ? 24.0f : 28.0f) * k);
    auto bottom = r.removeFromBottom (20.0f * k);
    r.removeFromTop (simple ? 3.0f : 6.0f);
    r.removeFromBottom (4.0f);

    // the gain reduction in the middle is what one looks for first: the wider column, the larger number
    const float midW = r.getWidth() * 0.40f, sideW = (r.getWidth() - midW) * 0.5f;
    auto column = [&] (juce::Rectangle<float> area, int col)
    {
        return area.withX (col == 0 ? area.getX() : col == 1 ? area.getX() + sideW : area.getX() + sideW + midW).withWidth (col == 1 ? midW : sideW);
    };
    auto mapY = [&r] (float db) { return r.getBottom() - juce::jlimit (0.0f, 1.0f, (db - kBottomDb) / (kTopDb - kBottomDb)) * r.getHeight(); };

    auto levelColumn = [&] (int col, const float* v, float held)
    {
        auto c = column (r, col).reduced (3.0f, 0.0f);
        const int nBars = stereo ? 2 : 1;
        const float bw = (c.getWidth() - 3.0f * (float) (nBars - 1)) / (float) nBars;
        for (int b = 0; b < nBars; ++b)
        {
            auto bar = juce::Rectangle<float> (c.getX() + (bw + 3.0f) * (float) b, c.getY(), bw, c.getHeight());
            g.setColour (p.meterWell);
            g.fillRoundedRectangle (bar, 2.0f);
            g.setGradientFill (juce::ColourGradient (p.meterHigh, 0.0f, mapY (kTopDb), p.meterLow, 0.0f, mapY (-40.0f), false));
            g.fillRoundedRectangle (bar.withTop (mapY (v[b])), 2.0f);
            if (b == 0)
                bars[col] = bar;
        }
        g.setColour (p.textDim);
        g.fillRect (c.getX(), mapY (0.0f) - 0.5f, c.getWidth(), 1.0f);
        if (held > kBottomDb)
        {
            g.setColour (held >= 0.0f ? p.over : p.text);
            g.fillRect (c.getX(), mapY (held) - 1.0f, c.getWidth(), 2.0f);
        }
    };
    levelColumn (0, in, inHold.get());
    levelColumn (2, out, outHold.get());

    // gain reduction: 0 at the top, the end of the graph's scale at the bottom
    {
        auto c = column (r, 1).reduced (7.0f, 0.0f);
        auto down = [this, &c] (float db) { return c.getHeight() * juce::jlimit (0.0f, 1.0f, db / grRange); };
        g.setColour (p.meterWell);
        g.fillRoundedRectangle (c, 2.0f);
        g.setColour (bypassed ? p.grOff : p.grBar);
        g.fillRoundedRectangle (c.withHeight (down (gr)), 2.0f);
        if (grTop >= 0.05f)
        {
            g.setColour (bypassed ? p.textDim : p.grText);
            g.fillRect (c.getX(), c.getY() + juce::jmin (down (grTop), c.getHeight() - 2.0f), c.getWidth(), 2.0f);
        }
        bars[1] = c;
    }

    auto dbText = [] (float v)
    {
        const float r1 = std::round (v * 10.0f) / 10.0f;   // "-0.0" is never shown
        return v <= -99.0f ? juce::String ("-inf") : juce::String (r1 == 0.0f ? 0.0f : r1, 1);
    };
    auto level = [&] (int col, float held)
    {
        const auto box = column (top, col).expanded (4.0f, 0.0f);
        const bool over = held >= 0.0f;                      // it has reached 0 dBFS, bypassed or not: white on red
        if (over)
        {
            g.setColour (p.over);
            g.fillRoundedRectangle (box.reduced (4.0f, 2.0f), 5.0f);
        }
        g.setColour (over ? p.overText : p.text);
        g.setFont (uiFont (14.0f * k, true));
        g.drawText (dbText (held), box, juce::Justification::centred, false);
    };
    level (0, inHold.get());
    level (2, outHold.get());
    if (! simple)
    {
        g.setColour (grColour);
        g.setFont (uiFont (18.0f * k, true));
        g.drawText (grText, column (top, 1).expanded (4.0f, 0.0f), juce::Justification::centred, false);
    }

    g.setFont (uiFont (13.0f * k, true));
    g.setColour (p.textDim);
    const char* names[] = { "IN", "GR", "OUT" };
    for (int col = 0; col < 3; ++col)
        g.drawText (names[col], column (bottom, col), juce::Justification::centred, false);
}

//==============================================================================
MainView::MainView (HanamiAudioProcessor& p, HanamiLookAndFeel& laf)
    : proc (p), lnf (laf),
      threshKnob (p.apvts, pid::thresh, "Threshold", ko (u8"어디부터 누를지")),
      kneeKnob (p.apvts, pid::knee, "Knee"),
      attackKnob (p.apvts, pid::attack, "Attack"),
      releaseKnob (p.apvts, pid::release, "Release"),
      harmKnob (p.apvts, pid::harm, "Harmonics", ko (u8"배음을 얼마나 더할지")),
      mixKnob (p.apvts, pid::mix, "Mix", ko (u8"원음과 섞기")),
      gainKnob (p.apvts, pid::gain, "Gain", ko (u8"나가는 크기")),
      graph (p)
{
    setOpaque (true);

    gearButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (gearButton);

    simpleButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    simpleButton.onClick = [this] { theme->setView (ViewId::Simple); };
    fullButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    fullButton.onClick = [this] { theme->setView (ViewId::Full); };
    setHint (simpleButton, ko (u8"Simple — 자주 쓰는 것만 크게 봅니다. 소리와 설정은 그대로입니다"));
    setHint (fullButton, ko (u8"Full — 모든 설정을 봅니다 (Knee, Attack, Release, Listen, A / B). 소리와 설정은 그대로입니다"));
    listenMark.setToggleState (true, juce::dontSendNotification);
    listenMark.onClick = [this] { setListen (0); };
    setHint (listenMark, ko (u8"지금은 확인용 소리를 듣고 있습니다 (Listen). 누르면 평소 소리로 돌아갑니다"));
    addAndMakeVisible (simpleButton);
    addAndMakeVisible (fullButton);
    addChildComponent (listenMark);

    for (auto* k : knobs)
        addAndMakeVisible (*k);
    gainKnob.getSlider().getProperties().set ("bipolar", true);
    threshKnob.getSlider().getProperties().set ("threshold", true);

    setHint (gearButton, ko (u8"설정 — 테마 (Sakura / Dark), 화면 배율 (UI Scale), 맨 아래 줄은 버전"));
    setHint (threshKnob, ko (u8"Threshold — 이 크기를 넘는 소리부터 누릅니다. 낮출수록 많이 눌립니다"));
    setHint (kneeKnob, ko (u8"Knee — Threshold 근처에서 부드럽게 걸리는 폭. 0 dB = 딱 걸림, 클수록 일찍 · 부드럽게 걸림"));
    setHint (attackKnob, ko (u8"Attack — 소리가 커진 뒤 누르기까지 걸리는 시간. 길수록 첫 타격이 살아남습니다"));
    setHint (releaseKnob, ko (u8"Release — 누르던 것을 놓기까지 걸리는 시간. 짧을수록 빨리 원래 크기로 돌아옵니다"));
    setHint (harmKnob, ko (u8"Harmonics — 누른 만큼 더해지는 배음의 양. 0 % = 없음, 100 % = 기본, 200 % = 두 배"));
    setHint (mixKnob, ko (u8"Mix — 누른 소리와 원음을 섞는 비율. 0 % = 원음, 100 % = 누른 소리만"));
    setHint (gainKnob, ko (u8"Gain — 마지막에 나가는 크기 (-12 ~ +12 dB)"));

    // compare row
    for (int i = 0; i < 2; ++i)
    {
        auto& b = slotButtons[i];
        b.setButtonText (i == 0 ? "A" : "B");
        setHint (b, ko (u8"A / B — 설정 두 벌을 번갈아 듣기. B는 A와 같은 값으로 시작합니다. Bypass와 Listen은 그대로"));
        b.onClick = [this, i] { proc.setActiveSlot (i); syncButtons(); };
        addAndMakeVisible (b);
    }
    setHint (copyButton, ko (u8"Copy — 지금 설정을 반대쪽 (A ↔ B)에 복사. Undo로 되돌릴 수 있습니다"));
    copyButton.onClick = [this] { proc.copyActiveSlotToOther(); syncButtons(); };
    setHint (undoButton, ko (u8"Undo — 마지막으로 바꾼 설정을 되돌리기"));
    undoButton.onClick = [this] { proc.undo(); syncButtons(); };
    setHint (redoButton, ko (u8"Redo — 되돌린 것을 다시 적용하기"));
    redoButton.onClick = [this] { proc.redo(); syncButtons(); };
    for (auto* b : { &copyButton, &undoButton, &redoButton })
        addAndMakeVisible (*b);

    listenLabel.setText ("Listen", juce::dontSendNotification);
    listenLabel.setFont (uiFont (kButtonFont, true));
    listenLabel.setMinimumHorizontalScale (1.0f);
    listenLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (listenLabel);
    const auto listenText = listenNames();
    const char* listenHints[] = { u8"Listen Off — 평소처럼 듣기",
                                  u8"Listen Delta — 바뀐 부분만 듣기: 나가는 소리에서 원음을 뺀 것 (Auto Gain이 올린 만큼도 포함)",
                                  u8"Listen Harmonics — 더해진 배음만 듣기. 저장되지 않아 프로젝트를 다시 열면 항상 Off" };
    setHint (listenLabel, ko (u8"Listen — 바뀐 부분이나 배음만 따로 듣기 (확인용)"));
    for (int i = 0; i < 3; ++i)
    {
        auto& b = listenButtons[i];
        b.setButtonText (listenText[i]);
        setHint (b, ko (listenHints[i]));
        b.onClick = [this, i] { setListen (i); };
        addAndMakeVisible (b);
    }
    bypassButton.setClickingTogglesState (true);
    setHint (bypassButton, ko (u8"Bypass — 원음 그대로 듣기 (지연을 맞춰 두어 켜고 꺼도 어긋나지 않음)"));
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::bypass, bypassButton);
    addAndMakeVisible (bypassButton);

    const auto names = ratioNames();
    for (int i = 0; i < kNumRatios; ++i)
    {
        auto& b = ratioButtons[i];
        b.setButtonText (names[i]);
        b.setClickingTogglesState (false);
        b.onClick = [this, i] { setRatio (i); };
        setHint (b, ko (u8"Ratio — 넘은 소리를 누르는 세기. 4:1 = Threshold를 4 dB 넘은 소리가 1 dB만 넘게 됩니다"));
        addAndMakeVisible (b);
    }
    ratioLabel.setText ("Ratio", juce::dontSendNotification);
    ratioLabel.setMinimumHorizontalScale (1.0f);
    ratioLabel.setJustificationType (juce::Justification::centred);
    setHint (ratioLabel, ratioButtons[0].getProperties()["hint"].toString());
    addAndMakeVisible (ratioLabel);
    ratioCaption.setText (ko (u8"누르는 세기"), juce::dontSendNotification);
    setHint (ratioCaption, ratioButtons[0].getProperties()["hint"].toString());

    autoGainButton.setClickingTogglesState (true);
    setHint (autoGainButton, ko (u8"Auto Gain — 원음만 한 크기로 맞추기 (최대 +24 dB). 숫자 = 맞추는 양 (꺼져 있으면 켤 때의 양)"));
    setHint (autoGainValue, autoGainButton.getProperties()["hint"].toString());
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (autoGainValue);
    autoGainLabel.setText ("Auto Gain", juce::dontSendNotification);
    autoGainCaption.setText (ko (u8"원래 크기에 맞추기"), juce::dontSendNotification);
    for (auto* l : { &autoGainLabel, &autoGainCaption })
        setHint (*l, autoGainButton.getProperties()["hint"].toString());
    for (auto* l : { &ratioCaption, &autoGainLabel, &autoGainCaption })
    {
        l->setJustificationType (juce::Justification::centred);
        l->setMinimumHorizontalScale (1.0f);
        l->setBorderSize (juce::BorderSize<int> (0));
        addChildComponent (l);
    }

    addAndMakeVisible (graph);
    setHint (meters, ko (u8"IN 들어온 크기, GR 누른 양, OUT 나가는 크기. 숫자 = 최근 1.5초의 최댓값, 빨강 = 0 dBFS 이상"));
    addAndMakeVisible (meters);

    hintLabel.setFont (uiFont (15.0f));
    hintLabel.setMinimumHorizontalScale (1.0f);
    versionLabel.setFont (uiFont (13.0f));
    versionLabel.setMinimumHorizontalScale (1.0f);
    versionLabel.setJustificationType (juce::Justification::centredRight);
    versionLabel.setText (juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, juce::dontSendNotification);
    addAndMakeVisible (hintLabel);
    addAndMakeVisible (versionLabel);

    shown = theme->getView();
    hintLabel.setText (hintFor (nullptr), juce::dontSendNotification);
    applyThemeColours();
    lastScale = theme->getScale();
    theme->addChangeListener (this);

    // A clicked button must not keep the keyboard: juce::Button answers Enter with another click (Bypass would
    // flip back, Undo take one more step), and the DAW may have a use of its own for the key.
    for (auto* c : getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c))
            b->setWantsKeyboardFocus (false);

    // peaks gathered while no window was open are not "the last 1.5 s": the displays start from now
    for (int c = 0; c < 2; ++c)
    {
        proc.inPeak[c].store (0.0f);
        proc.outPeak[c].store (0.0f);
    }
    proc.grPeak.store (0.0f);

    syncButtons();
    startTimerHz (60);
}

MainView::~MainView()
{
    stopTimer();
    theme->removeChangeListener (this);
}

void MainView::setListen (int index)
{
    auto* prm = proc.apvts.getParameter (pid::listen);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) index));
    prm->endChangeGesture();
    syncButtons();
}

void MainView::setRatio (int index)
{
    auto* prm = proc.apvts.getParameter (pid::ratio);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) index));
    prm->endChangeGesture();
    syncButtons();
}

// Everything on the buttons that follows the processor: ratio, A / B, Undo / Redo, Listen, Bypass.
void MainView::syncButtons()
{
    auto lit = [] (juce::Button& b, bool on)
    {
        if (b.getToggleState() != on)
            b.setToggleState (on, juce::dontSendNotification);
    };
    auto index = [this] (const juce::String& id)
    {
        auto* prm = proc.apvts.getParameter (id);
        return juce::roundToInt (prm->convertFrom0to1 (prm->getValue()));
    };

    const int ratio = index (pid::ratio);
    for (int i = 0; i < kNumRatios; ++i)
        lit (ratioButtons[i], i == ratio);

    const int slot = proc.getActiveSlot();
    for (int i = 0; i < 2; ++i)
        lit (slotButtons[i], i == slot);
    const juce::String copyText = slot == 0 ? "Copy to B" : "Copy to A";
    if (copyButton.getButtonText() != copyText)
        copyButton.setButtonText (copyText);
    undoButton.setEnabled (proc.canUndo());
    redoButton.setEnabled (proc.canRedo());

    const int listen = index (pid::listen);
    for (int i = 0; i < 3; ++i)
        lit (listenButtons[i], i == listen);

    const bool bypassed = bypassButton.getToggleState();
    graph.setBypassed (bypassed);
    meters.setBypassed (bypassed);

    // the switch; in Simple nothing that is on in Full stays unseen
    const bool simple = shown == ViewId::Simple;
    lit (simpleButton, simple);
    lit (fullButton, ! simple);
    const int hidden = simple ? hiddenSettings().size() : 0;
    const auto fullText = hidden > 0 ? "Full (" + juce::String (hidden) + ")" : juce::String ("Full");
    if (fullButton.getButtonText() != fullText)
    {
        fullButton.setButtonText (fullText);
        fullButton.setColour (juce::TextButton::textColourOffId, hidden > 0 ? pal().accentText : pal().text);
    }
    if (simple && listen != 0)
        placeListenMark (listen);
    if (listenMark.isVisible() != (simple && listen != 0))
    {
        listenMark.setVisible (simple && listen != 0);
        repaint (headerArea);       // it takes the place of the word beside the name
    }
}

// Beside the name, in the free part of the header; the words "a click turns it off" go first when there is no room.
void MainView::placeListenMark (int listen)
{
    const int left = titleRight() + 14, room = undoButton.getX() - 10 - left;
    auto widthOf = [this] (const juce::String& text) { return juce::roundToInt (textWidth (lnf.getTextButtonFont (listenMark, kButtonHeight), text)) + 24; };
    const auto what = "LISTEN: " + listenNames()[listen].toUpperCase();
    auto text = what + ko (u8" — 누르면 끕니다");
    if (widthOf (text) > room)
        text = what;
    listenMark.setButtonText (text);
    listenMark.setBounds (left, headerArea.getCentreY() - kButtonHeight / 2, widthOf (text), kButtonHeight);
}

// Something only the Full view shows must not change the sound unseen: the switch counts it, its hint lists it.
juce::StringArray MainView::hiddenSettings() const
{
    juce::StringArray list;
    auto value = [this] (const juce::String& id)
    {
        auto* prm = proc.apvts.getParameter (id);
        return prm->convertFrom0to1 (prm->getValue());
    };
    if (value (pid::bypass) > 0.5f)
        return list;                                    // the sound goes past all of it
    if (value (pid::mix) > 0.0f)                        // at 0 % nothing of the compressed sound is in the output
        for (const auto& id : { pid::knee, pid::attack, pid::release })
        {
            auto* prm = proc.apvts.getParameter (id);
            const auto text = prm->getCurrentValueAsText();
            if (text != prm->getText (prm->getDefaultValue(), 1024))     // as shown: what reads like the default is the default
                list.add (prm->getName (64) + " " + text);
        }
    if (const int listen = juce::roundToInt (value (pid::listen)); listen != 0)
        list.add ("Listen " + listenNames()[listen]);
    return list;
}

// The view picked in this window, in another one or in another copy of the plug-in. While a control is held the change
// waits until it is let go: the other view may not have that control. A value that is being typed counts, as when one
// clicks anywhere else.
void MainView::followView()
{
    if (shown == theme->getView() || graph.isHeld() || std::any_of (knobs.begin(), knobs.end(), [] (auto* k) { return k->isHeld(); }))
        return;
    for (auto* k : knobs)
        k->finishTyping();
    shown = theme->getView();
    resized();
    syncButtons();
    refreshHint();
    repaint();
}

void MainView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    applyTheme();
    followView();
    if (theme->getScale() != lastScale)
    {
        lastScale = theme->getScale();
        if (onScaleChanged)
            onScaleChanged (lastScale);
    }
}

void MainView::applyTheme()
{
    lnf.applyPalette (pal());
    applyThemeColours();
    sendLookAndFeelChange();
}

void MainView::applyThemeColours()
{
    for (auto* k : knobs)
        k->applyThemeColours();
    // Bypass, and Listen while it is not Off, light up in the warning colour: what is heard is not the mix
    for (auto* b : { &bypassButton, &listenButtons[1], &listenButtons[2], &listenMark })
    {
        b->setColour (juce::TextButton::buttonOnColourId, pal().warnOn);
        b->setColour (juce::TextButton::textColourOnId, pal().warnOnText);
    }
    for (auto* l : { &listenLabel, &versionLabel, &ratioCaption, &autoGainCaption })
        l->setColour (juce::Label::textColourId, pal().textDim);
    fullButton.setColour (juce::TextButton::textColourOffId, fullButton.getButtonText() == "Full" ? pal().text : pal().accentText);
    autoGainValue.setColour (juce::Label::textColourId, autoGainButton.getToggleState() ? pal().accentText : pal().textDim);
}

juce::PopupMenu MainView::createSettingsMenu()
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.setLookAndFeel (&lnf);   // the menu is a window of its own: without this it comes up in JUCE's default colours and font
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    m.addSectionHeader ("UI Scale");
    for (int i = 0; i < (int) std::size (kScales); ++i)
        m.addItem (kMenuScaleBase + i, juce::String (juce::roundToInt (kScales[i] * 100.0f)) + " %", true, std::abs (theme->getScale() - kScales[i]) < 0.01f);
    m.addSeparator();
    m.addItem (99, juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, false, false);   // to read, not to choose
    return m;
}

void MainView::settingsMenuChosen (int result)
{
    if (result == 1)
        theme->setTheme (ThemeId::Sakura);
    else if (result == 2)
        theme->setTheme (ThemeId::Dark);
    else if (result >= kMenuScaleBase && result < kMenuScaleBase + (int) std::size (kScales))
        theme->setScale (kScales[result - kMenuScaleBase]);
}

void MainView::showSettingsMenu (juce::Component* parentForTesting)
{
    juce::Component::SafePointer<MainView> safe (this);
    auto options = juce::PopupMenu::Options().withTargetComponent (&gearButton);
    if (parentForTesting != nullptr)
        options = options.withParentComponent (parentForTesting);
    createSettingsMenu().showMenuAsync (options,
                                        [safe] (int r)
                                        {
                                            if (safe != nullptr)
                                                safe->settingsMenuChosen (r);
                                        });
}

juce::String MainView::hintFor (juce::Component* c) const
{
    if (c == &graph)
        return graph.onThreshold() ? ko (u8"가로 선 = Threshold. 위아래로 끌어서 조절, Shift나 Ctrl = 미세하게, 더블클릭 = 기본값")
             : pal().light         ? ko (u8"분홍 = 들어온 크기, 자주색 선 = 나간 크기, 위에서 내려오는 파란색 = 누른 양 (오른쪽 눈금)")
                                   : ko (u8"회색 = 들어온 크기, 흰 선 = 나간 크기, 위에서 내려오는 하늘색 = 누른 양 (오른쪽 눈금)");
    if (c == &fullButton && shown == ViewId::Simple)
        if (const auto hidden = hiddenSettings(); ! hidden.isEmpty())
            return ko (u8"Full에서 바꾼 설정 ") + juce::String (hidden.size()) + ko (u8"개: ") + hidden.joinIntoString (", ");
    for (; c != nullptr && c != this; c = c->getParentComponent())
        if (c->getProperties().contains ("hint"))
            return c->getProperties()["hint"].toString();
    if (shown == ViewId::Simple)
        return ko (u8"Hanami — 큰 소리를 눌러 고르게 만들고, 누른 만큼 배음을 더하는 컴프레서");
    return ko (u8"컨트롤 위에 마우스를 올리면 설명이 나옵니다. 더블클릭 = 기본값, Shift + 드래그 = 미세 조절");
}

void MainView::setShownScale (float chosen, float used)
{
    auto percent = [] (float s) { return juce::String (juce::roundToInt (100.0f * s)) + " %"; };
    notice = used < chosen - 0.004f ? ko (u8"화면에 다 들어오지 않아 ") + percent (used) + ko (u8"로 줄였습니다. 고른 배율 ") + percent (chosen) + ko (u8"는 그대로 저장됩니다")
                                    : juce::String();
    noticeUntilMs = 0.0;
    refreshHint();
}

void MainView::refreshHint()
{
    if (notice.isNotEmpty())
    {
        hintLabel.setText (notice, juce::dontSendNotification);
        return;
    }
    auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    hintLabel.setText (hintFor (under != nullptr && isParentOf (under) ? under : nullptr), juce::dontSendNotification);
}

void MainView::timerCallback()
{
    tick (juce::Time::getMillisecondCounterHiRes());
}

void MainView::tick (double now)
{
    // Hosts hand audio over in bursts (Studio One with a large buffer: several blocks at once, then nothing for
    // tens of ms). Update the displays only when new audio arrived (meters fall by the time since the last
    // update) and repeat / hold the last values in between; with no audio for a while they fall normally. That while
    // is a quarter of a second, or twice the last gap where the bursts are further apart, and never more than a second.
    const auto blocks = proc.blockCount.load();
    const bool fresh = blocks != lastBlocks;
    lastBlocks = blocks;
    if (fresh)
    {
        // (it shrinks slowly: the blocks of one burst may arrive in two or three updates)
        patienceMs = juce::jlimit (250.0, 1000.0, juce::jmax (2.0 * (now - lastFreshMs), 0.9 * patienceMs));
        lastFreshMs = now;
    }
    const bool update = fresh || now - lastFreshMs >= patienceMs;

    if (update)
    {
        const float dt = lastUpdateMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastUpdateMs) / 1000.0) : 0.0f;
        lastUpdateMs = now;
        const bool stereo = proc.getTotalNumOutputChannels() > 1;
        float inDb[2], outDb[2];
        for (int c = 0; c < 2; ++c)
        {
            inDb[c] = toDb (proc.inPeak[c].exchange (0.0f));
            outDb[c] = toDb (proc.outPeak[c].exchange (0.0f));
        }
        const float gr = proc.grPeak.exchange (0.0f);
        lastIn = juce::jmax (inDb[0], stereo ? inDb[1] : -120.0f);
        lastOut = juce::jmax (outDb[0], stereo ? outDb[1] : -120.0f);
        lastGr = gr;
        meters.setValues (inDb, outDb, gr, stereo, dt, now);
    }
    graph.push (lastIn, lastOut, lastGr);   // one point per tick keeps the history scrolling in real time
    meters.setGrRange (graph.getGrRange());
    followView();
    syncButtons();

    const bool on = autoGainButton.getToggleState();
    autoGainValue.setText (signedDbText (proc.autoGainDb.load()) + (proc.autoGainAtMax.load() ? " (max)" : ""), juce::dontSendNotification);
    autoGainValue.setColour (juce::Label::textColourId, on ? pal().accentText : pal().textDim);

    if (notice.isNotEmpty())                    // stays for five seconds from the first update that shows it
    {
        if (noticeUntilMs <= 0.0)
            noticeUntilMs = now + 5000.0;
        else if (now >= noticeUntilMs)
            notice.clear();
    }
    refreshHint();

    // about once a second: a theme or scale picked in another copy of the plug-in that does not share this one's memory
    // (the VST3 and the Audio Unit loaded into one host) reaches this window through the settings file
    if (++ticks % 60 == 0)
        theme->syncWithFile();
}

void MainView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);

    g.setColour (p.bar);
    g.fillRect (headerArea);
    g.fillRect (hintArea);
    g.setColour (p.line);
    g.drawHorizontalLine (headerArea.getBottom() - 1, 0.0f, (float) getWidth());
    if (! compareArea.isEmpty())
        g.drawHorizontalLine (compareArea.getBottom() - 1, 0.0f, (float) getWidth());
    g.drawHorizontalLine (hintArea.getY(), 0.0f, (float) getWidth());

    // loose petals drifting across the header
    const float hh = (float) headerArea.getHeight();
    struct Petal { float x, y, len, angle; };
    const Petal headerPetals[] = {
        { 0.02f, 0.30f, 11.0f, 0.5f }, { 0.16f, 0.66f, 8.0f, 2.3f }, { 0.33f, 0.24f, 13.0f, 4.1f },
        { 0.50f, 0.62f, 9.0f, 1.2f },  { 0.67f, 0.33f, 12.0f, 3.2f }, { 0.83f, 0.68f, 8.0f, 5.3f },
        { 0.98f, 0.28f, 10.0f, 0.9f },
    };
    if (! p.petal.isTransparent())   // Sakura; Dark has no decoration, like Tamer
    {
        // in the header they keep to the free space between the name and the first button
        g.setColour (p.petal.withMultipliedAlpha (2.2f));
        const float gap = (float) headerGap.getLength();
        float lastX = -1000.0f;
        for (const auto& pt : headerPetals)
            if (const float x = (float) headerGap.getStart() + pt.x * gap; ! listenMark.isVisible() && x - lastX >= 28.0f)
            {
                g.fillPath (makePetal (x, pt.y * hh, pt.len, pt.angle));
                lastX = x;
            }
    }

    // title: a blossom and the name
    const float cy = hh * 0.5f;
    g.setColour (p.petalCentre);
    g.fillPath (makeBlossom (30.0f, cy, 14.0f, 0.3f));
    g.setColour (p.flowerEye);
    g.fillEllipse (30.0f - 3.0f, cy - 3.0f, 6.0f, 6.0f);
    g.setFont (uiFont (kTitleFont, true));
    g.setColour (p.title);
    g.drawText ("HANAMI", juce::Rectangle<float> (52.0f, 0.0f, 200.0f, hh), juce::Justification::centredLeft);
    if (! listenMark.isVisible())
    {
        g.setFont (uiFont (kSubtitleFont));
        g.setColour (p.textDim);
        g.drawText ("compressor", juce::Rectangle<float> ((float) titleRight() + 14.0f, 3.0f, 140.0f, hh), juce::Justification::centredLeft);
    }
}

int MainView::titleRight() const
{
    return 52 + juce::roundToInt (textWidth (uiFont (kTitleFont, true), "HANAMI"));
}

void MainView::resized()
{
    const bool simple = shown == ViewId::Simple;
    for (auto* c : std::initializer_list<juce::Component*> { &kneeKnob, &attackKnob, &releaseKnob, &slotButtons[0], &slotButtons[1], &copyButton,
                                                             &listenLabel, &listenButtons[0], &listenButtons[1], &listenButtons[2] })
        c->setVisible (! simple);
    for (auto* c : { &ratioCaption, &autoGainLabel, &autoGainCaption })
        c->setVisible (simple);

    auto r = getLocalBounds();
    headerArea = r.removeFromTop (kHeaderHeight);
    hintArea = r.removeFromBottom (kHintHeight);
    {
        auto bar = hintArea.withTrimmedLeft (11).withTrimmedRight (26);   // the corner that resizes the window is on the right
        const int versionW = juce::roundToInt (textWidth (versionLabel.getFont(), versionLabel.getText())) + 14;
        versionLabel.setBounds (bar.removeFromRight (versionW));
        hintLabel.setBounds (bar);
    }

    // Every button in the header and in the row below it is as wide as its text needs.
    const auto font = uiFont (kButtonFont, true);
    auto widthFor = [&font] (const juce::String& text) { return juce::roundToInt (textWidth (font, text)); };

    // header, from the right: settings, then Simple | Full at the same place in both views (with room for "Full (4)")
    auto head = headerArea.withTrimmedRight (16).withSizeKeepingCentre (headerArea.getWidth() - 16, kButtonHeight);
    head.setX (0);
    gearButton.setBounds (head.removeFromRight (kButtonHeight));
    head.removeFromRight (8);
    fullButton.setBounds (head.removeFromRight (widthFor ("Full (4)") + 24));
    simpleButton.setBounds (head.removeFromRight (widthFor ("Simple") + 24));
    if (simple)
    {
        const int gap = juce::jlimit (10, 20, (getWidth() - 820) / 8);
        head.removeFromRight (gap);
        bypassButton.setBounds (head.removeFromRight (widthFor ("Bypass") + 24));
        head.removeFromRight (gap);
        redoButton.setBounds (head.removeFromRight (widthFor ("Redo") + 24));
        head.removeFromRight (4);
        undoButton.setBounds (head.removeFromRight (widthFor ("Undo") + 24));
        compareArea = {};
    }
    const int subtitle = juce::roundToInt (textWidth (uiFont (kSubtitleFont), "compressor"));
    headerGap = { titleRight() + 14 + subtitle + 20, juce::jmax (titleRight() + 14 + subtitle + 20, head.getRight() - 24) };

    if (simple)
        layoutSimple (r);
    else
        layoutFull (r);
}

// The display, and below it the six controls one turns every time. They share four rows: value, knob (or buttons), name,
// caption. Knobs and text grow with the window.
void MainView::layoutSimple (juce::Rectangle<int> r)
{
    r = r.withTrimmedLeft (16).withTrimmedRight (16).withTrimmedTop (12).withTrimmedBottom (8);

    // the letters are at their smallest in the smallest window and grow half as fast as it does
    SimpleRows rows;
    rows.text = juce::jlimit (1.0f, 1.4f, 0.5f + 0.5f * juce::jmin ((float) r.getWidth() / 868.0f, (float) r.getHeight() / 486.0f));
    auto scaled = [&rows] (float size) { return juce::roundToInt (size * rows.text); };
    rows.value = scaled (36.0f) + 4;
    rows.name = scaled (26.0f);
    rows.caption = scaled (22.0f);
    rows.knob = juce::jlimit (100, scaled (130.0f), juce::roundToInt ((float) r.getHeight() * 0.42f) - rows.value - rows.name - rows.caption);

    auto bottom = r.removeFromBottom (rows.total());
    r.removeFromBottom (12);
    graph.setLook (true, rows.text);
    meters.setLook (true, rows.text);
    meters.setBounds (r.removeFromRight (juce::jlimit (scaled (180.0f), scaled (200.0f), r.getWidth() / 5)));
    r.removeFromRight (12);
    graph.setBounds (r);

    // each column is as wide as its widest part; what is left is shared out evenly
    const auto name = uiFont (18.0f * rows.text, true), caption = uiFont (15.0f * rows.text), value = uiFont (20.0f * rows.text, true);
    auto width = [] (const juce::Font& f, const juce::String& text) { return juce::roundToInt (textWidth (f, text)) + 4; };
    auto columnFor = [&] (int control, const juce::String& nameText, const juce::String& captionText)
    {
        return juce::jmax (control, width (name, nameText), width (caption, captionText));
    };
    const int ratioW = scaled (72.0f), ratioGap = scaled (8.0f), autoW = scaled (112.0f);
    struct Column { HanamiKnob* knob; int width; };
    Column columns[] = { { &threshKnob, 0 }, { nullptr, columnFor (ratioW * 2 + ratioGap, ratioLabel.getText(), ratioCaption.getText()) },
                         { &harmKnob, 0 }, { &mixKnob, 0 }, { &gainKnob, 0 },
                         { nullptr, columnFor (juce::jmax (autoW, width (value, "+24.0 dB (max)")), autoGainLabel.getText(), autoGainCaption.getText()) } };
    int used = 0;
    for (auto& c : columns)
    {
        if (c.knob != nullptr)
            c.width = columnFor (juce::jmax (rows.knob, scaled (112.0f)), c.knob->getNameLabel().getText(), c.knob->getCaptionLabel().getText());
        used += c.width;
    }
    const float extra = (float) (bottom.getWidth() - used) / (float) std::size (columns);
    juce::Rectangle<int> cells[std::size (columns)];
    float x = (float) bottom.getX();
    for (size_t i = 0; i < std::size (columns); ++i)
    {
        const float next = x + (float) columns[i].width + extra;
        cells[i] = bottom.withX (juce::roundToInt (x)).withRight (juce::roundToInt (next));
        x = next;
        if (auto* k = columns[i].knob)
        {
            k->setRows (rows);
            k->setBounds (cells[i]);
        }
    }

    auto nameAndCaption = [&] (juce::Rectangle<int>& cell, juce::Label& nameLabel, juce::Label& captionLabel)
    {
        nameLabel.setFont (name);
        captionLabel.setFont (caption);
        captionLabel.setBounds (cell.removeFromBottom (rows.caption));
        nameLabel.setBounds (cell.removeFromBottom (rows.name));
    };

    // Ratio: two by two, in the middle of the space the others use for value and knob
    {
        auto cell = cells[1];
        nameAndCaption (cell, ratioLabel, ratioCaption);
        const int h = scaled (46.0f);
        auto block = cell.withSizeKeepingCentre (ratioW * 2 + ratioGap, h * 2 + ratioGap);
        for (int i = 0; i < kNumRatios; ++i)
        {
            ratioButtons[i].getProperties().set ("fontSize", 20.0f * rows.text);
            ratioButtons[i].setBounds (block.getX() + (i % 2) * (ratioW + ratioGap), block.getY() + (i / 2) * (h + ratioGap), ratioW, h);
        }
    }
    // Auto Gain: its amount in the row of the values, the button in the middle of the row of the knobs
    {
        auto cell = cells[5];
        nameAndCaption (cell, autoGainLabel, autoGainCaption);
        autoGainValue.setBorderSize (juce::BorderSize<int> (0));
        autoGainValue.setFont (value);
        autoGainValue.setBounds (cell.removeFromTop (rows.value).withTrimmedBottom (4));
        autoGainButton.setButtonText ("Auto");
        autoGainButton.getProperties().set ("fontSize", 18.0f * rows.text);
        autoGainButton.setBounds (cell.withSizeKeepingCentre (autoW, scaled (46.0f)));
    }
}

void MainView::layoutFull (juce::Rectangle<int> r)
{
    // compare row: A / B, copy, Undo / Redo, Listen on the left, Bypass on the right
    compareArea = r.removeFromTop (44);
    {
        auto row = compareArea.reduced (16, 0).withTrimmedTop (4).withTrimmedBottom (7);
        const auto font = uiFont (kButtonFont, true);
        auto widthFor = [&font] (const juce::String& text) { return juce::roundToInt (textWidth (font, text)) + 28; };
        auto place = [&row] (juce::Component& c, int w, int gapAfter) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (gapAfter); };

        bypassButton.setBounds (row.removeFromRight (widthFor ("Bypass")));
        place (slotButtons[0], widthFor ("A") + 8, 4);
        place (slotButtons[1], widthFor ("B") + 8, 4);
        place (copyButton, widthFor ("Copy to B"), 18);
        place (undoButton, widthFor ("Undo"), 4);
        place (redoButton, widthFor ("Redo"), 12);
        place (listenLabel, juce::roundToInt (textWidth (font, "Listen")) + 16, 2);
        for (int i = 0; i < 3; ++i)
            place (listenButtons[i], widthFor (listenNames()[i]), 4);
    }

    r = r.withTrimmedLeft (16).withTrimmedRight (16).withTrimmedTop (12).withTrimmedBottom (6);
    // the controls get the height they can use, the display the rest
    const int cell = (r.getWidth() - 180) / (int) knobs.size();
    const int controls = juce::jlimit (168, juce::jmax (168, r.getHeight() * 45 / 100),
                                       juce::roundToInt (53.0f * juce::jlimit (1.0f, 1.4f, (float) cell / 110.0f)) + cell + 4);
    const float text = juce::jlimit (1.0f, 1.4f, (float) controls / 172.0f);     // grows with the knobs
    auto scaled = [text] (float size) { return juce::roundToInt (size * text); };
    auto bottom = r.removeFromBottom (controls);
    r.removeFromBottom (8);
    graph.setLook (false, text);
    meters.setLook (false, text);
    meters.setBounds (r.removeFromRight (juce::jlimit (164, scaled (180.0f), r.getWidth() / 5)));
    r.removeFromRight (12);
    graph.setBounds (r);

    auto ratioCol = bottom.removeFromRight (scaled (164.0f));
    bottom.removeFromRight (16);

    const int kw = bottom.getWidth() / (int) knobs.size();
    for (auto* k : knobs)
    {
        k->setRows ({});
        k->setBounds (bottom.removeFromLeft (kw));
    }

    ratioLabel.setFont (uiFont (14.0f * text, true));
    ratioLabel.setBounds (ratioCol.removeFromTop (scaled (24.0f)));
    ratioCol.removeFromTop (scaled (2.0f));
    for (int row = 0; row < 2; ++row)
    {
        auto line = ratioCol.removeFromTop (scaled (33.0f));
        ratioButtons[row * 2].setBounds (line.removeFromLeft (line.getWidth() / 2).reduced (3, 1));
        ratioButtons[row * 2 + 1].setBounds (line.reduced (3, 1));
        ratioCol.removeFromTop (scaled (3.0f));
    }
    ratioCol.removeFromTop (scaled (10.0f));
    autoGainButton.setButtonText ("Auto Gain");
    autoGainButton.setBounds (ratioCol.removeFromTop (scaled (33.0f)).reduced (3, 0));
    autoGainValue.setBorderSize (juce::BorderSize<int> (0));
    autoGainValue.setFont (uiFont (14.0f * text, true));
    autoGainValue.setBounds (ratioCol.removeFromTop (scaled (24.0f)));
    for (auto* b : { &ratioButtons[0], &ratioButtons[1], &ratioButtons[2], &ratioButtons[3], &autoGainButton })
        b->getProperties().set ("fontSize", 14.0f * text);
}

//==============================================================================
HanamiAudioProcessorEditor::HanamiAudioProcessorEditor (HanamiAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p), view (p, lnf)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (view);
    view.onScaleChanged = [this] (float s) { applyScale (s); };
    setResizable (true, true);
    applyScale (theme->getScale());
}

HanamiAudioProcessorEditor::~HanamiAudioProcessorEditor()
{
    juce::PopupMenu::dismissAllActiveMenus();      // an open gear menu is drawn with lnf
    view.onScaleChanged = nullptr;
    setLookAndFeel (nullptr);
}

namespace { juce::Rectangle<int> workAreaForTesting; }
void HanamiAudioProcessorEditor::setWorkAreaForTesting (juce::Rectangle<int> area) { workAreaForTesting = area; }

// Of the screen the window is on, or will most likely open on: the one with the mouse. Empty: nothing is known about a screen.
juce::Rectangle<int> HanamiAudioProcessorEditor::workArea() const
{
    if (! workAreaForTesting.isEmpty())
        return workAreaForTesting;
    auto& desktop = juce::Desktop::getInstance();
    const auto& displays = desktop.getDisplays();
    const auto* display = isShowing() ? displays.getDisplayForRect (getScreenBounds())
                                      : displays.getDisplayForPoint (desktop.getMainMouseSource().getScreenPosition());
    if (display == nullptr)
        display = displays.getPrimaryDisplay();
    return display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int>();
}

void HanamiAudioProcessorEditor::applyScale (float s)
{
    int w = juce::jlimit (kMinWidth, kMaxWidth, proc.uiWidth), h = juce::jlimit (kMinHeight, kMaxHeight, proc.uiHeight);
    proc.uiWidth = w;
    proc.uiHeight = h;
    scale = s;

    // nothing larger than the screen: first the window gets smaller, then the scale
    constexpr int kTitleBar = 80;               // what the host puts around the window
    if (const auto area = workArea(); area.getWidth() > 200 && area.getHeight() > 200)
    {
        const auto room = juce::Point<int> (area.getWidth(), area.getHeight() - kTitleBar).toFloat();
        scale = juce::jmin (s, room.x / (float) kMinWidth, room.y / (float) kMinHeight);
        w = juce::jlimit (kMinWidth, w, (int) (room.x / scale + 0.001f));
        h = juce::jlimit (kMinHeight, h, (int) (room.y / scale + 0.001f));
    }

    placing = true;                             // (setResizeLimits() already runs resized())
    view.setTransform (juce::AffineTransform::scale (scale));
    auto pixels = [this] (int size) { return juce::roundToInt ((float) size * scale); };
    setResizeLimits (pixels (kMinWidth), pixels (kMinHeight), pixels (kMaxWidth), pixels (kMaxHeight));
    setSize (pixels (w), pixels (h));
    given = { getWidth(), getHeight() };
    placing = false;
    resized();
    view.setShownScale (s, scale);
}

void HanamiAudioProcessorEditor::paint (juce::Graphics& g) { g.fillAll (pal().bg); }

void HanamiAudioProcessorEditor::resized()
{
    // What is saved is in unscaled pixels, and only what somebody has chosen: a size this class has given the window, less
    // than the project's on a small screen or a pixel off by the rounding of the scale, leaves the saved one alone.
    if (! placing)
    {
        if (getWidth() != given.x)
            proc.uiWidth = juce::roundToInt ((float) getWidth() / scale);
        if (getHeight() != given.y)
            proc.uiHeight = juce::roundToInt ((float) getHeight() / scale);
        given = { getWidth(), getHeight() };
    }
    // the view covers the last pixel too
    auto covering = [this] (int pixels) { return (int) std::ceil ((float) pixels / scale - 0.001f); };
    view.setBounds (0, 0, covering (getWidth()), covering (getHeight()));
}
