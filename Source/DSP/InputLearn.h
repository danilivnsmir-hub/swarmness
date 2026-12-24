#pragma once

#include "DSPUtils.h"
#include <algorithm>
#include <array>
#include <cmath>

/**
 * INPUT LEARN's ear: how loud the hard picking is, from the raw input.
 *
 * The playing is cut into 50 ms windows, and the level is the peak of the 4th loudest one: a knock on the strings or a
 * plug pushed in is one or two windows and does not count, while a few hard picks are enough. The target is where the
 * factory presets were levelled: a DI whose peaks reach -2 dBFS, its hard picks about -5.
 */
class InputLearn
{
public:
    static constexpr double kSeconds = 5.0;
    static constexpr float kTargetDb = -5.0f;
    static constexpr float kNothingPlayedDb = -50.0f;   // quieter than this is hiss and hum, not a guitar

    void start (double sampleRate) noexcept
    {
        windowLength = sw::jmax (1, (int) (0.05 * sampleRate));
        filled = 0;
        windowPeak = 0.0f;
        loudest = {};
    }

    /** One sample: the largest magnitude of the channels. */
    void push (float magnitude) noexcept
    {
        if (magnitude < 1.0e4f)   // (false for a NaN too)
            windowPeak = sw::jmax (windowPeak, magnitude);
        if (++filled < windowLength)
            return;
        if (windowPeak > loudest.back())
        {
            loudest.back() = windowPeak;
            std::sort (loudest.begin(), loudest.end(), [] (float a, float b) { return a > b; });
        }
        filled = 0;
        windowPeak = 0.0f;
    }

    float levelDb() const noexcept     { return 20.0f * std::log10 (sw::jmax (1.0e-6f, loudest.back())); }
    bool heardPlaying() const noexcept { return levelDb() > kNothingPlayedDb; }
    /** The INPUT gain that brings the playing to the target. */
    float gainDb() const noexcept      { return kTargetDb - levelDb(); }

private:
    int windowLength = 2400, filled = 0;
    float windowPeak = 0.0f;
    std::array<float, 4> loudest {};
};
