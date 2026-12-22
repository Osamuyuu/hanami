#include "PluginEditor.h"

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
HanamiKnob::HanamiKnob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& title)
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
    valueLabel.setFont (uiFont (15.0f, true));
    valueLabel.setMinimumHorizontalScale (1.0f);   // never squeezed sideways
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this] { valueTyped(); };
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
    nameLabel.setFont (uiFont (15.0f, true));
    nameLabel.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (nameLabel);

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
    valueLabel.setColour (juce::Label::outlineColourId, pal().line);
    valueLabel.setColour (juce::TextEditor::outlineColourId, pal().line);
}

void HanamiKnob::resized()
{
    // value box, knob and name stay together as one group in the middle of the cell, and the text grows
    // with the knob (15 px at the smallest window, up to 21 px)
    auto r = getLocalBounds();
    const float scale = juce::jlimit (1.0f, 1.4f, (float) juce::jmin (r.getWidth(), r.getHeight() - 51) / 120.0f);
    const int valueH = juce::roundToInt (27.0f * scale), nameH = juce::roundToInt (24.0f * scale);
    const int d = juce::jmax (20, juce::jmin (r.getWidth(), r.getHeight() - valueH - nameH) - 4);
    const auto font = uiFont (15.0f * scale, true);
    valueLabel.setFont (font);
    nameLabel.setFont (font);

    auto group = r.withSizeKeepingCentre (r.getWidth(), valueH + d + 4 + nameH);
    valueLabel.setBounds (group.removeFromTop (valueH).withSizeKeepingCentre (juce::jmin (r.getWidth() - 8, juce::roundToInt (100.0f * scale)), valueH - 2));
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

void GraphView::push (float inDb, float outDb, float grDb)
{
    inH[(size_t) head] = inDb;
    outH[(size_t) head] = outDb;
    grH[(size_t) head] = grDb;
    head = (head + 1) % kHistory;
    repaint();
}

void GraphView::resized()
{
    plot = getLocalBounds().toFloat().reduced (1.0f).withTrimmedLeft (34.0f).withTrimmedRight (10.0f)
                                     .withTrimmedTop (10.0f).withTrimmedBottom (10.0f);
}

float GraphView::yForDb (float db) const
{
    return plot.getY() + (kTopDb - juce::jlimit (kBottomDb, kTopDb, db)) / (kTopDb - kBottomDb) * plot.getHeight();
}

float GraphView::dbForY (float y) const
{
    return kTopDb - (y - plot.getY()) / plot.getHeight() * (kTopDb - kBottomDb);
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

    g.setFont (uiFont (12.5f));
    for (int db : { 0, -12, -24, -36, -48, -60, -72 })
    {
        const float y = yForDb ((float) db);
        g.setColour (p.line.withAlpha (0.7f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (p.textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (bounds.getX() + 1.0f, y - 8.0f, 30.0f, 16.0f),
                    juce::Justification::centredRight);
    }

    g.saveState();
    g.reduceClipRegion (plot.toNearestInt());

    const float dx = plot.getWidth() / (float) (kHistory - 1);
    auto idxAt = [this] (int k) { return (size_t) ((head + k) % kHistory); };

    // input level
    {
        juce::Path in;
        in.startNewSubPath (plot.getX(), plot.getBottom());
        for (int k = 0; k < kHistory; ++k)
            in.lineTo (plot.getX() + (float) k * dx, yForDb (inH[idxAt (k)]));
        in.lineTo (plot.getRight(), plot.getBottom());
        in.closeSubPath();
        g.setGradientFill (juce::ColourGradient (p.inTop, 0.0f, plot.getY(), p.inBottom, 0.0f, plot.getBottom(), false));
        g.fillPath (in);
    }
    // output level
    {
        juce::Path out;
        for (int k = 0; k < kHistory; ++k)
        {
            const float x = plot.getX() + (float) k * dx, y = yForDb (outH[idxAt (k)]);
            if (k == 0) out.startNewSubPath (x, y);
            else        out.lineTo (x, y);
        }
        g.setColour (p.outLine.withAlpha (0.8f));
        g.strokePath (out, juce::PathStrokeType (1.3f));
    }
    // threshold
    {
        const float t = threshP->convertFrom0to1 (threshP->getValue());
        const float y = yForDb (t);
        const float a = hoverThresh || dragging ? 1.0f : 0.85f;
        g.setColour (p.thresh.withAlpha (a));
        g.drawLine (plot.getX(), y, plot.getRight(), y, hoverThresh || dragging ? 2.2f : 1.5f);
        g.fillRoundedRectangle (plot.getX() + 10.0f, y - 3.5f, 40.0f, 7.0f, 3.0f);
    }
    // gain reduction, hanging from the top
    {
        const float pxPerDb = plot.getHeight() * 0.45f / kGrRangeDb;
        juce::Path line, fill;
        fill.startNewSubPath (plot.getX(), plot.getY());
        for (int k = 0; k < kHistory; ++k)
        {
            const float x = plot.getX() + (float) k * dx;
            const float y = plot.getY() + juce::jmin (grH[idxAt (k)], kGrRangeDb) * pxPerDb;
            fill.lineTo (x, y);
            if (k == 0) line.startNewSubPath (x, y);
            else        line.lineTo (x, y);
        }
        fill.lineTo (plot.getRight(), plot.getY());
        fill.closeSubPath();
        // bypassed: the compressor still runs (so switching back is seamless) but is not heard: shown faintly
        g.setColour (p.grFill.withMultipliedAlpha (bypassed ? 0.3f : 1.0f));
        g.fillPath (fill);
        g.setColour (p.gr.withMultipliedAlpha (bypassed ? 0.3f : 1.0f));
        g.strokePath (line, juce::PathStrokeType (1.6f));
    }
    // threshold readout, above the line (below it when the line is at the very top)
    {
        const float t = threshP->convertFrom0to1 (threshP->getValue());
        const float y = yForDb (t);
        const auto font = uiFont (13.5f, true);
        const auto text = "Threshold " + juce::String (t, 1) + " dB";
        auto box = juce::Rectangle<float> (plot.getX() + 56.0f, y - 24.0f,
                                           juce::GlyphArrangement::getStringWidth (font, text) + 14.0f, 20.0f);
        if (box.getY() < plot.getY() + 2.0f)
            box.setY (y + 5.0f);
        threshBox = box;
        readoutBox (g, box);
        g.setFont (font);
        g.setColour (p.threshText.withAlpha (hoverThresh || dragging ? 1.0f : 0.9f));
        g.drawText (text, box, juce::Justification::centred, false);
    }
    g.restoreState();

    // current gain reduction
    const float now = grH[(size_t) ((head - 1 + kHistory) % kHistory)];
    const auto grFont = uiFont (17.0f, true);
    const float grW = juce::GlyphArrangement::getStringWidth (grFont, "GR -00.0 dB") + 18.0f;   // fixed: no jumping
    const auto grBox = juce::Rectangle<float> (plot.getRight() - grW - 6.0f, plot.getY() + 6.0f, grW, 26.0f);
    readoutBox (g, grBox);
    g.setFont (grFont);
    g.setColour (p.grText.withMultipliedAlpha (bypassed ? 0.4f : 1.0f));
    g.drawText ("GR " + (now >= 0.05f ? "-" + juce::String (now, 1) : juce::String ("0.0")) + " dB",
                grBox.reduced (9.0f, 0.0f), juce::Justification::centredRight, false);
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
    if (nearThreshold (e.position))
    {
        dragging = true;
        dragDb = threshP->convertFrom0to1 (threshP->getValue());
        dragY = e.position.y;
        threshP->beginChangeGesture();
    }
}

// The line moves by as much as the mouse does from where it was grabbed (it does not jump to the pointer);
// with Shift held it moves a tenth as far.
void GraphView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float moved = dbForY (e.position.y) - dbForY (dragY);
    dragY = e.position.y;
    dragDb = juce::jlimit (kThreshMin, kThreshMax, dragDb + moved * (e.mods.isShiftDown() ? 0.1f : 1.0f));
    threshP->setValueNotifyingHost (threshP->convertTo0to1 (dragDb));
}

void GraphView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (nearThreshold (e.position))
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

void MeterView::setValues (const float* inDb, const float* outDb, float grDb, bool isStereo, float dt, double now)
{
    stereo = isStereo;
    for (int c = 0; c < 2; ++c)
    {
        in[c] = juce::jmax (inDb[c], in[c] - 24.0f * dt);
        out[c] = juce::jmax (outDb[c], out[c] - 24.0f * dt);
    }
    gr = juce::jmax (grDb, gr - 40.0f * dt);

    // numbers on top: highest value of the last 1.5 s
    auto hold = [now] (float& h, double& until, float v)
    {
        if (v >= h || now > until)
        {
            h = v;
            until = now + 1500.0;
        }
    };
    hold (inHold, holdUntil[0], juce::jmax (inDb[0], stereo ? inDb[1] : -120.0f));
    hold (outHold, holdUntil[1], juce::jmax (outDb[0], stereo ? outDb[1] : -120.0f));
    hold (grHold, holdUntil[2], grDb);
    repaint();
}

void MeterView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    panel (g, bounds);

    auto r = bounds.reduced (10.0f, 8.0f);
    auto top = r.removeFromTop (20.0f);
    auto bottom = r.removeFromBottom (18.0f);
    r.removeFromTop (4.0f);
    r.removeFromBottom (4.0f);

    const float colW = r.getWidth() / 3.0f;
    auto mapY = [&r] (float db) { return r.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f) * r.getHeight(); };

    auto levelColumn = [&] (int col, const float* v)
    {
        auto c = juce::Rectangle<float> (r.getX() + colW * (float) col, r.getY(), colW, r.getHeight()).reduced (6.0f, 0.0f);
        const int nBars = stereo ? 2 : 1;
        const float bw = (c.getWidth() - 3.0f * (float) (nBars - 1)) / (float) nBars;
        for (int b = 0; b < nBars; ++b)
        {
            auto bar = juce::Rectangle<float> (c.getX() + (bw + 3.0f) * (float) b, c.getY(), bw, c.getHeight());
            g.setColour (p.meterWell);
            g.fillRoundedRectangle (bar, 2.0f);
            g.setGradientFill (juce::ColourGradient (p.meterHigh, 0.0f, mapY (6.0f), p.meterLow, 0.0f, mapY (-40.0f), false));
            g.fillRoundedRectangle (bar.withTop (mapY (v[b])), 2.0f);
        }
        g.setColour (p.line);
        g.drawHorizontalLine (juce::roundToInt (mapY (0.0f)), c.getX(), c.getRight());
    };
    levelColumn (0, in);
    levelColumn (2, out);

    // gain reduction: 0 at the top, 24 dB at the bottom
    {
        auto c = juce::Rectangle<float> (r.getX() + colW, r.getY(), colW, r.getHeight()).reduced (10.0f, 0.0f);
        g.setColour (p.meterWell);
        g.fillRoundedRectangle (c, 2.0f);
        g.setColour (p.gr.withMultipliedAlpha (bypassed ? 0.3f : 1.0f));
        g.fillRoundedRectangle (c.withHeight (c.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 24.0f)), 2.0f);
    }

    g.setFont (uiFont (13.0f, true));
    auto readout = [&] (int col, const juce::String& s, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawText (s, juce::Rectangle<float> (top.getX() + colW * (float) col - 6.0f, top.getY(), colW + 12.0f, top.getHeight()),
                    juce::Justification::centred);
    };
    auto dbText = [] (float v)
    {
        const float r = std::round (v * 10.0f) / 10.0f;   // "-0.0" is never shown
        return v <= -99.0f ? juce::String ("-inf") : juce::String (r == 0.0f ? 0.0f : r, 1);
    };
    readout (0, dbText (inHold), inHold > 0.0f ? p.meterClip : p.text);
    readout (1, grHold >= 0.05f ? "-" + juce::String (grHold, 1) : juce::String ("0.0"), p.grText.withMultipliedAlpha (bypassed ? 0.4f : 1.0f));
    readout (2, dbText (outHold), outHold > 0.0f ? p.meterClip : p.text);

    g.setFont (uiFont (12.5f, true));
    g.setColour (p.textDim);
    const char* names[] = { "IN", "GR", "OUT" };
    for (int col = 0; col < 3; ++col)
        g.drawText (names[col], juce::Rectangle<float> (bottom.getX() + colW * (float) col, bottom.getY(), colW, bottom.getHeight()),
                    juce::Justification::centred);
}

