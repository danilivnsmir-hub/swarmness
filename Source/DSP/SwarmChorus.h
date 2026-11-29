#pragma once

#include "DSPUtils.h"
#include "ModWave.h"
#include <array>
#include <vector>

/**
 * SWARM: multi-voice stereo ensemble.
 *
 *  Classic : 4 voices, ~7 ms base delay, up to ~9 ms of sweep - from lush to seasick.
 *  Deep    : 8 voices, ~12 ms base delay, up to ~16 ms of sweep, strong filtered feedback
 *            and random rate drift per voice - a dense, detuned, metallic "swarm".
 *
 * The wet path is coloured like a bucket-brigade chorus (dark low-pass, soft saturation),
 * voices are spread across the stereo field and high-passed at 90 Hz so the low end stays
 * tight and mono-compatible. MIX follows a pedal-style law: at 50% both dry and wet are at
 * full level, above that the dry fades out towards pure vibrato.
 *
 * setShape() adds SWARM's engine controls (WAVE, WIDTH, FEEDBACK, MANUAL); at their defaults
 * (sine, 1, 0, 0.5) the chorus is sample for sample what it always was.
 */
class SwarmChorus
{
public:
    static constexpr int kMaxVoices = 8;

    void prepare (double sr)
    {
        sampleRate = sr;
        const int needed = (int) std::ceil (sr * 0.1) + 8;   // MANUAL doubles the base delay
        bufferSize = sw::nextPowerOfTwo (needed);
        mask = bufferSize - 1;
        for (auto& b : buffers)
            b.assign ((size_t) bufferSize, 0.0f);

        mixSmoothed  .reset (sr, 0.03);
        depthSmoothed.reset (sr, 0.05);
        modeBlend    .reset (sr, 0.08);
        ringSmoothed .reset (sr, 0.05);
        ringSmoothed .setCurrentAndTargetValue (0.0f);
        ringPhase = 0.0f;
        mixSmoothed  .setCurrentAndTargetValue (targetMix);
        depthSmoothed.setCurrentAndTargetValue (targetDepth);
        modeBlend    .setCurrentAndTargetValue (deep ? 1.0f : 0.0f);
        widthSmoothed.reset (sr, 0.05);
        fbSmoothed   .reset (sr, 0.05);
        scaleSmoothed.reset (sr, 0.08);
        widthSmoothed.setCurrentAndTargetValue (targetWidth);
        fbSmoothed   .setCurrentAndTargetValue (targetFb);
        scaleSmoothed.setCurrentAndTargetValue (targetScale);

        for (auto& f : lowCut)
        {
            f.setType (swarm::SVF::Type::highPass);
            f.setParams (sr, 90.0f, 0.7071f);
        }
        for (auto& f : bbdLp)
            f.setType (swarm::SVF::Type::lowPass);
        lastBbdHz = -1.0f;

        reset();
    }

    void reset()
    {
        for (auto& b : buffers)
            std::fill (b.begin(), b.end(), 0.0f);
        for (auto& f : lowCut)
            f.reset();
        for (auto& f : bbdLp)
            f.reset();
        writePos = 0;
        feedbackL = feedbackR = 0.0f;

        for (int v = 0; v < kMaxVoices; ++v)
        {
            phases[(size_t) v] = (float) v / (float) kMaxVoices;
            drift [(size_t) v] = 1.0f;
            driftTarget[(size_t) v] = 1.0f;
            walks[(size_t) v].reset();
        }
    }

    /** ring01: RING - the voices are ring-modulated by a sine; the knob sets its amount (fading in over
        the first quarter) and its frequency, 40 Hz .. 1.3 kHz (a slow tremble to metallic bells). */
    void setParams (float rateHz, float depth01, float mix01, bool deepMode, float ring01 = 0.0f) noexcept
    {
        rate = rateHz;
        targetDepth = depth01;
        targetMix = mix01;
        deep = deepMode;
        depthSmoothed.setTargetValue (depth01);
        mixSmoothed.setTargetValue (mix01);
        modeBlend.setTargetValue (deepMode ? 1.0f : 0.0f);
        ringSmoothed.setTargetValue (sw::jlimit (0.0f, 1.0f, ring01));
    }

