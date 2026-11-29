#pragma once

#include <JuceHeader.h>
#include <vector>

/** HONEY: what comes in and what goes out, on a -48 .. 0 dB scale. */
namespace CompGraph
{
    struct Sample { float in = 0.0f; float grDb = 0.0f; };   // linear input peak, gain reduction in dB (>= 0)
    float level (float linear);                              // 0..1, 0 for silence or NaN
    float outLevel (const Sample&);                          // the input turned down by grDb, never above it
    float thresholdLevel (float sustain01);                  // where SUSTAIN starts to squeeze
}

/** WINGS / HIVE: the steps share the width, whatever their number. */
namespace StepGraph
{
    /** Step i of n across the bars. */
    juce::Rectangle<float> slot (juce::Rectangle<float> bars, int i, int n);
    /** The step under x, clamped to 0 .. n-1. */
    int stepAt (juce::Rectangle<float> bars, int n, float x);
    /** The modulation the steps make, as points across the bars (high level = high on screen); soft (0..1) eases
        each step's start out of the one before (WINGS with HARD off). */
    std::vector<juce::Point<float>> modulation (const std::vector<float>& levels, float soft, juce::Rectangle<float> bars, int pointsPerStep = 24);
}

/** The live graphs' clock: restarts on a pluck (a jump in the input's peak), not on a held note or on noise. */
struct PluckClock
{
    void feed (float peak, double nowSeconds)
    {
        if (! std::isfinite (peak))
            peak = 0.0f;
        if (peak > 0.03f && peak > slow * 2.2f && nowSeconds - last > 0.12)
            last = nowSeconds;
        slow = slow * 0.85f + peak * 0.15f;
    }
    /** Seconds since the last pluck (huge before the first). */
    float secondsSince (double nowSeconds) const { return last < -1.0e8 ? 1.0e9f : (float) (nowSeconds - last); }
    double last = -1.0e9;
    float slow = 0.0f;
};

/** The geometry the graphs draw, as pure functions (the tests call them without painting). */
namespace HauntGraph
{
    struct Settings { int mode = 0, stereo = 0; float feedback = 0.4f; bool hold = false; float timeS = 0.38f; };
    /** One repeat: when, how loud (linear), where (0 left / top, 1 right / bottom, -1 both: MONO), which pass. */
    struct Repeat { float t = 0.0f; float gain = 1.0f; int lane = 0; int n = 1; };

    /** The time line's length for a delay time: clamp (6.5 x time, 0.8 s, 8 s). */
    float span (float timeS);
    /** The repeats on screen: at most 64, louder than -36 dB. */
    std::vector<Repeat> repeats (const Settings&);
    /** 0..1 on a dB scale: 0 dB -> 1, -36 dB -> 0. */
    float height (float gain);
    /** One repeat's outline (n = 0: the dry pluck) starting at x0 (REVERSE: ending there), pxPerS across, around the
        centre line midY; amp = the lane's full height; lane 0 upwards, 1 downwards, -1 both. */
    juce::Path shape (int mode, int n, float x0, float pxPerS, float midY, float amp, int lane, float gain,
                      float minX = -1.0e9f, float maxX = 1.0e9f);   // kept inside minX .. maxX (the plot)
}
