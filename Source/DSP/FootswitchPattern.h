#pragma once

#include "DSPUtils.h"
#include <array>
#include <cmath>
#include <optional>

/** A pick on the strings: the level jumps over what was ringing. */
class PickDetector
{
public:
    void prepare (double sampleRate) noexcept
    {
        fall = std::exp (-1.0f / (float) (0.030 * sampleRate));
        follow = 1.0f - std::exp (-1.0f / (float) (0.045 * sampleRate));
        minGap = (int) (0.07 * sampleRate);
        reset();
    }

    void reset() noexcept
    {
        fast = slow = 0.0f;
        sinceLast = 1 << 24;
        armed = true;
    }

    /** One sample (its magnitude): true on the sample a pick is heard. */
    bool push (float magnitude) noexcept
    {
        if (! (magnitude < 1.0e4f))   // (a NaN too)
            magnitude = 0.0f;
        fast = magnitude > fast ? magnitude : fast * fall;
        slow += follow * (fast - slow);
        sinceLast = sw::jmin (sinceLast + 1, 1 << 24);
        if (fast < slow * 1.25f)
            armed = true;
        if (! armed || sinceLast < minGap || fast < kFloor || fast < slow * 1.7f)
            return false;
        armed = false;
        sinceLast = 0;
        return true;
    }

private:
    static constexpr float kFloor = 0.01f;   // -40 dBFS: hiss and fingers on the strings are no pick
    float fall = 0.999f, follow = 0.001f, fast = 0.0f, slow = 0.0f;
    int minGap = 3360, sinceLast = 1 << 24;
    bool armed = true;
};

/**
 * AUTO: a step pattern that presses the footswitches (SHIFT A / B, VENOM, STING).
 *
 * The caller asks for the next slice of the block: advance() says how many samples the present step still covers and
 * pressed() which switches it holds, so every step starts on its exact sample whatever the host's block size.
 */
class FootswitchPattern
{
public:
    static constexpr int maxSteps = 16;
    enum Switch { shiftA = 1, shiftB = 2, venom = 4, sting = 8 };
    enum Run { always = 0, onPick, whileHeld };

    struct Settings
    {
        bool on = false;
        int run = always;
        int numSteps = 8;
        double stepSamples = 12000.0;
        std::array<int, maxSteps> steps {};    // Switch bits
        bool held = false;                     // whileHeld: a footswitch is down
        std::optional<double> songStep;        // always: where the song is, in steps (the host is playing)
    };

    void prepare (double sampleRate) noexcept { picks.prepare (sampleRate); reset(); }

    void reset() noexcept
    {
        picks.reset();
        running = wasOn = triggered = false;
        phase = 0.0;
        current = -1;
        mask = 0;
    }

    /** The next slice of x (numSamples left of it): 1 .. numSamples samples that share pressed(). */
    int advance (const Settings& s, const float* const* x, int numChannels, int numSamples) noexcept
    {
        if (! s.on)
        {
            if (wasOn)
                reset();
            return numSamples;
        }
        const int steps = sw::jlimit (1, maxSteps, s.numSteps);
        const double length = sw::jmax (16.0, s.stepSamples);
        if (! wasOn)
        {
            running = false;
            phase = 0.0;
        }
        wasOn = true;

        if (s.run == always)
        {
            running = true;
            if (s.songStep.has_value())
                phase = *s.songStep;
        }
        else if (s.run == whileHeld)
        {
            if (s.held && ! running)
                phase = 0.0;
            running = s.held;
        }
        else if (lastRun != onPick)
        {
            running = false;   // (it waits for the first pick)
        }
        lastRun = s.run;

        // PICK: up to the pick the old state goes on; the slice that starts with it starts the pattern
        int slice = numSamples;
        if (s.run == onPick)
        {
            if (running && std::floor (phase + kEdge) >= steps)
                running = false;   // one pass per pick
            int i = 0;
            if (triggered)
            {
                triggered = false;
                startPass();
                i = 1;   // (this sample was heard already)
            }
            for (const int n = sw::jmin (numSamples, samplesToNextStep (length)); i < n; ++i)
            {
                float m = std::abs (x[0][i]);
                for (int ch = 1; ch < numChannels; ++ch)
                    m = sw::jmax (m, std::abs (x[ch][i]));
                if (! picks.push (m))
                    continue;
                if (i > 0)
                {
                    triggered = true;
                    break;
                }
                startPass();
            }
            slice = i;   // (what was listened to)
        }

        if (! running)
        {
            current = -1;
            mask = 0;
            return slice;
        }
        const double at = std::floor (phase + kEdge);
        current = (int) (at - std::floor (at / steps) * steps);
        mask = s.steps[(size_t) current];
        const int n = sw::jmin (slice, samplesToNextStep (length));
        phase += n / length;
        return n;
    }

    /** The switches the present slice holds (Switch bits), and its step (-1: the pattern is not running). */
    int pressed() const noexcept { return mask; }
    int step() const noexcept    { return current; }
    /** HOLD: the steps play in place of the switch that is held. */
    bool replacesFoot() const noexcept { return wasOn && lastRun == whileHeld; }

private:
    static constexpr double kEdge = 1.0e-6;

    void startPass() noexcept { running = true; phase = 0.0; }

    int samplesToNextStep (double length) const noexcept
    {
        if (! running)
            return 1 << 30;
        const double left = (std::floor (phase + kEdge) + 1.0 - phase) * length;
        return (int) sw::jlimit (1.0, 1.0e9, std::ceil (left - 1.0e-3));
    }

    PickDetector picks;
    bool running = false, wasOn = false, triggered = false;
    int lastRun = -1, current = -1, mask = 0;
    double phase = 0.0;
};
