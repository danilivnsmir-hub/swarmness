#pragma once

#include "DSPUtils.h"
#include "LivePitchShifter.h"
#include "CrushSteps.h"
#include <array>

/**
 * Cheap-converter emulation: a soft ADC overload, a band-limit, bit-depth reduction and - for CRUSH - a
 * sample-and-hold rate reduction with the aliasing that brings. Without aliasing (RAW) there is no rate
 * reduction and the band-limit is steep (8th order): dark and lo-fi, but nothing folds back as an
 * inharmonic hash (a 26 kHz hold on a 48 kHz grid, held one or two samples by turns, did).
 */
class LoFiConverter
{
public:
    void prepare (double sr)
    {
        sampleRate = sr;
        for (auto& f : preLp)  { f.setType (swarm::SVF::Type::lowPass); f.reset(); }
        for (auto& f : postLp) { f.setType (swarm::SVF::Type::lowPass); f.reset(); }
        for (auto& ch : steepLp)
            for (auto& f : ch) { f.setType (swarm::SVF::Type::lowPass); f.reset(); }
        configure (rateHz, bits, bandHz, aliasing);
        holdPhase = 1.0f;
        held = { 0.0f, 0.0f };
        for (auto& s : steps) s.prepare (sr);
    }

    void configure (float targetRateHz, float bitDepth, float bandLimitHz, bool withAliasing = true) noexcept
    {
        rateHz = targetRateHz;
        bits = bitDepth;
        bandHz = bandLimitHz;
        aliasing = withAliasing;
        holdStep = aliasing ? sw::jmin (1.0f, rateHz / (float) sampleRate) : 1.0f;
        quant = std::pow (2.0f, bits - 1.0f);
        for (auto& f : preLp)  f.setParams (sampleRate, bandHz * 1.3f, 0.6f);
        for (auto& f : postLp) f.setParams (sampleRate, bandHz, 0.7071f);
        static constexpr float q[4] { 0.5098f, 0.6013f, 0.9000f, 2.5629f };   // 8th-order Butterworth
        for (auto& ch : steepLp)
            for (size_t k = 0; k < 4; ++k)
                ch[k].setParams (sampleRate, sw::jmin (bandHz, 0.45f * (float) sampleRate), q[k]);
    }

    /** Processes one frame (all channels) in place. */
    void processFrame (float* frame, int numChannels) noexcept
    {
        holdPhase += holdStep;
        const bool sample = holdPhase >= 1.0f;
        if (sample)
            holdPhase -= 1.0f;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            // ADC: gentle overload, then band-limit
            const float in = std::tanh (1.4f * frame[ch]) * (1.0f / 1.4f);
            if (! aliasing)
            {
                float x = std::round (in * quant) / quant;
                for (auto& f : steepLp[(size_t) ch])
                    x = f.process (x);
                frame[ch] = x;
                continue;
            }
            const float x = preLp[(size_t) ch].process (in);
            steps[(size_t) ch].follow (x);
            if (sample)
                held[(size_t) ch] = steps[(size_t) ch].quantise (x, 1.0f / quant);
            frame[ch] = postLp[(size_t) ch].process (held[(size_t) ch]);
        }
    }

private:
    double sampleRate = 44100.0;
    float rateHz = 24000.0f, bits = 12.0f, bandHz = 9000.0f;
    float holdStep = 0.5f, holdPhase = 1.0f, quant = 2048.0f;
    bool aliasing = true;
    std::array<float, 2> held {};
    std::array<CrushSteps, 2> steps;
    std::array<swarm::SVF, 2> preLp, postLp;
    std::array<std::array<swarm::SVF, 4>, 2> steepLp;
};

//==============================================================================
/**
 * One harmony / octave voice. The pitch itself always comes from the splice-aligned
 * LivePitchShifter, so it stays in tune and on the pick. RAW adds the character of cheap
 * pedal DSPs on top: a slow random pitch warble (like FV-1-era shifters), rougher splices and
 * cheap-converter emulation. Switching RAW crossfades over 30 ms.
 *
 * (An FV-1-style free-running crossfade shifter was tried: with windows short enough to stay
 * on the pick it drifts 20-50 cents out of tune, which turns stacked voices into mush.)
 *
 * Every voice keeps its own history of the input, low-passed for its ratio (8th-order Butterworth at
 * 0.45 x Nyquist / ratio, 20 kHz at most): an up-shift reads the input faster, and what lay above
 * Nyquist / ratio folded back as inharmonic aliases - a ring-modulated fizz on high voices.
 */
class PitchVoice
{
public:
    static constexpr int kMaxChunk = 64;

    void prepare (double sr, int numChannels = 2)
    {
        sampleRate = sr;
        input.prepare (sr, numChannels);
        shifter.prepare (input);
        for (auto& ch : antiAlias)
            for (auto& f : ch)
                f.setType (swarm::SVF::Type::lowPass);
        aaCutoff = -1.0f;
        lofi.prepare (sampleRate);
        warbleSmoother.setTime (sampleRate / kMaxChunk, 0.08);
        rawMix = rawTarget ? 1.0f : 0.0f;
        applyTightness();
    }

    void reset()
    {
        shifter.reset();
        input.clear();
        for (auto& ch : antiAlias)
            for (auto& f : ch)
                f.reset();
        lofi.prepare (sampleRate);
        warbleSmoother.reset (0.0f);
        warbleCounter = 0;
        rawMix = rawTarget ? 1.0f : 0.0f;
    }

