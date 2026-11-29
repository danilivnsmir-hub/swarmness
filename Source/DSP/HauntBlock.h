#pragma once

#include "DSPUtils.h"
#include "Equalisers.h"
#include <array>
#include <atomic>
#include <vector>

/**
 * HAUNT: stereo delay.
 *
 * MODE
 *  - DIGITAL: clean repeats; a new TIME crossfades between two read heads (no pitch sweep).
 *  - TAPE: wow + flutter + drift, the head saturates, every pass loses highs and lows;
 *    a new TIME glides like a varispeed (the pitch bends).
 *  - ANALOG: bucket-brigade - the longer the time the darker, a soft compander clip, a chorus-like
 *    wobble; time changes glide.
 *  - REVERSE: every window of TIME comes back backwards (two overlapping heads, no clicks).
 * STEREO: MONO, PING-PONG (the repeats bounce left / right), DUAL (the right line at 3/4 of the time).
 * The feedback path: LOW CUT, HIGH CUT, DRIVE (saturation), DIFFUSE (all-passes smear the repeats into
 * a wash). FEEDBACK goes to 120 %: past 100 the loop runs away and the saturation keeps it bounded.
 * HOLD: the loop turns lossless and stops taking input - an endless repeat to play over; let go, the loop
 * goes back to FEEDBACK over RELEASE.
 * DUCK: the repeats dip while you play and come up in the gaps.
 * Switching the block off stops feeding it; the repeats ring out (spill-over), or with TRAILS off fade out
 * over RELEASE.
 */
class HauntBlock
{
public:
    // (3 was LO-FI, removed in 1.4.1: it plays as TAPE and loads as TAPE - see PresetManager::migrateLegacyValues)
    enum Mode : int { digital = 0, tape, analog, oldLofi, reverse, numModes };
    enum Stereo : int { mono = 0, pingPong, dual };

    static constexpr float kMinTimeMs = 10.0f;
    static constexpr float kMaxTimeMs = 4000.0f;          // synced 1/1 at 60 BPM
    static constexpr float kMaxReverseMs = 2000.0f;       // a reverse window reads up to twice its length back
    static constexpr float kDualRatio = 0.75f;

    struct Settings
    {
        bool on = false;
        int mode = digital, stereo = mono;
        float timeMs = 380.0f;          // resolved by the caller (free or synced)
        float feedback = 0.35f;         // 0..1.2
        float mix = 0.3f;               // 0.5 = dry and repeats both at full level
        float lowCutHz = 80.0f, highCutHz = 6000.0f;
        float mod = 0.15f, modRateHz = 0.8f;
        float drive = 0.0f, diffuse = 0.0f, duck = 0.0f;
        bool hold = false;
        float release = 1.5f;           // s: a released HOLD goes back to FEEDBACK over this; TRAILS off: the repeats' fade
        bool trails = true;             // switched off (the block or the plug-in), the repeats ring on
    };

