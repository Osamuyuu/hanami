#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cstring>

using namespace hanami;

namespace
{
    constexpr int kAgBlock = 256;
    constexpr double kAgTauS = 2.0;
    constexpr double kAgGateLufs = -60.0;
    constexpr double kAgMaxDb = 24.0;
    constexpr double kPi = 3.14159265358979323846;

    // A sample far beyond anything a mix holds (+30 dBFS) is cut to this before the compressor and the loudness
    // measurement: the harmonic shaper's peak follower would otherwise carry it for seconds. The dry path
    // (Bypass, the dry side of Mix) is not limited.
    constexpr float kWetLimit = 32.0f;
    constexpr int kMaxUndoSteps = 100;
    constexpr juce::uint32 kSameGestureMs = 400;   // mouse-wheel notches on one control this close together are one undo step

    // Inf and NaN (written out by bit pattern so no compiler option can optimise the test away)
    inline bool isFiniteSample (float v) noexcept
    {
        juce::uint32 u;
        std::memcpy (&u, &v, sizeof (u));
        return (u & 0x7f800000u) != 0x7f800000u;
    }

    void storeMax (std::atomic<float>& slot, float v) noexcept
    {
        float cur = slot.load();
        while (v > cur && ! slot.compare_exchange_weak (cur, v)) {}
    }
}

HanamiAudioProcessor::HanamiAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "HANAMI", createParameterLayout())
{
    rawThresh  = apvts.getRawParameterValue (pid::thresh);
    rawRatio   = apvts.getRawParameterValue (pid::ratio);
    rawAttack  = apvts.getRawParameterValue (pid::attack);
    rawRelease = apvts.getRawParameterValue (pid::release);
    rawGain    = apvts.getRawParameterValue (pid::gain);
    rawAuto    = apvts.getRawParameterValue (pid::autogain);
    rawBypass  = apvts.getRawParameterValue (pid::bypass);
    rawKnee    = apvts.getRawParameterValue (pid::knee);
    rawMix     = apvts.getRawParameterValue (pid::mix);
    rawHarm    = apvts.getRawParameterValue (pid::harm);
    rawListen  = apvts.getRawParameterValue (pid::listen);

    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID != pid::bypass && rp->paramID != pid::listen)
            {
                compareParams.push_back (rp);
                rp->addListener (this);
            }
}

HanamiAudioProcessor::~HanamiAudioProcessor()
{
    for (auto* rp : compareParams)
        rp->removeListener (this);
}

