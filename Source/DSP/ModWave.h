#pragma once

#include "DSPUtils.h"

/** SWARM's LFO shapes. Phase 0..1 gives -1..1, every shape starting at 0 and rising like a sine
    (so a change of WAVE does not jump). Edges are rounded: a delay line swept by a hard edge clicks. */
namespace modwave
{
    enum Wave { sine = 0, triangle, square, rampUp, rampDown, random, numWaves };

    inline float shape (int wave, float ph) noexcept
    {
        switch (wave)
        {
            case triangle:
                return ph < 0.25f ? 4.0f * ph : (ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f);
            case square:
            {
                static const float norm = 1.0f / std::tanh (6.0f);
                return std::tanh (6.0f * std::sin (swarm::kTwoPi * ph)) * norm;
            }
            case rampUp:
            case rampDown:
            {
                // a rise over 92 % of the cycle and a quick (but not instant) fall
                float u = ph + 0.5f;
                u -= std::floor (u);
                const float v = u < 0.92f ? -1.0f + 2.0f * u / 0.92f : 1.0f - 2.0f * (u - 0.92f) / 0.08f;
                return wave == rampUp ? v : -v;
            }
            default:
                return std::sin (swarm::kTwoPi * ph);
        }
    }

    /** RANDOM: a new level every cycle, glided to (two one-poles, about a quarter of the cycle). */
    struct RandomWalk
    {
        float target = 0.0f, a = 0.0f, b = 0.0f;
        void reset() noexcept { target = a = b = 0.0f; }
        void next (swarm::FastRandom& rng) noexcept { target = rng.nextBipolar(); }
        float process (float coeff) noexcept
        {
            a += coeff * (target - a);
            b += coeff * (a - b);
            return b;
        }
        /** The glide coefficient for an LFO at rateHz. */
        static float coeffFor (float rateHz, double sampleRate) noexcept
        {
            return 1.0f - std::exp (-14.0f * rateHz / (float) sampleRate);
        }
    };
}
