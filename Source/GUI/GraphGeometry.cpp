#include "GraphGeometry.h"
#include "../DSP/HauntBlock.h"
#include "../DSP/HoneyBlock.h"

namespace CompGraph
{
    float level (float lin)
    {
        if (! (lin > 0.0f) || ! std::isfinite (lin))
            return 0.0f;
        return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (lin, -100.0f) + 48.0f) / 48.0f);
    }

    float outLevel (const Sample& s)
    {
        const float gr = std::isfinite (s.grDb) ? juce::jmax (0.0f, s.grDb) : 0.0f;
        return juce::jmin (level (s.in), level (s.in * juce::Decibels::decibelsToGain (-gr)));
    }

    float thresholdLevel (float sustain01)
    {
        return level (juce::Decibels::decibelsToGain (HoneyBlock::thresholdDb (juce::jlimit (0.0f, 1.0f, sustain01))));
    }
}

namespace HauntGraph
{
    float span (float timeS) { return juce::jlimit (0.8f, 8.0f, timeS * 6.5f); }

    float height (float gain)
    {
        return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain, -100.0f) + 36.0f) / 36.0f);
    }

    std::vector<Repeat> repeats (const Settings& s)
    {
        std::vector<Repeat> out;
        const float fb = s.hold ? 1.0f : juce::jlimit (0.0f, 1.0f, s.feedback);
        const float total = span (s.timeS), floorGain = juce::Decibels::decibelsToGain (-36.0f);
        const float timeS = juce::jmax (0.001f, s.timeS);
        for (int n = 1; n <= 64 && (int) out.size() < 64; ++n)
        {
            const float gain = 0.8f * std::pow (fb, (float) (n - 1));
            if (gain <= floorGain)
                break;
            const float t = timeS * (float) n;
            if (s.stereo == HauntBlock::dual)
            {
                const float tr = t * HauntBlock::kDualRatio;   // the right side runs at its own time
                if (t <= total)
                    out.push_back ({ t, gain, 0, n });
                if (tr <= total && (int) out.size() < 64)
                    out.push_back ({ tr, gain, 1, n });
                if (t > total && tr > total)
                    break;
                continue;
            }
            if (t > total)
                break;
            out.push_back ({ t, gain, s.stereo == HauntBlock::pingPong ? (n - 1) % 2 : -1, n });
        }
        return out;
    }

    juce::Path shape (int mode, int n, float x0, float pxPerS, float midY, float amp, int lane, float gain, float minX, float maxX)
    {
        using HB = HauntBlock;
        const bool repeat = n > 0;
        const float perPass = mode == HB::tape ? 0.22f : mode == HB::analog ? 0.32f : mode == HB::reverse ? 0.15f : 0.0f;
        const float soft = repeat ? juce::jmin (1.0f, perPass * (float) n) : 0.0f;
        const float grow = mode == HB::tape ? 16.0f : mode == HB::analog ? 10.0f : mode == HB::reverse ? 8.0f : 0.0f;
        const float lengthIn = juce::jlimit (12.0f, 70.0f, 0.18f * pxPerS) + (repeat ? grow * (float) n : 0.0f);
        const float drift = repeat && mode == HB::tape ? 6.0f * juce::jmin (1.0f, 0.25f * (float) n) * std::sin ((float) n * 1.7f) : 0.0f;
        const float a = amp * (repeat ? height (gain) : 1.0f);
        const bool backwards = repeat && mode == HB::reverse;

        juce::Random rng ((juce::int64) (n * 7919 + mode * 31 + (lane + 2)));
        constexpr int steps = 36;
        std::array<float, steps + 1> env {};
        for (int i = 0; i <= steps; ++i)
        {
            float u = (float) i / (float) steps;
            if (backwards)
                u = 1.0f - u;
            float e = (1.0f - std::exp (-u * 40.0f)) * std::exp (-u * 3.2f);
            e *= 1.0f + (rng.nextFloat() - 0.5f) * 0.9f * (1.0f - soft);
            env[(size_t) i] = juce::jmax (0.0f, e);
        }
        const float length = lengthIn, start = x0 + drift - (backwards ? length : 0.0f);
        // cropped to minX .. maxX (the plot): a long tape repeat near the end stops at the edge, an early REVERSE
        // swell starts at it
        auto side = [&] (float sign)
        {
            juce::Path p;
            bool begun = false;
            float prevY = midY, lastX = start;
            for (int i = 0; i <= steps; ++i)
            {
                const float x = start + length * (float) i / (float) steps, y = midY + sign * a * env[(size_t) i];
                if (x < minX || x > maxX)
                    continue;
                if (! begun)
                {
                    p.startNewSubPath (x, midY);
                    begun = true;
                }
                p.lineTo (x, y);
                prevY = y;
                lastX = x;
            }
            if (begun)
            {
                p.lineTo (lastX, midY);
                p.closeSubPath();
            }
            return p;
        };
        juce::Path out;
        if (lane != 1) out.addPath (side (-1.0f));
        if (lane != 0) out.addPath (side (1.0f));
        return out;
    }
}

namespace StepGraph
{
    juce::Rectangle<float> slot (juce::Rectangle<float> bars, int i, int n)
    {
        n = juce::jmax (1, n);
        const float w = bars.getWidth() / (float) n;
        return { bars.getX() + w * (float) i, bars.getY(), w, bars.getHeight() };
    }

    int stepAt (juce::Rectangle<float> bars, int n, float x)
    {
        n = juce::jmax (1, n);
        return juce::jlimit (0, n - 1, (int) std::floor ((x - bars.getX()) / bars.getWidth() * (float) n));
    }

    std::vector<juce::Point<float>> modulation (const std::vector<float>& levels, float soft, juce::Rectangle<float> bars, int pointsPerStep)
    {
        std::vector<juce::Point<float>> out;
        const int n = juce::jmax (1, (int) levels.size());
        pointsPerStep = juce::jmax (1, pointsPerStep);
        for (int k = 0; k <= n * pointsPerStep; ++k)
        {
            const float u = (float) k / (float) pointsPerStep;
            const int i = juce::jmin (n - 1, (int) u);
            const float fr = u - (float) i;
            float v = levels.empty() ? 0.0f : levels[(size_t) i];
            if (soft > 0.0f && fr < soft && ! levels.empty())
            {
                const float prev = levels[(size_t) ((i + n - 1) % n)];
                v = prev + (v - prev) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * fr / soft));
            }
            out.push_back ({ bars.getX() + bars.getWidth() * u / (float) n,
                             bars.getBottom() - bars.getHeight() * (0.1f + 0.8f * juce::jlimit (0.0f, 1.0f, v)) });
        }
        return out;
    }
}