bool HanamiAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void HanamiAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    numCh = juce::jlimit (1, 2, getTotalNumOutputChannels());
    maxBlock = juce::jmax (64, samplesPerBlock);

    oversampling = std::make_unique<juce::dsp::Oversampling<float>> (
        (size_t) numCh, (size_t) kOversamplingFactorLog2,
        juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, false);
    oversampling->initProcessing ((size_t) maxBlock);
    {
        const int factor = 1 << kOversamplingFactorLog2;
        const double filters = (double) oversampling->getLatencyInSamples();          // e.g. 60.75
        osDelayLen = juce::roundToInt ((std::ceil (filters - 1.0e-6) - filters) * factor);   // 0..factor-1
        latency = juce::roundToInt (filters + (double) osDelayLen / factor);
        osDelay.setSize (numCh, juce::jmax (1, osDelayLen));
        osDelay.clear();
        osDelayPos = 0;
    }
    setLatencySamples (latency);

    comp.prepare (sampleRate * (double) (1 << kOversamplingFactorLog2), numCh);

    dryRing.setSize (numCh, juce::jmax (1, latency));
    dryNow.setSize (numCh, maxBlock);

    sGain.reset (sampleRate, 0.02);
    sBypass.reset (sampleRate, 0.02);
    sAuto.reset (sampleRate, 0.05);
    sMix.reset (sampleRate, 0.02);
    sDelta.reset (sampleRate, 0.02);
    sSolo.reset (sampleRate, 0.02);

    // K-weighting: RBJ high shelf +4 dB @ 1.5 kHz (Q 0.7071) and high pass 38 Hz (Q 0.5)
    Biquad shelf, hp;
    {
        const double A = std::pow (10.0, 4.0 / 40.0), w0 = 2.0 * kPi * 1500.0 / sampleRate;
        const double alpha = std::sin (w0) / (2.0 * (1.0 / std::sqrt (2.0))), cw = std::cos (w0), sA = std::sqrt (A);
        const double a0 = (A + 1) - (A - 1) * cw + 2 * sA * alpha;
        shelf.b0 = A * ((A + 1) + (A - 1) * cw + 2 * sA * alpha) / a0;
        shelf.b1 = -2 * A * ((A - 1) + (A + 1) * cw) / a0;
        shelf.b2 = A * ((A + 1) + (A - 1) * cw - 2 * sA * alpha) / a0;
        shelf.a1 = 2 * ((A - 1) - (A + 1) * cw) / a0;
        shelf.a2 = ((A + 1) - (A - 1) * cw - 2 * sA * alpha) / a0;
    }
    {
        const double w0 = 2.0 * kPi * 38.0 / sampleRate, alpha = std::sin (w0) / (2.0 * 0.5), cw = std::cos (w0);
        const double a0 = 1 + alpha;
        hp.b0 = (1 + cw) / 2 / a0;
        hp.b1 = -(1 + cw) / a0;
        hp.b2 = (1 + cw) / 2 / a0;
        hp.a1 = -2 * cw / a0;
        hp.a2 = (1 - alpha) / a0;
    }
    for (int c = 0; c < 2; ++c)
    {
        shelfD[c] = shelfW[c] = shelf;
        hpD[c] = hpW[c] = hp;
    }
    agA = 1.0 - std::exp (-(double) kAgBlock / (sampleRate * kAgTauS));
    // half a second more than the longest block the host said it would send (see reset())
    stoppedAfterMs = 500 + (juce::uint32) std::ceil (1000.0 * maxBlock / sampleRate);
    resetState();
}

// Everything that remembers earlier audio starts again from silence and from the current settings.
// Hosts call this between two renders (VST3 setProcessing (false), Audio Unit Reset) without prepareToPlay().
void HanamiAudioProcessor::reset()
{
    // JUCE's Audio Unit wrapper also calls reset() when the host switches Bypass on through the Audio Unit's
    // bypass property, whether or not audio is running at that moment. While it runs, clearing the delayed input
    // and jumping the bypass fade would replace the 20 ms cross-fade with a gap of one latency (silence) and an
    // instant switch. So with Bypass on, the fade towards it not finished and audio processed since the last
    // reset, the reset is left to the next block, which tells the two cases apart: if it comes less than
    // stoppedAfterMs after the last block, the audio has carried on and nothing is cleared; if it comes later,
    // the audio had stopped and everything is cleared before that block is processed.
    if (rawBypass->load() > 0.5f && ! bypassSettled.load() && audioSeen.load())
    {
        resetPending.store (true);
        return;
    }
    resetState();
}

void HanamiAudioProcessor::resetState()
{
    if (oversampling == nullptr)
        return;

    oversampling->reset();
    osDelay.clear();
    osDelayPos = 0;
    dryRing.clear();
    dryNow.clear();
    dryPos = 0;

    const int listen = juce::roundToInt (rawListen->load());
    comp.setParams (rawThresh->load(), ratioForIndex (juce::roundToInt (rawRatio->load())), rawKnee->load(),
                    rawAttack->load(), rawRelease->load());
    comp.setHarmonicAmount (rawHarm->load() / 100.0f);
    comp.setHarmonicsOnly (listen == (int) Listen::harmonics);
    comp.reset();

    sGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (rawGain->load()));
    sBypass.setCurrentAndTargetValue (rawBypass->load() > 0.5f ? 1.0f : 0.0f);
    sAuto.setCurrentAndTargetValue (rawAuto->load() > 0.5f ? 1.0f : 0.0f);
    sMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 100.0f, rawMix->load()) / 100.0f);
    sDelta.setCurrentAndTargetValue (listen == (int) Listen::delta ? 1.0f : 0.0f);
    sSolo.setCurrentAndTargetValue (listen == (int) Listen::harmonics ? 1.0f : 0.0f);
    agHold = 0;
    resetAutoGain();
    bypassSettled.store (rawBypass->load() > 0.5f);
    audioSeen.store (false);
    resetPending.store (false);
}

