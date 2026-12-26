#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cstring>

using namespace hanami;

namespace
{
    constexpr int kAgBlock = 256;
    constexpr double kAgTauS = 2.0;
    constexpr double kAgGateLufs = -60.0;
    constexpr double kAgMaxDb = (double) HanamiAudioProcessor::kAutoGainMaxDb;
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

    // A knob's value for the audio. A value that is not a number (a host that sends NaN; a state never loads one)
    // is read as the knob's default: Mix as NaN would turn every output sample into NaN, also with Bypass on.
    inline float numberOr (const std::atomic<float>* raw, float def) noexcept
    {
        const float v = raw->load();
        return isFiniteSample (v) ? v : def;
    }

    bool sameValues (const std::vector<float>& a, const std::vector<float>& b) noexcept
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::abs (a[i] - b[i]) > 1.0e-6f)
                return false;
        return true;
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

    auto defaultOf = [this] (const juce::String& id)
    {
        auto* rp = apvts.getParameter (id);
        return rp->convertFrom0to1 (rp->getDefaultValue());
    };
    defThresh  = defaultOf (pid::thresh);
    defKnee    = defaultOf (pid::knee);
    defAttack  = defaultOf (pid::attack);
    defRelease = defaultOf (pid::release);
    defHarm    = defaultOf (pid::harm);
    defMix     = defaultOf (pid::mix);
    defGain    = defaultOf (pid::gain);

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
    wholeNow.setSize (numCh, maxBlock);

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
    comp.setParams (numberOr (rawThresh, defThresh), ratioForIndex (juce::roundToInt (rawRatio->load())), numberOr (rawKnee, defKnee),
                    numberOr (rawAttack, defAttack), numberOr (rawRelease, defRelease));
    comp.setHarmonicAmount (numberOr (rawHarm, defHarm) / 100.0f);
    comp.setHarmonicsOnly (listen == (int) Listen::harmonics);
    comp.reset();

    sGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (numberOr (rawGain, defGain)));
    sBypass.setCurrentAndTargetValue (rawBypass->load() > 0.5f ? 1.0f : 0.0f);
    sAuto.setCurrentAndTargetValue (rawAuto->load() > 0.5f ? 1.0f : 0.0f);
    sMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 100.0f, numberOr (rawMix, defMix)) / 100.0f);
    sDelta.setCurrentAndTargetValue (listen == (int) Listen::delta ? 1.0f : 0.0f);
    sSolo.setCurrentAndTargetValue (listen == (int) Listen::harmonics ? 1.0f : 0.0f);
    agWhole = 0;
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
    autoGainAtMax.store (false);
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
    {
        const double wanted = 10.0 * std::log10 (pD / pW);
        agTgtDb = juce::jlimit (0.0, kAgMaxDb, wanted);
        autoGainAtMax.store (wanted > kAgMaxDb);
    }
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
    comp.setParams (numberOr (rawThresh, defThresh), ratioForIndex (juce::roundToInt (rawRatio->load())), numberOr (rawKnee, defKnee),
                    numberOr (rawAttack, defAttack), numberOr (rawRelease, defRelease));
    comp.setHarmonicAmount (numberOr (rawHarm, defHarm) / 100.0f);
    comp.setHarmonicsOnly (listen == (int) Listen::harmonics);
    sDelta.setTargetValue (listen == (int) Listen::delta ? 1.0f : 0.0f);
    sSolo.setTargetValue (listen == (int) Listen::harmonics ? 1.0f : 0.0f);
    sMix.setTargetValue (juce::jlimit (0.0f, 100.0f, numberOr (rawMix, defMix)) / 100.0f);
    sGain.setTargetValue (juce::Decibels::decibelsToGain (numberOr (rawGain, defGain)));
    sBypass.setTargetValue (rawBypass->load() > 0.5f ? 1.0f : 0.0f);
    sAuto.setTargetValue (rawAuto->load() > 0.5f ? 1.0f : 0.0f);

    float inMag[kMaxChannels] {};
    for (int c = 0; c < nCh; ++c)
        inMag[c] = buffer.getMagnitude (c, 0, n);   // before the audio is processed in place

    float gr = 0.0f;
    for (int start = 0; start < n; start += maxBlock)
        gr = juce::jmax (gr, processChunk (buffer, start, juce::jmin (maxBlock, n - start), nCh));

    float outMag[kMaxChannels] {};
    for (int c = 0; c < nCh; ++c)
        outMag[c] = buffer.getMagnitude (c, 0, n);

    // The editor empties the three peaks whenever blockCount has moved. They are stored together, right before it
    // moves. (Stored as the block went along, the input peak first, a display update in the middle of the last
    // block of a burst took that block's input peak away; the update that followed the end of the block then
    // found none, and the graph's input level sat on the floor until the next burst.)
    for (int c = 0; c < nCh; ++c)
    {
        storeMax (inPeak[c], inMag[c]);
        storeMax (outPeak[c], outMag[c]);
    }
    storeMax (grPeak, gr);
    bypassSettled.store (! sBypass.isSmoothing() && sBypass.getCurrentValue() >= 1.0f);
    lastBlockMs.store (nowMs());
    audioSeen.store (true);
    blockCount.fetch_add (1);
}