    void setTightness (float t) noexcept            { tightness = t; applyTightness(); }
    void setGrit (float g) noexcept                  { shifter.setGrit (g); }
    void setRaw (bool raw) noexcept                  { if (raw != rawTarget) { rawTarget = raw; applyTightness(); } }
    /** RAW's converter: no rate reduction (rateHz is kept for its band), bits, a steep band-limit - no aliasing. */
    void setLoFi (float rateHz, float bits, float bandHz) noexcept { lofi.configure (rateHz, bits, bandHz, false); }
    /** RAW pitch warble: depth in cents, rate of new random targets in Hz; roughness 0..1 loosens the splices. */
    void setRawCharacter (float warbleCents, float warbleRateHz, float roughness01) noexcept
    {
        warbleDepth = warbleCents;
        warbleRate = sw::jmax (0.5f, warbleRateHz);
        roughness = sw::jlimit (0.0f, 1.0f, roughness01);
        applyTightness();
    }
    bool isRaw() const noexcept                      { return rawMix > 0.5f; }
    const LivePitchShifter& engine() const noexcept  { return shifter; }

    /** Shifts the input chunk into out (numSamples per channel); the ratio glides from ratioStart to ratioEnd. */
    void process (const float* const* in, float* const* out, int numChannels, int numSamples, float ratioStart, float ratioEnd) noexcept
    {
        numChannels = sw::jmin (numChannels, sw::jmin (2, input.getNumChannels()));
        for (int start = 0; start < numSamples; start += kMaxChunk)
        {
            const int n = sw::jmin (kMaxChunk, numSamples - start);
            const float r0 = ratioStart + (ratioEnd - ratioStart) * (float) start / (float) numSamples;
            const float r1 = ratioStart + (ratioEnd - ratioStart) * (float) (start + n) / (float) numSamples;

            // the input, low-passed for the faster of the two ratios, into this voice's history
            updateAntiAlias (sw::jmax (r0, r1));
            float filtered[2][kMaxChunk];
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    float x = in[ch][start + i];
                    for (auto& f : antiAlias[(size_t) ch])
                        x = f.process (x);
                    filtered[ch][i] = x;
                }
            const float* fin[2] = { filtered[0], filtered[1] };
            const int base = input.write (fin, numChannels, n);

            float* sub[2] = { out[0] + start, out[numChannels > 1 ? 1 : 0] + start };
            processChunk (sub, numChannels, n, base + start, r0, r1);
        }
    }

private:
    void updateAntiAlias (float ratio) noexcept
    {
        const float fc = sw::jmin (20000.0f, 0.45f * (float) sampleRate / sw::jmax (1.0f, ratio));
        if (aaCutoff > 0.0f && std::abs (fc - aaCutoff) < 0.01f * aaCutoff)
            return;
        aaCutoff = fc;
        static constexpr float q[4] { 0.5098f, 0.6013f, 0.9000f, 2.5629f };   // 8th-order Butterworth
        for (auto& ch : antiAlias)
            for (size_t k = 0; k < 4; ++k)
                ch[k].setParams (sampleRate, fc, q[k]);
    }

    void applyTightness() noexcept
    {
        shifter.setTightness (rawTarget ? tightness * (1.0f - 0.45f * roughness) : tightness);
    }

    void processChunk (float* const* ch, int numChannels, int n, int base, float r0, float r1) noexcept
    {
        const float step = (float) n / (float) (0.03 * sampleRate);
        const float mixStart = rawMix;
        rawMix = rawTarget ? sw::jmin (1.0f, rawMix + step) : sw::jmax (0.0f, rawMix - step);
        const float mixEnd = rawMix;

        // Warble (scaled by the RAW amount so switching is smooth)
        warbleCounter += n;
        if (warbleCounter >= (int) (sampleRate / warbleRate))
        {
            warbleCounter = 0;
            warbleTarget = rng.nextBipolar() * warbleDepth;
        }
        const float cents = warbleSmoother.process (warbleTarget) * mixEnd;
        const float w = std::pow (2.0f, cents / 1200.0f);
        shifter.process (ch, numChannels, n, base, r0 * lastWarble, r1 * w);
        lastWarble = w;

        if (mixStart <= 0.0f && mixEnd <= 0.0f)
            return;

        float frame[2];
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < numChannels; ++c)
                frame[c] = ch[c][i];
            lofi.processFrame (frame, numChannels);

            const float m = mixStart + (mixEnd - mixStart) * (float) (i + 1) / (float) n;
            for (int c = 0; c < numChannels; ++c)
                ch[c][i] = m >= 1.0f ? frame[c] : ch[c][i] + m * (frame[c] - ch[c][i]);
        }
    }

    double sampleRate = 44100.0;
    ShiftRing input;
    std::array<std::array<swarm::SVF, 4>, 2> antiAlias;
    float aaCutoff = -1.0f;
    LivePitchShifter shifter;
    LoFiConverter lofi;
    bool rawTarget = true;
    float rawMix = 1.0f, tightness = 1.0f, roughness = 0.0f;

    float warbleDepth = 0.0f, warbleRate = 5.0f, warbleTarget = 0.0f, lastWarble = 1.0f;
    int warbleCounter = 0;
    swarm::OnePole warbleSmoother;
    swarm::FastRandom rng { 0xB0BACAFEu };
};
