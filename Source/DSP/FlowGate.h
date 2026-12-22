#pragma once

#include "DSPUtils.h"

#include <optional>
#include <vector>

/**
 * WINGS: a rhythm engine on a step pattern.
 *
 * One cycle (SPEED in Hz, or DIV of the host tempo when synced) is cut into 1 .. 16 steps, each
 * with its own level - a pattern tremolo. The default pattern (2 steps: on, off) is the plain
 * square / sine of the old gate.
 *
 *  Hard   : every step holds its level, ~1.5 ms raised-cosine edges between steps (tight but
 *           click-free stutter)
 *  Smooth : a cosine glide from each step's level to the next (a tremolo shaped by the pattern)
 *
 * Edited levels glide over ~5 ms, so painting the pattern while it plays doesn't click.
 * Runs free, or locks to the host tempo and bar position when synced.
 *
 * What the pattern drives (MODE):
 *  TREMOLO : the level (as it always was - a gate with HARD)
 *  PAN     : where the sound sits: a step at 0 is hard left, 1 hard right, in between the middle (AMOUNT = how wide)
 *  FILTER  : a resonant low-pass: a step at 1 is open, at 0 closed down by AMOUNT x 7 octaves
 *  STUTTER : the level, and an ACTION per step - PLAY (the live sound), REPEAT (the first SLICE of the step
 *            looped), REVERSE (the step before, backwards), HALF (an octave down, half speed), STOP (a tape
 *            stop over the step), SCATTER (one of them at random, every time round)
 * HOLD (any mode): the last SLICE loops for as long as it is held - the stutter button.
 * Every jump between sources is a 2.5 ms cross-fade.
 */
class FlowGate
{
public:
    static constexpr int kMaxSteps = swarm::StepPattern::kMaxSteps;

    /** Ready-made patterns (ParamChoices::wingFills names them in this order). */
    enum Mode : int { tremolo = 0, pan, filter, stutter, numModes };
    enum Action : int { actPlay = 0, actRepeat, actReverse, actHalf, actStop, actScatter, numActions };

    enum Fill : int { fillPulse = 0, fillOffbeat, fillGallop, fillTriplet, fillRampUp, fillRampDown, fillStutter, fillGlitch,
                      fillRoll, fillReverseEnd, fillStopEnd, fillScatter, numFills };   // (the last four: STUTTER's actions)
    static swarm::StepPattern makeFill (int fill) noexcept
    {
        swarm::StepPattern p;
        p.move.fill (actPlay);   // (the STUTTER actions; HIVE's moves default to up)
        auto acts = [&p] (std::initializer_list<int> a) { int k = 0; for (auto v : a) p.move[(size_t) k++ % kMaxSteps] = v; };
        auto set = [&p] (int n, std::initializer_list<float> levels)
        {
            p.numSteps = n;
            int k = 0;
            for (auto l : levels) p.level[(size_t) k++ % kMaxSteps] = l;
        };
        switch (fill)
        {
            case fillOffbeat:  set (2, { 0, 1 }); break;
            case fillGallop:   set (4, { 1, 0, 1, 1 }); break;
            case fillTriplet:  set (3, { 1, 1, 0 }); break;
            case fillRampUp:   set (8, { 0.15f, 0.3f, 0.45f, 0.6f, 0.75f, 0.9f, 1, 1 }); break;
            case fillRampDown: set (8, { 1, 1, 0.9f, 0.75f, 0.6f, 0.45f, 0.3f, 0.15f }); break;
            case fillStutter:  set (8, { 1, 0, 1, 0, 1, 1, 0, 0 }); break;
            case fillGlitch:   set (16, { 1, 0.8f, 0, 1, 0.6f, 0, 1, 0.7f, 1, 0, 0.5f, 1, 0, 1, 0.7f, 0.9f }); break;
            case fillRoll:       set (8, { 1, 1, 1, 1, 1, 1, 1, 1 });  acts ({ 0, 0, 0, 0, 0, 0, actRepeat, actRepeat }); break;
            case fillReverseEnd: set (4, { 1, 1, 1, 1 });              acts ({ 0, 0, 0, actReverse }); break;
            case fillStopEnd:    set (4, { 1, 1, 1, 1 });              acts ({ 0, 0, 0, actStop }); break;
            case fillScatter:    set (8, { 1, 1, 1, 1, 1, 1, 1, 1 });  acts ({ 0, actScatter, actScatter, 0, actScatter, actScatter, actScatter, actScatter }); break;
            case fillPulse:
            default:           set (2, { 1, 0 }); break;
        }
        return p;
    }

