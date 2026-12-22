#pragma once

#include <JuceHeader.h>

#include <array>
#include <atomic>
#include <cmath>
#include <vector>

/**
 * TUNER: the audio thread only low-passes and decimates the guitar (to ~12 kHz) into a lock-free
 * ring while the tuner is open; the pitch is estimated on the UI side (YIN) from the latest window.
 * The range reaches below a low F# (8-string) and drop tunings: ~25 Hz .. 1.3 kHz.
 */
class TunerTap
{
public:
    static constexpr int kRingSize = 8192;   // ~0.68 s at 12 kHz

    void prepare (double sampleRate)
    {
        decim = juce::jmax (1, (int) std::round (sampleRate / 12000.0));
        rate.store (sampleRate / decim);
        // one-pole pair at ~2.5 kHz in front of the decimation (the fundamental is what matters)
        lpA = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 2500.0 / sampleRate));
        lp1 = lp2 = acc = 0.0f;
        count = 0;
    }

    /** Audio thread: cheap, and nothing at all while the tuner is closed. */
    void push (const float* const* audio, int numCh, int numSamples) noexcept
    {
        if (! active.load (std::memory_order_relaxed))
            return;
        auto w = writeIndex.load (std::memory_order_relaxed);
        for (int i = 0; i < numSamples; ++i)
        {
            float x = audio[0][i];
            if (numCh > 1) x = 0.5f * (x + audio[1][i]);
            if (! (std::abs (x) < 1.0e4f)) x = 0.0f;   // a NaN / Inf from the host would stay in the filters
            lp1 += lpA * (x - lp1);
            lp2 += lpA * (lp1 - lp2);
            acc += lp2;
            if (++count >= decim)
            {
                ring[(size_t) (w & (kRingSize - 1))] = acc / (float) decim;
                ++w;
                acc = 0.0f;
                count = 0;
            }
        }
        writeIndex.store (w, std::memory_order_release);
    }

    /** UI thread: the latest n samples (n <= kRingSize / 2). */
    void read (std::vector<float>& out, int n) const
    {
        out.resize ((size_t) n);
        const auto w = writeIndex.load (std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            out[(size_t) i] = ring[(size_t) ((w - (unsigned) n + (unsigned) i) & (kRingSize - 1))];
    }

    double getRate() const noexcept { return rate.load(); }

    std::atomic<bool> active { false }, mute { false };
    std::atomic<float> a4 { 440.0f };   // the reference pitch (saved with the session)

private:
    std::array<float, kRingSize> ring {};
    std::atomic<unsigned> writeIndex { 0 };
    std::atomic<double> rate { 12000.0 };
    int decim = 4, count = 0;
    float lpA = 0.3f, lp1 = 0.0f, lp2 = 0.0f, acc = 0.0f;
};

/** YIN pitch estimate (UI thread). */
struct TunerEstimate
{
    float hz = 0.0f;        // 0 = no clear pitch
    float clarity = 0.0f;   // 1 - YIN's aperiodicity at the chosen lag
    float levelDb = -120.0f;