void HanamiAudioProcessor::resetAutoGain() noexcept
{
    for (int c = 0; c < 2; ++c)
    {
        shelfD[c].reset();
        hpD[c].reset();
        shelfW[c].reset();
        hpW[c].reset();
    }
    accD = accW = pD = pW = 0.0;
    agGain = 1.0;
    agStep = agTgtDb = 0.0;
    agCount = 0;
    agValid = false;
    autoGainDb.store (0.0f);
}

void HanamiAudioProcessor::updateAutoGain() noexcept
{
    const double msD = accD / kAgBlock, msW = accW / kAgBlock;
    accD = accW = 0.0;
    agCount = 0;
    if (-0.691 + 10.0 * std::log10 (msD + 1e-30) > kAgGateLufs)   // ignore silence / room tone
    {
        pD += agA * (msD - pD);
        pW += agA * (msW - pW);
        agValid = true;
    }
    if (agValid && pW > 0.0)
        agTgtDb = juce::jlimit (0.0, kAgMaxDb, 10.0 * std::log10 (pD / pW));
    agStep = (std::pow (10.0, agTgtDb / 20.0) - agGain) / kAgBlock;
    autoGainDb.store ((float) (20.0 * std::log10 (agGain)));
}

void HanamiAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);
    const int nCh = juce::jmin (numCh, buffer.getNumChannels());
    if (n <= 0 || nCh <= 0 || oversampling == nullptr)
        return;

    // a reset() that waited for this block (see reset()): it is carried out if the audio had stopped in between
    if (resetPending.exchange (false) && nowMs() - lastBlockMs.load() >= stoppedAfterMs)
        resetState();

    // Inf / NaN in the input (a broken plug-in upstream) would stay in the filters and followers for good
    // and come out as NaN even with Bypass on: such a sample is treated as silence
    for (int c = 0; c < nCh; ++c)
    {
        float* x = buffer.getWritePointer (c);
        for (int i = 0; i < n; ++i)
            if (! isFiniteSample (x[i]))
                x[i] = 0.0f;
    }

    const int listen = juce::roundToInt (rawListen->load());
    comp.setParams (rawThresh->load(), ratioForIndex (juce::roundToInt (rawRatio->load())), rawKnee->load(),
                    rawAttack->load(), rawRelease->load());
    comp.setHarmonicAmount (rawHarm->load() / 100.0f);
    comp.setHarmonicsOnly (listen == (int) Listen::harmonics);
    sDelta.setTargetValue (listen == (int) Listen::delta ? 1.0f : 0.0f);
    sSolo.setTargetValue (listen == (int) Listen::harmonics ? 1.0f : 0.0f);
    sMix.setTargetValue (juce::jlimit (0.0f, 100.0f, rawMix->load()) / 100.0f);
    sGain.setTargetValue (juce::Decibels::decibelsToGain (rawGain->load()));
    sBypass.setTargetValue (rawBypass->load() > 0.5f ? 1.0f : 0.0f);
    sAuto.setTargetValue (rawAuto->load() > 0.5f ? 1.0f : 0.0f);

    for (int c = 0; c < nCh; ++c)
        storeMax (inPeak[c], buffer.getMagnitude (c, 0, n));

    for (int start = 0; start < n; start += maxBlock)
        processChunk (buffer, start, juce::jmin (maxBlock, n - start), nCh);

    for (int c = 0; c < nCh; ++c)
        storeMax (outPeak[c], buffer.getMagnitude (c, 0, n));
    bypassSettled.store (! sBypass.isSmoothing() && sBypass.getCurrentValue() >= 1.0f);
    lastBlockMs.store (nowMs());
    audioSeen.store (true);
    blockCount.fetch_add (1);
}

