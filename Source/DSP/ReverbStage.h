#pragma once

#include "DSPUtils.h"
#include "Equalisers.h"
#include <array>
#include <vector>

/**
 * CRYPT: stereo reverb.
 *
 *  - Algorithmic: pre-delay -> early reflections (a tapped delay per type, different left /
 *    right) -> 4-stage all-pass input diffuser per channel -> 16-line feedback delay network:
 *    orthonormal Hadamard mixing, an all-pass inside every line (echo density builds up fast,
 *    no flutter), two-band decay per line (lows and highs each reach their own RT60 - TONE sets
 *    how much faster the highs die), slow modulated reads against metallic ringing, and
 *    decorrelated left / right output taps. ROOM / PLATE / HALL / ABYSS set the line lengths,
 *    early reflections, diffusion, modulation, bass decay and colour.
 *  - IR: a loaded impulse response through juce::dsp::Convolution (zero latency). The IR is
 *    handed over from the message thread through a try-locked slot, so the audio thread
 *    never blocks and never allocates.
 *
 *  - SPRING: three dispersive spring lines (a stretched all-pass chain in each loop: the lows come
 *    back later than the highs - the drip and the boing of an amp's tank).
 *  - CHAMBER / BLOOM: the FDN as a dense, mid-forward chamber, or behind a chain of long all-passes
 *    that smear the attack, so the tail swells up instead of starting at once.
 *  - REVERSE / GATED: a non-linear tapped line (40 taps per side over the length DECAY sets) - a
 *    tail that rises and stops, or one that stays full and is cut off.
 *  - SPACE: EARLY (reflections), DIFFUSION (grainy <-> smooth), LOW DECAY (how much longer the lows
 *    ring), WIDTH; SHIMMER feeds the tail back through a pitch shifter (+1 oct, +5th ...), so it climbs.
 *
 * All share pre-delay, TONE, LOW CUT, DUCK (the wet dips while you play), WIDTH and MIX.
 * Switching the block off stops feeding it but lets the tail ring out (spill-over).
 * FREEZE (algorithmic types): the tail is held - the loop becomes lossless and stops taking input,
 * so what is ringing stays as a pad (the modulation keeps it alive); play over it, the dry signal
 * and the early reflections still pass. Let go, the loop goes back to DECAY over RELEASE.
 * TRAILS off: switched off (the block or the plug-in), the tail fades out over RELEASE instead of ringing on.
 * A shorter DECAY (a knob, a scene) glides there over about 1.5 s, a new type fades the old tail over 0.3 s.
 */
class ReverbStage
{
public:
    enum Type : int { room = 0, plate, hall, abyss, impulse, spring, chamber, bloom, reverse, gated, numTypes };

    struct Settings
    {
        bool on = false;
        int type = hall;
        float mix = 0.25f, decay = 2.5f, size = 0.6f, preDelayMs = 15.0f, tone = 0.5f;
        float lowCutHz = 150.0f, mod = 0.3f, duck = 0.0f;
        bool freeze = false;
        float early = 0.5f, diffusion = 0.5f, bass = 1.0f, width = 1.0f, shimmer = 0.0f;
        int shimmerSemitones = 12;
        float release = 2.0f;           // s: a released FREEZE goes back to DECAY over this; TRAILS off: the tail's fade
        bool trails = true;             // switched off (the block or the plug-in), the tail rings on
    };

    /** REVERSE / GATED: their length (s) for a DECAY setting. */
    static float nonlinSeconds (float decay) noexcept { return juce::jlimit (0.1f, 1.5f, decay * 0.4f); }
    static bool isFdnType (int t) noexcept { return t == room || t == plate || t == hall || t == abyss || t == chamber || t == bloom; }

    void prepare (double sr, int maxBlock)
    {
        sampleRate = sr;
        maxBlockSize = juce::jmax (1, maxBlock);

        preDelay.prepare ((int) std::ceil (0.26 * sr) + 4);
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < kDiffusers; ++s)
                diffusers[(size_t) ch][(size_t) s].prepare ((int) std::ceil (0.03 * sr) + 4);

        // longest line: 72 ms x 1.45 (ABYSS) x 1.45 (SIZE) + modulation
        const int maxLine = (int) std::ceil ((0.0722 * 1.45 * 1.45 + 0.006) * sr) + 8;
        for (auto& line : lines)
            line.prepare (maxLine);
        for (auto& ap : loopAllPass)
            ap.prepare ((int) std::ceil (0.0065 * sr) + 4);
        for (auto& er : erLine)
            er.prepare ((int) std::ceil (0.16 * 1.25 * sr) + 4);
        for (auto& sp : springs)
            sp.line.prepare ((int) std::ceil (0.07 * sr) + 8);
        chirpK = juce::jlimit (1, kChirpMem - 1, juce::roundToInt (sr / 9600.0));
        for (auto& ch : bloomAp)
            for (auto& a : ch)
                a.prepare ((int) std::ceil (0.24 * sr) + 4);
        for (auto& l : nlLine)
            l.prepare ((int) std::ceil (1.55 * sr) + 4);
        {
            swarm::FastRandom rng (0xC0FFEEu);
            for (int ch = 0; ch < 2; ++ch)
                for (int k = 0; k < kTaps; ++k)
                {
                    nlPos[(size_t) ch][(size_t) k] = ((float) k + 0.15f + 0.7f * rng.nextFloat()) / (float) kTaps;
                    nlSign[(size_t) ch][(size_t) k] = rng.nextFloat() < 0.5f ? -1.0f : 1.0f;
                }
        }
        shifter.line.prepare ((int) std::ceil (0.12 * sr) + 8);

        wet.setSize (2, maxBlockSize, false, false, true);
        dryCopy.setSize (2, maxBlockSize, false, false, true);

        convolution.reset();
        pickUpImpulseResponse();   // prepare() installs a pending IR at once: an offline render starts with it
        convolution.prepare ({ sr, (juce::uint32) maxBlockSize, 2 });
        irSettle = 0;
        irEngineReady = irLoaded && std::abs (convolution.getCurrentIRSize() - expectedIRSize()) <= 1;