    /** x: the latest samples; the pitch is found in its last 2048, low strings are refined over all of it. */
    static TunerEstimate estimate (const std::vector<float>& all, double rate)
    {
        constexpr size_t coarseSize = 2048;
        const std::vector<float> tail = all.size() > coarseSize ? std::vector<float> (all.end() - (std::ptrdiff_t) coarseSize, all.end()) : all;
        const auto& x = tail;
        TunerEstimate r;
        const int n = (int) x.size();
        if (n < 256) return r;
        double mean = 0.0, rms = 0.0;
        for (float v : x) mean += v;
        mean /= n;
        for (float v : x) rms += (v - mean) * (v - mean);
        rms = std::sqrt (rms / n);
        r.levelDb = (float) juce::Decibels::gainToDecibels (rms, -120.0);
        if (r.levelDb < -62.0f)
            return r;

        const int tauMin = juce::jmax (2, (int) (rate / 1300.0)), tauMax = juce::jmin (n / 2, (int) (rate / 25.0));
        const int w = n - tauMax;
        std::vector<double> d ((size_t) tauMax + 2, 0.0);
        for (int tau = 1; tau <= tauMax + 1 && tau < n - w; ++tau)
        {
            double s = 0.0;
            for (int i = 0; i < w; ++i)
            {
                const double diff = (double) x[(size_t) i] - x[(size_t) (i + tau)];
                s += diff * diff;
            }
            d[(size_t) tau] = s;
        }
        // cumulative mean normalised difference
        std::vector<double> cmnd ((size_t) tauMax + 2, 1.0);
        double running = 0.0;
        for (int tau = 1; tau <= tauMax + 1; ++tau)
        {
            running += d[(size_t) tau];
            cmnd[(size_t) tau] = running > 0.0 ? d[(size_t) tau] * tau / running : 1.0;
        }
        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
            if (cmnd[(size_t) tau] < 0.15)
            {
                while (tau + 1 <= tauMax && cmnd[(size_t) (tau + 1)] < cmnd[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        if (best < 0)
            return r;
        // parabolic interpolation around the minimum
        const double b = cmnd[(size_t) best];
        // the minimum's position from the raw difference (unbiased by the normalisation)
        const double a = d[(size_t) (best - 1)], c = d[(size_t) (best + 1)], m = d[(size_t) best];
        const double den = a - 2.0 * m + c;
        const double shift = std::abs (den) > 1.0e-12 ? 0.5 * (a - c) / den : 0.0;
        double period = best + juce::jlimit (-1.0, 1.0, shift);
        // refine at a multiple of the period (the interpolation error shrinks k times)
        const int k = (int) ((tauMax - 2) / period);
        if (k >= 2)
        {
            int t0 = (int) std::round (k * period);
            for (int t = t0 - 2; t <= t0 + 2; ++t)
                if (t >= 1 && t <= tauMax && d[(size_t) t] < d[(size_t) t0]) t0 = t;
            if (t0 > 1 && t0 < tauMax)
            {
                const double a2 = d[(size_t) (t0 - 1)], m2 = d[(size_t) t0], c2 = d[(size_t) (t0 + 1)];
                const double den2 = a2 - 2.0 * m2 + c2;
                const double s2 = std::abs (den2) > 1.0e-12 ? 0.5 * (a2 - c2) / den2 : 0.0;
                const double refined = (t0 + juce::jlimit (-1.0, 1.0, s2)) / k;
                if (std::abs (refined - period) < 0.5)
                    period = refined;
            }
        }
        period = refineLowPeriod (all, rate, period);
        r.hz = (float) (rate / period);
        r.clarity = (float) juce::jlimit (0.0, 1.0, 1.0 - b);
        return r;
    }

    /**
     * Low strings: a wound string is stiff, its partials run sharp (more the higher they go) and drift against the
     * fundamental, so the whole waveform's period reads sharp and wanders. Below ~180 Hz the period is measured again
     * on the fundamental alone - the window low-passed (zero phase) just above it - over as many periods as fit.
     */
    static double refineLowPeriod (const std::vector<float>& x, double rate, double period)
    {
        const double f0 = rate / period;
        if (f0 > 180.0 || period < 4.0)
            return period;
        const int n = (int) x.size();
        std::vector<double> y ((size_t) n);
        double mean = 0.0;
        for (float v : x) mean += v;
        mean /= n;
        for (int i = 0; i < n; ++i)
            y[(size_t) i] = x[(size_t) i] - mean;

        // a 2nd-order low-pass at 1.4 x f0, run forward and back twice: 8th order, no phase shift
        const double w0 = juce::MathConstants<double>::twoPi * juce::jmin (1.4 * f0, 0.45 * rate) / rate;
        const double alpha = std::sin (w0) / (2.0 * 0.7071), cw = std::cos (w0), a0 = 1.0 + alpha;
        const double b0 = (1.0 - cw) * 0.5 / a0, b1 = (1.0 - cw) / a0, b2 = b0, a1 = -2.0 * cw / a0, a2 = (1.0 - alpha) / a0;
        auto pass = [&] (bool forward)
        {
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
            for (int j = 0; j < n; ++j)
            {
                auto& v = y[(size_t) (forward ? j : n - 1 - j)];
                const double out = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = v; y2 = y1; y1 = out;
                v = out;
            }
        };
        for (int k = 0; k < 2; ++k)
        {
            pass (true);
            pass (false);
        }

        // the difference at k periods, away from the filter's edges
        const int margin = n / 8;
        const int k = juce::jmax (1, (int) ((n - 2 * margin) / 2 / period));
        const int t0 = (int) std::round (k * period), w = n - 2 * margin - t0 - 4;
        if (w < 64)
            return period;
        auto d = [&] (int t)
        {
            double s = 0.0;
            for (int i = margin; i < margin + w; ++i)
            {
                const double diff = y[(size_t) i] - y[(size_t) (i + t)];
                s += diff * diff;
            }
            return s;
        };
        int best = t0;
        double bestD = d (t0);
        for (int t = t0 - 3; t <= t0 + 3; ++t)
            if (const double dt = d (t); dt < bestD) { bestD = dt; best = t; }
        const double a = d (best - 1), c = d (best + 1), den = a - 2.0 * bestD + c;
        const double shift = std::abs (den) > 1.0e-18 ? juce::jlimit (-1.0, 1.0, 0.5 * (a - c) / den) : 0.0;
        const double refined = (best + shift) / k;
        return std::abs (refined - period) < 0.03 * period ? refined : period;
    }
};