void HanamiAudioProcessor::processChunk (juce::AudioBuffer<float>& buffer, int start, int n, int nCh) noexcept
{
    // 1) the dry input, delayed by the oversampling latency (bypass, the dry part of Mix, the auto-gain reference)
    const int ringLen = dryRing.getNumSamples();
    for (int c = 0; c < nCh; ++c)
    {
        const float* x = buffer.getReadPointer (c, start);
        float* ring = dryRing.getWritePointer (c);
        float* d = dryNow.getWritePointer (c);
        int pos = dryPos;
        for (int i = 0; i < n; ++i)
        {
            if (latency > 0)
            {
                d[i] = ring[pos];
                ring[pos] = x[i];
                if (++pos == ringLen)
                    pos = 0;
            }
            else
            {
                d[i] = x[i];
            }
        }
    }
    if (latency > 0)
        dryPos = (dryPos + n) % ringLen;

    // 2) compressor + harmonics at 4x the sample rate, in place
    for (int c = 0; c < nCh; ++c)
        juce::FloatVectorOperations::clip (buffer.getWritePointer (c, start), buffer.getReadPointer (c, start), -kWetLimit, kWetLimit, n);
    juce::dsp::AudioBlock<float> block (buffer.getArrayOfWritePointers(), (size_t) nCh, (size_t) start, (size_t) n);
    auto up = oversampling->processSamplesUp (juce::dsp::AudioBlock<const float> (block));
    float* chans[kMaxChannels] = { up.getChannelPointer (0), nCh > 1 ? up.getChannelPointer (1) : nullptr };
    const int nUp = (int) up.getNumSamples();
    storeMax (grPeak, comp.process (chans, nCh, nUp));
    if (osDelayLen > 0)
    {
        int pos = osDelayPos;
        for (int c = 0; c < nCh; ++c)
        {
            float* s = chans[c];
            float* ring = osDelay.getWritePointer (c);
            pos = osDelayPos;
            for (int i = 0; i < nUp; ++i)
            {
                const float v = ring[pos];
                ring[pos] = s[i];
                s[i] = v;
                if (++pos == osDelayLen)
                    pos = 0;
            }
        }
        osDelayPos = pos;
    }
    oversampling->processSamplesDown (block);

    // 3) auto gain on the compressed signal, dry/wet mix, output gain, Listen, bypass (the dry path is latency-compensated)
    for (int i = 0; i < n; ++i)
    {
        const float gain = sGain.getNextValue();
        const float byp = sBypass.getNextValue();
        const float autoBlend = sAuto.getNextValue();
        const float mix = sMix.getNextValue();
        const float delta = sDelta.getNextValue();   // Listen Delta: 1 = the dry signal taken out of the output
        const float solo = sSolo.getNextValue();     // Listen Harmonics: 1 = harmonics only (the compressor leaves out the rest)

        // While only the harmonics are heard the wet signal is far quieter than the input: the loudness match
        // waits (and for the latency after it) instead of running up to its limit.
        if (solo > 0.0f)
            agHold = latency + 16;
        const bool measure = agHold == 0;
        if (! measure)
            --agHold;

        for (int c = 0; c < nCh; ++c)
        {
            const double d = juce::jlimit ((double) -kWetLimit, (double) kWetLimit, (double) dryNow.getSample (c, i));
            const double w = buffer.getSample (c, start + i);
            const double kd = hpD[c].process (shelfD[c].process (d));
            const double kw = hpW[c].process (shelfW[c].process (w));
            if (measure)
            {
                accD += kd * kd;
                accW += kw * kw;
            }
        }
        const float agNow = (float) agGain;
        if (measure)
        {
            agGain += agStep;
            if (++agCount == kAgBlock)
                updateAutoGain();
        }
        const float ag = 1.0f + (agNow - 1.0f) * autoBlend;
        const float dryMix = solo > 0.0f ? (1.0f - mix) * (1.0f - solo) : 1.0f - mix;

        for (int c = 0; c < nCh; ++c)
        {
            float* out = buffer.getWritePointer (c, start);
            const float d = dryNow.getSample (c, i);
            float o = (d * dryMix + out[i] * ag * mix) * gain;
            if (delta > 0.0f)
                o -= delta * d * gain;   // what the plug-in changed: output minus the (level-matched) input
            o += (d - o) * byp;          // last, so Bypass is the input whatever Listen says
            out[i] = o;
        }
    }
}

juce::AudioProcessorParameter* HanamiAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter (pid::bypass);
}

juce::AudioProcessorEditor* HanamiAudioProcessor::createEditor()
{
    return new HanamiAudioProcessorEditor (*this);
}