    /** WAVE (modwave::Wave), WIDTH (0 = the voices in the middle .. 1 = spread as always), FEEDBACK (-1..1, on top of
        the mode's own) and MANUAL (0..1: the base delay x0.5 .. x2). */
    void setShape (int waveIndex, float width01, float feedback, float manual01) noexcept
    {
        wave = waveIndex;
        targetWidth = sw::jlimit (0.0f, 1.0f, width01);
        targetFb = sw::jlimit (-1.0f, 1.0f, feedback);
        targetScale = std::exp2 ((sw::jlimit (0.0f, 1.0f, manual01) - 0.5f) * 2.0f);
        widthSmoothed.setTargetValue (targetWidth);
        fbSmoothed.setTargetValue (targetFb);
        scaleSmoothed.setTargetValue (targetScale);
    }

    /** The first voice's LFO phase (0..1), for the display. */
    float getPhase() const noexcept { return phases[0]; }

    static float ringHz (float ring01) noexcept { return 40.0f * std::exp2 (5.0f * ring01); }

    bool isSilent() const noexcept { return mixSmoothed.getCurrentValue() < 1.0e-4f && ! mixSmoothed.isSmoothing(); }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        if (isSilent() && targetMix < 1.0e-4f)
        {
            // Keep the delay line primed so re-engaging is seamless.
            for (int i = 0; i < numSamples; ++i)
            {
                buffers[0][(size_t) writePos] = audio[0][i];
                buffers[1][(size_t) writePos] = audio[numChannels > 1 ? 1 : 0][i];
                writePos = (writePos + 1) & mask;
            }
            return;
        }

        const float inc = rate / (float) sampleRate;
        const float walkCoeff = modwave::RandomWalk::coeffFor (rate, sampleRate);

        // Occasionally retarget the per-voice rate drift (organic, non-periodic motion).
        driftCounter += numSamples;
        if (driftCounter > (int) (sampleRate * 0.25))
        {
            driftCounter = 0;
            for (auto& t : driftTarget)
                t = 1.0f + 0.12f * rng.nextBipolar();
        }

        // BBD darkness: brighter in classic mode, darker in deep mode
        const float bbdHz = 7000.0f - 2500.0f * modeBlend.getCurrentValue();
        if (std::abs (bbdHz - lastBbdHz) > 20.0f)
        {
            lastBbdHz = bbdHz;
            for (auto& f : bbdLp)
                f.setParams (sampleRate, bbdHz, 0.6f);
        }

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = audio[0][i];
            const float inR = numChannels > 1 ? audio[1][i] : inL;

            const float blend = modeBlend.getNextValue();      // 0 = classic, 1 = deep
            const float depth = depthSmoothed.getNextValue();
            const float mix   = mixSmoothed.getNextValue();
            const float width = widthSmoothed.getNextValue();
            const float fbExtra = fbSmoothed.getNextValue();
            const float scale = scaleSmoothed.getNextValue();

            const float fb = sw::jlimit (-0.9f, 0.9f, 0.1f + 0.3f * blend + 0.55f * fbExtra);
            buffers[0][(size_t) writePos] = inL + fb * feedbackL;
            buffers[1][(size_t) writePos] = inR + fb * feedbackR;

            const float baseMs  = (7.0f + 5.0f * blend) * scale;
            const float depthMs = (9.0f + 7.0f * blend) * depth * (0.3f + 0.7f * depth);
            const float baseSamples  = baseMs  * 0.001f * (float) sampleRate;
            const float depthSamples = depthMs * 0.001f * (float) sampleRate;

            float wetL = 0.0f, wetR = 0.0f;

