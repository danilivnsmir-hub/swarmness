#pragma once

#include "DSPUtils.h"
#include "ModWave.h"
#include <cmath>
#include <vector>

/** A second take: one side hears the guitar a few ms later, the gap wandering slowly (a few cents of drift). */
class DoubleTracker
{
public:
    void prepare (double sampleRate)
    {
        fs = (float) sampleRate;
        line.assign ((size_t) sw::nextPowerOfTwo ((int) (0.05 * sampleRate) + 8), 0.0f);
        walkCoeff = modwave::RandomWalk::coeffFor (0.25f, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        std::fill (line.begin(), line.end(), 0.0f);
        pos = 0;
        delay = 0.0f;
        walk.reset();
    }

    /** amount 0..1: up to 12 ms late, wandering +/- 3 ms. */
    void process (float* audio, int numSamples, float amount) noexcept
    {
        const int size = (int) line.size();
        if (size == 0)
            return;
        const int mask = size - 1;
        const float msToSamples = 0.001f * fs;
        const float glide = 1.0f - std::exp (-1.0f / (0.05f * fs));   // turned: no zipper
        for (int i = 0; i < numSamples; ++i)
        {
            line[(size_t) pos] = audio[i];
            phase += 0.25f / fs;
            if (phase >= 1.0f)
            {
                phase -= 1.0f;
                walk.next (rng);
            }
            const float wander = walk.process (walkCoeff);
            const float target = amount * (12.0f + 3.0f * wander) * msToSamples;
            delay += glide * (target - delay);
            if (delay > 0.01f)
            {
                const float at = (float) pos - delay;
                const float fl = std::floor (at);
                const int i1 = (int) fl;
                audio[i] = swarm::hermite (line[(size_t) ((i1 - 1) & mask)], line[(size_t) (i1 & mask)],
                                           line[(size_t) ((i1 + 1) & mask)], line[(size_t) ((i1 + 2) & mask)], at - fl);
            }
            pos = (pos + 1) & mask;
        }
    }

private:
    std::vector<float> line;
    int pos = 0;
    float fs = 48000.0f, delay = 0.0f, phase = 0.0f, walkCoeff = 0.0f;
    modwave::RandomWalk walk;
    swarm::FastRandom rng { 0xD0B1Eu };
};