//==============================================================================
bool HanamiAudioProcessor::Settings::sameAs (const Settings& o) const noexcept
{
    if (slot != o.slot || values.size() != o.values.size())
        return false;
    for (size_t i = 0; i < values.size(); ++i)
        if (std::abs (values[i] - o.values[i]) > 1.0e-6f)
            return false;
    return true;
}

HanamiAudioProcessor::Settings HanamiAudioProcessor::captureSettings() const
{
    Settings s;
    s.values.reserve (compareParams.size());
    for (auto* rp : compareParams)
        s.values.push_back (rp->getValue());
    const juce::ScopedLock sl (compareLock);
    s.slot = activeSlot;
    return s;
}

// Not called with compareLock held: setting a parameter calls into the host.
void HanamiAudioProcessor::applySettings (const Settings& s)
{
    const auto current = captureSettings();
    {
        const juce::ScopedLock sl (compareLock);
        if (s.slot != activeSlot)
        {
            slotValues[activeSlot] = current.values;   // leaving a slot (undoing an A / B switch) keeps what it held
            activeSlot = s.slot;
        }
    }
    applying = true;
    for (size_t i = 0; i < compareParams.size() && i < s.values.size(); ++i)
        if (std::abs (compareParams[i]->getValue() - s.values[i]) > 1.0e-7f)
        {
            compareParams[i]->beginChangeGesture();
            compareParams[i]->setValueNotifyingHost (s.values[i]);
            compareParams[i]->endChangeGesture();
        }
    applying = false;
}

void HanamiAudioProcessor::parameterGestureChanged (int parameterIndex, bool starting)
{
    // gestures come from this plug-in's own controls; automation played by the host has none
    if (applying || ! juce::MessageManager::existsAndIsCurrentThread())
        return;
    const auto now = nowMs();
    if (starting)
    {
        const bool sameMove = parameterIndex == lastGestureIndex && now - lastGestureEndMs < kSameGestureMs;
        if (! sameMove || undoStack.empty())
            markUndoStep();
    }
    else
    {
        lastGestureIndex = parameterIndex;
        lastGestureEndMs = now;
    }
}

juce::uint32 HanamiAudioProcessor::nowMs() const noexcept
{
    return testClock != nullptr ? testClock() : juce::Time::getMillisecondCounter();
}

void HanamiAudioProcessor::markUndoStep()
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    if (undoStack.empty() || ! undoStack.back().sameAs (cur))
        undoStack.push_back (cur);
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
}

void HanamiAudioProcessor::clearHistory()
{
    const juce::ScopedLock sl (compareLock);
    undoStack.clear();
    redoStack.clear();
    lastApplied = {};
}

bool HanamiAudioProcessor::canUndo() const
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    for (const auto& s : undoStack)
        if (! s.sameAs (cur))
            return true;
    return false;
}

bool HanamiAudioProcessor::canRedo() const
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    return ! redoStack.empty() && cur.sameAs (lastApplied);
}

void HanamiAudioProcessor::undo()
{
    const auto cur = captureSettings();
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        while (! undoStack.empty() && undoStack.back().sameAs (cur))
            undoStack.pop_back();
        if (undoStack.empty())
            return;
        target = undoStack.back();
        if (! redoStack.empty() && ! cur.sameAs (lastApplied))
            redoStack.clear();   // something was changed since the last Undo: the old Redo steps no longer follow
        redoStack.push_back (cur);
    }
    applySettings (target);
    const auto now = captureSettings();
    const juce::ScopedLock sl (compareLock);
    lastApplied = now;
}

void HanamiAudioProcessor::redo()
{
    const auto cur = captureSettings();
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        if (redoStack.empty())
            return;
        if (! cur.sameAs (lastApplied))
        {
            redoStack.clear();
            return;
        }
        target = redoStack.back();
        redoStack.pop_back();
        if (undoStack.empty() || ! undoStack.back().sameAs (cur))
            undoStack.push_back (cur);
    }
    applySettings (target);
    const auto now = captureSettings();
    const juce::ScopedLock sl (compareLock);
    lastApplied = now;
}

int HanamiAudioProcessor::getActiveSlot() const
{
    const juce::ScopedLock sl (compareLock);
    return activeSlot;
}