    void prepare (double sr)
    {
        sampleRate = sr;
        // the stutter's memory: 4 s (REVERSE reads a whole step back, HALF a whole step behind)
        recSize = sw::nextPowerOfTwo ((int) std::ceil (sr * 4.0) + 8);
        recMask = recSize - 1;
        for (auto* bufs : { &rec, &held })
            for (auto& r : *bufs)
                r.assign ((size_t) recSize, 0.0f);
        engage.reset (sr, 0.02);
        engage.setCurrentAndTargetValue (0.0f);
        fadeLen = juce::jmax (8, (int) (0.0025 * sr));
        for (auto& f : lowPass)
            f.setType (swarm::SVF::Type::lowPass);
        amountSmoothed.reset (sr, 0.02);
        amountSmoothed.setCurrentAndTargetValue (0.0f);
        shapeBlend.reset (sr, 0.03);
        shapeBlend.setCurrentAndTargetValue (hard ? 1.0f : 0.0f);
        levelGlide = (float) (1.0 - std::exp (-1.0 / (0.005 * sr)));
        reset();
    }

    void reset()
    {
        phase = 0.0;
        levelNow = pattern.level;
        for (auto& r : rec)
            std::fill (r.begin(), r.end(), 0.0f);
        now = 0;
        lastStep = -1;
        patternRestarted = false;
        cur = prev = {};
        fade = 0;
        holding = false;
        for (auto& f : lowPass)
            f.reset();
        lastCutoff = -1.0f;
    }

    void setMode (int m) noexcept { mode = juce::jlimit (0, numModes - 1, m); }
    int getMode() const noexcept { return mode; }
    /** STUTTER's action per step (Action). */
    void setActions (const std::array<int, kMaxSteps>& a) noexcept { actions = a; }
    /** REPEAT / HOLD loop length in samples (0 = a whole step). */
    void setSliceSamples (int n) noexcept { sliceSamples = juce::jmax (0, n); }
    void setHold (bool h) noexcept { holdWanted = h; }
    /** On / off for PAN, FILTER and STUTTER (a 20 ms fade; TREMOLO fades by its AMOUNT). */
    void setEngaged (bool e) noexcept { engage.setTargetValue (e ? 1.0f : 0.0f); }

