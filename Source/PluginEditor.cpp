#include "PluginEditor.h"

#include "Params.h"

using namespace hanami;

namespace
{
    juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }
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

    valueLabel.setJustificationType (juce::Justification::centred);
    valueLabel.setFont (uiFont (13.5f));
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this]
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->getValueForText (valueLabel.getText()));
        param->endChangeGesture();
        refreshValue();
    };
    addAndMakeVisible (valueLabel);

    nameLabel.setText (title, juce::dontSendNotification);
    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setFont (uiFont (14.0f));
    addAndMakeVisible (nameLabel);

    applyThemeColours();
    refreshValue();
}

void HanamiKnob::refreshValue()
{
    valueLabel.setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

void HanamiKnob::applyThemeColours()
{
    valueLabel.setColour (juce::Label::backgroundColourId, pal().field);
    valueLabel.setColour (juce::Label::outlineColourId, pal().line);
    valueLabel.setColour (juce::TextEditor::outlineColourId, pal().line);
}

void HanamiKnob::resized()
{
    auto r = getLocalBounds();
    valueLabel.setBounds (r.removeFromTop (24).withSizeKeepingCentre (juce::jmin (r.getWidth() - 12, 96), 22));
    nameLabel.setBounds (r.removeFromBottom (22));
    const int d = juce::jmax (20, juce::jmin (r.getWidth(), r.getHeight()) - 4);
    slider.setBounds (r.withSizeKeepingCentre (d, d));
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

    g.setFont (uiFont (10.5f));
    for (int db : { 0, -12, -24, -36, -48, -60, -72 })
    {
        const float y = yForDb ((float) db);
        g.setColour (p.line.withAlpha (0.7f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (p.textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (bounds.getX() + 2.0f, y - 7.0f, 28.0f, 14.0f),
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
        g.setFont (uiFont (12.0f));
        g.setColour (p.threshText.withAlpha (a));
        g.drawText ("Threshold " + juce::String (t, 1) + " dB",
                    juce::Rectangle<float> (plot.getX() + 56.0f, y - 18.0f, 200.0f, 15.0f),
                    juce::Justification::centredLeft);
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
        g.setColour (p.grFill);
        g.fillPath (fill);
        g.setColour (p.gr);
        g.strokePath (line, juce::PathStrokeType (1.6f));
    }
    g.restoreState();

    // current gain reduction
    const float now = grH[(size_t) ((head - 1 + kHistory) % kHistory)];
    g.setFont (uiFont (15.0f, true));
    g.setColour (p.gr);
    g.drawText ("GR " + (now >= 0.05f ? "-" + juce::String (now, 1) : juce::String ("0.0")) + " dB",
                juce::Rectangle<float> (plot.getRight() - 150.0f, plot.getY() + 4.0f, 144.0f, 20.0f),
                juce::Justification::centredRight);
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
        threshP->beginChangeGesture();
    }
}

void GraphView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging)
        threshP->setValueNotifyingHost (threshP->convertTo0to1 (juce::jlimit (kThreshMin, kThreshMax, dbForY (e.position.y))));
}

void GraphView::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
        threshP->endChangeGesture();
    dragging = false;
}