// Returns the largest gain reduction (dB) reached in the chunk.
float HanamiAudioProcessor::processChunk (juce::AudioBuffer<float>& buffer, int start, int n, int nCh) noexcept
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
    const bool soloed = agWhole > 0 || sSolo.isSmoothing() || sSolo.getTargetValue() > 0.0f;
    const float gr = comp.process (chans, nCh, nUp, soloed ? wholeNow.getArrayOfWritePointers() : nullptr);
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

        // While only the harmonics are heard (and for the latency after it) the wet signal here is far quieter than
        // the compressed one: the loudness match goes on with the whole signal the compressor hands over beside it.
        // (Until 1.2.1 it stood still: at 0 dB if Listen was on when the audio started, at the old amount if a control
        // was moved meanwhile.)
        if (solo > 0.0f)
            agWhole = latency + 16;
        const bool fromWhole = agWhole > 0;
        if (fromWhole)
            --agWhole;

        for (int c = 0; c < nCh; ++c)
        {
            const double d = juce::jlimit ((double) -kWetLimit, (double) kWetLimit, (double) dryNow.getSample (c, i));
            const double w = fromWhole ? wholeNow.getSample (c, i) : buffer.getSample (c, start + i);
            const double kd = hpD[c].process (shelfD[c].process (d));
            const double kw = hpW[c].process (shelfW[c].process (w));
            accD += kd * kd;
            accW += kw * kw;
        }
        const float agNow = (float) agGain;
        agGain += agStep;
        if (++agCount == kAgBlock)
            updateAutoGain();
        const float ag = 1.0f + (agNow - 1.0f) * autoBlend;
        const float dryMix = solo > 0.0f ? (1.0f - mix) * (1.0f - solo) : 1.0f - mix;

        for (int c = 0; c < nCh; ++c)
        {
            float* out = buffer.getWritePointer (c, start);
            const float d = dryNow.getSample (c, i);
            float o = (d * dryMix + out[i] * ag * mix) * gain;
            if (delta > 0.0f)
                o -= delta * d * gain;   // what the plug-in changed: output minus the (level-matched) input
            // last, so Bypass is the input whatever Listen says; when the fade is over, bit for bit (o + (d - o) is not)
            o = byp >= 1.0f ? d : o + (d - o) * byp;
            out[i] = o;
        }
    }
    return gr;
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
    return slot == o.slot && sameValues (values, o.values);
}

bool HanamiAudioProcessor::Settings::nothingToDo (const Settings& now) const noexcept
{
    if (param == kCopyStep)
        return slot == now.slot && sameValues (other, now.other);
    if (param < 0)
        return sameAs (now);
    const auto i = (size_t) param;
    return slot == now.slot && i < values.size() && i < now.values.size() && std::abs (values[i] - now.values[i]) <= 1.0e-6f;
}

HanamiAudioProcessor::Settings HanamiAudioProcessor::captureSettings() const
{
    Settings s;
    s.values.reserve (compareParams.size());
    for (auto* rp : compareParams)
        s.values.push_back (rp->getValue());
    const juce::ScopedLock sl (compareLock);
    s.slot = activeSlot;
    s.other = slotValues[1 - activeSlot];
    return s;
}

// Sets the one control the step is about, or all of them and the slot (A / B switch), or what the other slot holds (copy).
// Not called with compareLock held: setting a parameter calls into the host.
void HanamiAudioProcessor::applySettings (const Settings& s)
{
    if (s.param == kCopyStep)
    {
        const juce::ScopedLock sl (compareLock);
        slotValues[1 - s.slot] = s.other;
        return;
    }
    if (s.param < 0)
    {
        const auto current = captureSettings();
        const juce::ScopedLock sl (compareLock);
        if (s.slot != activeSlot)
        {
            slotValues[activeSlot] = current.values;   // leaving a slot (undoing an A / B switch) keeps what it held
            activeSlot = s.slot;
        }
    }
    applying = true;
    for (size_t i = 0; i < compareParams.size() && i < s.values.size(); ++i)
        if ((s.param < 0 || i == (size_t) s.param) && std::abs (compareParams[i]->getValue() - s.values[i]) > 1.0e-7f)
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
    int param = -1;
    for (size_t i = 0; i < compareParams.size(); ++i)
        if (compareParams[i]->getParameterIndex() == parameterIndex)
            param = (int) i;
    if (param < 0)
        return;
    const auto now = nowMs();
    const float value = compareParams[(size_t) param]->getValue();
    if (starting)
    {
        gestureStartValue = value;
        bool sameMove = param == lastGestureParam && now - lastGestureEndMs < kSameGestureMs;
        {
            const juce::ScopedLock sl (compareLock);
            sameMove = sameMove && ! undoStack.empty() && undoStack.back().param == param;
        }
        if (! sameMove)
            markUndoStep (param);
    }
    else
    {
        lastGestureParam = param;
        lastGestureEndMs = now;
        const auto cur = captureSettings();
        const juce::ScopedLock sl (compareLock);
        if (std::abs (value - gestureStartValue) > 1.0e-6f)
            redoStack.clear();   // the Redo steps no longer follow (a click that changes nothing leaves them)
        // A move that ends where it began is no step. (Left in the history, it would come to life as soon as the
        // host moved the control: Undo would light up and take the host's move back.)
        if (! undoStack.empty() && undoStack.back().param == param && undoStack.back().nothingToDo (cur))
        {
            undoStack.pop_back();
            lastGestureParam = -1;
        }
    }
}