    /** While the block is not processed: keeps the stutter's memory listening (so HOLD has something to loop). */
    void listen (const float* const* audio, int numChannels, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const auto w = (size_t) (now & recMask);
            rec[0][w] = audio[0][i];
            rec[1][w] = audio[numChannels > 1 ? 1 : 0][i];
            ++now;
        }
    }

    /** amount in [0, 1] */
    void setParams (float amount01, bool hardMode) noexcept
    {
        hard = hardMode;
        amountSmoothed.setTargetValue (amount01);
        shapeBlend.setTargetValue (hardMode ? 1.0f : 0.0f);
    }

    /** The step pattern (levels and length; moves are ignored). */
    void setPattern (const swarm::StepPattern& p) noexcept
    {
        pattern.numSteps = juce::jlimit (1, kMaxSteps, p.numSteps);
        for (int k = 0; k < kMaxSteps; ++k)
            pattern.level[(size_t) k] = juce::jlimit (0.0f, 1.0f, p.level[(size_t) k]);
    }

    /** Free-running rate (one pattern per cycle). */
    void setRateHz (float hz) noexcept { cyclesPerSample = hz / sampleRate; }

    /** Tempo-synced: phase is derived from the host's PPQ position when available. */
    void setSynced (double cycleLengthInBeats, double bpm, std::optional<double> ppqAtBlockStart) noexcept
    {
        const double cyclesPerBeat = 1.0 / juce::jmax (1.0e-6, cycleLengthInBeats);
        cyclesPerSample = cyclesPerBeat * bpm / 60.0 / sampleRate;

        if (ppqAtBlockStart.has_value())
        {
            const double p = *ppqAtBlockStart * cyclesPerBeat;
            const double now01 = p - std::floor (p);
            if (now01 < phase - 0.5)
                patternRestarted = true;   // the bar line fell between two blocks
            phase = now01;
        }
    }

    bool isIdle() const noexcept
    {
        return amountSmoothed.getCurrentValue() <= 0.0f && ! amountSmoothed.isSmoothing()
            && (mode == tremolo || (engage.getCurrentValue() <= 0.0f && ! engage.isSmoothing())) && ! holdWanted && ! holding && fade == 0;
    }

    /** The step playing now (for the editor). */
    int getCurrentStep() const noexcept { return juce::jlimit (0, pattern.numSteps - 1, (int) (phase * pattern.numSteps)); }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        const int n = pattern.numSteps;
        stepLen = juce::jmax (16.0, 1.0 / juce::jmax (1.0e-9, cyclesPerSample * n));
        // edge width in steps (1.5 ms), at most 40 % of a step
        const float edge = juce::jmin (0.4f, (float) juce::jmax (1.0e-4, 0.0015 * sampleRate * cyclesPerSample * n));

        for (int i = 0; i < numSamples; ++i)
        {
            const float amount = amountSmoothed.getNextValue();
            const float blend  = shapeBlend.getNextValue();
            for (int k = 0; k < n; ++k)
                levelNow[(size_t) k] += levelGlide * (pattern.level[(size_t) k] - levelNow[(size_t) k]);

            const float pos = (float) phase * (float) n;
            const int k = juce::jmin (n - 1, (int) pos);
            const float frac = pos - (float) k;
            const float prev = levelNow[(size_t) ((k + n - 1) % n)], cur = levelNow[(size_t) k], next = levelNow[(size_t) ((k + 1) % n)];

            const float smooth = cur + (next - cur) * (0.5f - 0.5f * std::cos (swarm::kPi * frac));
            const float square = frac < edge ? prev + (cur - prev) * (0.5f - 0.5f * std::cos (swarm::kPi * frac / edge)) : cur;

            const float shape = smooth + blend * (square - smooth);
            const float gain  = 1.0f - amount * (1.0f - shape);

            if (mode == tremolo && ! holding && ! holdWanted && fade == 0)
            {
                record (audio, numChannels, i);   // (the input: HOLD loops what was played, not the gate)
                for (int c = 0; c < numChannels; ++c)
                    audio[c][i] *= gain;
            }
            else
                processSample (audio, numChannels, i, k, shape, gain, amount);

            phase += cyclesPerSample;
            if (phase >= 1.0)
            {
                phase -= std::floor (phase);
                patternRestarted = true;
            }
        }
    }