    void prepare (double sr, int maxBlock)
    {
        sampleRate = sr;
        juce::ignoreUnused (maxBlock);
        const int maxDelay = (int) std::ceil ((2.0 * kMaxReverseMs > kMaxTimeMs ? 2.0 * kMaxReverseMs : kMaxTimeMs) * 0.001 * sr
                                              + 0.02 * sr) + 8;
        for (auto& l : lines)
            l.prepare (maxDelay);
        for (auto& ch : diffusers)
            for (auto& d : ch)
                d.prepare ((int) std::ceil (0.02 * sr) + 4);

        feedGain.reset (sr, 0.03);
        holdAmount.reset (sr, 0.05);
        holdLoop.prepare (sr);
        holdLoop.reset (0.0f);
        tailGain = 1.0f;
        tailRestore = (float) (1.0 - std::exp (-1.0 / (0.03 * sr)));
        dryGain.reset (sr, 0.03);
        wetGain.reset (sr, 0.03);
        fbGain.reset (sr, 0.05);
        glide.setTime (sr, 0.25);
        duckGain.setTime (sr, 0.03);
        duckAttack  = (float) (1.0 - std::exp (-1.0 / (0.005 * sr)));
        duckRelease = (float) (1.0 - std::exp (-1.0 / (0.25 * sr)));
        xfadeInc = (float) (1.0 / (0.04 * sr));
        driftSmooth = (float) (1.0 - std::exp (-1.0 / (0.15 * sr)));

        feedGain.setCurrentAndTargetValue (settings.on ? 1.0f : 0.0f);
        holdAmount.setCurrentAndTargetValue (0.0f);
        dryGain.setCurrentAndTargetValue (targetDry());
        wetGain.setCurrentAndTargetValue (targetWet());
        fbGain.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.2f, settings.feedback));
        timeNow = timeNext = targetTimeSamples();
        glide.reset (timeNow);
        reset();
    }

    void reset() noexcept
    {
        for (auto& l : lines)
            l.clear();
        for (auto& ch : diffusers)
            for (auto& d : ch)
                d.clear();
        for (auto& ch : filters)
            for (auto& f : ch)
                f.reset();
        for (auto& s : extraLp)
            s = 0.0f;
        lfoPhase = 0.0f;
        flutterPhase = 0.0f;
        drift = driftTarget = 0.0f;
        revPos = { 0.0f, 0.0f };
        xfade = 1.0f;
        duckEnv = 0.0f;
        duckGain.reset (1.0f);
        samplesSinceInput = 1 << 30;
        idle = true;
    }

    void setParams (const Settings& s) noexcept
    {
        settings = s;
        settings.mix = juce::jlimit (0.0f, 1.0f, s.mix);
        settings.mode = juce::jlimit (0, numModes - 1, s.mode);
        if (settings.mode == oldLofi)
            settings.mode = tape;
        settings.stereo = juce::jlimit (0, 2, s.stereo);
        settings.timeMs = juce::jlimit (kMinTimeMs, kMaxTimeMs, s.timeMs);
        feedGain.setTargetValue (s.on ? 1.0f : 0.0f);
        const bool holding = s.hold && s.on;
        holdAmount.setTargetValue (holding ? 1.0f : 0.0f);
        holdLoop.setTarget (holding ? 1.0f : 0.0f, holding ? 0.05f : juce::jmax (0.01f, s.release));
        dryGain.setTargetValue (targetDry());
        wetGain.setTargetValue (targetWet());
        fbGain.setTargetValue (juce::jlimit (0.0f, 1.2f, s.feedback));
    }

    bool isIdle() const noexcept { return idle; }
    float getWetLevel() const noexcept { return wetLevel.load (std::memory_order_relaxed); }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = juce::jmin (numChannels, 2);
        const bool feeding = settings.on || feedGain.isSmoothing();
        float inPeak = 0.0f;
        if (feeding)
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 0; i < numSamples; ++i)
                    inPeak = juce::jmax (inPeak, std::abs (audio[ch][i]));

        if (idle && (! feeding || inPeak < 1.0e-6f) && ! dryGain.isSmoothing() && ! wetGain.isSmoothing())
        {
            const float g = dryGain.getCurrentValue();
            if (std::abs (g - 1.0f) > 1.0e-6f)
                for (int ch = 0; ch < numChannels; ++ch)
                    juce::FloatVectorOperations::multiply (audio[ch], g, numSamples);
            feedGain.skip (numSamples);
            holdAmount.skip (numSamples);
            holdLoop.skip (numSamples);
            fbGain.skip (numSamples);
            tailGain = 1.0f;
            timeNow = timeNext = targetTimeSamples();
            glide.reset (timeNow);
            xfade = 1.0f;
            wetLevel.store (0.0f, std::memory_order_relaxed);
            return;
        }
        idle = false;
        updateBlockParameters();

        const int mode = settings.mode;
        const bool jump = mode == digital;                           // crossfade to a new time
        const bool isReverse = mode == reverse;
        const float target = targetTimeSamples();
        const float rateR = settings.stereo == dual ? kDualRatio : 1.0f;
        const float msToSamples = 0.001f * (float) sampleRate;
        const float driveGain = juce::Decibels::decibelsToGain (18.0f * effectiveDrive());
        const float invDrive = 1.0f / driveGain;
        const float wetMakeUp = std::sqrt (driveGain);
        const float headroom = mode == analog ? 0.8f : (mode == tape ? 0.9f : 1.2f);
        const float diffG = 0.72f * settings.diffuse;
        const bool diffusing = diffG > 0.001f;
        const float lfoInc = settings.modRateHz / (float) sampleRate;
        const float flutterInc = 6.3f / (float) sampleRate;
        const float modDepth = settings.mod * msToSamples * (mode == tape ? 2.2f : (mode == analog ? 2.6f : 1.6f));
        // tape and a worn cassette wander on their own (a little even at MOD 0); MOD adds more
        const float flutterDepth = mode == tape ? (0.1f + settings.mod) * 0.12f * msToSamples : 0.0f;
        const float driftDepth = mode == tape ? (0.1f + settings.mod) * 0.8f * msToSamples : 0.0f;

        // TRAILS off and switched off: the repeats fade out, -60 dB over RELEASE
        const bool cutting = ! settings.on && ! settings.trails;
        const float cutStep = std::pow (10.0f, -3.0f / (juce::jmax (0.01f, settings.release) * (float) sampleRate));

        float peak = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float dl = audio[0][i];
            const float dr = numChannels > 1 ? audio[1][i] : dl;
            const float feed = feedGain.getNextValue();
            // HOLD: the input stops at once; the loop's own gain comes back to FEEDBACK over RELEASE
            const float holdIn = holdAmount.getNextValue();
            const float hold = holdLoop.next();
            const float fb = fbGain.getNextValue() + hold * (1.0f - fbGain.getCurrentValue());
            const float inj = feed * (1.0f - holdIn);

            // ---- the time: crossfade (digital) or glide (tape, analog, reverse)
            if (jump)
            {
                if (xfade >= 1.0f && std::abs (target - timeNow) > 0.5f)
                {
                    timeNext = target;
                    xfade = 0.0f;
                }
            }
            else
            {
                timeNow = timeNext = glide.process (target);
            }

            // ---- modulation: LFO (+ tape flutter and a slow random drift)
            lfoPhase += lfoInc;
            if (lfoPhase >= 1.0f) lfoPhase -= 1.0f;
            flutterPhase += flutterInc;
            if (flutterPhase >= 1.0f) flutterPhase -= 1.0f;
            if ((i & 63) == 0 && driftDepth > 0.0f)
                driftTarget = rng.nextBipolar();
            drift += driftSmooth * (driftTarget - drift);
            float modL = 0.0f, modR = 0.0f;
            if (modDepth > 0.0f || flutterDepth > 0.0f || driftDepth > 0.0f)
            {
                const float a = swarm::kTwoPi * lfoPhase;
                const float shape = mode == analog ? 1.0f - 4.0f * std::abs (lfoPhase - 0.5f) : std::sin (a);          // triangle for the BBD
                const float shapeR = mode == analog ? 1.0f - 4.0f * std::abs (std::fmod (lfoPhase + 0.25f, 1.0f) - 0.5f) : std::cos (a);
                const float fl = flutterDepth * std::sin (swarm::kTwoPi * flutterPhase);
                modL = modDepth * (1.0f + shape) * 0.5f + fl + driftDepth * (1.0f + drift);
                modR = modDepth * (1.0f + (settings.stereo == mono ? shape : shapeR)) * 0.5f + fl + driftDepth * (1.0f + drift);
            }

            // ---- read the repeats
            float yL, yR;
            if (isReverse)
            {
                yL = readReverse (0, timeNow);
                yR = settings.stereo == mono ? yL : readReverse (1, timeNow * rateR);
            }
            else if (jump && xfade < 1.0f)
            {
                const float x = xfade;
                const float gOld = std::cos (x * swarm::kPi * 0.5f), gNew = std::sin (x * swarm::kPi * 0.5f);
                yL = gOld * lines[0].read (timeNow + modL) + gNew * lines[0].read (timeNext + modL);
                yR = gOld * lines[1].read (timeNow * rateR + modR) + gNew * lines[1].read (timeNext * rateR + modR);
                xfade = juce::jmin (1.0f, xfade + xfadeInc);
                if (xfade >= 1.0f)
                    timeNow = timeNext;
            }
            else
            {
                yL = lines[0].read (timeNow + modL);
                yR = lines[1].read (timeNow * rateR + modR);
            }

            // ---- what goes back on the line: the input and the repeats, coloured once per pass
            float wL, wR;
            if (settings.stereo == pingPong)
            {
                wL = 0.5f * (dl + dr) * inj + fb * yR;
                wR = fb * yL;
            }
            else if (settings.stereo == mono)
            {
                wL = wR = 0.5f * (dl + dr) * inj + fb * yL;
            }
            else
            {
                wL = dl * inj + fb * yL;
                wR = dr * inj + fb * yR;
            }

            float w[2] { wL, wR };
            const int nLines = settings.stereo == mono ? 1 : 2;
            for (int c = 0; c < nLines; ++c)
            {
                float s = w[c];
                const float raw = s;
                if (lowCutOn)
                    s = filters[(size_t) c][0].process (coeffs[0], s);
                if (highCutOn)
                    s = filters[(size_t) c][1].process (coeffs[1], s);
                if (mode == tape || mode == analog)
                {
                    auto& z = extraLp[(size_t) c];
                    z += extraLpCoeff * (s - z);
                    s = z;
                }
                if (diffusing)
                    for (auto& d : diffusers[(size_t) c])
                        s = d.process (s, diffG);
                // saturation: unity for small signals, DRIVE pushes into it (the wet is made up afterwards)
                s = headroom * softClip (s * driveGain / headroom) * invDrive;
                w[c] = raw + (1.0f - hold) * (s - raw);
            }
            if (nLines == 1)
                w[1] = w[0];

            const float wa = std::abs (w[0]) + std::abs (w[1]);
            if (! (wa < 64.0f))   // never let a NaN / runaway sit in the loop
                w[0] = w[1] = 0.0f;
            lines[0].push (w[0]);
            lines[1].push (w[1]);
            samplesSinceInput = wa > 3.0e-6f ? 0 : samplesSinceInput + 1;

            // ---- DUCK, the mix
            const float in = juce::jmax (std::abs (dl), std::abs (dr));
            duckEnv += (in > duckEnv ? duckAttack : duckRelease) * (in - duckEnv);
            float duckTarget = 1.0f;
            if (settings.duck > 0.0f)
            {
                const float over = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (duckEnv, -100.0f) + 48.0f) / 30.0f);
                duckTarget = juce::Decibels::decibelsToGain (-30.0f * settings.duck * over);
            }
            tailGain = cutting ? tailGain * cutStep : tailGain + tailRestore * (1.0f - tailGain);
            const float wg = wetGain.getNextValue() * duckGain.process (duckTarget) * wetMakeUp * tailGain;
            const float drg = dryGain.getNextValue();
            const float outL = yL * wg, outR = (settings.stereo == mono ? yL : yR) * wg;
            peak = juce::jmax (peak, std::abs (outL), std::abs (outR));
            if (numChannels == 2)
            {
                audio[0][i] = dl * drg + outL;
                audio[1][i] = dr * drg + outR;
            }
            else
            {
                audio[0][i] = dl * drg + 0.5f * (outL + outR);
            }
        }
        wetLevel.store (peak, std::memory_order_relaxed);
        if (cutting && tailGain > 0.0f && tailGain < 1.0e-3f)
        {
            // TRAILS off and faded: everything in the loop goes (the filters and diffusers too, or what they still
            // hold would feed the empty lines again and grow back past 100 % FEEDBACK); the block is idle
            reset();
            tailGain = 0.0f;
            return;
        }

        // idle once nothing has been written for longer than the line reaches back, and nothing comes in
        const float reach = (isReverse ? 2.0f : 1.0f) * juce::jmax (timeNow, timeNext) + 0.05f * (float) sampleRate;
        if (samplesSinceInput > (int) reach && peak < 3.0e-6f && (inPeak < 1.0e-6f || ! settings.on) && ! feedGain.isSmoothing())
        {
            for (auto& l : lines)
                l.clear();
            idle = true;
        }
    }

    /** The delay time in ms for a tempo division (quarter notes) at a tempo. */
    static float syncedMs (double beats, double bpm) noexcept
    {
        return (float) juce::jlimit ((double) kMinTimeMs, (double) kMaxTimeMs, beats * 60000.0 / juce::jmax (20.0, bpm));
    }

