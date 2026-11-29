#pragma once

#include "DSPUtils.h"
#include <array>
#include <cmath>

/**
 * A single-sideband frequency shifter: every frequency moves by the same number of Hz, so harmonics stop being
 * harmonic - metallic, out of tune. In a feedback loop each pass moves them further: the endless climb (or fall)
 * of a barber's pole. A Hilbert pair (two chains of 2nd-order all-passes whose outputs stay 90 degrees apart over
 * the audio band; the classic polyphase IIR design) and a quadrature oscillator: out = I cos + Q sin (the upper side).
 */
class FrequencyShifter
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : chans)
            c = {};
        phase = 0.0;
    }

    /** One frame (numChannels <= 2) shifted by `hz` (negative = down). */
    void processFrame (float* frame, int numChannels, float hz) noexcept
    {
        phase += (double) hz / sampleRate;
        phase -= std::floor (phase);
        const float w = (float) (phase * (double) swarm::kTwoPi);
        const float co = std::cos (w), si = std::sin (w);
        for (int ch = 0; ch < numChannels && ch < 2; ++ch)
        {
            auto& c = chans[(size_t) ch];
            const float x = frame[ch];
            float i = x, q = x;
            for (size_t k = 0; k < 4; ++k)
            {
                i = c.a[k].process (i, kPathI[k]);
                q = c.b[k].process (q, kPathQ[k]);
            }
            // the in-phase path one sample later
            const float iDelayed = c.iz;
            c.iz = i;
            frame[ch] = iDelayed * co + q * si;
        }
    }

private:
    /** y[n] = a^2 (x[n] + y[n-2]) - x[n-2] */
    struct AllPass2
    {
        float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
        float process (float x, float a2) noexcept
        {
            const float y = a2 * (x + y2) - x2;
            x2 = x1; x1 = x;
            y2 = y1; y1 = y;
            return y;
        }
    };
    struct Channel
    {
        std::array<AllPass2, 4> a {}, b {};
        float iz = 0.0f;
    };

    static constexpr float kPathI[4] { (float) (0.6923878 * 0.6923878), (float) (0.9360654322959 * 0.9360654322959),
                                       (float) (0.9882295226860 * 0.9882295226860), (float) (0.9987488452737 * 0.9987488452737) };
    static constexpr float kPathQ[4] { (float) (0.4021921162426 * 0.4021921162426), (float) (0.8561710882420 * 0.8561710882420),
                                       (float) (0.9722909545651 * 0.9722909545651), (float) (0.9952884791278 * 0.9952884791278) };

    double sampleRate = 48000.0, phase = 0.0;
    std::array<Channel, 2> chans {};
};