juce::uint32 HanamiAudioProcessor::nowMs() const noexcept
{
    return testClock != nullptr ? testClock() : juce::Time::getMillisecondCounter();
}

// The settings as they are now, before the control param is moved (-1 = before an A / B switch, kCopyStep = before a copy).
void HanamiAudioProcessor::markUndoStep (int param)
{
    auto cur = captureSettings();
    cur.param = param;
    const juce::ScopedLock sl (compareLock);
    // (a copy leaves the active slot as it was, that does not make it a step that led nowhere)
    if (param != kCopyStep && ! undoStack.empty() && undoStack.back().param != kCopyStep && undoStack.back().sameAs (cur))
        undoStack.back().param = param;   // the step before led back to where it began: this one takes its place
    else
        undoStack.push_back (cur);
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
}

void HanamiAudioProcessor::clearHistory()
{
    const juce::ScopedLock sl (compareLock);
    undoStack.clear();
    redoStack.clear();
    lastGestureParam = -1;
}

bool HanamiAudioProcessor::canUndo() const
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    for (const auto& s : undoStack)
        if (! s.nothingToDo (cur))
            return true;
    return false;
}

bool HanamiAudioProcessor::canRedo() const
{
    const auto cur = captureSettings();
    const juce::ScopedLock sl (compareLock);
    for (const auto& s : redoStack)
        if (! s.nothingToDo (cur))
            return true;
    return false;
}

void HanamiAudioProcessor::undo()
{
    auto cur = captureSettings();
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        while (! undoStack.empty() && undoStack.back().nothingToDo (cur))
            undoStack.pop_back();
        if (undoStack.empty())
            return;
        target = undoStack.back();
        undoStack.pop_back();
        cur.param = target.param;
        redoStack.push_back (cur);
        lastGestureParam = -1;   // the next move of the same control is a step of its own, however soon it comes
    }
    applySettings (target);
    if (target.slot != cur.slot || target.param == kCopyStep)
        slotStateChanged();
}

void HanamiAudioProcessor::redo()
{
    const auto cur = captureSettings();
    int slotBefore = 0;
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        // (as in undo(): a step the host has carried out meanwhile would only leave an empty step for Undo)
        while (! redoStack.empty() && redoStack.back().nothingToDo (cur))
            redoStack.pop_back();
        if (redoStack.empty())
            return;
        target = redoStack.back();
        redoStack.pop_back();
        slotBefore = activeSlot;
        lastGestureParam = -1;
    }
    markUndoStep (target.param);
    applySettings (target);
    if (target.slot != slotBefore || target.param == kCopyStep)
        slotStateChanged();
}

// The slots are saved with the project but are no parameters: the host learns of a change to them only from here,
// and may otherwise close the project without offering to save it. Not called with compareLock held.
void HanamiAudioProcessor::slotStateChanged()
{
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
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
    markUndoStep (-1);
    const auto cur = captureSettings();
    Settings target;
    {
        const juce::ScopedLock sl (compareLock);
        redoStack.clear();
        lastGestureParam = -1;
        slotValues[activeSlot] = cur.values;
        if (slotValues[slot].empty())
            slotValues[slot] = cur.values;
        target.values = slotValues[slot];
        target.slot = slot;
        activeSlot = slot;
    }
    applySettings (target);
    slotStateChanged();
}

void HanamiAudioProcessor::copyActiveSlotToOther()
{
    const auto cur = captureSettings();
    if (sameValues (cur.values, cur.other))
        return;
    markUndoStep (kCopyStep);
    {
        const juce::ScopedLock sl (compareLock);
        redoStack.clear();
        lastGestureParam = -1;
        slotValues[activeSlot] = cur.values;
        slotValues[1 - activeSlot] = cur.values;
    }
    slotStateChanged();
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
            {
                auto saved = tree.getChildWithProperty ("id", rp->paramID);
                if (! saved.isValid())
                {
                    juce::ValueTree v ("PARAM");
                    v.setProperty ("id", rp->paramID, nullptr);
                    v.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
                    tree.appendChild (v, nullptr);
                }
                else if (! isFiniteSample ((float) saved.getProperty ("value")))
                {
                    // "nan" in a damaged state would become the parameter's value as it is, and be saved again
                    saved.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
                }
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
                for (auto* rp : compareParams)   // a slot saved before a parameter existed gets its default,
                {                                // and so does a value that is not a number
                    const float value = (float) slot->getDoubleAttribute (rp->paramID);
                    v.push_back (slot->hasAttribute (rp->paramID) && isFiniteSample (value)
                                     ? rp->convertTo0to1 (value)
                                     : rp->getDefaultValue());
                }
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