            for (int v = 0; v < kMaxVoices; ++v)
            {
                // Voices 4..7 fade in with the Deep blend.
                const float voiceGain = v < 4 ? 1.0f : blend;

                auto& d = drift[(size_t) v];
                d += 0.00002f * (driftTarget[(size_t) v] - d);

                auto& ph = phases[(size_t) v];
                ph += inc * d * (1.0f + 0.07f * (float) v);
                const float wrapped = std::floor (ph);
                ph -= wrapped;
                auto& walk = walks[(size_t) v];
                if (wave == modwave::random)
                {
                    if (wrapped != 0.0f)
                        walk.next (rng);
                    walk.process (walkCoeff);
                }

                if (voiceGain <= 0.0f)
                    continue;

                const float lfo = wave == modwave::sine ? std::sin (swarm::kTwoPi * ph)
                                : (wave == modwave::random ? walk.b : modwave::shape (wave, ph));
                const float delay = baseSamples * (1.0f + 0.13f * (float) v) + depthSamples * (0.5f + 0.5f * lfo);

                // Pan voices alternately left/right with varying width.
                const float pan = ((v & 1) == 0 ? -1.0f : 1.0f) * (0.35f + 0.65f * (float) (v / 2) / 3.0f) * width;
                const float gl = std::sqrt (0.5f * (1.0f - pan));
                const float gr = std::sqrt (0.5f * (1.0f + pan));

                const float sL = read (0, delay);
                const float sR = read (1, delay);
                const float s  = 0.5f * (sL + sR) + 0.5f * pan * (sR - sL);

                wetL += voiceGain * gl * s;
                wetR += voiceGain * gr * s;
            }

            const float norm = 1.0f / std::sqrt (4.0f + 4.0f * blend);
            wetL *= norm * 1.414f;
            wetR *= norm * 1.414f;

            // Bucket-brigade colour: dark and slightly saturated (also inside the feedback loop)
            wetL = std::tanh (1.4f * bbdLp[0].process (wetL)) * (1.0f / 1.4f);
            wetR = std::tanh (1.4f * bbdLp[1].process (wetR)) * (1.0f / 1.4f);

            // Keep lows centred and clean: high-pass only the wet voices (feedback is taken
            // after the high-pass so the coherent low end can never run away).
            const float hpL = lowCut[0].process (wetL);
            const float hpR = lowCut[1].process (wetR);
            feedbackL = hpL;
            feedbackR = hpR;

            const float dryG = sw::jmin (1.0f, 2.0f * (1.0f - mix));
            const float wetG = sw::jmin (1.0f, 2.0f * mix) * 1.15f;

            // RING: the voices through a ring modulator (the feedback stays clean, so it cannot run away)
            float outL = hpL, outR = hpR;
            const float ring = ringSmoothed.getNextValue();
            if (ring > 1.0e-4f)
            {
                ringPhase += ringHz (ring) / (float) sampleRate;
                ringPhase -= std::floor (ringPhase);
                const float carrier = std::sin (swarm::kTwoPi * ringPhase);
                const float amount = sw::jmin (1.0f, 4.0f * ring);
                outL += amount * (hpL * carrier - hpL);
                outR += amount * (hpR * carrier - hpR);
            }

            audio[0][i] = dryG * inL + wetG * outL;
            if (numChannels > 1)
                audio[1][i] = dryG * inR + wetG * outR;

            writePos = (writePos + 1) & mask;
        }
    }

private:
    float read (int ch, float delay) const noexcept
    {
        const float readPos = (float) writePos - delay;
        const float fl = std::floor (readPos);
        const int i1 = (int) fl;
        const float frac = readPos - fl;
        const auto& b = buffers[(size_t) ch];
        return swarm::hermite (b[(size_t) ((i1 - 1) & mask)], b[(size_t) (i1 & mask)],
                               b[(size_t) ((i1 + 1) & mask)], b[(size_t) ((i1 + 2) & mask)], frac);
    }

    double sampleRate = 44100.0;
    std::array<std::vector<float>, 2> buffers;
    int bufferSize = 0, mask = 0, writePos = 0;

    std::array<float, kMaxVoices> phases {}, drift {}, driftTarget {};
    int driftCounter = 0;
    swarm::FastRandom rng { 0xC0FFEEu };

    std::array<swarm::SVF, 2> lowCut, bbdLp;
    float lastBbdHz = -1.0f;
    float feedbackL = 0.0f, feedbackR = 0.0f;

    float rate = 0.6f, targetDepth = 0.5f, targetMix = 0.0f, ringPhase = 0.0f;
    bool deep = false;
    sw::SmoothedValue<float> mixSmoothed, depthSmoothed, modeBlend, ringSmoothed;

    int wave = modwave::sine;
    float targetWidth = 1.0f, targetFb = 0.0f, targetScale = 1.0f;
    sw::SmoothedValue<float> widthSmoothed, fbSmoothed, scaleSmoothed;
    std::array<modwave::RandomWalk, kMaxVoices> walks {};
};
