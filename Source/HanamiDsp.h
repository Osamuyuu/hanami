// Hanami compressor core. Runs at the oversampled rate (see PluginProcessor).
#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace hanami
{

constexpr int kMaxChannels = 2;
constexpr int kOversamplingFactorLog2 = 2;   // 4x: keeps the generated harmonics (up to 5x) from aliasing
constexpr float kDefaultKneeDb = 6.0f;       // knee width around the threshold (parameter, 0 = hard knee)

// Harmonics follow the gain reduction: these amounts (relative to the fundamental) at 12 dB of
// gain reduction, proportional to it, and no further growth beyond 20 dB.
constexpr float kHarmRefGrDb = 12.0f;
constexpr float kHarmMaxGrDb = 20.0f;
constexpr float kH2 = 0.05f, kH3 = 0.03f, kH4 = 0.02f, kH5 = 0.005f;

constexpr double kEnvReleaseS = 0.1;   // peak follower that normalises the harmonic shaper
constexpr double kRampS = 0.02;        // Harmonics amount 0 <-> 100 % and harmonics-only on / off glide over this long
constexpr double kDcHz = 10.0;         // DC blocker on the generated harmonics

/** Output level (dB) of the static curve for an input level (dB): soft knee of kneeDb, 0 = hard knee. */
inline float staticOutputDb (float inDb, float threshDb, float ratio, float kneeDb) noexcept
{
    const float over = inDb - threshDb;
    if (kneeDb < 0.01f)
        return over > 0.0f ? threshDb + over / ratio : inDb;
    if (2.0f * over < -kneeDb)
        return inDb;
    if (2.0f * std::abs (over) <= kneeDb)
    {
        const float t = over + 0.5f * kneeDb;
        return inDb + (1.0f / ratio - 1.0f) * t * t / (2.0f * kneeDb);
    }
    return threshDb + over / ratio;
}

/** Harmonic amount for a gain reduction: 1 at 12 dB, proportional below, 20/12 from 20 dB up. */
inline float harmonicScale (float grDb) noexcept
{
    return juce::jlimit (0.0f, kHarmMaxGrDb, grDb) / kHarmRefGrDb;
}

/** Linked peak detector -> gain computer (knee 0 = hard) -> attack/release in dB -> gain,
    then the harmonic shaper on the compressed signal. */
class Compressor
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;
    void setParams (float threshDb, float ratio, float kneeDb, float attackMs, float releaseMs) noexcept;

    /** Multiplier on the generated harmonics (1 = the amounts above, 0 = none). Glides to the new value. */
    void setHarmonicAmount (float amount) noexcept { amtTarget = juce::jlimit (0.0f, 2.0f, amount); }
    /** Leave out the compressed signal and keep only the generated harmonics (Listen: Harmonics). Glides. */
    void setHarmonicsOnly (bool on) noexcept { soloTarget = on ? 1.0f : 0.0f; }

    /** In place. Returns the largest gain reduction (dB) reached in the block.
        whole, if given, gets the compressed signal with its harmonics at the plain sample rate, also while Listen:
        Harmonics leaves the compressed signal out of the output: the loudness match goes on measuring that. */
    float process (float* const* channels, int numChannels, int numSamples, float* const* whole = nullptr) noexcept;

    float getGainReductionDb() const noexcept { return gr; }

private:
    void updateCoefficients() noexcept;

    double fs = 44100.0;
    int nCh = 1;
    float thresh = -18.0f, ratio = 4.0f, knee = kDefaultKneeDb, attackMs = 10.0f, releaseMs = 100.0f;
    float aA = 0.0f, aR = 0.0f, envRel = 0.0f;
    float gr = 0.0f;
    float amt = 1.0f, amtTarget = 1.0f, solo = 0.0f, soloTarget = 0.0f, rampStep = 0.0f;
    float env[kMaxChannels] {};
    double dcX[kMaxChannels] {}, dcY[kMaxChannels] {}, dcR = 0.0;
};

} // namespace hanami