private:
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
            delay = juce::jlimit (2.0f, (float) (mask - 4), delay);
            const int d = (int) delay;
            const float frac = delay - (float) d;
            return swarm::hermite (at (d - 1), at (d), at (d + 1), at (d + 2), frac);
        }
    };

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

    /** REVERSE: two heads, half a window apart, each reading its window backwards under a sin^2 fade
        (the fades add up to 1). A head at p reads 2p back: the last window, played from its end. */
    float readReverse (int ch, float window) noexcept
    {
        window = juce::jlimit (8.0f, kMaxReverseMs * 0.001f * (float) sampleRate, window);
        auto& pos = revPos[(size_t) ch];
        pos += 1.0f;
        while (pos >= window)
            pos -= window;
        float y = 0.0f;
        for (int head = 0; head < 2; ++head)
        {
            float p = pos + 0.5f * window * (float) head;
            if (p >= window)
                p -= window;
            const float g = std::sin (swarm::kPi * p / window);
            y += g * g * lines[(size_t) ch].read (2.0f * p + 2.0f);
        }
        return y;
    }

    /** Smooth saturation: ~unity below 0.5, never above 1 (a rational tanh). */
    static float softClip (float x) noexcept
    {
        x = juce::jlimit (-3.0f, 3.0f, x);
        return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
    }

    float effectiveDrive() const noexcept
    {
        const float base = settings.mode == tape ? 0.22f : (settings.mode == analog ? 0.15f : 0.0f);
        return juce::jlimit (0.0f, 1.0f, base + settings.drive * (1.0f - base));
    }

    float targetTimeSamples() const noexcept
    {
        const float maxMs = settings.mode == reverse ? kMaxReverseMs : kMaxTimeMs;
        return juce::jlimit (kMinTimeMs, maxMs, settings.timeMs) * 0.001f * (float) sampleRate;
    }

    float targetDry() const noexcept { return settings.on ? juce::jmin (1.0f, 2.0f * (1.0f - settings.mix)) : 1.0f; }
    float targetWet() const noexcept { return juce::jmin (1.0f, 2.0f * settings.mix); }

    void updateBlockParameters() noexcept
    {
        float lo = settings.lowCutHz, hi = settings.highCutHz;
        const float timeMs = timeNow / (0.001f * (float) sampleRate);
        switch (settings.mode)
        {
            case tape:   lo = juce::jmax (lo, 45.0f); hi = juce::jmin (hi, 9000.0f); break;
            // the bucket brigade: fewer stages per ms the longer the time, so the darker
            case analog: hi = juce::jmin (hi, juce::jlimit (1600.0f, 9000.0f, 9000.0f * std::pow (80.0f / juce::jmax (80.0f, timeMs), 0.55f))); break;
            default: break;
        }
        // at the ends of their ranges the cuts are off: DIGITAL repeats are then exact copies
        lowCutOn = lo > 20.5f;
        highCutOn = hi < 19900.0f;
        coeffs[0] = swarm::EqBand::make (swarm::EqBand::Type::highPass, sampleRate, lo, 0.7071f, 0.0f);
        coeffs[1] = swarm::EqBand::make (swarm::EqBand::Type::lowPass, sampleRate, hi, 0.7071f, 0.0f);
        const float extraHz = settings.mode == tape ? 6500.0f : 7000.0f;
        extraLpCoeff = 1.0f - std::exp (-swarm::kTwoPi * juce::jmin (extraHz, (float) sampleRate * 0.45f) / (float) sampleRate);

        static constexpr float diffMs[2][4] { { 4.13f, 6.29f, 9.71f, 13.93f }, { 4.57f, 6.83f, 10.37f, 14.71f } };
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < 4; ++k)
                diffusers[(size_t) c][(size_t) k].delay = juce::jmax (1, (int) (diffMs[c][k] * 0.001f * (float) sampleRate));
    }

    double sampleRate = 44100.0;
    Settings settings;
    std::array<Line, 2> lines;
    std::array<std::array<AllPass, 4>, 2> diffusers;
    std::array<swarm::EqBand::Coeffs, 2> coeffs {};
    std::array<std::array<swarm::EqBand::State, 2>, 2> filters {};
    std::array<float, 2> extraLp {};
    float extraLpCoeff = 0.5f;
    bool lowCutOn = true, highCutOn = true;

    juce::SmoothedValue<float> feedGain, holdAmount, dryGain, wetGain, fbGain;
    swarm::Ramp holdLoop;                                         // the loop's HOLD: in at once, out over RELEASE
    float tailGain = 1.0f, tailRestore = 0.001f;
    swarm::OnePole glide, duckGain;
    float timeNow = 1000.0f, timeNext = 1000.0f, xfade = 1.0f, xfadeInc = 0.001f;
    float lfoPhase = 0.0f, flutterPhase = 0.0f, drift = 0.0f, driftTarget = 0.0f, driftSmooth = 0.001f;
    std::array<float, 2> revPos {};
    float duckEnv = 0.0f, duckAttack = 0.01f, duckRelease = 0.001f;
    swarm::FastRandom rng { 0x5EEDu };
    int samplesSinceInput = 1 << 30;
    bool idle = true;
    std::atomic<float> wetLevel { 0.0f };
};