//==============================================================================
HanamiAudioProcessorEditor::HanamiAudioProcessorEditor (HanamiAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      threshKnob (p.apvts, pid::thresh, "Threshold"),
      kneeKnob (p.apvts, pid::knee, "Knee"),
      attackKnob (p.apvts, pid::attack, "Attack"),
      releaseKnob (p.apvts, pid::release, "Release"),
      harmKnob (p.apvts, pid::harm, "Harmonics"),
      mixKnob (p.apvts, pid::mix, "Mix"),
      gainKnob (p.apvts, pid::gain, "Gain"),
      graph (p)
{
    setLookAndFeel (&lnf);

    gearButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (gearButton);

    for (auto* k : knobs)
        addAndMakeVisible (*k);
    gainKnob.getSlider().getProperties().set ("bipolar", true);
    harmKnob.getSlider().setTooltip ("Amount of harmonics. 100 % = 5 / 3 / 2 / 0.5 % (2nd to 5th) at 12 dB of gain reduction, 0 % = none");

    // compare row
    for (int i = 0; i < 2; ++i)
    {
        auto& b = slotButtons[i];
        b.setButtonText (i == 0 ? "A" : "B");
        b.setTooltip ("Two settings to switch between while listening. B starts as a copy of A. Bypass and Listen stay as they are");
        b.onClick = [this, i] { proc.setActiveSlot (i); syncButtons(); };
        addAndMakeVisible (b);
    }
    copyButton.setTooltip ("Copy the current settings to the other slot");
    copyButton.onClick = [this] { proc.copyActiveSlotToOther(); };
    undoButton.setTooltip ("Undo the last change to the settings");
    undoButton.onClick = [this] { proc.undo(); syncButtons(); };
    redoButton.setTooltip ("Redo the change that was undone");
    redoButton.onClick = [this] { proc.redo(); syncButtons(); };
    for (auto* b : { &copyButton, &undoButton, &redoButton })
        addAndMakeVisible (*b);

    listenLabel.setText ("Listen", juce::dontSendNotification);
    listenLabel.setFont (uiFont (15.0f, true));
    listenLabel.setMinimumHorizontalScale (1.0f);
    listenLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (listenLabel);
    const auto listenText = listenNames();
    const char* listenTips[] = { "Normal output",
                                 "Hear only what Hanami changes: the output minus the input (with Auto Gain on, its gain counts as a change)",
                                 "Hear only the harmonics Hanami adds. Not saved with the project: it always opens Off" };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = listenButtons[i];
        b.setButtonText (listenText[i]);
        b.setTooltip (listenTips[i]);
        b.onClick = [this, i] { setListen (i); };
        addAndMakeVisible (b);
    }
    bypassButton.setClickingTogglesState (true);
    bypassButton.setTooltip ("The input straight through, delayed by the plug-in latency (the plug-in's Bypass parameter)");
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::bypass, bypassButton);
    addAndMakeVisible (bypassButton);

    const auto names = ratioNames();
    for (int i = 0; i < kNumRatios; ++i)
    {
        auto& b = ratioButtons[i];
        b.setButtonText (names[i]);
        b.setClickingTogglesState (false);
        b.onClick = [this, i] { setRatio (i); };
        addAndMakeVisible (b);
    }
    ratioLabel.setText ("Ratio", juce::dontSendNotification);
    ratioLabel.setFont (uiFont (15.0f, true));
    ratioLabel.setMinimumHorizontalScale (1.0f);
    ratioLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (ratioLabel);

    autoGainButton.setClickingTogglesState (true);
    autoGainButton.setTooltip ("Matches the output loudness (K-weighted) to the input");
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setFont (uiFont (14.5f));
    autoGainValue.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (autoGainValue);

    addAndMakeVisible (graph);
    addAndMakeVisible (meters);

    applyThemeColours();
    theme->addChangeListener (this);

    // setResizeLimits() already sizes the window (to the minimum) and so runs resized(), which stores the size
    // in the processor: read the saved size first, or every window would open at the minimum
    const int savedW = proc.uiWidth, savedH = proc.uiHeight;
    setResizable (true, true);
    setResizeLimits (kMinWidth, kMinHeight, kMaxWidth, kMaxHeight);
    setSize (juce::jlimit (kMinWidth, kMaxWidth, savedW), juce::jlimit (kMinHeight, kMaxHeight, savedH));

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