//==============================================================================
void MeterView::setValues (const float* inDb, const float* outDb, float grDb, bool isStereo, float dt)
{
    stereo = isStereo;
    const double now = juce::Time::getMillisecondCounterHiRes();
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
    auto top = r.removeFromTop (18.0f);
    auto bottom = r.removeFromBottom (16.0f);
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
        g.setColour (p.gr);
        g.fillRoundedRectangle (c.withHeight (c.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 24.0f)), 2.0f);
    }

    g.setFont (uiFont (11.0f));
    auto readout = [&] (int col, const juce::String& s, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawText (s, juce::Rectangle<float> (top.getX() + colW * (float) col - 6.0f, top.getY(), colW + 12.0f, top.getHeight()),
                    juce::Justification::centred);
    };
    auto dbText = [] (float v) { return v <= -99.0f ? juce::String ("-inf") : juce::String (v, 1); };
    readout (0, dbText (inHold), inHold > 0.0f ? p.meterClip : p.text);
    readout (1, grHold >= 0.05f ? "-" + juce::String (grHold, 1) : juce::String ("0.0"), p.gr);
    readout (2, dbText (outHold), outHold > 0.0f ? p.meterClip : p.text);

    g.setColour (p.textDim);
    const char* names[] = { "IN", "GR", "OUT" };
    for (int col = 0; col < 3; ++col)
        g.drawText (names[col], juce::Rectangle<float> (bottom.getX() + colW * (float) col, bottom.getY(), colW, bottom.getHeight()),
                    juce::Justification::centred);
}

//==============================================================================
void HarmonicsView::setGainReduction (float grDb)
{
    if (std::abs (grDb - gr) > 0.01f)
    {
        gr = grDb;
        repaint();
    }
}

void HarmonicsView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    panel (g, bounds);

    auto r = bounds.reduced (12.0f, 8.0f);
    auto title = r.removeFromTop (20.0f);
    g.setFont (uiFont (14.0f, true));
    g.setColour (p.text);
    g.drawText ("Harmonics", title, juce::Justification::centredLeft);
    g.setFont (uiFont (11.5f));
    g.setColour (p.textDim);
    g.drawText ("GR " + juce::String (gr, 1) + " dB", title, juce::Justification::centredRight);

    auto caption = r.removeFromBottom (16.0f);
    g.drawText (ko (u8"압축 12 dB 기준, 20 dB까지 늘어남"), caption, juce::Justification::centred);

    auto names = r.removeFromBottom (18.0f);
    auto values = r.removeFromTop (18.0f);
    r.removeFromTop (2.0f);

    const float s = harmonicScale (gr), sMax = harmonicScale (kHarmMaxGrDb);
    const float h[] = { kH2, kH3, kH4, kH5 };
    const char* labels[] = { "2nd", "3rd", "4th", "5th" };
    const float colW = r.getWidth() / 4.0f;
    auto yFor = [&r] (float pct)   // dB scale, -60 dB at the bottom, -18 dB at the top
    {
        const float db = 20.0f * std::log10 (juce::jmax (pct, 1.0e-6f));
        return r.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 42.0f) * r.getHeight();
    };
    for (int k = 0; k < 4; ++k)
    {
        auto col = juce::Rectangle<float> (r.getX() + colW * (float) k, r.getY(), colW, r.getHeight());
        auto bar = col.withSizeKeepingCentre (juce::jmin (26.0f, colW - 14.0f), col.getHeight());
        g.setColour (p.harmMax);
        g.fillRoundedRectangle (bar.withTop (yFor (sMax * h[k])), 4.0f);
        const float now = s * h[k];
        if (now > 0.0f)
        {
            g.setColour (p.harm);
            g.fillRoundedRectangle (bar.withTop (yFor (now)), 4.0f);
        }
        g.setFont (uiFont (12.0f));
        g.setColour (now > 0.0f ? p.accentText : p.textDim);
        const float pct = now * 100.0f;
        g.drawText (juce::String (pct, pct < 1.0f ? 2 : 1) + "%",
                    juce::Rectangle<float> (col.getX(), values.getY(), colW, values.getHeight()), juce::Justification::centred);
        g.setColour (p.textDim);
        g.drawText (labels[k], juce::Rectangle<float> (col.getX(), names.getY(), colW, names.getHeight()),
                    juce::Justification::centred);
    }
}