int HanamiAudioProcessor::getHistorySizeForTesting() const
{
    const juce::ScopedLock sl (compareLock);
    return (int) (undoStack.size() + redoStack.size());
}

void HanamiAudioProcessor::setActiveSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == getActiveSlot())
        return;
    markUndoStep();
    const auto cur = captureSettings();
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        slotValues[activeSlot] = cur.values;
        if (slotValues[slot].empty())
            slotValues[slot] = cur.values;
        target.values = slotValues[slot];
        target.slot = slot;
        activeSlot = slot;
    }
    applySettings (target);
}

void HanamiAudioProcessor::copyActiveSlotToOther()
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    slotValues[activeSlot] = cur.values;
    slotValues[1 - activeSlot] = cur.values;
}

//==============================================================================
void HanamiAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement root ("HanamiState");
    root.setAttribute ("version", 1);
    root.setAttribute ("uiW", uiWidth);
    root.setAttribute ("uiH", uiHeight);

    auto state = apvts.copyState();
    auto listen = state.getChildWithProperty ("id", pid::listen);
    if (listen.isValid())
        listen.setProperty ("value", 0.0f, nullptr);   // Listen is for checking by ear, never part of a saved setting
    if (auto xml = state.createXml())
        root.addChildElement (xml.release());

    // the A / B slots. Hanami 1.1 reads only the element above and skips this one.
    const auto cur = captureSettings();
    auto* compare = root.createNewChildElement ("Compare");
    const juce::ScopedLock sl (compareLock);
    compare->setAttribute ("active", activeSlot);
    for (int k = 0; k < 2; ++k)
    {
        const auto& v = k == activeSlot ? cur.values : slotValues[k];
        if (v.size() != compareParams.size())
            continue;
        auto* slot = compare->createNewChildElement ("Slot");
        slot->setAttribute ("index", k);
        for (size_t i = 0; i < compareParams.size(); ++i)
            slot->setAttribute (compareParams[i]->paramID, (double) compareParams[i]->convertFrom0to1 (v[i]));
    }
    copyXmlToBinary (root, destData);
}

void HanamiAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName ("HanamiState"))
        return;
    if (auto* st = xml->getChildByName (apvts.state.getType()))
    {
        // a state saved before a parameter existed (Knee and Mix came in 1.1) sets it to its default;
        // JUCE would otherwise leave whatever value the instance had before
        auto tree = juce::ValueTree::fromXml (*st);
        auto listen = tree.getChildWithProperty ("id", pid::listen);
        if (listen.isValid())
            listen.setProperty ("value", 0.0f, nullptr);   // always opens with Listen Off
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (! tree.getChildWithProperty ("id", rp->paramID).isValid())
                {
                    juce::ValueTree v ("PARAM");
                    v.setProperty ("id", rp->paramID, nullptr);
                    v.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
                    tree.appendChild (v, nullptr);
                }
        apvts.replaceState (tree);
    }

    clearHistory();
    {
        const juce::ScopedLock sl (compareLock);
        slotValues[0].clear();
        slotValues[1].clear();
        activeSlot = 0;
        if (auto* compare = xml->getChildByName ("Compare"))
        {
            activeSlot = juce::jlimit (0, 1, compare->getIntAttribute ("active", 0));
            for (auto* slot : compare->getChildWithTagNameIterator ("Slot"))
            {
                const int k = slot->getIntAttribute ("index", -1);
                if (k < 0 || k > 1)
                    continue;
                auto& v = slotValues[k];
                v.clear();
                for (auto* rp : compareParams)   // a slot saved before a parameter existed gets its default
                    v.push_back (slot->hasAttribute (rp->paramID)
                                     ? rp->convertTo0to1 ((float) slot->getDoubleAttribute (rp->paramID))
                                     : rp->getDefaultValue());
            }
        }
    }

    // The window size is taken from the state only while no window is open. With the editor open (a host
    // preset loaded into a running instance) the window stays as it is, and that is what gets saved next.
    if (getActiveEditor() == nullptr)
    {
        uiWidth = xml->getIntAttribute ("uiW", uiWidth);
        uiHeight = xml->getIntAttribute ("uiH", uiHeight);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new HanamiAudioProcessor();
}