HanamiAudioProcessorEditor::~HanamiAudioProcessorEditor()
{
    stopTimer();
    theme->removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void HanamiAudioProcessorEditor::setListen (int index)
{
    auto* prm = proc.apvts.getParameter (pid::listen);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) index));
    prm->endChangeGesture();
    syncButtons();
}

void HanamiAudioProcessorEditor::setRatio (int index)
{
    auto* prm = proc.apvts.getParameter (pid::ratio);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) index));
    prm->endChangeGesture();
    syncButtons();
}

// Everything on the buttons that follows the processor: ratio, A / B, Undo / Redo, Listen, Bypass.
void HanamiAudioProcessorEditor::syncButtons()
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
}

void HanamiAudioProcessorEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    applyTheme();
}

void HanamiAudioProcessorEditor::applyTheme()
{
    lnf.applyPalette (pal());
    applyThemeColours();
    sendLookAndFeelChange();
}

void HanamiAudioProcessorEditor::applyThemeColours()
{
    for (auto* k : knobs)
        k->applyThemeColours();
    // Bypass, and Listen while it is not Off, light up in the warning colour: what is heard is not the mix
    for (auto* b : { &bypassButton, &listenButtons[1], &listenButtons[2] })
        b->setColour (juce::TextButton::buttonOnColourId, pal().bypassOn);
    listenLabel.setColour (juce::Label::textColourId, pal().textDim);
    autoGainValue.setColour (juce::Label::textColourId, autoGainButton.getToggleState() ? pal().accentText : pal().textDim);
}

