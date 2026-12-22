#pragma once

#include "DSPUtils.h"
#include <cmath>

/** A brickwall at -0.5 dBFS: instant attack, 120 ms release, the channels linked. Below the ceiling it does nothing. */
class OutputLimiter
{
public:
    void prepare (double sampleRate) noexcept
    {
        release = (float) (1.0 - std::exp (-1.0 / (0.12 * sampleRate)));
        reset();
    }

    void reset() noexcept { gain = 1.0f; }

    /** It is holding the level down (or still letting go). */
    bool isWorking() noexcept
    {
        if (gain > 0.9999f)
            gain = 1.0f;
        return gain < 1.0f;
    }

    /** Returns the lowest gain in the block (1 = untouched). */
    float process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        constexpr float ceiling = 0.944f;
        float worst = 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                peak = sw::jmax (peak, std::abs (audio[ch][i]));
            const float needed = peak > ceiling ? ceiling / peak : 1.0f;
            if (needed < gain) gain = needed;                          // down at once
            else               gain += release * (needed - gain);      // back up slowly
            worst = sw::jmin (worst, gain);
            for (int ch = 0; ch < numChannels; ++ch)
                audio[ch][i] *= gain;
        }
        return worst;
    }

private:
    float gain = 1.0f, release = 0.001f;
};