//==============================================================================
HanamiAudioProcessorEditor::HanamiAudioProcessorEditor (HanamiAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      threshKnob (p.apvts, pid::thresh, "Threshold"),
      attackKnob (p.apvts, pid::attack, "Attack"),
      releaseKnob (p.apvts, pid::release, "Release"),
      gainKnob (p.apvts, pid::gain, "Gain"),
      graph (p)
{
    setLookAndFeel (&lnf);

    gearButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (gearButton);

    for (auto* k : { &threshKnob, &attackKnob, &releaseKnob, &gainKnob })
        addAndMakeVisible (*k);
    gainKnob.getSlider().getProperties().set ("bipolar", true);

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
    ratioLabel.setFont (uiFont (14.0f));
    ratioLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (ratioLabel);

    autoGainButton.setClickingTogglesState (true);
    autoGainButton.setTooltip ("Slowly matches the output loudness (K-weighted) to the input");
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setFont (uiFont (13.0f));
    addAndMakeVisible (autoGainValue);

    addAndMakeVisible (graph);
    addAndMakeVisible (meters);
    addAndMakeVisible (harmonics);

    applyThemeColours();
    theme->addChangeListener (this);
    addMouseListener (this, true);   // begin a new undo transaction on every click

    setResizable (true, true);
    setResizeLimits (820, 520, 1600, 1000);
    setSize (juce::jlimit (820, 1600, proc.uiWidth), juce::jlimit (520, 1000, proc.uiHeight));

    syncRatioButtons();
    startTimerHz (60);
}

HanamiAudioProcessorEditor::~HanamiAudioProcessorEditor()
{
    stopTimer();
    theme->removeChangeListener (this);
    removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void HanamiAudioProcessorEditor::mouseDown (const juce::MouseEvent&)
{
    proc.undoManager.beginNewTransaction();
}

void HanamiAudioProcessorEditor::setRatio (int index)
{
    auto* prm = proc.apvts.getParameter (pid::ratio);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) index));
    prm->endChangeGesture();
    syncRatioButtons();
}

void HanamiAudioProcessorEditor::syncRatioButtons()
{
    auto* prm = proc.apvts.getParameter (pid::ratio);
    const int idx = juce::roundToInt (prm->convertFrom0to1 (prm->getValue()));
    for (int i = 0; i < kNumRatios; ++i)
        if (ratioButtons[i].getToggleState() != (i == idx))
            ratioButtons[i].setToggleState (i == idx, juce::dontSendNotification);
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
    for (auto* k : { &threshKnob, &attackKnob, &releaseKnob, &gainKnob })
        k->applyThemeColours();
    autoGainValue.setColour (juce::Label::textColourId, autoGainButton.getToggleState() ? pal().accentText : pal().textDim);
}

juce::PopupMenu HanamiAudioProcessorEditor::createSettingsMenu() const
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    return m;
}

void HanamiAudioProcessorEditor::settingsMenuChosen (int result)
{
    if (result == 1)
        theme->setTheme (ThemeId::Sakura);
    else if (result == 2)
        theme->setTheme (ThemeId::Dark);
}

void HanamiAudioProcessorEditor::showSettingsMenu()
{
    juce::Component::SafePointer<HanamiAudioProcessorEditor> safe (this);
    createSettingsMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gearButton),
                                        [safe] (int r)
                                        {
                                            if (safe != nullptr)
                                                safe->settingsMenuChosen (r);
                                        });
}

void HanamiAudioProcessorEditor::timerCallback()
{
    // Hosts hand audio over in bursts (Studio One with a large buffer: several blocks at once, then nothing for
    // tens of ms). Update the displays only when new audio arrived (meters fall by the time since the last
    // update) and repeat / hold the last values in between; with no audio for a while they fall normally.
    const double now = juce::Time::getMillisecondCounterHiRes();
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
        meters.setValues (inDb, outDb, gr, stereo, dt);
        harmonics.setGainReduction (meters.getGr());
    }
    graph.push (lastIn, lastOut, lastGr);   // one point per tick keeps the history scrolling in real time
    syncRatioButtons();

    const bool on = autoGainButton.getToggleState();
    const float db = proc.autoGainDb.load();
    autoGainValue.setText ((db >= 0.0f ? "+" : "") + juce::String (db, 1) + " dB", juce::dontSendNotification);
    autoGainValue.setColour (juce::Label::textColourId, on ? pal().accentText : pal().textDim);
}

void HanamiAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);

    g.setColour (p.bar);
    g.fillRect (headerArea);
    g.setColour (p.line);
    g.drawHorizontalLine (headerArea.getBottom() - 1, 0.0f, (float) getWidth());

    // loose petals drifting across the header, and two resting in the bottom corners
    const float W = (float) getWidth(), H = (float) getHeight(), hh = (float) headerArea.getHeight();
    struct Petal { float x, y, len, angle; };
    const Petal headerPetals[] = {
        { 0.36f, 0.30f, 11.0f, 0.5f }, { 0.43f, 0.66f, 8.0f, 2.3f }, { 0.52f, 0.24f, 13.0f, 4.1f },
        { 0.61f, 0.62f, 9.0f, 1.2f },  { 0.70f, 0.33f, 12.0f, 3.2f }, { 0.79f, 0.68f, 8.0f, 5.3f },
        { 0.87f, 0.28f, 10.0f, 0.9f },
    };
    g.setColour (p.petal.withMultipliedAlpha (2.2f));
    for (const auto& pt : headerPetals)
        g.fillPath (makePetal (pt.x * W, pt.y * hh, pt.len, pt.angle));
    g.setColour (p.petal);
    g.fillPath (makePetal (14.0f, H - 12.0f, 22.0f, 3.9f));
    g.fillPath (makePetal (38.0f, H - 6.0f, 15.0f, 2.6f));
    g.fillPath (makePetal (W - 20.0f, H - 16.0f, 20.0f, 0.7f));

    // title: a blossom and the name
    const float cy = hh * 0.5f;
    g.setColour (p.petalCentre);
    g.fillPath (makeBlossom (30.0f, cy, 13.0f, 0.3f));
    g.setColour (p.accentText);
    g.fillEllipse (30.0f - 3.0f, cy - 3.0f, 6.0f, 6.0f);
    g.setFont (uiFont (24.0f, true));
    g.setColour (p.title);
    g.drawText ("HANAMI", juce::Rectangle<float> (52.0f, 0.0f, 150.0f, hh), juce::Justification::centredLeft);
    g.setFont (uiFont (12.5f));
    g.setColour (p.textDim);
    g.drawText ("compressor", juce::Rectangle<float> (160.0f, 2.0f, 120.0f, hh), juce::Justification::centredLeft);
}

void HanamiAudioProcessorEditor::resized()
{
    proc.uiWidth = getWidth();
    proc.uiHeight = getHeight();

    auto r = getLocalBounds();
    headerArea = r.removeFromTop (54);
    gearButton.setBounds (headerArea.getRight() - 46, 13, 30, 28);

    r.reduce (16, 12);
    auto top = r.removeFromTop (juce::roundToInt ((float) r.getHeight() * 0.52f));
    meters.setBounds (top.removeFromRight (juce::jlimit (150, 220, r.getWidth() / 5)));
    top.removeFromRight (12);
    graph.setBounds (top);
    r.removeFromTop (14);

    auto bottom = r;
    harmonics.setBounds (bottom.removeFromRight (juce::jlimit (210, 300, bottom.getWidth() / 4)));
    bottom.removeFromRight (16);
    auto ratioCol = bottom.removeFromRight (164);
    bottom.removeFromRight (12);

    const int kw = bottom.getWidth() / 4;
    for (auto* k : { &threshKnob, &attackKnob, &releaseKnob, &gainKnob })
        k->setBounds (bottom.removeFromLeft (kw));

    ratioLabel.setBounds (ratioCol.removeFromTop (22));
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
    autoGainValue.setBounds (ratioCol.removeFromTop (22));
}