juce::PopupMenu HanamiAudioProcessorEditor::createSettingsMenu()
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.setLookAndFeel (&lnf);   // the menu is a window of its own: without this it comes up in JUCE's default colours and font
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    m.addSeparator();
    m.addItem (99, juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, false, false);   // to read, not to choose
    return m;
}

void HanamiAudioProcessorEditor::settingsMenuChosen (int result)
{
    if (result == 1)
        theme->setTheme (ThemeId::Sakura);
    else if (result == 2)
        theme->setTheme (ThemeId::Dark);
}

void HanamiAudioProcessorEditor::showSettingsMenu (juce::Component* parentForTesting)
{
    juce::Component::SafePointer<HanamiAudioProcessorEditor> safe (this);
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

void HanamiAudioProcessorEditor::timerCallback()
{
    tick (juce::Time::getMillisecondCounterHiRes());
}

void HanamiAudioProcessorEditor::tick (double now)
{
    // Hosts hand audio over in bursts (Studio One with a large buffer: several blocks at once, then nothing for
    // tens of ms). Update the displays only when new audio arrived (meters fall by the time since the last
    // update) and repeat / hold the last values in between; with no audio for a while they fall normally.
    const auto blocks = proc.blockCount.load();
    const bool fresh = blocks != lastBlocks;
    lastBlocks = blocks;
    if (fresh)
        lastFreshMs = now;
    const bool update = fresh || now - lastFreshMs >= 250.0;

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
    syncButtons();

    const bool on = autoGainButton.getToggleState();
    autoGainValue.setText (signedDbText (proc.autoGainDb.load()), juce::dontSendNotification);
    autoGainValue.setColour (juce::Label::textColourId, on ? pal().accentText : pal().textDim);

    // about once a second: a theme picked in another copy of the plug-in that does not share this one's memory
    // (the VST3 and the Audio Unit loaded into one host) reaches this window through the settings file
    if (++ticks % 60 == 0)
        theme->syncWithFile();
}

void HanamiAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);

    g.setColour (p.bar);
    g.fillRect (headerArea);
    g.setColour (p.line);
    g.drawHorizontalLine (headerArea.getBottom() - 1, 0.0f, (float) getWidth());
    g.drawHorizontalLine (compareArea.getBottom() - 1, 0.0f, (float) getWidth());

    // loose petals drifting across the header, and two resting in the bottom corners
    const float W = (float) getWidth(), H = (float) getHeight(), hh = (float) headerArea.getHeight();
    struct Petal { float x, y, len, angle; };
    const Petal headerPetals[] = {
        { 0.36f, 0.30f, 11.0f, 0.5f }, { 0.43f, 0.66f, 8.0f, 2.3f }, { 0.52f, 0.24f, 13.0f, 4.1f },
        { 0.61f, 0.62f, 9.0f, 1.2f },  { 0.70f, 0.33f, 12.0f, 3.2f }, { 0.79f, 0.68f, 8.0f, 5.3f },
        { 0.87f, 0.28f, 10.0f, 0.9f },
    };
    if (! p.petal.isTransparent())   // Sakura; Dark has no decoration, like Tamer
    {
        g.setColour (p.petal.withMultipliedAlpha (2.2f));
        for (const auto& pt : headerPetals)
            g.fillPath (makePetal (pt.x * W, pt.y * hh, pt.len, pt.angle));
        g.setColour (p.petal);
        g.fillPath (makePetal (14.0f, H - 12.0f, 22.0f, 3.9f));
        g.fillPath (makePetal (38.0f, H - 6.0f, 15.0f, 2.6f));
        g.fillPath (makePetal (W - 20.0f, H - 16.0f, 20.0f, 0.7f));
    }

    // title: a blossom and the name
    const float cy = hh * 0.5f;
    g.setColour (p.petalCentre);
    g.fillPath (makeBlossom (30.0f, cy, 13.0f, 0.3f));
    g.setColour (p.flowerEye);
    g.fillEllipse (30.0f - 3.0f, cy - 3.0f, 6.0f, 6.0f);
    const auto titleFont = uiFont (26.0f, true);
    g.setFont (titleFont);
    g.setColour (p.title);
    g.drawText ("HANAMI", juce::Rectangle<float> (52.0f, 0.0f, 200.0f, hh), juce::Justification::centredLeft);
    const float subX = 52.0f + juce::GlyphArrangement::getStringWidth (titleFont, "HANAMI") + 14.0f;
    g.setFont (uiFont (14.0f));
    g.setColour (p.textDim);
    g.drawText ("compressor", juce::Rectangle<float> (subX, 3.0f, 140.0f, hh), juce::Justification::centredLeft);
}