        feedGain.reset (sr, 0.03);
        freezeAmount.reset (sr, 0.05);
        freezeAmount.setCurrentAndTargetValue (0.0f);
        freezeLoop.prepare (sr);
        freezeLoop.reset (0.0f);
        tailGain = 1.0f;
        tailRestore = (float) (1.0 - std::exp (-1.0 / (0.03 * sr)));
        decayNow = settings.decay;
        dryGain.reset (sr, 0.03);
        wetGain.reset (sr, 0.03);
        typeFade.reset (sr, 0.012);
        typeFade.setCurrentAndTargetValue (1.0f);

        sizeSmooth.setTime (sr, 0.35);
        preDelaySmooth.setTime (sr, 0.08);
        duckEnv = 0.0f;
        duckGain.setTime (sr, 0.03);
        duckGain.reset (1.0f);
        duckAttack  = (float) (1.0 - std::exp (-1.0 / (0.005 * sr)));
        duckRelease = (float) (1.0 - std::exp (-1.0 / (0.30 * sr)));

        activeType = settings.type;
        applyTypeInstantly();
        feedGain.setCurrentAndTargetValue (settings.on ? 1.0f : 0.0f);
        dryGain.setCurrentAndTargetValue (targetDry());
        wetGain.setCurrentAndTargetValue (targetWet());
        reset();
    }

    void reset() noexcept
    {
        preDelay.clear();
        for (auto& ch : diffusers)
            for (auto& d : ch)
                d.clear();
        for (auto& line : lines)
            line.clear();
        for (auto& ap : loopAllPass)
            ap.clear();
        for (auto& er : erLine)
            er.clear();
        for (auto& d : damp)
            d = 0.0f;
        for (auto& f : outFilters)
            for (auto& s : f)
                s.reset();
        clearExtraTails();
        silentSamples = 0;
        idle = true;
        lastWetPeak = 0.0f;
        for (int j = 0; j < kLines; ++j)
            lfo[(size_t) j] = { std::cos (1.7f * (float) j), std::sin (1.7f * (float) j) };
    }

    /** Early reflections of the current type (ms, gain; left / right), for the editor's tail view too. */
    struct Reflection { float ms, gain; };

    void setParams (const Settings& s) noexcept
    {
        settings = s;
        settings.mix = juce::jlimit (0.0f, 1.0f, s.mix);
        feedGain.setTargetValue (s.on ? 1.0f : 0.0f);
        const bool freezing = s.freeze && s.on;
        freezeAmount.setTargetValue (freezing ? 1.0f : 0.0f);
        freezeLoop.setTarget (freezing ? 1.0f : 0.0f, freezing ? 0.05f : juce::jmax (0.01f, s.release));
        dryGain.setTargetValue (targetDry());
        wetGain.setTargetValue (targetWet());
        if (s.type != activeType && ! typeFade.isSmoothing())
        {
            typeFade.reset (sampleRate, kTypeFadeOut);   // fade the old tail out, swap the room, fade back in
            typeFade.setTargetValue (0.0f);
        }
    }

    /** Message thread: hand an impulse response to the audio thread (ownership is taken). */
    void setImpulseResponse (juce::AudioBuffer<float>&& ir, double irSampleRate)
    {
        const juce::SpinLock::ScopedLockType sl (irLock);
        pendingIR = std::move (ir);
        pendingIRRate = irSampleRate;
        irPending = true;
    }

    /** Message thread: forget the impulse response (IR mode goes silent). */
    void clearImpulseResponse()
    {
        const juce::SpinLock::ScopedLockType sl (irLock);
        pendingIR.setSize (0, 0);
        irPending = false;
        irCleared = true;
    }

    bool isIdle() const noexcept { return idle; }

    /** Peak of the wet signal in the last block (for the editor). */
    float getWetLevel() const noexcept { return wetLevel.load (std::memory_order_relaxed); }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = juce::jmin (numChannels, 2);
        pickUpImpulseResponse();

        const bool feeding = settings.on || feedGain.isSmoothing();
        float inPeak = 0.0f;
        if (feeding)
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 0; i < numSamples; ++i)
                    inPeak = juce::jmax (inPeak, std::abs (audio[ch][i]));

        // Idle: nothing coming in and the tail has died away.
        if (idle && (! feeding || inPeak < 1.0e-6f) && ! dryGain.isSmoothing() && ! wetGain.isSmoothing())
        {
            if (settings.type != activeType)
            {
                activeType = settings.type;
                applyTypeInstantly();
                typeFade.setCurrentAndTargetValue (1.0f);
            }
            decayNow = settings.decay;
            tailGain = 1.0f;
            lastWetPeak = 0.0f;
            applyDryGainOnly (audio, numChannels, numSamples);
            wetLevel.store (0.0f, std::memory_order_relaxed);
            return;
        }
        idle = false;

        // a new type while nothing rings: no tail to fade, swap at once
        if (settings.type != activeType && lastWetPeak < 3.0e-6f)
        {
            activeType = settings.type;
            clearTail();
            applyTypeInstantly();
            typeFade.setCurrentAndTargetValue (1.0f);
        }

        // Keep the dry signal (the block works in place)
        for (int ch = 0; ch < numChannels; ++ch)
            dryCopy.copyFrom (ch, 0, audio[ch], numSamples);
        if (numChannels == 1)
            dryCopy.copyFrom (1, 0, audio[0], numSamples);

        updateBlockParameters (numSamples);
        float* wl = wet.getWritePointer (0);
        float* wr = wet.getWritePointer (1);
        const float* dl = dryCopy.getReadPointer (0);
        const float* dr = dryCopy.getReadPointer (1);

        // ---- pre-delay (and the feed on/off fade)
        for (int i = 0; i < numSamples; ++i)
        {
            const float f = feedGain.getNextValue();
            const float pd = preDelaySmooth.process (settings.preDelayMs * 0.001f * (float) sampleRate);
            preDelay.push (dl[i] * f, dr[i] * f);
            preDelay.read (pd, wl[i], wr[i]);
        }

        if (activeType == impulse)
            processConvolution (numSamples);
        else if (activeType == spring)
            processSpring (wl, wr, numSamples);
        else if (activeType == reverse || activeType == gated)
            processNonlin (wl, wr, numSamples);
        else
            processFdn (wl, wr, numSamples);
        const float width = juce::jlimit (0.0f, 1.5f, settings.width);

        // ---- wet colour: low cut + tone high cut, then ducking, fades and the mix
        // (TRAILS off and switched off: the tail fades out, -60 dB over RELEASE)
        const bool cutting = ! settings.on && ! settings.trails;
        const float cutStep = std::pow (10.0f, -3.0f / (juce::jmax (0.01f, settings.release) * (float) sampleRate));
        float peak = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            // DUCK: follow the dry input, dip the wet while you play
            const float in = juce::jmax (std::abs (dl[i]), std::abs (dr[i]));
            duckEnv += (in > duckEnv ? duckAttack : duckRelease) * (in - duckEnv);
            float duckTarget = 1.0f;
            if (settings.duck > 0.0f)
            {
                const float over = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (duckEnv, -100.0f) + 48.0f) / 30.0f);
                duckTarget = juce::Decibels::decibelsToGain (-24.0f * settings.duck * over);
            }
            const float dg = duckGain.process (duckTarget);
            const float tf = typeFade.getNextValue();
            tailGain = cutting ? tailGain * cutStep : tailGain + tailRestore * (1.0f - tailGain);
            const float wg = wetGain.getNextValue() * dg * tf * tailGain;
            const float drg = dryGain.getNextValue();

            float l = wl[i], r = wr[i];
            for (int f = 0; f < 2; ++f)
            {
                l = outFilters[0][(size_t) f].process (outCoeffs[(size_t) f], l);
                r = outFilters[1][(size_t) f].process (outCoeffs[(size_t) f], r);
            }
            if (width != 1.0f)
            {
                const float m = 0.5f * (l + r), sd = 0.5f * (l - r) * width;
                l = m + sd;
                r = m - sd;
            }
            peak = juce::jmax (peak, std::abs (l), std::abs (r));

            if (numChannels == 2)
            {
                audio[0][i] = dl[i] * drg + l * wg;
                audio[1][i] = dr[i] * drg + r * wg;
            }
            else
            {
                audio[0][i] = dl[i] * drg + 0.5f * (l + r) * wg;
            }
        }
        wetLevel.store (peak * wetGain.getCurrentValue(), std::memory_order_relaxed);
        lastWetPeak = peak;

        // Swap the room type once the old one has faded out
        if (typeFade.getCurrentValue() <= 0.0f && ! typeFade.isSmoothing())
        {
            activeType = settings.type;
            clearTail();
            applyTypeInstantly();
            typeFade.reset (sampleRate, kTypeFadeIn);
            typeFade.setTargetValue (1.0f);
        }
        // TRAILS off: once faded, the tail is gone - and what the pre-delay or the convolution still holds with it
        if (cutting && tailGain > 0.0f && tailGain < 1.0e-3f)
        {
            clearTail();
            preDelay.clear();
            if (activeType == impulse)
                convolution.reset();
            tailGain = 0.0f;
        }

        // Tail detection: go idle once the wet has been silent for a while and nothing feeds it
        if (peak < 3.0e-6f && (inPeak < 1.0e-6f || ! settings.on) && ! feedGain.isSmoothing())
        {
            silentSamples += numSamples;
            if (silentSamples > (int) (0.25 * sampleRate))
            {
                if (tailGain > 0.0f)   // (a tail cut by TRAILS off is cleared already)
                    clearTail();
                idle = true;
            }
        }
        else
        {
            silentSamples = 0;
        }
    }

