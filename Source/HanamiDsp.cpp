#include "HanamiDsp.h"

namespace hanami
{

void Compressor::prepare (double sampleRate, int numChannels)
{
    fs = sampleRate;
    nCh = juce::jlimit (1, kMaxChannels, numChannels);
    envRel = (float) std::exp (-1.0 / (kEnvReleaseS * fs));
    dcR = 1.0 - 2.0 * juce::MathConstants<double>::pi * kDcHz / fs;
    rampStep = (float) (1.0 / (kRampS * fs));
    updateCoefficients();
    reset();
}

void Compressor::reset() noexcept
{
    gr = 0.0f;
    amt = amtTarget;
    solo = soloTarget;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        env[c] = 0.0f;
        dcX[c] = dcY[c] = 0.0;
    }
}

void Compressor::setParams (float t, float r, float k, float att, float rel) noexcept
{
    const bool coef = att != attackMs || rel != releaseMs;
    thresh = t;
    ratio = juce::jmax (1.0f, r);
    knee = juce::jmax (0.0f, k);
    attackMs = att;
    releaseMs = rel;
    if (coef)
        updateCoefficients();
}

void Compressor::updateCoefficients() noexcept
{
    aA = (float) std::exp (-1.0 / (juce::jmax (0.01, (double) attackMs) * 1.0e-3 * fs));
    aR = (float) std::exp (-1.0 / (juce::jmax (0.01, (double) releaseMs) * 1.0e-3 * fs));
}

float Compressor::process (float* const* ch, int numChannels, int numSamples, float* const* whole) noexcept
{
    constexpr float dbToNep = 0.11512925464970229f;   // ln(10) / 20
    const int n = std::min (numChannels, nCh);
    float grMax = 0.0f;

    // Harmonics at 100 % and nothing soloed: exactly the arithmetic of Hanami 1.1
    const bool plain = amt == 1.0f && amtTarget == 1.0f && solo == 0.0f && soloTarget == 0.0f;
    auto glide = [this] (float& v, float target) noexcept
    {
        if (v < target)       v = std::min (target, v + rampStep);
        else if (v > target)  v = std::max (target, v - rampStep);
    };

    for (int i = 0; i < numSamples; ++i)
    {
        if (! plain)
        {
            glide (amt, amtTarget);
            glide (solo, soloTarget);
        }

        // linked detector: the louder channel sets the gain for both, so the stereo image stays put
        float peak = 0.0f;
        for (int c = 0; c < n; ++c)
            peak = std::max (peak, std::abs (ch[c][i]));
        const float level = 20.0f * std::log10 (std::max (peak, 1.0e-9f));
        const float target = std::max (0.0f, level - staticOutputDb (level, thresh, ratio, knee));
        gr = target > gr ? aA * gr + (1.0f - aA) * target
                         : aR * gr + (1.0f - aR) * target;
        if (gr < 1.0e-12f)
            gr = 0.0f;
        grMax = std::max (grMax, gr);

        const float g = std::exp (-gr * dbToNep);
        const float s = plain ? harmonicScale (gr) : harmonicScale (gr) * amt;

        for (int c = 0; c < n; ++c)
        {
            const float x = ch[c][i] * g;

            // Chebyshev shaper on the signal normalised by its peak: a sine of any level gets
            // exactly s * (5, 3, 2, 0.5) % of 2nd .. 5th harmonic
            float& A = env[c];
            A = std::max (std::abs (x), A * envRel);
            if (A < 1.0e-20f)
                A = 0.0f;
            float h = 0.0f;
            if (s > 0.0f && A > 0.0f)
            {
                const float u = juce::jlimit (-1.0f, 1.0f, x / A);
                const float u2 = u * u;
                const float t2 = 2.0f * u2 - 1.0f;
                const float t3 = u * (4.0f * u2 - 3.0f);
                const float t4 = (8.0f * u2 - 8.0f) * u2 + 1.0f;
                const float t5 = u * ((16.0f * u2 - 20.0f) * u2 + 5.0f);
                h = s * A * (kH2 * t2 + kH3 * t3 + kH4 * t4 + kH5 * t5);
            }

            // even harmonics of a non-sine carry DC: high-pass the generated part only
            const double hb = (double) h - dcX[c] + dcR * dcY[c];
            dcX[c] = h;
            dcY[c] = std::abs (hb) < 1.0e-30 ? 0.0 : hb;
            ch[c][i] = plain ? x + (float) hb : x * (1.0f - solo) + (float) hb;
            if (whole != nullptr && i % (1 << kOversamplingFactorLog2) == 0)   // (no filter: only its loudness is of interest)
                whole[c][i >> kOversamplingFactorLog2] = x + (float) hb;
        }
    }
    return grMax;
}

} // namespace hanami