void HanamiAudioProcessorEditor::resized()
{
    proc.uiWidth = getWidth();
    proc.uiHeight = getHeight();

    auto r = getLocalBounds();
    headerArea = r.removeFromTop (54);
    gearButton.setBounds (headerArea.getRight() - 46, 13, 30, 28);

    // compare row: A / B, copy, Undo / Redo, Listen on the left, Bypass on the right. Every button is as wide
    // as its text needs at the 16 px button font.
    compareArea = r.removeFromTop (38);
    {
        auto row = compareArea.reduced (16, 0).withTrimmedTop (3).withTrimmedBottom (5);
        const auto font = uiFont (16.0f, true);
        auto widthFor = [&font] (const juce::String& text) { return juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, text)) + 28; };
        auto place = [&row] (juce::Component& c, int w, int gapAfter) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (gapAfter); };

        bypassButton.setBounds (row.removeFromRight (widthFor ("Bypass")));
        place (slotButtons[0], widthFor ("A") + 8, 4);
        place (slotButtons[1], widthFor ("B") + 8, 4);
        place (copyButton, widthFor ("Copy to B"), 18);
        place (undoButton, widthFor ("Undo"), 4);
        place (redoButton, widthFor ("Redo"), 12);
        place (listenLabel, juce::roundToInt (juce::GlyphArrangement::getStringWidth (uiFont (15.0f, true), "Listen")) + 16, 2);
        for (int i = 0; i < 3; ++i)
            place (listenButtons[i], widthFor (listenNames()[i]), 4);
    }

    r.reduce (16, 12);
    auto top = r.removeFromTop (juce::roundToInt ((float) r.getHeight() * 0.52f));
    meters.setBounds (top.removeFromRight (juce::jlimit (150, 220, r.getWidth() / 5)));
    top.removeFromRight (12);
    graph.setBounds (top);
    r.removeFromTop (14);

    auto bottom = r;
    auto ratioCol = bottom.removeFromRight (164);
    bottom.removeFromRight (16);

    const int kw = bottom.getWidth() / (int) knobs.size();
    for (auto* k : knobs)
        k->setBounds (bottom.removeFromLeft (kw));

    ratioLabel.setBounds (ratioCol.removeFromTop (24));
    ratioCol.removeFromTop (2);
    for (int row = 0; row < 2; ++row)
    {
        auto line = ratioCol.removeFromTop (32);
        ratioButtons[row * 2].setBounds (line.removeFromLeft (line.getWidth() / 2).reduced (3, 1));
        ratioButtons[row * 2 + 1].setBounds (line.reduced (3, 1));
        ratioCol.removeFromTop (4);
    }
    ratioCol.removeFromTop (10);
    autoGainButton.setBounds (ratioCol.removeFromTop (32).reduced (3, 0));
    autoGainValue.setBounds (ratioCol.removeFromTop (24));
}
