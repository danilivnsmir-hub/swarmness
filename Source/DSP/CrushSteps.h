#pragma once

#include <cmath>

/**
 * CRUSH's bit depth, with steps that follow a dying note down.
 *
 * Fixed steps suit a loud note. As it fades, fewer and fewer of them are left: the wave turns into ever narrower
 * pulses, the tail sweeps up from the note to several kHz and stops dead - a chirp at the end of every note. Here the
 * steps are the usual ones while the note is loud and shrink with its level below that, so the last of the tail has the
 * texture it had before and simply gets quieter.
 */
class CrushSteps
{
public:
    void prepare (double sampleRate) noexcept { fall = std::exp (-1.0f / (0.08f * (float) sampleRate)); reset(); }
    void reset() noexcept { env = 0.0f; }

    /** Every sample, also the ones a sample-and-hold skips. */
    void follow (float x) noexcept
    {
        const float a = std::abs (x);
        env = a > env ? a : a + fall * (env - a);
    }

    float quantise (float x, float step) const noexcept
    {
        const float q = step * std::fmin (1.0f, env * (1.0f / kLoud));
        const float s = std::fmin (q, env * (1.0f / kFewest));   // (never fewer than this many to the peak)
        return s > 1.0e-9f ? std::round (x / s) * s : x;
    }

private:
    static constexpr float kLoud = 0.1f, kFewest = 4.0f;   // -20 dBFS peak
    float env = 0.0f, fall = 0.9997f;
};