private:
    //==============================================================================
    static constexpr int kLines = 16, kDiffusers = 4, kReflections = 10;

    /** Power-of-two circular buffer with fractional (Hermite) reads. */
    struct Line
    {
        std::vector<float> data;
        int mask = 0, writePos = 0;

        void prepare (int maxDelay)
        {
            int size = 1;
            while (size < maxDelay + 4) size <<= 1;
            data.assign ((size_t) size, 0.0f);
            mask = size - 1;
            writePos = 0;
        }
        void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); }
        void push (float x) noexcept { data[(size_t) writePos] = x; writePos = (writePos + 1) & mask; }
        float at (int delay) const noexcept { return data[(size_t) ((writePos - delay) & mask)]; }
        float read (float delay) const noexcept
        {
            const int d = (int) delay;
            const float frac = delay - (float) d;
            return swarm::hermite (at (d - 1), at (d), at (d + 1), at (d + 2), frac);
        }
    };

    /** Stereo pre-delay with linear interpolation (smoothly changeable). */
    struct PreDelay
    {
        std::array<Line, 2> ch;
        void prepare (int maxDelay) { for (auto& c : ch) c.prepare (maxDelay); }
        void clear() noexcept { for (auto& c : ch) c.clear(); }
        void push (float l, float r) noexcept { ch[0].push (l); ch[1].push (r); }
        void read (float delay, float& l, float& r) const noexcept
        {
            delay = juce::jmax (1.0f, delay);
            const int d = (int) delay;
            const float frac = delay - (float) d;
            l = ch[0].at (d) + frac * (ch[0].at (d + 1) - ch[0].at (d));
            r = ch[1].at (d) + frac * (ch[1].at (d + 1) - ch[1].at (d));
        }
    };

    /** Schroeder all-pass diffuser. */
    struct AllPass
    {
        Line line;
        int delay = 100;
        void prepare (int maxDelay) { line.prepare (maxDelay); }
        void clear() noexcept { line.clear(); }
        float process (float x, float g) noexcept
        {
            const float d = line.at (delay);
            const float v = x + g * d;
            line.push (v);
            return d - g * v;
        }
    };

    // scale = line lengths, diffusion = input all-passes, early = reflection level, modScale,
    // toneShift = brighter / darker, bass = how much longer the lows ring than the mids,
    // erTime = how far apart the early reflections are
    struct TypeConfig { float scale, diffusion, early, modScale, toneShift, bass, erTime; };

    static TypeConfig configFor (int type) noexcept
    {
        switch (type)
        {
            case room:    return { 0.42f, 0.62f, 0.55f, 1.0f,  0.0f,   1.0f,  1.0f };
            case plate:   return { 0.62f, 0.78f, 0.00f, 0.8f,  0.18f,  0.85f, 0.7f };
            case abyss:   return { 1.45f, 0.72f, 0.25f, 1.9f, -0.12f,  1.35f, 1.0f };
            case chamber: return { 0.58f, 0.80f, 0.70f, 1.0f, -0.06f, 1.05f, 1.5f };
            case bloom:   return { 1.15f, 0.75f, 0.00f, 1.4f, -0.04f,  1.2f,  1.6f };
            case spring:  return { 0.50f, 0.55f, 0.00f, 0.0f, -0.22f,  0.9f,  1.0f };
            case reverse:
            case gated:   return { 0.60f, 0.72f, 0.00f, 0.0f,  0.0f,   1.0f,  1.0f };
            case hall:
            default:      return { 1.00f, 0.70f, 0.35f, 1.0f,  0.0f,   1.15f, 1.0f };
        }
    }

    /** DIFFUSION: 50 % = the type's own, 0 = grainy (separate echoes), 100 = smooth. */
    float diffusionGain() const noexcept
    {
        const float k = juce::jlimit (0.0f, 1.0f, settings.diffusion);
        return k <= 0.5f ? 0.2f + (cfg.diffusion - 0.2f) * 2.0f * k : cfg.diffusion + (0.85f - cfg.diffusion) * 2.0f * (k - 0.5f);
    }

    /** EARLY: 50 % = the type's own reflections, 0 = none, 100 = up front (a plate gets some too). */
    float earlyLevel() const noexcept
    {
        const float k = juce::jlimit (0.0f, 1.0f, settings.early);
        return k <= 0.5f ? cfg.early * 2.0f * k : cfg.early + 1.2f * (k - 0.5f);
    }

    /** Early reflections per type: a few discrete echoes before the dense tail, different on each side. */
    static const std::array<std::array<Reflection, kReflections>, 2>& reflectionsFor (int type) noexcept
    {
        static const std::array<std::array<Reflection, kReflections>, 2> roomER {{
            {{ { 3.1f, 0.80f }, { 5.9f, 0.62f }, { 8.3f, 0.55f }, { 11.9f, 0.47f }, { 14.1f, 0.40f }, { 17.9f, 0.33f }, { 21.1f, 0.28f }, { 25.7f, 0.22f }, { 29.3f, 0.18f }, { 34.1f, 0.14f } }},
            {{ { 4.3f, 0.78f }, { 6.7f, 0.60f }, { 9.7f, 0.52f }, { 12.7f, 0.45f }, { 15.9f, 0.38f }, { 19.3f, 0.32f }, { 23.3f, 0.26f }, { 27.1f, 0.21f }, { 31.3f, 0.17f }, { 36.7f, 0.13f } }} }};
        static const std::array<std::array<Reflection, kReflections>, 2> hallER {{
            {{ { 9.7f, 0.62f }, { 15.1f, 0.55f }, { 21.7f, 0.50f }, { 27.9f, 0.44f }, { 36.1f, 0.38f }, { 43.3f, 0.33f }, { 52.9f, 0.28f }, { 61.1f, 0.23f }, { 71.9f, 0.19f }, { 83.3f, 0.15f } }},
            {{ { 11.3f, 0.60f }, { 17.3f, 0.54f }, { 23.9f, 0.48f }, { 31.1f, 0.43f }, { 38.9f, 0.37f }, { 47.1f, 0.32f }, { 55.7f, 0.27f }, { 65.3f, 0.22f }, { 75.1f, 0.18f }, { 87.7f, 0.14f } }} }};
        static const std::array<std::array<Reflection, kReflections>, 2> abyssER {{
            {{ { 21.1f, 0.55f }, { 33.7f, 0.50f }, { 47.3f, 0.45f }, { 59.9f, 0.40f }, { 71.3f, 0.36f }, { 86.9f, 0.32f }, { 99.1f, 0.28f }, { 113.3f, 0.24f }, { 127.9f, 0.20f }, { 143.1f, 0.17f } }},
            {{ { 25.3f, 0.53f }, { 38.9f, 0.48f }, { 51.7f, 0.44f }, { 64.3f, 0.39f }, { 77.9f, 0.35f }, { 91.3f, 0.31f }, { 105.7f, 0.27f }, { 119.9f, 0.23f }, { 133.1f, 0.19f }, { 149.3f, 0.16f } }} }};
        static const std::array<std::array<Reflection, kReflections>, 2> none {};
        switch (type)
        {
            case room: case plate: case chamber: case bloom: return roomER;
            case hall:  return hallER;
            case abyss: return abyssER;
            default:    return none;
        }
    }

    float targetDry() const noexcept { return settings.on ? juce::jmin (1.0f, 2.0f * (1.0f - settings.mix)) : 1.0f; }
    float targetWet() const noexcept { return juce::jmin (1.0f, 2.0f * settings.mix); }

    void applyDryGainOnly (float* const* audio, int numChannels, int numSamples) noexcept
    {
        // Idle reverb: only the dry level matters (and it is 1 unless the block is on at MIX > 50%).
        const float g = dryGain.getCurrentValue();
        if (std::abs (g - 1.0f) > 1.0e-6f)
            for (int ch = 0; ch < numChannels; ++ch)
                juce::FloatVectorOperations::multiply (audio[ch], g, numSamples);
        feedGain.skip (numSamples);
        freezeAmount.skip (numSamples);
        freezeLoop.skip (numSamples);
        wetGain.skip (numSamples);
    }

    void applyTypeInstantly() noexcept
    {
        cfg = configFor (activeType == impulse ? hall : activeType);
        // Diffuser lengths (ms), slightly different per side for width
        static constexpr float diffMs[2][kDiffusers] { { 4.77f, 3.59f, 12.73f, 9.30f }, { 4.99f, 3.73f, 13.19f, 8.91f } };
        const float dscale = std::sqrt (cfg.scale);
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < kDiffusers; ++s)
                diffusers[(size_t) ch][(size_t) s].delay = juce::jmax (1, (int) (diffMs[ch][s] * dscale * 0.001f * (float) sampleRate));
        sizeSmooth.reset (sizeScale());
        preDelaySmooth.reset (settings.preDelayMs * 0.001f * (float) sampleRate);
    }

    float sizeScale() const noexcept { return cfg.scale * (0.55f + 0.9f * juce::jlimit (0.0f, 1.0f, settings.size)); }

    void clearTail() noexcept
    {
        for (auto& ch : diffusers)
            for (auto& d : ch)
                d.clear();
        for (auto& line : lines)
            line.clear();
        for (auto& ap : loopAllPass)
            ap.clear();
        for (auto& er : erLine)
            er.clear();
        for (auto& d : damp)
            d = 0.0f;
        clearExtraTails();
    }

    void clearExtraTails() noexcept
    {
        for (auto& sp : springs)
            sp.clear();
        for (auto& ch : bloomAp)
            for (auto& a : ch)
                a.clear();
        for (auto& l : nlLine)
            l.clear();
        shifter.clear();
        shimmerOut = 0.0f;
        shimHp = shimLp = 0.0f;
        nlLen = -1.0f;
    }

    void updateBlockParameters (int blockLength) noexcept
    {
        // Output colour: low cut (2nd order) and a gentle high cut that follows TONE
        const float tone = juce::jlimit (0.0f, 1.0f, settings.tone + cfg.toneShift);
        outCoeffs[0] = swarm::EqBand::make (swarm::EqBand::Type::highPass, sampleRate, settings.lowCutHz, 0.7071f, 0.0f);
        outCoeffs[1] = swarm::EqBand::make (swarm::EqBand::Type::lowPass, sampleRate, 2500.0f * std::exp2 (tone * 3.0f), 0.6f, 0.0f);

        // Two-band decay inside the loop: DECAY is the RT60 of the mids; the lows ring a little longer
        // (per type) and the highs die faster the darker TONE is
        const float crossHz = 1800.0f * std::exp2 (tone * 1.2f);
        dampCoeff = 1.0f - std::exp (-swarm::kTwoPi * juce::jmin (crossHz, (float) sampleRate * 0.45f) / (float) sampleRate);
        highRatio = 0.18f + 0.72f * tone;
        // (a little movement even at MOD 0: a small room's few modes would otherwise ring like a pot)
        modDepth = (0.25f + 0.75f * settings.mod) * cfg.modScale * 0.0011f * (float) sampleRate;
        // a shorter DECAY glides there (a scene must not collapse the tail), a longer one is there at once
        const float decayTarget = juce::jmax (0.05f, settings.decay);
        if (decayTarget >= decayNow || ! (decayNow > 0.0f) || lastWetPeak < 3.0e-6f)
            decayNow = decayTarget;
        else
            decayNow = decayTarget * std::pow (decayNow / decayTarget, std::exp (-(float) blockLength / (kDecayGlide * (float) sampleRate)));
        rt60Samples = decayNow * (float) sampleRate;
        bassRatio = cfg.bass * juce::jlimit (0.5f, 2.0f, settings.bass);

        // BLOOM: the smearing all-passes follow SIZE
        static constexpr float bloomMs[2][kBloom] { { 37.1f, 61.3f, 89.7f, 127.1f }, { 41.3f, 67.1f, 97.3f, 131.9f } };
        const float bscale = std::sqrt (sizeScale());
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < kBloom; ++s)
                bloomAp[(size_t) ch][(size_t) s].delay = juce::jmax (1, (int) (bloomMs[ch][s] * bscale * 0.001f * (float) sampleRate));
        // a long all-pass rings on its own: never longer than about half the DECAY (a short BLOOM stays short)
        for (int s = 0; s < kBloom; ++s)
            bloomG[(size_t) s] = juce::jmin (0.62f, std::pow (10.0f, -3.0f * (float) bloomAp[0][(size_t) s].delay / (0.55f * rt60Samples)));

        // REVERSE / GATED: tap times over the length, gains from the envelope (energy normalised)
        if (activeType == reverse || activeType == gated)
        {
            const float target = nonlinSeconds (settings.decay) * (float) sampleRate;
            nlLen = nlLen < 0.0f ? target : nlLen + 0.35f * (target - nlLen);
            for (int ch = 0; ch < 2; ++ch)
            {
                float energy = 0.0f;
                for (int k = 0; k < kTaps; ++k)
                {
                    const float u = nlPos[(size_t) ch][(size_t) k];
                    float e = activeType == reverse ? (0.08f + 0.92f * u * std::sqrt (u)) * juce::jmin (1.0f, (1.0f - u) / 0.06f)
                                                    : (u < 0.78f ? 1.0f - 0.2f * u : (1.0f - u) / 0.22f * 0.84f);
                    nlGain[(size_t) ch][(size_t) k] = e * nlSign[(size_t) ch][(size_t) k];
                    nlDelay[(size_t) ch][(size_t) k] = juce::jmax (1, (int) (u * nlLen));
                    energy += e * e;
                }
                const float norm = kNonlinLevel / std::sqrt (juce::jmax (1.0e-6f, energy));
                for (auto& gk : nlGain[(size_t) ch])
                    gk *= norm;
            }
        }

        // SHIMMER: the pitch-shifted feedback
        shimmerRatio = std::exp2 ((float) settings.shimmerSemitones / 12.0f);
        shimmerGain = kShimmerMax * juce::jlimit (0.0f, 1.0f, settings.shimmer);

        // LFO increments (slow, unrelated rates)
        static constexpr float rates[kLines] { 0.13f, 0.21f, 0.34f, 0.47f, 0.59f, 0.71f, 0.83f, 0.97f,
                                               0.17f, 0.27f, 0.39f, 0.52f, 0.63f, 0.77f, 0.89f, 1.03f };
        for (int j = 0; j < kLines; ++j)
        {
            const float w = swarm::kTwoPi * rates[j] * (0.7f + 0.7f * settings.mod) / (float) sampleRate;
            lfoRot[(size_t) j] = { std::cos (w), std::sin (w) };
        }
    }

    void processFdn (float* wl, float* wr, int numSamples) noexcept
    {
        static constexpr float baseMs[kLines] { 17.3f, 19.9f, 22.7f, 25.1f, 28.3f, 31.1f, 34.7f, 37.9f,
                                                41.3f, 45.1f, 48.7f, 53.3f, 57.1f, 61.9f, 66.7f, 72.1f };
        static constexpr float allPassMs[kLines] { 1.13f, 2.71f, 1.61f, 3.37f, 2.03f, 1.39f, 3.89f, 2.39f,
                                                   1.79f, 3.13f, 1.27f, 2.83f, 3.61f, 1.97f, 2.57f, 1.51f };
        // output taps: two different Hadamard rows -> decorrelated left / right
        static constexpr float outSignL[kLines] { 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1 };
        static constexpr float outSignR[kLines] { 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1 };
        const float g = diffusionGain();
        const float loopG = 0.25f + 0.5f * juce::jlimit (0.0f, 1.0f, settings.diffusion);
        const float msToSamples = 0.001f * (float) sampleRate;
        const float targetScale = sizeScale();
        const auto& er = reflectionsFor (activeType);
        const float early = earlyLevel();
        const bool hasEarly = early > 0.0f;
        const float erScale = cfg.erTime * std::sqrt (sizeSmooth.get() / juce::jmax (0.01f, cfg.scale)) * msToSamples;
        const bool blooming = activeType == bloom;
        const bool shimmering = shimmerGain > 0.0f;
        const float shimWindow = 0.08f * (float) sampleRate;
        const float shimHpC = 1.0f - std::exp (-swarm::kTwoPi * 220.0f / (float) sampleRate);
        const float shimLpC = 1.0f - std::exp (-swarm::kTwoPi * 5500.0f / (float) sampleRate);

        std::array<float, kLines> lengths {}, gLow {}, gHigh {};
        std::array<int, kLines> apDelay {};
        float sizeGain = 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            // FREEZE: the decay gains lerp to 1 (a lossless loop; back over RELEASE), the input injection to 0
            const float fz = freezeAmount.getNextValue();
            const float fzLoop = freezeLoop.next();
            // line lengths glide with SIZE; decay gains per line and band from RT60
            const float scale = sizeSmooth.process (targetScale);
            if ((i & 15) == 0)
            {
                // longer lines = fewer echoes per second: keep the tail's energy, so a bigger room is not a quieter one
                sizeGain = std::pow (scale / juce::jmax (0.01f, cfg.scale), 0.8f);
            }
            if ((i & 15) == 0)
                for (int j = 0; j < kLines; ++j)
                {
                    lengths[(size_t) j] = baseMs[j] * scale * msToSamples;
                    apDelay[(size_t) j] = juce::jmax (1, (int) (allPassMs[j] * std::sqrt (scale) * msToSamples));
                    const float loop = lengths[(size_t) j] + (float) apDelay[(size_t) j];
                    gLow[(size_t) j]  = std::pow (10.0f, -3.0f * loop / (rt60Samples * bassRatio));
                    gHigh[(size_t) j] = std::pow (10.0f, -3.0f * loop / (rt60Samples * highRatio));
                }

            // early reflections: discrete echoes, different on each side
            float l = wl[i], r = wr[i];
            float erL = 0.0f, erR = 0.0f;
            if (hasEarly)
            {
                erLine[0].push (l);
                erLine[1].push (r);
                for (int k = 0; k < kReflections; ++k)
                {
                    erL += er[0][(size_t) k].gain * erLine[(k & 1) == 0 ? 0 : 1].at ((int) (er[0][(size_t) k].ms * erScale));
                    erR += er[1][(size_t) k].gain * erLine[(k & 1) == 0 ? 1 : 0].at ((int) (er[1][(size_t) k].ms * erScale));
                }
                erL *= 0.45f;
                erR *= 0.45f;
            }

            // input diffusion (the reflections feed the tail, so it grows out of them); SHIMMER comes back in here
            l += 0.5f * erL;
            r += 0.5f * erR;
            if (shimmering)
            {
                const float sh = shimmerGain * shimmerOut * (1.0f - fz);
                l += sh;
                r += sh;
            }
            for (int s = 0; s < kDiffusers; ++s)
            {
                l = diffusers[0][(size_t) s].process (l, g);
                r = diffusers[1][(size_t) s].process (r, g);
            }
            if (blooming)
                for (int s = 0; s < kBloom; ++s)
                {
                    l = bloomAp[0][(size_t) s].process (l, bloomG[(size_t) s]);
                    r = bloomAp[1][(size_t) s].process (r, bloomG[(size_t) s]);
                }

            // read the lines (modulated), two-band decay
            std::array<float, kLines> x {};
            float outL = 0.0f, outR = 0.0f;
            for (int j = 0; j < kLines; ++j)
            {
                auto& ph = lfo[(size_t) j];
                const auto& rot = lfoRot[(size_t) j];
                ph = { ph.first * rot.first - ph.second * rot.second, ph.first * rot.second + ph.second * rot.first };
                const float delay = juce::jmax (4.0f, lengths[(size_t) j] + modDepth * (1.0f + ph.second));
                const float y = lines[(size_t) j].read (delay);
                outL += outSignL[j] * y;
                outR += outSignR[j] * y;
                auto& lp = damp[(size_t) j];
                lp += dampCoeff * (y - lp);
                const float gl = gLow[(size_t) j] + fzLoop * (1.0f - gLow[(size_t) j]), gh = gHigh[(size_t) j] + fzLoop * (1.0f - gHigh[(size_t) j]);
                x[(size_t) j] = gl * lp + gh * (y - lp);
            }

            hadamard16 (x);

            // an all-pass in every line (echo density), then inject the diffused input:
            // left into even lines, right into odd lines, with alternating signs
            for (int j = 0; j < kLines; ++j)
            {
                auto& ap = loopAllPass[(size_t) j];
                ap.delay = apDelay[(size_t) j];
                const float v = ap.process (x[(size_t) j], loopG);
                lines[(size_t) j].push (v + ((j & 1) == 0 ? l : r) * ((j & 2) != 0 ? -kInject : kInject) * (1.0f - fz));
            }

            wl[i] = kOutScale * sizeGain * outL + early * erL;
            wr[i] = kOutScale * sizeGain * outR + early * erR;

            // SHIMMER: the tail through a pitch shifter, band-limited and soft-limited, back into the input next sample
            if (shimmering)
            {
                float m = 0.5f * (wl[i] + wr[i]);
                shimHp += shimHpC * (m - shimHp);
                m -= shimHp;
                shimLp += shimLpC * (m - shimLp);
                const float y = shifter.process (shimLp, shimmerRatio, shimWindow);
                shimmerOut = y / (1.0f + std::abs (y));
            }
        }

        // keep the LFO phasors on the unit circle
        for (auto& ph : lfo)
        {
            const float m = 1.0f / std::sqrt (ph.first * ph.first + ph.second * ph.second);
            ph.first *= m;
            ph.second *= m;
        }
    }

    /** SPRING: three loops, each a delay + a dispersive chain + the tank's band limits. */
    void processSpring (float* wl, float* wr, int numSamples) noexcept
    {
        static constexpr float lenMs[kSprings] { 33.1f, 39.7f, 46.3f };
        const float sizeK = 0.75f + 0.5f * juce::jlimit (0.0f, 1.0f, settings.size);
        const float msToSamples = 0.001f * (float) sampleRate;
        const int K = chirpK;
        const float tone = juce::jlimit (0.0f, 1.0f, settings.tone + cfg.toneShift);
        const float lpC = 1.0f - std::exp (-swarm::kTwoPi * juce::jmin (2200.0f * std::exp2 (tone * 1.6f), (float) sampleRate * 0.45f) / (float) sampleRate);
        const float hpC = 1.0f - std::exp (-swarm::kTwoPi * 90.0f / (float) sampleRate);
        std::array<float, kSprings> len {}, gain {};
        for (int j = 0; j < kSprings; ++j)
        {
            len[(size_t) j] = lenMs[j] * sizeK * msToSamples;
            // a pass = the loop delay + the chain's group delay in the mids (~ K per stage)
            const float loop = len[(size_t) j] + (float) (kChirpStages * K);
            gain[(size_t) j] = std::pow (10.0f, -3.0f * loop / (1.35f * rt60Samples));   // (the tank's band limits take some too)
        }

        for (int i = 0; i < numSamples; ++i)
        {
            const float fz = freezeAmount.getNextValue();
            const float fzLoop = freezeLoop.next();
            const float in[kSprings] { wl[i], wr[i], 0.5f * (wl[i] + wr[i]) };
            float out[kSprings];
            for (int j = 0; j < kSprings; ++j)
            {
                auto& sp = springs[(size_t) j];
                float y = sp.line.read (len[(size_t) j]);
                for (int st = 0; st < kChirpStages; ++st)
                {
                    float& xo = sp.xs[(size_t) st][(size_t) chirpPos];
                    float& yo = sp.ys[(size_t) st][(size_t) chirpPos];
                    const float o = kChirpA * y + xo - kChirpA * yo;
                    xo = y;
                    yo = o;
                    y = o;
                }
                sp.lp += lpC * (y - sp.lp);
                y = sp.lp;
                sp.hp += hpC * (y - sp.hp);
                y -= sp.hp;
                out[j] = y;
                const float gj = gain[(size_t) j] + fzLoop * (1.0f - gain[(size_t) j]);
                sp.line.push (in[j] * kSpringIn * (1.0f - fz) + gj * y);
            }
            chirpPos = chirpPos + 1 >= K ? 0 : chirpPos + 1;
            wl[i] = kSpringOut * (out[0] + 0.6f * out[2]);
            wr[i] = kSpringOut * (out[1] + 0.6f * out[2]);
        }
    }

    /** REVERSE / GATED: diffused input into a line, 40 taps per side under the envelope. */
    void processNonlin (float* wl, float* wr, int numSamples) noexcept
    {
        const float g = diffusionGain();
        for (int i = 0; i < numSamples; ++i)
        {
            const float fz = freezeAmount.getNextValue();
            freezeLoop.next();
            float l = wl[i] * (1.0f - fz), r = wr[i] * (1.0f - fz);
            for (int s = 0; s < kDiffusers; ++s)
            {
                l = diffusers[0][(size_t) s].process (l, g);
                r = diffusers[1][(size_t) s].process (r, g);
            }
            nlLine[0].push (l);
            nlLine[1].push (r);
            float oL = 0.0f, oR = 0.0f;
            for (int k = 0; k < kTaps; ++k)
            {
                oL += nlGain[0][(size_t) k] * nlLine[0].at (nlDelay[0][(size_t) k]);
                oR += nlGain[1][(size_t) k] * nlLine[1].at (nlDelay[1][(size_t) k]);
            }
            wl[i] = oL;
            wr[i] = oR;
        }
    }

    static void hadamard16 (std::array<float, kLines>& x) noexcept
    {
        for (int h = 1; h < kLines; h <<= 1)
            for (int i = 0; i < kLines; i += h << 1)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = x[(size_t) j], b = x[(size_t) (j + h)];
                    x[(size_t) j] = a + b;
                    x[(size_t) (j + h)] = a - b;
                }
        for (auto& v : x)
            v *= 0.25f;   // 1 / sqrt (16): orthonormal
    }

    void processConvolution (int numSamples) noexcept
    {
        freezeAmount.skip (numSamples);   // (no loop to freeze here, but FREEZE's ramps keep moving)
        freezeLoop.skip (numSamples);
        if (! irLoaded)
        {
            wet.clear (0, numSamples);
            return;
        }
        juce::dsp::AudioBlock<float> block (wet.getArrayOfWritePointers(), 2, (size_t) numSamples);
        convolution.process (juce::dsp::ProcessContextReplacing<float> (block));
        // a fresh engine is a unit impulse that JUCE fades into the IR (built on its own thread): that
        // would put the dry signal on the wet path - silent until the IR is in and the fade is over
        if (! irEngineReady)
        {
            if (std::abs (convolution.getCurrentIRSize() - expectedIRSize()) <= 1)
            {
                irSettle += numSamples;
                irEngineReady = irSettle >= (int) (0.06 * sampleRate);
            }
            else
                irSettle = 0;
            wet.clear (0, numSamples);
            return;
        }
        // Self-healing: a convolution that ever produces garbage is reset instead of hissing forever
        bool bad = false;
        for (int ch = 0; ch < 2 && ! bad; ++ch)
        {
            const float* w = wet.getReadPointer (ch);
            for (int i = 0; i < numSamples; ++i)
                if (! (std::abs (w[i]) < 32.0f)) { bad = true; break; }
        }
        if (bad)
        {
            convolution.reset();
            wet.clear (0, numSamples);
            for (auto& ch : outFilters)
                for (auto& f : ch)
                    f = {};
        }
    }

    void pickUpImpulseResponse() noexcept
    {
        const juce::GenericScopedTryLock<juce::SpinLock> sl (irLock);
        if (! sl.isLocked())
            return;
        if (irPending)
        {
            // wait-free hand-over (the convolution prepares the IR on its own background thread)
            // (cleaned and levelled on the message thread: irtools::sanitise + a fixed energy)
            irSize = pendingIR.getNumSamples();
            irRate = pendingIRRate;
            convolution.loadImpulseResponse (std::move (pendingIR), pendingIRRate, juce::dsp::Convolution::Stereo::yes,
                                             juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
            irPending = false;
            irLoaded = true;
        }
        if (irCleared)
        {
            irCleared = false;
            irLoaded = false;
            irEngineReady = false;
            irSettle = 0;
        }
    }

    static constexpr float kOutScale = 0.3f;    // FDN wet level
    static constexpr float kInject   = 0.35f;   // input into each line
    static constexpr float kSpringIn = 0.5f, kSpringOut = 1.5f;
    static constexpr float kNonlinLevel = 0.9f;
    static constexpr float kShimmerMax = 0.55f;
    static constexpr int kSprings = 3, kChirpStages = 30, kChirpMem = 32, kBloom = 4, kTaps = 40;
    static constexpr float kChirpA = -0.6f;     // negative: the lows are delayed more (the highs arrive first)

    struct Spring
    {
        Line line;
        std::array<std::array<float, kChirpMem>, kChirpStages> xs {}, ys {};
        float lp = 0.0f, hp = 0.0f;
        void clear() noexcept
        {
            line.clear();
            for (auto& a : xs) a.fill (0.0f);
            for (auto& a : ys) a.fill (0.0f);
            lp = hp = 0.0f;
        }
    };

    /** Two crossfaded read heads gliding through a short buffer: a pitch shifter for the shimmer. */
    struct Shifter
    {
        Line line;
        float phase = 0.0f;
        void clear() noexcept { line.clear(); phase = 0.0f; }
        float process (float x, float ratio, float window) noexcept
        {
            line.push (x);
            phase += (1.0f - ratio) / window;
            phase -= std::floor (phase);
            float y = 0.0f;
            for (int h = 0; h < 2; ++h)
            {
                float ph = phase + 0.5f * (float) h;
                if (ph >= 1.0f) ph -= 1.0f;
                const float gh = std::sin (swarm::kPi * ph);
                y += gh * gh * line.read (2.0f + ph * window);
            }
            return y;
        }
    };
public:
    /** Loaded IRs are levelled to this energy (sqrt of the sum of squares over both channels). */
    static constexpr float kIrLevel  = 0.87f;
private:

    double sampleRate = 44100.0;
    int maxBlockSize = 512;
    Settings settings;
    int activeType = hall;
    TypeConfig cfg = configFor (hall);

    PreDelay preDelay;
    std::array<std::array<AllPass, kDiffusers>, 2> diffusers;
    std::array<Line, kLines> lines;
    std::array<AllPass, kLines> loopAllPass;
    std::array<Line, 2> erLine;
    std::array<float, kLines> damp {};
    std::array<std::pair<float, float>, kLines> lfo {}, lfoRot {};
    float dampCoeff = 0.5f, highRatio = 0.5f, modDepth = 0.0f, rt60Samples = 44100.0f, bassRatio = 1.15f;
    std::array<Spring, kSprings> springs;
    int chirpK = 5, chirpPos = 0;
    std::array<std::array<AllPass, kBloom>, 2> bloomAp;
    std::array<float, kBloom> bloomG { 0.62f, 0.62f, 0.62f, 0.62f };
    std::array<Line, 2> nlLine;
    std::array<std::array<float, kTaps>, 2> nlPos {}, nlSign {}, nlGain {};
    std::array<std::array<int, kTaps>, 2> nlDelay {};
    float nlLen = -1.0f;
    Shifter shifter;
    float shimmerOut = 0.0f, shimHp = 0.0f, shimLp = 0.0f, shimmerRatio = 2.0f, shimmerGain = 0.0f;

    std::array<swarm::EqBand::Coeffs, 2> outCoeffs {};
    std::array<std::array<swarm::EqBand::State, 2>, 2> outFilters {};

    juce::AudioBuffer<float> wet, dryCopy;
    juce::SmoothedValue<float> feedGain, dryGain, wetGain, typeFade, freezeAmount;
    swarm::Ramp freezeLoop;                                       // the loop's FREEZE: in at once, out over RELEASE
    float tailGain = 1.0f, tailRestore = 0.001f, decayNow = 2.5f, lastWetPeak = 0.0f;
    static constexpr double kTypeFadeOut = 0.3, kTypeFadeIn = 0.012;
    static constexpr float kDecayGlide = 0.5f;                    // s: a shorter DECAY is ~95 % there after 1.5 s
    swarm::OnePole sizeSmooth, preDelaySmooth, duckGain;
    float duckEnv = 0.0f, duckAttack = 0.01f, duckRelease = 0.001f;

    juce::dsp::Convolution convolution;
    juce::SpinLock irLock;
    juce::AudioBuffer<float> pendingIR;
    double pendingIRRate = 44100.0;
    bool irPending = false, irCleared = false, irLoaded = false, irEngineReady = false;
    int irSize = -1, irSettle = 0;
    double irRate = 44100.0;
    /** The IR's length as JUCE runs it (it resamples to the host rate itself). */
    int expectedIRSize() const noexcept
    {
        return irRate == sampleRate ? irSize : juce::roundToInt (juce::jmax (1.0, irSize / (irRate / sampleRate)));
    }

    int silentSamples = 0;
    bool idle = true;
    std::atomic<float> wetLevel { 0.0f };
};