private:
    /** Where a stutter source reads from: the live input, or the memory in one of the action's ways. */
    struct Source
    {
        int kind = actPlay;
        juce::int64 t0 = 0;      // when it started (in the memory's clock)
        juce::int64 start = 0;   // where it reads from
        int len = 0;             // loop length (REPEAT / HOLD) or step length (STOP)
        bool fromHeld = false;   // HOLD: the slice kept in `held` (the memory goes round under a long hold)
    };

    void record (float* const* audio, int numChannels, int i) noexcept
    {
        const auto w = (size_t) (now & recMask);
        rec[0][w] = audio[0][i];
        rec[1][w] = audio[numChannels > 1 ? 1 : 0][i];
        ++now;
    }

    float readAt (int c, double pos) const noexcept
    {
        const double fl = std::floor (pos);
        const auto i1 = (juce::int64) fl;
        const float frac = (float) (pos - fl);
        const auto& b = rec[(size_t) c];
        auto at = [&] (juce::int64 k) { return b[(size_t) (k & recMask)]; };
        if (frac == 0.0f)
            return at (i1);
        return swarm::hermite (at (i1 - 1), at (i1), at (i1 + 1), at (i1 + 2), frac);
    }

    /** One sample of a source; `nowIndex` is the sample being played (already in the memory). */
    float sourceSample (const Source& s, int c, juce::int64 nowIndex, float live) const noexcept
    {
        const double t = (double) (nowIndex - s.t0);
        switch (s.kind)
        {
            case actRepeat:
            {
                const juce::int64 L = juce::jmax (1, s.len);
                const juce::int64 ti = nowIndex - s.t0;
                const juce::int64 x = ti % L;
                auto at = [&] (juce::int64 k) { return s.fromHeld ? held[(size_t) c][(size_t) k] : readAt (c, (double) (s.start + k)); };
                const float looped = at (x);
                if (ti >= L && x < fadeLen)   // the loop's seam: from where the last pass would go on, into the start again
                {
                    const float w = 0.5f - 0.5f * std::cos (swarm::kPi * (float) x / (float) fadeLen);
                    return at (L + x) * (1.0f - w) + looped * w;
                }
                return looped;
            }
            case actReverse: return readAt (c, (double) s.start - 1.0 - t);
            case actHalf:    return readAt (c, (double) s.start + 0.5 * t);
            case actStop:
            {
                const double L = juce::jmax (1, s.len);
                const double tt = juce::jmin (t, L);
                const float speed = (float) (1.0 - tt / L);
                const float g = juce::jmin (1.0f, 3.0f * speed);   // (the level sinks with the speed)
                return readAt (c, (double) s.start + tt - tt * tt / (2.0 * L)) * g * g;
            }
            default:         return live;
        }
    }

    Source sourceFor (int action, juce::int64 at) noexcept
    {
        if (action == actScatter)
        {
            const float r = rng.nextFloat();
            action = r < 0.4f ? actPlay : (r < 0.65f ? actRepeat : (r < 0.8f ? actReverse : (r < 0.92f ? actHalf : actStop)));
        }
        Source s;
        s.kind = action;
        s.t0 = at;
        s.start = at;
        const int step = (int) stepLen;
        s.len = action == actStop ? step : juce::jmin (step, sliceSamples > 0 ? sliceSamples : step);
        return s;
    }

    void switchTo (const Source& next) noexcept
    {
        if (next.kind == actPlay && cur.kind == actPlay && fade == 0)
            return;   // live to live: nothing to fade
        prev = cur;
        cur = next;
        fade = fadeLen;
    }

    void processSample (float* const* audio, int numChannels, int i, int step, float shape, float gain, float amount) noexcept
    {
        const float on = engage.getNextValue();
        float x[2] { audio[0][i], audio[numChannels > 1 ? 1 : 0][i] };
        record (audio, numChannels, i);
        const juce::int64 idx = now - 1;

        // the source: HOLD, else (STUTTER) the step's action
        if (holdWanted != holding)
        {
            holding = holdWanted;
            if (holding)
            {
                Source h;
                h.kind = actRepeat;
                h.len = juce::jlimit (32, recSize - fadeLen - 8, sliceSamples > 0 ? sliceSamples : (int) stepLen);
                h.fromHeld = true;
                h.t0 = idx;
                h.start = idx - h.len;   // the slice just played, at once
                switchTo (h);
            }
            else
            {
                Source back = mode == stutter && lastStep >= 0 ? sourceFor (actions[(size_t) lastStep], stepStart) : Source {};
                if (back.kind == actScatter) back.kind = actPlay;
                switchTo (back);
            }
        }
        // the slice is copied while its first pass (and the seam after it) plays - let go early, while it fades out too
        if (const auto& h = cur.fromHeld ? cur : prev; h.fromHeld && (cur.fromHeld || fade > 0))
            if (const auto k = idx - h.t0; k < h.len + fadeLen)
                for (size_t c = 0; c < 2; ++c)
                    held[c][(size_t) k] = rec[c][(size_t) ((h.start + k) & recMask)];

        // a new step - with a pattern of one step, every time round
        const bool again = patternRestarted && pattern.numSteps == 1;
        patternRestarted = false;
        if (step != lastStep || again)
        {
            lastStep = step;
            stepStart = idx;
            if (! holding && mode == stutter)
                switchTo (sourceFor (actions[(size_t) step], idx));
            else if (! holding && cur.kind != actPlay)
                switchTo (Source { actPlay, idx, idx, 0 });
        }

        float y[2];
        for (int c = 0; c < 2; ++c)
        {
            float v = sourceSample (cur, c, idx, x[c]);
            if (fade > 0)
            {
                const float w = 0.5f - 0.5f * std::cos (swarm::kPi * (float) (fadeLen - fade) / (float) fadeLen);
                v = sourceSample (prev, c, idx, x[c]) * (1.0f - w) + v * w;
            }
            y[c] = v;
        }
        if (fade > 0)
            --fade;

        switch (mode)
        {
            case pan:
            {
                const float pos = amount * (2.0f * shape - 1.0f);
                const float th = (pos + 1.0f) * swarm::kPi * 0.25f;
                y[0] *= 1.0f + on * (1.41421356f * std::cos (th) - 1.0f);
                y[1] *= 1.0f + on * (1.41421356f * std::sin (th) - 1.0f);
                break;
            }
            case filter:
            {
                const float hz = 18000.0f * std::exp2 (-(1.0f - shape) * amount * 7.0f);
                if (std::abs (hz - lastCutoff) > lastCutoff * 0.002f)
                {
                    lastCutoff = hz;
                    for (auto& f : lowPass)
                        f.setParams (sampleRate, hz, 2.2f);
                }
                for (int c = 0; c < 2; ++c)
                    y[c] += on * (lowPass[(size_t) c].process (y[c]) - y[c]);
                break;
            }
            case stutter:
                for (auto& v : y)
                    v *= gain;
                break;
            default:   // TREMOLO with HOLD
                for (auto& v : y)
                    v *= gain;
                break;
        }

        // STUTTER's actions fade in and out with the block (PAN / FILTER fade above); HOLD always plays
        if (mode == stutter && ! holding)
            for (int c = 0; c < 2; ++c)
                y[c] = x[c] + on * (y[c] - x[c]);

        audio[0][i] = y[0];
        if (numChannels > 1)
            audio[1][i] = y[1];
    }

    int mode = tremolo;
    std::array<int, kMaxSteps> actions {};
    int sliceSamples = 0, fadeLen = 120, fade = 0, lastStep = -1, recSize = 0;
    juce::int64 recMask = 0, now = 0, stepStart = 0;
    double stepLen = 1000.0;
    bool holdWanted = false, holding = false;
    std::array<std::vector<float>, 2> rec, held;
    bool patternRestarted = false;
    Source cur, prev;
    std::array<swarm::SVF, 2> lowPass;
    float lastCutoff = -1.0f;
    swarm::FastRandom rng { 0x77196Fu };
    juce::SmoothedValue<float> engage;

    double sampleRate = 44100.0;
    double phase = 0.0, cyclesPerSample = 4.0 / 44100.0;
    bool hard = true;
    swarm::StepPattern pattern { 2, { 1, 0 }, {} };
    std::array<float, kMaxSteps> levelNow { 1, 0 };
    float levelGlide = 0.005f;
    juce::SmoothedValue<float> amountSmoothed, shapeBlend;
};
