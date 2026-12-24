#include <algorithm>
// Offline, headless verification of the Swarmness DSP.
// Build target: SwarmnessTests   (run via `ctest` or directly)
//
// Optional: `SwarmnessTests --render <dir>` writes WAV renders of every factory preset.

#include <JuceHeader.h>
#include <set>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "GUI/PresetBrowser.h"
#include "GUI/ArtCache.h"
#include "GUI/Ink.h"
#include "GUI/AmpFaceplate.h"
#include "GUI/GraphGeometry.h"
#include "GUI/MascotBrain.h"
#ifndef SWARMNESS_TESTS_BEFORE_REVIEW
 #include "Preset/FileRefs.h"
#endif

#include <chrono>
#if JUCE_MAC
 #include <pthread.h>
extern "C" { extern void (*malloc_logger) (std::uint32_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t); }   // libmalloc
#endif
#include <thread>
#include <cstdio>

// CPU budgets catch regressions, not the sanitizer: instrumented builds (CI's ASan job) run several times slower
#if defined (__SANITIZE_ADDRESS__)
constexpr double kPerfSlack = 4.0;
#elif defined (__has_feature)
 #if __has_feature (address_sanitizer)
constexpr double kPerfSlack = 4.0;
 #else
constexpr double kPerfSlack = 1.0;
 #endif
#else
constexpr double kPerfSlack = 1.0;
#endif

namespace
{
    int failures = 0;

    /** This run's own temporary folder (several runs side by side must not share presets); gone when it ends. */
    juce::File testFolder()
    {
        struct Folder
        {
            juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("swarmness-tests-" + juce::Uuid().toString(), "", false);
            Folder()  { dir.createDirectory(); }
            ~Folder() { dir.deleteRecursively(); }
        };
        static const Folder folder;
        return folder.dir;
    }

    bool check (bool condition, const juce::String& what)
    {
        std::printf ("  [%s] %s\n", condition ? " OK " : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
        return condition;
    }

    void setParam (SwarmnessAudioProcessor& p, const char* id, float value)
    {
        auto* param = p.getAPVTS().getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    /** Guitar-ish test signal: decaying harmonic plucks plus a little noise. */
    juce::AudioBuffer<float> makeGuitar (double sr, int numSamples)
    {
        juce::AudioBuffer<float> b (2, numSamples);
        juce::Random rng (42);
        const float notes[] = { 82.41f, 110.0f, 146.83f, 196.0f };
        for (int i = 0; i < numSamples; ++i)
        {
            const double t = i / sr;
            const int note = (int) (t / 0.5) % 4;
            const double tn = std::fmod (t, 0.5);
            const double env = std::exp (-tn * 4.0);
            double s = 0.0;
            for (int h = 1; h <= 8; ++h)
                s += std::sin (juce::MathConstants<double>::twoPi * notes[note] * h * tn) / (double) h;
            s = 0.3 * env * s + 0.002 * (rng.nextFloat() - 0.5f);
            b.setSample (0, i, (float) s);
            b.setSample (1, i, (float) (s * 0.95));
        }
        return b;
    }

    juce::AudioBuffer<float> makeSine (double sr, int numSamples, double freq, float amp = 0.25f)
    {
        juce::AudioBuffer<float> b (2, numSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            const float s = amp * (float) std::sin (juce::MathConstants<double>::twoPi * freq * i / sr);
            b.setSample (0, i, s);
            b.setSample (1, i, s);
        }
        return b;
    }

    juce::AudioBuffer<float> render (SwarmnessAudioProcessor& p, const juce::AudioBuffer<float>& input, double sr, int blockSize)
    {
        p.prepareToPlay (sr, blockSize);
        juce::AudioBuffer<float> out (input);
        juce::MidiBuffer midi;
        for (int start = 0; start < out.getNumSamples(); start += blockSize)
        {
            const int n = juce::jmin (blockSize, out.getNumSamples() - start);
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), out.getNumChannels(), start, n);
            p.processBlock (view, midi);
        }
        return out;
    }

    bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    /** A short test cabinet IR in a temp WAV: a decaying burst, `delay` samples in (the caller deletes it). */
    juce::File writeTestIr (int delay)
    {
        auto f = juce::File::createTempFile (".wav");
        juce::AudioBuffer<float> ir (1, 2048);
        ir.clear();
        if (delay > 0)
            ir.setSample (0, 0, 0.2f);
        for (int i = 0; i < 400; ++i)
            ir.setSample (0, delay + i, (i % 4 == 0 ? 1.0f : -0.3f) * std::exp (-i / 60.0f));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
        auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
        w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        return f;
    }

    /** RMS of a channel of `a` minus a channel of `b`, relative to `b`'s, in dB. */
    double nullDbCh (const juce::AudioBuffer<float>& a, int chA, const juce::AudioBuffer<float>& b, int chB, int from, int to)
    {
        double err = 0.0, ref = 0.0;
        for (int i = from; i < to; ++i)
        {
            err += juce::square ((double) a.getSample (chA, i) - b.getSample (chB, i));
            ref += juce::square ((double) b.getSample (chB, i));
        }
        return 10.0 * std::log10 ((err + 1.0e-30) / (ref + 1.0e-30));
    }

    /** RMS of (a[n] - b[n - delay]) relative to RMS of a, in dB, over a window. */
    double nullDb (const juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& in, int delay, int from, int to)
    {
        double err = 0.0, ref = 0.0;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            for (int i = from; i < to; ++i)
            {
                const float x = i - delay >= 0 ? in.getSample (ch, i - delay) : 0.0f;
                const float d = out.getSample (ch, i) - x;
                err += d * d;
                ref += x * x;
            }
        return 10.0 * std::log10 ((err + 1.0e-20) / (ref + 1.0e-20));
    }

    /** Dominant frequency (Hz) via FFT with parabolic peak interpolation; also returns the purity in dB. */
    double dominantFrequency (const juce::AudioBuffer<float>& b, double sr, int start, double& purityDb)
    {
        constexpr int order = 15, size = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> data (size * 2, 0.0f);
        juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::blackmanHarris, false);
        for (int i = 0; i < size && start + i < b.getNumSamples(); ++i)
            data[(size_t) i] = b.getSample (0, start + i);
        window.multiplyWithWindowingTable (data.data(), size);
        fft.performFrequencyOnlyForwardTransform (data.data());

        int peak = 1;
        for (int i = 2; i < size / 2; ++i)
            if (data[(size_t) i] > data[(size_t) peak])
                peak = i;

        double total = 0.0, near = 0.0;
        for (int i = 1; i < size / 2; ++i)
        {
            const double e = (double) data[(size_t) i] * data[(size_t) i];
            total += e;
            if (std::abs (i - peak) <= 6)
                near += e;
        }
        purityDb = 10.0 * std::log10 ((total - near + 1.0e-20) / (near + 1.0e-20));

        const double a = data[(size_t) peak - 1], c = data[(size_t) peak], d = data[(size_t) peak + 1];
        const double offset = 0.5 * (a - d) / (a - 2.0 * c + d);
        return (peak + offset) * sr / size;
    }

    void resetToInit (SwarmnessAudioProcessor& p)
    {
        p.getPresetManager().loadPreset ("Init");
    }

    //==========================================================================
    /** Renders with the NOISE footswitch held for the middle half of the input (like a player would). */
    juce::AudioBuffer<float> renderWithFootswitch (SwarmnessAudioProcessor& p, const juce::AudioBuffer<float>& input,
                                                   double sr, int blockSize, const char* switchId, bool magic = false)
    {
        p.prepareToPlay (sr, blockSize);
        juce::AudioBuffer<float> out (input);
        juce::MidiBuffer midi;
        const int n = out.getNumSamples();
        for (int start = 0; start < n; start += blockSize)
        {
            const bool held = start > n / 4 && start < (3 * n) / 4;
            if (switchId != nullptr) setParam (p, switchId, held ? 1.0f : 0.0f);
            if (magic)               setParam (p, ParamIDs::magicHold, held ? 1.0f : 0.0f);
            const int len = juce::jmin (blockSize, n - start);
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), out.getNumChannels(), start, len);
            p.processBlock (view, midi);
        }
        return out;
    }

    void presetsStableAt (double sr)
    {
        std::printf ("\nFactory presets (with footswitches played): stability at several sample rates / block sizes\n");
        {
            for (int block : { 64, 333, 1024 })
            {
                SwarmnessAudioProcessor p;
                auto input = makeGuitar (sr, (int) (sr * 2.0));
                bool ok = true;
                float peak = 0.0f;
                for (const auto& name : p.getPresetManager().getFactoryPresetNames())
                {
                    for (const char* sw : { ParamIDs::oct1, ParamIDs::oct2 })
                    {
                        p.getPresetManager().loadPreset (name);
                        setParam (p, ParamIDs::flowSync, 0.0f);   // no playhead offline
                        auto out = renderWithFootswitch (p, input, sr, block, sw, true);
                        ok = ok && allFinite (out);
                        peak = juce::jmax (peak, out.getMagnitude (0, out.getNumSamples()));
                    }
                }
                check (ok && peak <= 2.0f, juce::String::formatted ("sr %.0f, block %d: finite, peak %.2f", sr, block, peak));
            }
        }
    }

    // (three tests, so that --part can share them out: they are most of the run)
    void testPresetsStable44()  { presetsStableAt (44100.0); }
    void testPresetsStable48()  { presetsStableAt (48000.0); }
    void testPresetsStable96()  { presetsStableAt (96000.0); }

    void testBypassNull()
    {
        std::printf ("\nBypass is sample-accurate and latency compensated\n");
        SwarmnessAudioProcessor p;
        p.getPresetManager().loadPreset ("Hive Collapse");
        setParam (p, ParamIDs::bypass, 1.0f);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        auto out = render (p, input, sr, 256);
        const int latency = p.getLatencySamples();
        const double db = nullDb (out, input, latency, 4096, input.getNumSamples());
        check (db < -120.0, juce::String::formatted ("bypass null %.1f dB (latency %d samples)", db, latency));
    }

    void testFootswitchesOverrideBypass()
    {
        std::printf ("\nFootswitches work like momentary pedals (even when bypassed / RAINBOW off)\n");
        const double sr = 48000.0;
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, 0.0f);   // exact pitch check: modern engine
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::bypass, 1.0f);
            setParam (p, ParamIDs::oct1, 1.0f);
            auto input = makeSine (sr, 48000 * 2, 220.0);
            auto out = render (p, input, sr, 256);
            double purity = 0.0;
            const double f = dominantFrequency (out, sr, 48000, purity);
            check (std::abs (1200.0 * std::log2 (f / 440.0)) < 5.0,
                   juce::String::formatted ("bypassed + hold +1 OCT: %.2f Hz (expected 440)", f));
        }
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);                     // RAINBOW off
            setParam (p, ParamIDs::bypass, 1.0f);
            setParam (p, ParamIDs::magicHold, 1.0f);
            auto input = makeGuitar (sr, 48000);
            auto out = render (p, input, sr, 256);
            const double db = nullDb (out, input, p.getLatencySamples(), 12000, input.getNumSamples());
            check (db > -20.0, juce::String::formatted ("bypassed + RAINBOW off + hold MAGIC: effect audible (residual %.1f dB)", db));
        }
    }

    void testVenomLink()
    {
        std::printf ("\nLINK: the VENOM footswitch drags the linked octave in\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::rbRaw, 0.0f);
        setParam (p, ParamIDs::rise, 0.0f);
        setParam (p, ParamIDs::rbPrimary, 0.0f);     // hear only the STING octave
        setParam (p, ParamIDs::linkOct1, 1.0f);
        setParam (p, ParamIDs::magicHold, 1.0f);
        const double sr = 48000.0;
        auto input = makeSine (sr, 48000 * 2, 220.0);
        auto out = render (p, input, sr, 256);
        double purity = 0.0;
        const double f = dominantFrequency (out, sr, 48000, purity);
        check (std::abs (1200.0 * std::log2 (f / 440.0)) < 5.0, juce::String::formatted ("hold VENOM with LINK +1: %.2f Hz (expected 440)", f));
    }

    void testDryAlignment()
    {
        std::printf ("\nSTING MIX 0%% with +1 OCT held returns the dry signal aligned with the reported latency\n");
        SwarmnessAudioProcessor p;
        p.getPresetManager().loadPreset ("Groove Dive");
        setParam (p, ParamIDs::fuzzOn, 0.0f);
        setParam (p, ParamIDs::drvOn, 0.0f);
        setParam (p, ParamIDs::inGate, 0.0f);
        setParam (p, ParamIDs::ampOn, 0.0f);   // (the presets play through a rig now - this test wants the bare path)
        setParam (p, ParamIDs::cabOn, 0.0f);
        setParam (p, ParamIDs::output, 0.0f);
        setParam (p, ParamIDs::stingMix, 0.0f);
        setParam (p, ParamIDs::oct1, 1.0f);
        const double sr = 44100.0;
        auto input = makeGuitar (sr, 44100);
        auto out = render (p, input, sr, 512);
        const double db = nullDb (out, input, p.getLatencySamples(), 8192, input.getNumSamples());
        check (db < -100.0, juce::String::formatted ("dry null %.1f dB", db));
    }

    void testCleanPathTransparency()
    {
        std::printf ("\nNothing engaged: the plug-in is transparent\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        auto out = render (p, input, sr, 256);
        const double db = nullDb (out, input, p.getLatencySamples(), 4096, input.getNumSamples());
        check (db < -100.0, juce::String::formatted ("idle residual %.1f dB", db));
    }

    /** Power-weighted mean frequency within +-1/2 octave of 'around' (sidebands of a warbly shifter average out). */
    static double spectralCentroid (const juce::AudioBuffer<float>& b, double sr, double around, int start, int n)
    {
        double num = 0.0, den = 0.0;
        for (double f = around / 1.41; f <= around * 1.41; f += 1.0)
        {
            const double w = juce::MathConstants<double>::twoPi * f / sr, c = 2.0 * std::cos (w);
            double s1 = 0.0, s2 = 0.0;
            for (int i = start; i < start + n; ++i)
            {
                const double s0 = b.getSample (0, i) + c * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
            num += power * f;
            den += power;
        }
        return den > 0.0 ? num / den : 0.0;
    }

    /** Mean instantaneous frequency from Schmitt-triggered zero crossings (robust to warble / AM). */
    static double crossingFrequency (const juce::AudioBuffer<float>& b, double sr, int start, int n)
    {
        const float hyst = 0.25f * b.getMagnitude (0, start, n) * 0.2f;
        int first = -1, last = -1, count = 0;
        bool high = b.getSample (0, start) > 0.0f;
        for (int i = start + 1; i < start + n; ++i)
        {
            const float v = b.getSample (0, i);
            if (! high && v > hyst)
            {
                high = true;
                if (first < 0) first = i; else ++count;
                last = i;
            }
            else if (high && v < -hyst)
                high = false;
        }
        return count > 0 ? count * sr / (double) (last - first) : 0.0;
    }

    /** Median of per-frame autocorrelation pitch (robust to the RAW engine's crossfade nulls). */
    static double framePitch (const juce::AudioBuffer<float>& b, double sr, double expected, int start, int n)
    {
        const int frame = 4096, hop = 2048;
        const int minLag = (int) (sr / (expected * 1.5)), maxLag = (int) (sr / (expected / 1.5));
        std::vector<double> pitches;
        const float* x = b.getReadPointer (0);
        for (int f0 = start; f0 + frame + maxLag < start + n; f0 += hop)
        {
            double best = -1.0; int bestLag = 0;
            std::vector<double> r ((size_t) (maxLag + 2), 0.0);
            for (int lag = minLag - 1; lag <= maxLag + 1; ++lag)
            {
                double num = 0.0, e1 = 0.0, e2 = 0.0;
                for (int i = 0; i < frame; ++i)
                {
                    num += (double) x[f0 + i] * x[f0 + i + lag];
                    e1  += (double) x[f0 + i] * x[f0 + i];
                    e2  += (double) x[f0 + i + lag] * x[f0 + i + lag];
                }
                r[(size_t) lag] = (e1 > 0 && e2 > 0) ? num / std::sqrt (e1 * e2) : 0.0;
            }
            for (int lag = minLag; lag <= maxLag; ++lag)
                if (r[(size_t) lag] > best) { best = r[(size_t) lag]; bestLag = lag; }
            if (best < 0.5) continue;
            const double a = r[(size_t) bestLag - 1], c = r[(size_t) bestLag + 1], m = r[(size_t) bestLag];
            const double denom = a - 2.0 * m + c;
            const double shift = std::abs (denom) > 1e-12 ? 0.5 * (a - c) / denom : 0.0;
            pitches.push_back (sr / (bestLag + shift));
        }
        if (pitches.empty()) return 0.0;
        std::sort (pitches.begin(), pitches.end());
        return pitches[pitches.size() / 2];
    }

    void testNoiseOctaves()
    {
        std::printf ("\nNOISE footswitches: pitch accuracy (220 Hz sine, no Panic/Chaos/Speed)\n");
        struct Case { const char* sw; bool down; double expected; };
        const Case cases[] = { { ParamIDs::oct1, false, 440.0 }, { ParamIDs::oct2, false, 880.0 },
                               { ParamIDs::oct1, true, 110.0 },  { ParamIDs::oct2, true, 55.0 } };
        for (bool raw : { false, true })
        for (const auto& c : cases)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, raw ? 1.0f : 0.0f);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::shiftA, c.down ? -12.0f : 12.0f);
            setParam (p, ParamIDs::shiftB, c.down ? -24.0f : 24.0f);
            setParam (p, c.sw, 1.0f);
            const double sr = 48000.0;
            auto input = makeSine (sr, 48000 * 2, 220.0);
            auto out = render (p, input, sr, 256);
            double purity = 0.0;
            const double f = raw ? framePitch (out, sr, c.expected, 48000, 48000) : dominantFrequency (out, sr, 48000, purity);
            const double cents = 1200.0 * std::log2 (f / c.expected);
            check (std::abs (cents) < (raw ? 20.0 : 5.0), juce::String::formatted ("%s %s %s: %.2f Hz (%+.1f cents), spurious %.1f dB",
                                                                    raw ? "RAW   " : "modern", c.sw, c.down ? "down" : "up  ", f, cents, purity));
        }
    }

    void testShiftQuality()
    {
        std::printf ("\nSHIFT octaves: a fast +2, the low B, clean attacks\n");
        const double sr = 48000.0;
        auto silenceThen = [sr] (const juce::AudioBuffer<float>& x, double lead)
        {
            juce::AudioBuffer<float> b (2, x.getNumSamples() + (int) (lead * sr));
            b.clear();
            for (int ch = 0; ch < 2; ++ch)
                b.copyFrom (ch, (int) (lead * sr), x, juce::jmin (ch, x.getNumChannels() - 1), 0, x.getNumSamples());
            return b;
        };
        auto shifted = [&] (const juce::AudioBuffer<float>& in, bool two)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::fall, 0.0f);
            setParam (p, two ? ParamIDs::oct2 : ParamIDs::oct1, 1.0f);
            return render (p, in, sr, 256);
        };
        // energy away from the target (outside +/- 1.5 %, at least the window's main lobe) against the target, over a steady second
        auto artifactsDb = [sr] (const juce::AudioBuffer<float>& b, double from, double target)
        {
            constexpr int order = 16, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            const int start = (int) (from * sr), len = juce::jmin (n, b.getNumSamples() - start);
            for (int i = 0; i < len; ++i)
                d[(size_t) i] = b.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len));
            fft.performFrequencyOnlyForwardTransform (d.data());
            double in = 1.0e-30, out = 1.0e-30;
            for (int k = 1; k < n / 2; ++k)
            {
                const double hz = k * sr / n, e = (double) d[(size_t) k] * d[(size_t) k];
                if (hz < 20.0 || hz > 20000.0) continue;
                const double half = juce::jmax (0.015 * target, 4.0 * sr / n);   // never narrower than the window's main lobe
                (std::abs (hz - target) < half ? in : out) += e;
            }
            return 10.0 * std::log10 (out / in);
        };
        auto onsetMs = [sr] (const juce::AudioBuffer<float>& b, double lead)
        {
            const int w = (int) (0.005 * sr);
            const float steady = b.getRMSLevel (0, (int) ((lead + 1.0) * sr), (int) sr);
            for (int i = (int) (lead * sr); i + w < b.getNumSamples(); i += 24)
                if (b.getRMSLevel (0, i, w) > 0.5f * steady)
                    return 1000.0 * (i + w / 2 - lead * sr) / sr;
            return 1.0e9;
        };

        {
            // +2 OCT starts as fast as +1 OCT (it used to trail it by ~20 ms)
            const auto in = silenceThen (makeSine (sr, (int) (2.5 * sr), 220.0), 0.5);
            const double one = onsetMs (shifted (in, false), 0.5), two = onsetMs (shifted (in, true), 0.5);
            check (two < one + 4.0 && two < 20.0, juce::String::formatted ("onset: +1 OCT %.1f ms, +2 OCT %.1f ms", one, two));
        }
        {
            // the low B of a 7-string (30.9 Hz): both octaves land clean
            const auto in = silenceThen (makeSine (sr, (int) (3.0 * sr), 30.87), 0.5);
            const double one = artifactsDb (shifted (in, false), 1.5, 61.74), two = artifactsDb (shifted (in, true), 1.5, 123.48);
            check (one < -25.0 && two < -20.0, juce::String::formatted ("low B: artifacts %.1f dB at +1 OCT, %.1f dB at +2 OCT", one, two));
        }
        {
            // no ring modulation: a low, harmonic note (110 Hz) shifted up an octave has only the octave's harmonics -
            // the input's odd harmonics (what amplitude modulation at the note's own frequency leaves) stay far down
            juce::AudioBuffer<float> note (2, (int) (3.0 * sr));
            for (int i = 0; i < note.getNumSamples(); ++i)
            {
                double v = 0.0;
                for (int h = 1; h * 110.0 < 20000.0; ++h)
                    v += std::sin (juce::MathConstants<double>::twoPi * 110.0 * h * i / sr) / std::pow ((double) h, 0.8);
                for (int ch = 0; ch < 2; ++ch)
                    note.setSample (ch, i, (float) (0.08 * v));
            }
            const auto out = shifted (silenceThen (note, 0.5), false);
            constexpr int order = 16, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            const int start = (int) (1.5 * sr);
            for (int i = 0; i < n; ++i)
                d[(size_t) i] = out.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
            fft.performFrequencyOnlyForwardTransform (d.data());
            double odd = 1.0e-30, even = 1.0e-30;
            for (int k = 1; k < n / 2; ++k)
            {
                const double hz = k * sr / n, h = std::round (hz / 110.0);
                if (h < 1.0 || std::abs (hz - h * 110.0) > 3.0) continue;
                const double e = (double) d[(size_t) k] * d[(size_t) k];
                ((int) h % 2 == 0 ? even : odd) += e;
            }
            const double ringDb = 10.0 * std::log10 (odd / even);
            // (about -41 dB on macOS, -40 on Windows / Linux; the old rippling restoration gave -34)
            check (ringDb < -38.0, juce::String::formatted ("a low note (110 Hz) up an octave: ring-mod products %.1f dB under the octave", ringDb));
        }
        {
            // no regression where it was already good: A3, plucks
            const auto a3 = silenceThen (makeSine (sr, (int) (3.0 * sr), 220.0), 0.5);
            const double one = artifactsDb (shifted (a3, false), 1.5, 440.0), two = artifactsDb (shifted (a3, true), 1.5, 880.0);
            check (one < -35.0 && two < -32.0, juce::String::formatted ("A3: artifacts %.1f dB at +1 OCT, %.1f dB at +2 OCT", one, two));

            juce::AudioBuffer<float> plucks (2, (int) (2.0 * sr));
            plucks.clear();
            for (int k = 0; k < 8; ++k)
                for (int i = 0; i < (int) (0.25 * sr); ++i)
                {
                    const double t = i / sr;
                    double v = 0.0;
                    for (int h = 1; h <= 8; ++h)
                        v += std::sin (juce::MathConstants<double>::twoPi * 110.0 * h * t) / h;
                    const float x = (float) (0.3 * v * std::exp (-12.0 * t) * juce::jmin (1.0, t / 0.002));
                    plucks.setSample (0, k * (int) (0.25 * sr) + i, x);
                    plucks.setSample (1, k * (int) (0.25 * sr) + i, x);
                }
            const auto pin = silenceThen (plucks, 0.5);
            for (bool two : { false, true })
            {
                const auto out = shifted (pin, two);
                int doubles = 0;
                for (int k = 0; k < 8; ++k)
                {
                    // the envelope after each pluck: does it fall below 60 % of its peak and come back over 85 %?
                    std::vector<float> env;
                    // (6 ms windows, a whole period of the shifted A2 and more, 2 ms apart)
                    const int from = (int) ((0.5 + 0.25 * k) * sr), w = (int) (0.006 * sr), hop = (int) (0.002 * sr);
                    for (int i = from; i < from + (int) (0.09 * sr); i += hop)
                        env.push_back (out.getRMSLevel (0, i, w));
                    const auto peak = std::max_element (env.begin(), env.end());
                    bool fell = false, again = false;
                    for (auto it = peak; it != env.end(); ++it)
                    {
                        fell = fell || *it < 0.6f * *peak;
                        again = again || (fell && *it > 0.85f * *peak);
                    }
                    doubles += again ? 1 : 0;
                }
                // (a guard against gross regressions: on a real guitar take - 70 attacks - about one in eight dips and comes
                // back either way, at +1 and +2, whatever the splice details)
                check (doubles <= (two ? 3 : 2), juce::String::formatted ("%s plucks: %d of 8 come back as a second attack", two ? "+2 OCT" : "+1 OCT", doubles));
            }
        }
    }

    void testFootswitchRelease()
    {
        std::printf ("\nNOISE footswitch release: glides home and returns to the clean signal\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::rise, 100.0f);
        setParam (p, ParamIDs::panic, 60.0f);
        setParam (p, ParamIDs::chaos, 60.0f);
        setParam (p, ParamIDs::speed, 60.0f);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 96000);
        auto out = renderWithFootswitch (p, input, sr, 128, ParamIDs::oct1);
        // Last quarter: released for > 0.4 s -> must be back to (latency-aligned) dry
        const double db = nullDb (out, input, p.getLatencySamples(), 96000 * 3 / 4 + 24000 / 2, 96000);
        check (db < -60.0, juce::String::formatted ("after release residual %.1f dB", db));
    }

    void testRiseFall()
    {
        std::printf ("\nRISE and FALL are independent glide times\n");
        const double sr = 48000.0;
        auto semisAfter = [sr] (float riseMs, float fallMs, bool released, double seconds)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, riseMs);
            setParam (p, ParamIDs::fall, fallMs);
            setParam (p, ParamIDs::oct1, 1.0f);
            p.prepareToPlay (sr, 256);
            auto block = makeSine (sr, 256, 220.0);
            juce::MidiBuffer midi;
            auto run = [&] (double secs) { for (int i = 0; i < (int) (secs * sr / 256); ++i) { juce::AudioBuffer<float> b (block); p.processBlock (b, midi); } };
            run (1.2);                                   // fully risen (RISE <= 1 s)
            if (released) setParam (p, ParamIDs::oct1, 0.0f);
            run (seconds);
            return p.getMeters().pitchSemitones.load();
        };
        const float midRise = [&] { SwarmnessAudioProcessor p; resetToInit (p);
                                    setParam (p, ParamIDs::rise, 1000.0f); setParam (p, ParamIDs::oct1, 1.0f);
                                    p.prepareToPlay (sr, 256); auto block = makeSine (sr, 256, 220.0); juce::MidiBuffer midi;
                                    for (int i = 0; i < (int) (0.5 * sr / 256); ++i) { juce::AudioBuffer<float> b (block); p.processBlock (b, midi); }
                                    return p.getMeters().pitchSemitones.load(); }();
        const float slowFall = semisAfter (0.0f, 1000.0f, true, 0.5);
        const float fastFall = semisAfter (1000.0f, 0.0f, true, 0.05);
        check (midRise > 4.0f && midRise < 8.0f, juce::String::formatted ("RISE 1 s: half way after 0.5 s (%.1f st)", midRise));
        check (slowFall > 4.0f && slowFall < 8.0f, juce::String::formatted ("FALL 1 s: half way back after 0.5 s (%.1f st)", slowFall));
        check (std::abs (fastFall) < 0.5f, juce::String::formatted ("FALL 0 with RISE 1 s: home immediately (%.1f st)", fastFall));
    }

    void testTrailsInterval()
    {
        std::printf ("\nRAINBOW primary voice interval (220 Hz sine, dry removed)\n");
        for (bool raw : { false, true })
        for (float pitch : { 7.0f, -5.0f, 12.0f })
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, raw ? 1.0f : 0.0f);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbPitch, pitch);
            setParam (p, ParamIDs::rbPrimary, 100.0f);
            setParam (p, ParamIDs::rbTracking, 100.0f);
            const double sr = 48000.0;
            auto input = makeSine (sr, 48000 * 2, 220.0);
            auto out = render (p, input, sr, 256);
            // remove the dry part (rainbow adds voices to the input)
            juce::AudioBuffer<float> voices (out);
            const int lat = p.getLatencySamples();
            for (int ch = 0; ch < 2; ++ch)
                for (int i = lat; i < voices.getNumSamples(); ++i)
                    voices.setSample (ch, i, out.getSample (ch, i) - input.getSample (ch, i - lat));
            double purity = 0.0;
            const double expected = 220.0 * std::pow (2.0, pitch / 12.0);
            const double f = raw ? framePitch (voices, sr, expected, 48000, 48000) : dominantFrequency (voices, sr, 48000, purity);
            const double cents = 1200.0 * std::log2 (f / expected);
            check (std::abs (cents) < (raw ? 20.0 : 5.0),
                   juce::String::formatted ("%s pitch %+.0f st: %.2f Hz (%+.1f cents)", raw ? "RAW   " : "modern", pitch, f, cents));
        }
    }

    void testMagicBounded()
    {
        std::printf ("\nMAGIC at maximum + switch held: self-oscillates but stays bounded\n");
        SwarmnessAudioProcessor p;
        p.getPresetManager().loadPreset ("Hive Collapse");
        // the trails' own feedback is under test, not the preset's taste: no MANGLE, the usual MIX
        setParam (p, ParamIDs::hvMangle, 0.0f);
        setParam (p, ParamIDs::rbMix, 50.0f);
        setParam (p, ParamIDs::fuzzOn, 0.0f);
        setParam (p, ParamIDs::ampOn, 0.0f);
        setParam (p, ParamIDs::cabOn, 0.0f);
        setParam (p, ParamIDs::output, 0.0f);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000 * 6);
        for (int ch = 0; ch < 2; ++ch)
            input.clear (ch, 48000 * 2, 48000 * 4);   // silence: whatever sounds now is self-oscillation
        auto out = renderWithFootswitch (p, input, sr, 256, nullptr, true);
        const float peak = out.getMagnitude (0, out.getNumSamples());
        const float tail = out.getRMSLevel (0, 48000 * 4, 48000);
        check (allFinite (out) && peak <= 2.0f && tail > 0.01f, juce::String::formatted ("peak %.2f, self-oscillation during silence %.1f dBFS", peak,
                                                                          juce::Decibels::gainToDecibels (tail)));
    }

    void testFuzzLevel()
    {
        std::printf ("\nFUZZ: loud but controlled output level\n");
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 96000);
        const double inRms = juce::Decibels::gainToDecibels ((double) input.getRMSLevel (0, 24000, 72000));
        const char* voices[] = { "DOWN", "MID", "UP" };
        for (int voice = 0; voice < 3; ++voice)
            for (float fz : { 0.0f, 50.0f, 100.0f })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::fuzzOn, 1.0f);
                setParam (p, ParamIDs::fuzzVoice, (float) voice);
                setParam (p, ParamIDs::fuzz, fz);
                auto out = render (p, input, sr, 256);
                const double rms = juce::Decibels::gainToDecibels ((double) out.getRMSLevel (0, 24000, 72000));
                check (rms - inRms > -3.0 && rms - inRms < 14.0,
                       juce::String::formatted ("%-4s fuzz %3.0f%%: %+.1f dB vs input", voices[voice], fz, rms - inRms));
            }

        for (auto [id, name] : { std::pair { ParamIDs::fuzzGlare, "GLARE" }, std::pair { ParamIDs::fuzzBlend, "BLEND" },
                                 std::pair { ParamIDs::fuzzScoop, "SCOOP" } })
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::fuzz, 100.0f);
            setParam (p, ParamIDs::fuzzTone, 100.0f);
            setParam (p, id, 100.0f);
            auto out = render (p, input, sr, 256);
            const float peak = out.getMagnitude (0, out.getNumSamples());
            const double rms = juce::Decibels::gainToDecibels ((double) out.getRMSLevel (0, 24000, 72000));
            check (peak < 2.0f && rms - inRms < 16.0, juce::String::formatted ("%s max: %+.1f dB vs input, peak %.2f", name, rms - inRms, peak));
        }
    }

    static double goertzelDb (const juce::AudioBuffer<float>& b, double sr, double freq, int start, int n)
    {
        const double w = juce::MathConstants<double>::twoPi * freq / sr, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = start; i < start + n; ++i)
        {
            const double s0 = b.getSample (0, i) + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        return juce::Decibels::gainToDecibels (std::sqrt (s1 * s1 + s2 * s2 - c * s1 * s2) / n + 1.0e-12);
    }

    void testGlareOctave()
    {
        std::printf ("\nSMOKE GLARE adds an octave-up\n");
        const double sr = 48000.0;
        auto input = makeSine (sr, 48000, 110.0, 0.3f);
        double second[2] {};
        for (int g = 0; g < 2; ++g)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::fuzz, 60.0f);
            setParam (p, ParamIDs::fuzzGlare, g == 0 ? 0.0f : 100.0f);
            auto out = render (p, input, sr, 256);
            second[g] = goertzelDb (out, sr, 220.0, 12000, 24000) - goertzelDb (out, sr, 110.0, 12000, 24000);
        }
        check (second[1] > second[0] + 6.0,
               juce::String::formatted ("2nd harmonic vs fundamental: %.1f dB -> %.1f dB with GLARE", second[0], second[1]));
    }

    void testHiveMix()
    {
        std::printf ("\nHIVE MIX: 100%% leaves only the HIVE voices; after SHIFT they follow the shifted note\n");
        const double sr = 48000.0;
        auto input = makeSine (sr, 48000 * 2, 220.0, 0.3f);
        for (bool octave : { false, true })
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbPitch, 7.0f);
            setParam (p, ParamIDs::rbPrimary, 100.0f);
            setParam (p, ParamIDs::rbMix, 100.0f);
            if (octave)
                setParam (p, ParamIDs::oct1, 1.0f);
            auto out = render (p, input, sr, 256);
            const double dry   = goertzelDb (out, sr, 220.0, 48000, 24000);
            const double voice = goertzelDb (out, sr, 330.0, 48000, 24000);
            if (! octave)
                check (voice - dry > 30.0, juce::String::formatted ("MIX 100%%: voice %.1f dB above the dry note", voice - dry));
            else
            {
                const double oct = goertzelDb (out, sr, 440.0, 48000, 24000);
                const double shiftedVoice = goertzelDb (out, sr, 659.26, 48000, 24000);
                check (shiftedVoice - oct > 30.0 && shiftedVoice - dry > 30.0,
                       juce::String::formatted ("MIX 100%% + hold +1 OCT (SHIFT -> HIVE): the voice moves to 659 Hz, the octave itself %.1f dB below it", shiftedVoice - oct));
            }
        }
    }

    void testTrails()
    {
        std::printf ("\nHIVE TRAILS: repeats at TIME, decay on their own, no self-oscillation without VENOM\n");
        const double sr = 48000.0;
        auto input = makeSine (sr, 48000 * 5, 220.0, 0.3f);
        for (int ch = 0; ch < 2; ++ch)
            input.clear (ch, 4800, input.getNumSamples() - 4800);    // 100 ms burst, then silence

        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::rbOn, 1.0f);
        setParam (p, ParamIDs::rbPitch, 7.0f);
        setParam (p, ParamIDs::rbPrimary, 100.0f);
        setParam (p, ParamIDs::rbTracking, 100.0f);
        setParam (p, ParamIDs::rbMagic, 100.0f);
        setParam (p, ParamIDs::rbTime, 300.0f);
        auto out = render (p, input, sr, 256);

        // Energy between repeats vs. at the first repeat (~300 ms after the burst)
        const float atRepeat  = out.getRMSLevel (0, (int) (0.30 * sr), (int) (0.08 * sr));
        const float between   = out.getRMSLevel (0, (int) (0.19 * sr), (int) (0.06 * sr));
        const float tail      = out.getRMSLevel (0, (int) (4.0 * sr), (int) (0.8 * sr));
        check (atRepeat > 3.0f * between, juce::String::formatted ("first repeat at TIME: %.1f dB above the gap",
                                                                   juce::Decibels::gainToDecibels (atRepeat / (between + 1.0e-9f))));
        check (tail < 0.003f, juce::String::formatted ("TRAILS 100%% has faded after 4 s: tail %.1f dBFS", juce::Decibels::gainToDecibels (tail + 1.0e-9f)));
    }

    void testInputSensitivity()
    {
        std::printf ("\nINPUT: a plain input gain, how hard the effects are hit\n");
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::input, -6.0f);   // (the test guitar peaks near 0 dBFS: a boost would meet the output limiter)
            auto out = render (p, input, sr, 256);
            juce::AudioBuffer<float> ref (input);
            ref.applyGain (juce::Decibels::decibelsToGain (-6.0f));
            const double db = nullDb (out, ref, p.getLatencySamples(), 4096, input.getNumSamples());
            check (db < -100.0, juce::String::formatted ("INPUT -6 dB, nothing engaged: a plain -6 dB gain (residual %.1f dB)", db));
        }
        double rms[2] {};
        for (int k = 0; k < 2; ++k)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::fuzz, 20.0f);
            setParam (p, ParamIDs::input, k == 0 ? -18.0f : 12.0f);
            auto out = render (p, input, sr, 256);
            rms[k] = out.getRMSLevel (0, 12000, 24000);
        }
        // A plain input gain: louder in -> louder out, but SMOKE compresses the 30 dB step heavily
        const double stepDb = juce::Decibels::gainToDecibels (rms[1] / juce::jmax (1.0e-9, rms[0]));
        check (stepDb > 1.0 && stepDb < 20.0,
               juce::String::formatted ("INPUT -18 -> +12 dB into SMOKE: output +%.1f dB (plain gain, fuzz compresses)", stepDb));
    }

    double toneDb (const juce::AudioBuffer<float>& b, double sr, double freq, int from, int length);

    void testWings()
    {
        std::printf ("\nWINGS: a pattern gate (steps per cycle, HARD / smooth, fills)\n");
        const double sr = 48000.0;
        auto run = [&] (const swarm::StepPattern& pat, bool hard, float hz, int numSamples, std::function<void (FlowGate&, int)> onBlock = nullptr)
        {
            FlowGate g;
            g.prepare (sr);
            g.setParams (1.0f, hard);
            g.setPattern (pat);
            g.setRateHz (hz);
            auto buf = makeSine (sr, numSamples, 1000.0, 0.25f);
            for (int i = 0; i < numSamples; i += 256)
            {
                if (onBlock) onBlock (g, i);
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                g.process (ptr, 2, juce::jmin (256, numSamples - i));
            }
            return buf;
        };
        auto rmsAt = [] (const juce::AudioBuffer<float>& b, int from, int len) { return b.getRMSLevel (0, from, len); };
        const float sineRms = 0.25f * 0.70710678f;
        {
            // the default 2-step pattern = the old square gate: on for the first half, off for the second
            auto out = run (FlowGate::makeFill (FlowGate::fillPulse), true, 4.0f, 48000);
            const float on = rmsAt (out, 24000 + 1000, 4000), off = rmsAt (out, 24000 + 7000, 4000);
            check (std::abs (on / sineRms - 1.0f) < 0.02f && off < 1.0e-4f,
                   juce::String::formatted ("Pulse, HARD: first half %.3f (sine %.3f), second half %.5f", on, sineRms, off));
            // smooth: a cosine, half way down at a quarter of the cycle
            auto sm = run (FlowGate::makeFill (FlowGate::fillPulse), false, 4.0f, 48000);
            const float quarter = rmsAt (sm, 24000 + 3000 - 48, 96);
            check (std::abs (quarter / sineRms - 0.5f) < 0.03f, juce::String::formatted ("Pulse, smooth: %.2f of the level at a quarter cycle (0.5)", quarter / sineRms));
        }
        {
            // a 4-step pattern at 2 Hz: every step 6000 samples, levels 1, 0, 0.5, 0
            swarm::StepPattern pat;
            pat.numSteps = 4;
            pat.level = { 1.0f, 0.0f, 0.5f, 0.0f };
            auto out = run (pat, true, 2.0f, 96000);
            const float l0 = rmsAt (out, 48000 + 1000, 4000), l1 = rmsAt (out, 54000 + 1000, 4000), l2 = rmsAt (out, 60000 + 1000, 4000), l3 = rmsAt (out, 66000 + 1000, 4000);
            check (std::abs (l0 / sineRms - 1.0f) < 0.02f && l1 < 1.0e-4f && std::abs (l2 / sineRms - 0.5f) < 0.02f && l3 < 1.0e-4f,
                   juce::String::formatted ("4 steps [1 0 0.5 0]: %.2f %.2f %.2f %.2f of the level", l0 / sineRms, l1 / sineRms, l2 / sineRms, l3 / sineRms));
            // the step edges are short but rounded: no energy above 8 kHz from a 1 kHz sine beyond -40 dB
            const double hf = toneDb (out, sr, 9000.0, 48000, 48000) - toneDb (out, sr, 1000.0, 48000, 48000);
            check (hf < -40.0, juce::String::formatted ("HARD edges are rounded: 9 kHz vs 1 kHz %.1f dB", hf));
        }
        {
            // editing a level while it plays: the change glides (no click)
            swarm::StepPattern pat;
            pat.numSteps = 1;
            pat.level[0] = 1.0f;
            auto out = run (pat, true, 2.0f, 48000, [&] (FlowGate& g, int i)
            {
                if (i == 24064) { pat.level[0] = 0.0f; g.setPattern (pat); }
            });
            float worst = 0.0f;
            for (int i = 2; i < out.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (out.getSample (0, i) - 2.0f * out.getSample (0, i - 1) + out.getSample (0, i - 2)));
            // a 1 kHz sine's own second difference is ~0.004; a jump of 0.25 would be a click
            check (worst < 0.01f && rmsAt (out, 40000, 8000) < 1.0e-4f, juce::String::formatted ("level 1 -> 0 while playing: largest step %.4f, then silent", worst));
        }
        {
            // the fills: Pulse is the parameter default; through the processor, Gallop gates the steps
            PresetManager::ValueMap v;
            PresetManager::writeWingFill (v, FlowGate::fillPulse);
            check (v[ParamIDs::wgSteps] == 2.0f && v[ParamIDs::wgLevels[0]] == 100.0f && v[ParamIDs::wgLevels[1]] == 0.0f, "Pulse = 2 steps, on / off (the default)");
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::flowOn, 1.0f);
            setParam (p, ParamIDs::flowAmount, 100.0f);
            setParam (p, ParamIDs::flowSpeed, 2.0f);
            PresetManager::writeWingFill (v, FlowGate::fillGallop);
            for (const auto& [id, val] : v)
                setParam (p, id.toRawUTF8(), val);
            auto out = render (p, makeSine (sr, 96000, 1000.0, 0.25f), sr, 256);
            const float l0 = rmsAt (out, 48000 + 1000, 4000), l1 = rmsAt (out, 54000 + 1000, 4000), l2 = rmsAt (out, 60000 + 1000, 4000), l3 = rmsAt (out, 66000 + 1000, 4000);
            check (l0 > 0.9f * sineRms && l1 < 1.0e-3f && l2 > 0.9f * sineRms && l3 > 0.9f * sineRms,
                   juce::String::formatted ("processor, Gallop [1 0 1 1]: %.2f %.2f %.2f %.2f of the level", l0 / sineRms, l1 / sineRms, l2 / sineRms, l3 / sineRms));
            // a session without the step parameters opens as the old gate: Pulse
            check (p.getAPVTS().getRawParameterValue (ParamIDs::wgSteps)->load() == 4.0f, "steps parameter applied");
        }
    }

    void testStomps()
    {
        std::printf ("\nStomps: VENOM and STING engage / disengage what they are wired to\n");
        const double sr = 48000.0;
        auto guitar = makeGuitar (sr, 48000);
        auto rendered = [&] (std::function<void (SwarmnessAudioProcessor&)> setup)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setup (p);
            return render (p, guitar, sr, 256);
        };
        auto clean = rendered ([] (SwarmnessAudioProcessor&) {});
        auto fuzzOn = rendered ([] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::fuzzOn, 1.0f); });
        {
            // VENOM wired to SMOKE (On) and not to HIVE: holding it = the fuzz, nothing else
            auto out = rendered ([] (SwarmnessAudioProcessor& p)
            {
                setParam (p, ParamIDs::venomBlock[Chain::pitch], 0.0f);
                setParam (p, ParamIDs::venomBlock[Chain::smoke], 1.0f);
                setParam (p, ParamIDs::magicHold, 1.0f);
            });
            const double vsFuzz = nullDb (out, fuzzOn, 0, 9600, 38400), vsClean = nullDb (out, clean, 0, 9600, 38400);
            check (vsFuzz < -60.0 && vsClean > -20.0, juce::String::formatted ("VENOM -> SMOKE on: equals SMOKE on (%.1f dB), not the clean signal (%.1f dB)", vsFuzz, vsClean));
        }
        {
            // STING wired to SMOKE (Off) while SMOKE's power is on: holding it drops the fuzz
            auto out = rendered ([] (SwarmnessAudioProcessor& p)
            {
                setParam (p, ParamIDs::fuzzOn, 1.0f);
                setParam (p, ParamIDs::stingBlock[Chain::smoke], 2.0f);
                setParam (p, ParamIDs::stingHold, 1.0f);
            });
            const double vsClean = nullDb (out, clean, 0, 9600, 38400);
            check (vsClean < -60.0, juce::String::formatted ("STING -> SMOKE off: the clean signal (%.1f dB)", vsClean));
        }
        {
            // the default wiring is the old VENOM: HIVE on with self-oscillation
            auto out = rendered ([] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::magicHold, 1.0f); });
            check (nullDb (out, clean, 0, 9600, 38400) > -20.0, "VENOM by default: HIVE engaged");
            // STING drags SHIFT A in
            auto shifted = rendered ([] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::stingShiftA, 1.0f); setParam (p, ParamIDs::stingHold, 1.0f); });
            auto octave = rendered ([] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::oct1, 1.0f); });
            check (nullDb (shifted, octave, 0, 9600, 38400) < -60.0, "STING -> SHIFT A: the same as the SHIFT A footswitch");
        }
        {
            // the wiring is a scene / preset setting, the footswitch itself is not
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::stingBlock[Chain::crypt], 1.0f);
            setParam (p, ParamIDs::stingHold, 1.0f);
            p.getPresetManager().saveUserPreset ("Stomp Test");
            SwarmnessAudioProcessor q;
            resetToInit (q);
            q.getPresetManager().loadPreset ("Stomp Test");
            check (q.getAPVTS().getRawParameterValue (ParamIDs::stingBlock[Chain::crypt])->load() == 1.0f
                   && q.getAPVTS().getRawParameterValue (ParamIDs::stingHold)->load() == 0.0f, "the wiring is saved with the preset, the footswitch state is not");
            p.getPresetManager().deleteUserPreset ("Stomp Test");
        }
    }

    /** Dominant frequency by zero crossings (Hz) over a window. */
    static double zeroCrossingHz (const juce::AudioBuffer<float>& b, double sr, int from, int len)
    {
        int crossings = 0;
        for (int i = from + 1; i < from + len; ++i)
            if ((b.getSample (0, i) >= 0.0f) != (b.getSample (0, i - 1) >= 0.0f))
                ++crossings;
        return 0.5 * crossings * sr / len;
    }

    void testStutter()
    {
        std::printf ("\nHIVE STUTTER move: the repeat is a re-triggered slice\n");
        const double sr = 48000.0;
        auto renderMove = [&] (int move)
        {
            juce::AudioBuffer<float> in (2, (int) (sr * 2.0));
            in.clear();
            for (int i = 0; i < (int) (0.25 * sr); ++i)
            {
                const float v = 0.3f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) sr) * juce::jmin (1.0f, (float) i / 480.0f);
                in.setSample (0, i, v); in.setSample (1, i, v);
            }
            HiveBlock h;
            h.prepare (sr, 256);
            HiveBlock::Settings s;
            s.voicesOn = true; s.drone = 0.0f; s.queen = 0.0f; s.trails = 1.0f; s.repeatSeconds = 0.3f; s.fromDry = true; s.mix = 1.0f; s.tone = 1.0f;
            for (auto& m : s.steps.move) m = move;
            h.setParams (s);
            for (int i = 0; i < in.getNumSamples(); i += 256)
            {
                float* ptr[2] { in.getWritePointer (0, i), in.getWritePointer (1, i) };
                h.process (ptr, 2, 256);
            }
            return in;
        };
        auto held = renderMove (HiveBlock::hold), stuttered = renderMove (HiveBlock::stutter);
        // the second repeat: HOLD plays the burst through, STUTTER re-triggers its first 50 ms slice with gaps.
        // (A pass takes TIME + the trail shifter's delay and the steps follow the repeats: find where it comes back.)
        int from = (int) (0.62 * sr);
        while (from < (int) (0.8 * sr) && held.getRMSLevel (0, from, 48) < 0.05f)
            ++from;
        const int slice = (int) (0.3 * sr / 6.0);
        float loud = 0.0f, quiet = 1.0f;
        for (int k = 0; k < 5; ++k)
        {
            loud  = juce::jmax (loud,  stuttered.getRMSLevel (0, from + k * slice + slice / 4, slice / 4));
            if (k > 0)
                quiet = juce::jmin (quiet, stuttered.getRMSLevel (0, from + k * slice - 48, 96));   // between two slices
        }
        const float heldLevel = held.getRMSLevel (0, from, 3 * slice);
        check (allFinite (stuttered) && loud > 0.3f * heldLevel && quiet < 0.25f * loud && nullDb (stuttered, held, 0, from, from + 3 * slice) > -20.0,
               juce::String::formatted ("slices %.3f, edges %.3f (HOLD %.3f; the second repeat at %.3f s)", loud, quiet, heldLevel, from / sr));
    }

    void testCrushTail()
    {
        std::printf ("\nCRUSH on a dying note: it fades as it is, no chirp when only a few steps are left (SMOKE, SHIFT, HIVE)\n");
        const double sr = 48000.0;
        juce::AudioBuffer<float> note (2, (int) (6.0 * sr));
        for (int i = 0; i < note.getNumSamples(); ++i)
        {
            const double t = i / sr, w = juce::MathConstants<double>::twoPi * 110.0 * t;
            const float v = (float) (0.3 * std::exp (-1.6 * t) * (std::sin (w) + 0.4 * std::sin (2.0 * w) * std::exp (-t) + 0.2 * std::sin (3.0 * w) * std::exp (-2.0 * t)));
            note.setSample (0, i, v);
            note.setSample (1, i, v);
        }
        using Set = std::vector<std::pair<const char*, float>>;
        const std::pair<const char*, Set> blocks[] {
            { "SMOKE", { { ParamIDs::fuzzOn, 1.0f }, { ParamIDs::fuzz, 40.0f } } },
            { "SHIFT", { { ParamIDs::shOn, 1.0f }, { ParamIDs::shiftA, -12.0f }, { ParamIDs::stingMix, 100.0f } } },
            { "HIVE",  { { ParamIDs::rbOn, 1.0f }, { ParamIDs::rbRaw, 0.0f }, { ParamIDs::rbMix, 100.0f }, { ParamIDs::rbMagic, 0.0f } } } };
        const char* const knobs[] { ParamIDs::fuzzCrush, ParamIDs::shCrush, ParamIDs::hvCrush };
        for (int b = 0; b < 3; ++b)
            for (float crush : { 30.0f, 60.0f, 100.0f })
            {
                auto play = [&] (float amount)
                {
                    SwarmnessAudioProcessor p;
                    resetToInit (p);
                    for (const auto& [id, v] : blocks[b].second) setParam (p, id, v);
                    setParam (p, knobs[b], amount);
                    return render (p, note, sr, 256);
                };
                // brightness: how much the signal moves from sample to sample against its level
                auto bright = [&] (const juce::AudioBuffer<float>& buf, double t, double& level)
                {
                    const int from = (int) (t * sr), n = 4800;
                    double d = 0.0, e = 1.0e-30;
                    for (int i = from; i < from + n; ++i)
                    {
                        const double x = buf.getSample (0, i), y = buf.getSample (0, i - 1);
                        d += (x - y) * (x - y);
                        e += x * x;
                    }
                    level = 10.0 * std::log10 (e / n);
                    return std::sqrt (d / e);
                };
                const auto out = play (crush), plain = play (0.0f);
                double before = 0.0, worst = 0.0, last = 0.0, plainLast = 0.0;
                for (double t = 0.5; t < 5.8; t += 0.1)
                {
                    double level = 0.0, plainLevel = 0.0;
                    const double now = bright (out, t, level), without = bright (plain, t, plainLevel);
                    if (t < 1.0) before = juce::jmax (before, now);
                    if (plainLevel > -80.0) plainLast = t;
                    if (level < -80.0) continue;
                    last = t;
                    if (t >= 1.0) worst = juce::jmax (worst, now / juce::jmax (before, without));   // (the block's own tail aside)
                }
                check (worst < 1.8 && last > plainLast - 0.35, juce::String::formatted ("%s CRUSH %.0f: the tail gets %.1f times as bright as the note, heard for %.1f s (without: %.1f s)",
                                                                    blocks[b].first, crush, worst, last, plainLast));
            }
    }

    void testCrushAndRing()
    {
        std::printf ("\nSMOKE CRUSH and SWARM RING\n");
        const double sr = 48000.0;
        {
            auto renderFuzz = [&] (float crush)
            {
                FuzzStage f;
                f.prepare (sr, 256);
                FuzzStage::Settings s;
                s.fuzz = 0.5f; s.crush = crush; s.sag = 0.0f;
                f.setParams (true, s);
                auto buf = makeSine (sr, 48000, 220.0, 0.1f);
                for (int i = 0; i < 48000; i += 256)
                {
                    float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                    f.process (ptr, 2, juce::jmin (256, 48000 - i));
                }
                return buf;
            };
            auto plain = renderFuzz (0.0f), crushed = renderFuzz (1.0f);
            int held = 0;
            for (int i = 24001; i < 48000; ++i)
                held += std::abs (crushed.getSample (0, i) - crushed.getSample (0, i - 1)) < 1.0e-4f ? 1 : 0;
            const double heldRatio = held / 23999.0;
            const double diff = nullDb (crushed, plain, 0, 24000, 48000);
            check (allFinite (crushed) && diff > -20.0 && heldRatio > 0.8,
                   juce::String::formatted ("CRUSH 100: the fuzz is sample-held (%.0f%% repeated samples), %.1f dB away from CRUSH 0", 100.0 * heldRatio, diff));
            const double again = nullDb (plain, renderFuzz (0.0f), 0, 24000, 48000);
            check (again < -200.0, juce::String::formatted ("CRUSH 0: untouched (%.1f dB)", again));
        }
        {
            auto renderSwarm = [&] (float ring)
            {
                SwarmChorus c;
                c.prepare (sr);
                c.setParams (0.5f, 0.0f, 1.0f, false, ring);
                auto buf = makeSine (sr, 48000, 1000.0, 0.25f);
                for (int i = 0; i < 48000; i += 256)
                {
                    float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                    c.process (ptr, 2, juce::jmin (256, 48000 - i));
                }
                return buf;
            };
            auto ringed = renderSwarm (1.0f), plain = renderSwarm (0.0f);
            const double hz = SwarmChorus::ringHz (1.0f);
            const double tone = toneDb (ringed, sr, 1000.0, 24000, 24000);   // (from, length)
            const double lo = toneDb (ringed, sr, 1000.0 - hz, 24000, 24000), hi = toneDb (ringed, sr, 1000.0 + hz, 24000, 24000);
            const double plainHi = toneDb (plain, sr, 1000.0 + hz, 24000, 24000) - toneDb (plain, sr, 1000.0, 24000, 24000);
            check (allFinite (ringed) && lo > tone - 3.0 && hi > tone - 3.0 && plainHi < -40.0,
                   juce::String::formatted ("RING 100 (%.0f Hz): sidebands %.1f / %.1f dB vs the tone %.1f dB; RING 0: %.1f dB", hz, lo, hi, tone, plainHi));
        }
    }

    void testFuzzCircuits()
    {
        std::printf ("\nSMOKE: five circuits, and HOWL\n");
        const double sr = 48000.0;
        const char* names[] { "JUMBO", "RUST", "TORN", "OCTAVE", "LOGIC" };
        auto play = [&] (FuzzStage::Settings s, juce::AudioBuffer<float> b)
        {
            FuzzStage f;
            f.prepare (sr, 256);
            f.setParams (true, s);
            for (int i = 0; i < b.getNumSamples(); i += 256)
            {
                float* x[2] { b.getWritePointer (0, i), b.getWritePointer (1, i) };
                f.process (x, 2, juce::jmin (256, b.getNumSamples() - i));
            }
            return b;
        };
        auto rmsDb = [] (const juce::AudioBuffer<float>& b, int from, int n) { return juce::Decibels::gainToDecibels ((double) b.getRMSLevel (0, from, n), -150.0); };
        const auto guitar = makeGuitar (sr, 96000);

        // they are level with each other, at any FUZZ
        for (float fz : { 0.35f, 0.7f, 1.0f })
        {
            juce::String line;
            double lo = 100.0, hi = -100.0;
            for (int c = 0; c < fuzzcircuits::numTypes; ++c)
            {
                FuzzStage::Settings s;
                s.fuzz = fz; s.circuit = c;
                const auto out = play (s, guitar);
                const double db = rmsDb (out, 24000, 72000);
                line << " " << names[c] << " " << juce::String (db, 1);
                lo = juce::jmin (lo, db); hi = juce::jmax (hi, db);
                if (! allFinite (out) || out.getMagnitude (0, 96000) > 2.0f)
                    check (false, juce::String (names[c]) + " stays finite and under 2");
            }
            check (hi - lo < 7.0, juce::String::formatted ("FUZZ %.0f%%: within %.1f dB of each other -", fz * 100.0f, hi - lo) + line);
        }

        // what makes each one itself: partials of a 110 Hz note against its fundamental
        auto partial = [&] (int c, float amp, double ratio)
        {
            FuzzStage::Settings s;
            s.circuit = c;
            const auto out = play (s, makeSine (sr, 48000, 110.0, amp));
            return toneDb (out, sr, 110.0 * ratio, 28800, 19200) - (ratio == 1.0 ? 0.0 : toneDb (out, sr, 110.0, 28800, 19200));
        };
        check (partial (fuzzcircuits::octave, 0.1f, 2.0) > 6.0 && partial (fuzzcircuits::jumbo, 0.1f, 2.0) < -20.0, "OCTAVE: the octave is over the note; JUMBO has hardly any");
        check (partial (fuzzcircuits::logic, 0.1f, 0.5) > -6.0 && partial (fuzzcircuits::jumbo, 0.1f, 0.5) < -60.0, "LOGIC: an octave below comes along");
        const double rustTouch = partial (fuzzcircuits::rust, 0.3f, 3.0) - partial (fuzzcircuits::rust, 0.01f, 3.0);
        const double jumboTouch = partial (fuzzcircuits::jumbo, 0.3f, 3.0) - partial (fuzzcircuits::jumbo, 0.01f, 3.0);
        check (rustTouch > jumboTouch + 10.0, juce::String::formatted ("RUST: cleans up under a light touch (its 3rd falls %.0f dB, JUMBO's %.0f)", rustTouch, jumboTouch));
        const double tornFall = partial (fuzzcircuits::torn, 0.3f, 1.0) - partial (fuzzcircuits::torn, 0.005f, 1.0);
        const double jumboFall = partial (fuzzcircuits::jumbo, 0.3f, 1.0) - partial (fuzzcircuits::jumbo, 0.005f, 1.0);
        check (tornFall > jumboFall + 30.0, juce::String::formatted ("TORN: shuts under a dying note (%.0f dB down, JUMBO %.0f)", tornFall, jumboFall));

        // HOWL: sings in silence, steadily and in tune with itself; the note pushes it aside; nothing at 0
        for (int c = 0; c < fuzzcircuits::numTypes; ++c)
        {
            FuzzStage::Settings s;
            s.circuit = c;
            juce::AudioBuffer<float> silence (2, 72000);
            silence.clear();
            const double off = rmsDb (play (s, silence), 48000, 24000);
            s.howl = 0.6f;
            const auto alone = play (s, silence);
            const double on = rmsDb (alone, 48000, 24000);
            check (off < -100.0 && on > -26.0 && on < -6.0 && allFinite (alone), juce::String::formatted ("%s: HOWL 60 sings by itself at %.0f dB (0: %.0f dB)", names[c], on, off));
            auto low = s;
            low.fuzz = 0.4f;
            // the lowest partial that carries the sound (LOGIC sings with its octave below)
            auto pitch = [&] (const juce::AudioBuffer<float>& b)
            {
                std::vector<double> level;
                for (int hz = 40; hz < 2400; hz += 2) level.push_back (toneDb (b, sr, hz, 48000, 24000));
                const double top = *std::max_element (level.begin(), level.end());
                for (size_t k = 1; k + 1 < level.size(); ++k)
                    if (level[k] > top - 9.0 && level[k] >= level[k - 1] && level[k] >= level[k + 1]) return 40 + 2 * (int) k;
                return 0;
            };
            const int high = pitch (alone), deep = pitch (play (low, silence));
            juce::AudioBuffer<float> sum (1, 72000);
            sum.clear();
            sum.addFrom (0, 0, alone, 0, 0, 72000, 0.5f);
            sum.addFrom (0, 0, alone, 1, 0, 72000, 0.5f);
            const double mono = juce::Decibels::gainToDecibels ((double) sum.getRMSLevel (0, 24000, 48000), -150.0);
            check (mono > on - 3.0, juce::String::formatted ("...and stays there in mono (%.1f dB)", mono - on));
            check (high > deep * 5 / 4, juce::String::formatted ("...FUZZ moves its pitch (%d Hz, %d Hz at FUZZ 40)", high, deep));
            check (high < 400, juce::String::formatted ("...in the guitar's own register, not a whistle (%d Hz)", high));
            s.howl = 0.35f;
            const auto note = play (s, makeSine (sr, 48000, 110.0, 0.3f));
            double between = -200.0;
            // (half way between the partials of the note and of the octave below it)
            for (double hz = 200.0; hz < 4000.0; hz += 110.0)
                between = juce::jmax (between, toneDb (note, sr, hz - 7.5, 28800, 19200));
            check (between < toneDb (note, sr, 110.0, 28800, 19200) - 20.0, juce::String::formatted ("...a note pushes it aside (%.0f dB)", between));
        }

        // under a dying note it sinks: the pitch at rest is the lowest one
        check (fuzzcircuits::Howl::pitchHz (0.7f, 0.0f, 0.5f, 0.0f) < 0.85f * fuzzcircuits::Howl::pitchHz (0.7f, 0.0f, 0.5f, 0.4f), "HOWL glides down as the note dies");

        // another circuit: no bang, and what it is afterwards does not depend on what it was
        {
            FuzzStage f;
            f.prepare (sr, 256);
            FuzzStage::Settings s;
            f.setParams (true, s);
            auto b = makeSine (sr, 96000, 110.0, 0.2f);
            float jump = 0.0f, last = 0.0f;
            for (int i = 0; i < 96000; i += 256)
            {
                s.circuit = i < 48000 ? fuzzcircuits::jumbo : fuzzcircuits::rust;
                f.setParams (true, s);
                float* x[2] { b.getWritePointer (0, i), b.getWritePointer (1, i) };
                f.process (x, 2, juce::jmin (256, 96000 - i));
            }
            float usual = 0.0f;
            for (int i = 24000; i < 96000; ++i)
            {
                const float d = std::abs (b.getSample (0, i) - last);
                last = b.getSample (0, i);
                if (i > 47000 && i < 50000) jump = juce::jmax (jump, d);
                else if (i > 24000)         usual = juce::jmax (usual, d);
            }
            check (jump < usual * 1.5f, juce::String::formatted ("a new circuit comes in without a click (step %.3f, playing %.3f)", jump, usual));
        }
    }

    void testProgramChange()
    {
        std::printf ("\nMIDI Program Change -> presets\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        const auto names = p.getPresetManager().getAllPresetNames();
        juce::AudioBuffer<float> audio (2, 256);
        audio.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::programChange (1, 5), 0);
        p.processBlock (audio, midi);
        p.flushPendingChanges();
        check (p.getPresetManager().getCurrentPresetName() == names[5], "Program Change 5 loads preset #5 (" + names[5] + ")");
        juce::MidiBuffer out;
        const int last = juce::jmin (127, names.size() - 1);
        out.addEvent (juce::MidiMessage::programChange (1, last), 0);
        p.processBlock (audio, out);
        p.flushPendingChanges();
        check (p.getPresetManager().getCurrentPresetName() == names[last], "the last number of the list loads its preset (" + names[last] + ")");
    }

    //==============================================================================
    /** AUTO on a dry guitar with SHIFT's switches: the pattern, eight steps of an eighth at 120 BPM (12000 samples). */
    void setAutoPattern (SwarmnessAudioProcessor& p, int run, std::initializer_list<int> steps)
    {
        setParam (p, ParamIDs::atOn, 1.0f);
        setParam (p, ParamIDs::atRun, (float) run);
        setParam (p, ParamIDs::atSteps, (float) steps.size());
        setParam (p, ParamIDs::atDiv, 3.0f);
        setParam (p, ParamIDs::atTempo, 120.0f);
        int k = 0;
        for (int s : steps)
            setParam (p, ParamIDs::atStep[k++], (float) s);
    }

    /** Plays `in`; before each block `press` may move the footswitches. */
    juce::AudioBuffer<float> playThrough (SwarmnessAudioProcessor& p, const juce::AudioBuffer<float>& in, double sr, int blockSize,
                                          const std::function<void (int)>& press = {}, int maxBlock = 0)
    {
        p.prepareToPlay (sr, maxBlock > 0 ? maxBlock : blockSize);
        juce::AudioBuffer<float> out (in);
        juce::MidiBuffer midi;
        for (int i = 0; i < in.getNumSamples(); i += blockSize)
        {
            if (press) press (i);
            const int n = juce::jmin (blockSize, in.getNumSamples() - i);
            juce::AudioBuffer<float> b (out.getArrayOfWritePointers(), 2, i, n);
            p.processBlock (b, midi);
        }
        return out;
    }

    float worstDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        float worst = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return worst;
    }

    void testFootswitchPattern()
    {
        std::printf ("\nAUTO: a pattern presses the footswitches\n");
        const double sr = 48000.0;
        const auto guitar = makeGuitar (sr, (int) (4.0 * sr));
        const float* x[] { guitar.getReadPointer (0), guitar.getReadPointer (1) };

        // the steps start on the same samples whatever the block size
        auto trace = [&] (FootswitchPattern::Settings s, int blockSize)
        {
            FootswitchPattern pat;
            pat.prepare (sr);
            std::vector<int> steps;
            for (int i = 0; i < guitar.getNumSamples(); i += blockSize)
                for (int done = 0, n = juce::jmin (blockSize, guitar.getNumSamples() - i); done < n;)
                {
                    const float* at[] { x[0] + i + done, x[1] + i + done };
                    const int len = pat.advance (s, at, 2, n - done);
                    if (len < 1 || len > n - done) { check (false, "a slice lies inside the block"); return steps; }
                    steps.insert (steps.end(), (size_t) len, pat.step());
                    done += len;
                }
            return steps;
        };
        FootswitchPattern::Settings s;
        s.on = true;
        s.stepSamples = 5333.3333;
        s.numSteps = 5;
        for (int run : { (int) FootswitchPattern::always, (int) FootswitchPattern::onPick })
        {
            s.run = run;
            const auto one = trace (s, 1), odd = trace (s, 37), big = trace (s, 4096);
            check (one == odd && one == big && one.size() == (size_t) guitar.getNumSamples(),
                   juce::String (run == 0 ? "ALWAYS" : "PICK") + ": the same steps on the same samples in blocks of 1, 37 and 4096");
            if (run == 0)
                check (one[5333] == 0 && one[5334] == 1 && one[(size_t) (5333.3333 * 5.0) + 2] == 0, "...a step is as long as it should be, and the pattern comes round");
        }
        // PICK: a pluck every half second; three steps of 100 ms, then it waits for the next one
        s.run = FootswitchPattern::onPick;
        s.stepSamples = 4800.0;
        s.numSteps = 3;
        const auto picked = trace (s, 256);
        int starts = 0, late = 0;
        for (size_t i = 1; i < picked.size(); ++i)
            if (picked[i] == 0 && picked[i - 1] != 0)
            {
                ++starts;
                late = juce::jmax (late, (int) (i % 24000));
            }
        check (starts + (picked[0] == 0 ? 1 : 0) == 8, "PICK: one pass per pluck (" + juce::String (starts) + " more after the first, 8 plucks)");
        check (late < 240, "...it starts within 5 ms of the pluck (" + juce::String (late) + " samples)");
        check (picked[23000] == -1, "...and stops after its last step");

        // the sound: exactly what a foot on the switches would do, at every step's first sample
        for (auto [name, steps] : { std::pair<const char*, std::vector<int>> { "SHIFT A / B", { 1, 0, 2, 3 } }, { "VENOM / STING", { 4, 0, 8, 1 } } })
        {
            auto setUp = [&] (SwarmnessAudioProcessor& p)
            {
                resetToInit (p);
                setParam (p, ParamIDs::shiftA, 12.0f);
                setParam (p, ParamIDs::shiftB, -5.0f);
                setParam (p, ParamIDs::stingBlock[Chain::smoke], 1.0f);
            };
            SwarmnessAudioProcessor foot, pattern;
            setUp (foot);
            setUp (pattern);
            setAutoPattern (pattern, 0, { steps[0], steps[1], steps[2], steps[3] });
            const auto byFoot = playThrough (foot, guitar, sr, 480, [&, st = steps] (int i)
            {
                const int m = st[(size_t) ((i / 12000) % 4)];
                setParam (foot, ParamIDs::oct1, (m & 1) != 0 ? 1.0f : 0.0f);
                setParam (foot, ParamIDs::oct2, (m & 2) != 0 ? 1.0f : 0.0f);
                setParam (foot, ParamIDs::magicHold, (m & 4) != 0 ? 1.0f : 0.0f);
                setParam (foot, ParamIDs::stingHold, (m & 8) != 0 ? 1.0f : 0.0f);
            });
            const auto byPattern = playThrough (pattern, guitar, sr, 480);
            SwarmnessAudioProcessor still;
            setUp (still);
            const auto plain = playThrough (still, guitar, sr, 480);
            check (worstDifference (byFoot, plain) > 0.01f, juce::String (name) + ": the switches change the sound");
            check (worstDifference (byFoot, byPattern) < 1.0e-6f, "...and AUTO sounds exactly like a foot (off by "
                                                                      + juce::String (worstDifference (byFoot, byPattern), 7) + ")");
            // larger blocks than a step
            SwarmnessAudioProcessor coarse;
            setUp (coarse);
            setAutoPattern (coarse, 0, { steps[0], steps[1], steps[2], steps[3] });
            check (allFinite (playThrough (coarse, guitar, sr, 16384, {}, 4096)), "...finite in blocks longer than a step");
        }

        // the song: it follows the bar
        {
            struct Song : juce::AudioPlayHead
            {
                double ppq = 0.0;
                bool playing = true;
                juce::Optional<PositionInfo> getPosition() const override
                {
                    PositionInfo i;
                    i.setBpm (90.0);
                    i.setPpqPosition (ppq);
                    i.setIsPlaying (playing);
                    return i;
                }
            } song;
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setAutoPattern (p, 0, { 0, 1, 0, 2 });
            p.setPlayHead (&song);
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            bool right = true;
            for (double ppq : { 0.51, 1.01, 1.51, 2.51, 9.6 })
            {
                song.ppq = ppq;
                juce::AudioBuffer<float> b (2, 256);
                b.clear();
                p.processBlock (b, midi);
                right = right && p.getMeters().autoStep.load() == (int) std::floor (ppq * 2.0) % 4;
            }
            check (right, "with the host playing the step is where the song is");
            p.setPlayHead (nullptr);
        }

        // HOLD: a held switch plays the pattern instead of itself
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setAutoPattern (p, 2, { 2, 0 });
            int before = 99, first = 99, second = 99, after = 99;
            playThrough (p, guitar, sr, 480, [&] (int i)
            {
                if (i == 4800) before = p.getMeters().autoPressed.load();
                if (i == 4800) setParam (p, ParamIDs::oct1, 1.0f);
                if (i == 9600) first = p.getMeters().autoPressed.load();
                if (i == 24000) second = p.getMeters().autoPressed.load();
                if (i == 24000) setParam (p, ParamIDs::oct1, 0.0f);
                if (i == 28800) after = p.getMeters().autoPressed.load();
            });
            check (before == 0 && first == 2 && second == 0 && after == 0, "HOLD: runs from its first step while a switch is held");

            SwarmnessAudioProcessor silent, none;
            for (auto* q : { &silent, &none })
                resetToInit (*q);
            setAutoPattern (silent, 2, { 0, 0 });
            setParam (silent, ParamIDs::shiftA, 12.0f);
            const auto held = playThrough (silent, guitar, sr, 480, [&] (int i) { if (i == 0) setParam (silent, ParamIDs::oct1, 1.0f); });
            check (worstDifference (held, playThrough (none, guitar, sr, 480)) < 1.0e-6f, "...the switch itself does not sound, only the steps do");
        }

        // bypassed it stays out; LOOP's button is only ever pressed by a foot
        {
            SwarmnessAudioProcessor p, plain;
            for (auto* q : { &p, &plain })
            {
                resetToInit (*q);
                setParam (*q, ParamIDs::bypass, 1.0f);
            }
            setAutoPattern (p, 0, { 1, 4 });
            check (worstDifference (playThrough (p, guitar, sr, 480), playThrough (plain, guitar, sr, 480)) == 0.0f, "bypassed: AUTO presses nothing");
            setParam (p, ParamIDs::bypass, 0.0f);
            setParam (p, ParamIDs::venomLoop, 1.0f);
            int state = 0, pressed = 0;
            playThrough (p, guitar, sr, 480, [&] (int) { state = juce::jmax (state, p.getMeters().loopState.load()); pressed |= p.getMeters().autoPressed.load(); });
            check (state == 0 && pressed == 5, "VENOM wired to LOOP: the pattern does not record");
        }
    }

    /** What LEARN sets INPUT to after hearing `in` (from +3 dB, to see that it leaves INPUT alone when it should). */
    float learnedInputDb (const juce::AudioBuffer<float>& in, double sr, int blockSize)
    {
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::input, 3.0f);
        p.prepareToPlay (sr, blockSize);
        p.startInputLearn();
        juce::MidiBuffer midi;
        for (int i = 0; i + blockSize <= in.getNumSamples(); i += blockSize)
        {
            juce::AudioBuffer<float> block (2, blockSize);
            for (int ch = 0; ch < 2; ++ch)
                block.copyFrom (ch, 0, in, ch, i, blockSize);
            p.processBlock (block, midi);
        }
        p.flushPendingChanges();
        check (! p.isInputLearning(), "LEARN is over after five seconds");
        return p.getAPVTS().getRawParameterValue (ParamIDs::input)->load();
    }

    void testInputLearn()
    {
        std::printf ("\nINPUT LEARN: five seconds of playing set the input gain\n");
        const double sr = 48000.0;
        const int n = (int) (6.0 * sr);
        for (int blockSize : { 64, 256, 2048 })
        {
            const float db = learnedInputDb (makeSine (sr, n, 220.0, 0.1f), sr, blockSize);   // peaks at -20 dBFS
            check (std::abs (db - 15.0f) < 0.3f, juce::String::formatted ("peaks at -20 dBFS -> INPUT %+.1f dB (expected +15, blocks of %d)", db, blockSize));
        }
        // a hot guitar, like the recording the factory presets are levelled on: it stays about where it is
        const float hot = learnedInputDb (makeSine (sr, n, 220.0, 0.56f), sr, 256);
        check (std::abs (hot) < 0.3f, juce::String::formatted ("hard picking at -5 dBFS -> INPUT %+.1f dB (expected 0)", hot));

        // a knock on the strings, 14 dB over the playing, does not turn the guitar down
        auto knock = makeSine (sr, n, 220.0, 0.1f);
        for (int ch = 0; ch < knock.getNumChannels(); ++ch)
            for (int i = 0; i < 40; ++i)
                knock.setSample (ch, (int) (2.0 * sr) + i, 0.5f);
        const float k = learnedInputDb (knock, sr, 256);
        check (std::abs (k - 15.0f) < 0.3f, juce::String::formatted ("the same with one knock at -6 dBFS -> INPUT %+.1f dB (expected +15)", k));

        // nobody played: INPUT stays (it went to +18 dB)
        juce::AudioBuffer<float> hiss (2, n);
        juce::Random r (3);
        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < 2; ++ch)
                hiss.setSample (ch, i, 0.0005f * (r.nextFloat() * 2.0f - 1.0f));
        const float quiet = learnedInputDb (hiss, sr, 256);
        check (std::abs (quiet - 3.0f) < 0.05f, juce::String::formatted ("only hiss: INPUT stays at %+.1f dB", quiet));
    }

    void testBlockCopy()
    {
        std::printf ("\nCopy / paste of a block's settings\n");
        SwarmnessAudioProcessor a, b;
        a.getPresetManager().loadPreset ("Endless Sustain");
        resetToInit (b);
        const auto ids = a.getPresetManager().parameterIdsOf (Chain::drive);
        check (ids.contains (ParamIDs::drvDrive) && ids.contains (ParamIDs::drvCharacter) && ! ids.contains (Chain::slotIds[Chain::drive])
               && ! ids.contains (ParamIDs::ampGain) && ! ids.contains (ParamIDs::venomBlock[Chain::drive]),
               "WASP's ids: its knobs and character, not its chain slot, the AMP or the stomps' wiring (" + juce::String (ids.size()) + " ids)");
        const auto text = a.getPresetManager().copyBlock (Chain::drive);
        check (PresetManager::clipboardHoldsBlock (text, Chain::drive) && ! PresetManager::clipboardHoldsBlock (text, Chain::amp), "the clipboard text names the block");
        check (! b.getPresetManager().pasteBlock (Chain::amp, text), "WASP settings do not paste into the AMP");
        check (b.getPresetManager().pasteBlock (Chain::drive, text)
               && b.getAPVTS().getRawParameterValue (ParamIDs::drvCharacter)->load() == a.getAPVTS().getRawParameterValue (ParamIDs::drvCharacter)->load()
               && std::abs (b.getAPVTS().getRawParameterValue (ParamIDs::drvDrive)->load() - a.getAPVTS().getRawParameterValue (ParamIDs::drvDrive)->load()) < 0.01f
               && b.getAPVTS().getRawParameterValue (ParamIDs::ampMid)->load() != a.getAPVTS().getRawParameterValue (ParamIDs::ampMid)->load(),
               "pasted into another instance: WASP matches, the AMP is untouched");
        check (a.getPresetManager().parameterIdsOf (Chain::smoke).contains (ParamIDs::fuzzCrush)
               && a.getPresetManager().parameterIdsOf (Chain::swarm).contains (ParamIDs::swarmRing),
               "the appended knobs (CRUSH, RING) belong to their blocks");
    }

    void testPedalOrder()
    {
        std::printf ("\nFactory presets: the drive pedals (SMOKE, WASP) sit in front of the amp and the time effects\n");
        SwarmnessAudioProcessor p;
        juce::StringArray wrong;
        const int after[] { Chain::amp, Chain::cab, Chain::swarm, Chain::wings, Chain::haunt, Chain::crypt };
        for (const auto& name : p.getPresetManager().getAllPresetNames())
        {
            p.getPresetManager().loadPreset (name);
            for (int scene = 0; scene < PresetManager::kScenes; ++scene)
            {
                if (scene > 0 && ! p.getPresetManager().isSceneUsed (scene))
                    continue;
                p.getPresetManager().selectScene (scene);
                auto on = [&p] (const char* id) { return p.getAPVTS().getRawParameterValue (id)->load() > 0.5f; };
                std::array<float, Chain::numBlocks> slots {};
                for (int b = 0; b < Chain::numBlocks; ++b)
                    slots[(size_t) b] = p.getAPVTS().getRawParameterValue (Chain::slotIds[b])->load();
                const auto order = Chain::orderFromSlots (slots);
                auto position = [&order] (int block) { return (int) (std::find (order.begin(), order.end(), block) - order.begin()); };
                const std::pair<int, const char*> pedals[] { { Chain::smoke, ParamIDs::fuzzOn }, { Chain::drive, ParamIDs::drvOn } };
                for (auto [pedal, power] : pedals)
                {
                    if (! on (power))
                        continue;
                    for (int b : after)
                    {
                        const char* bp = b == Chain::amp ? ParamIDs::ampOn : b == Chain::cab ? ParamIDs::cabOn : b == Chain::swarm ? ParamIDs::swarmOn
                                       : b == Chain::wings ? ParamIDs::flowOn : b == Chain::haunt ? ParamIDs::dlOn : ParamIDs::revOn;
                        if (on (bp) && position (pedal) > position (b))
                            wrong.addIfNotAlreadyThere (name + (scene > 0 ? " / " + juce::String::charToString ((juce::juce_wchar) ('A' + scene)) : juce::String())
                                                        + ": " + Chain::names[pedal] + " after " + Chain::names[b]);
                    }
                }
            }
            p.getPresetManager().selectScene (0);
        }
        for (const auto& w : wrong)
            std::printf ("    %s\n", w.toRawUTF8());
        check (wrong.isEmpty(), juce::String::formatted ("every factory preset has SMOKE / WASP in front of AMP, CAB and the time effects (%d wrong)", wrong.size()));
    }

    void testBlockPresets()
    {
        std::printf ("\nBlock presets: a block from a factory preset, and the user's own\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        auto& pm = p.getPresetManager();
        const auto amps = pm.blockPresetSources (Chain::amp);
        check (amps.contains ("Modern Rhythm") && ! amps.contains ("Init") && ! amps.contains ("Jumbo Wall (FX)"), "AMP sources: presets with the AMP on, no FX copies (" + juce::String (amps.size()) + ")");
        check (pm.applyBlockFromPreset (Chain::amp, "Modern Rhythm") && p.getAPVTS().getRawParameterValue (ParamIDs::ampChannel)->load() == 2.0f
               && p.getAPVTS().getRawParameterValue (ParamIDs::ampOn)->load() == 1.0f && p.getAPVTS().getRawParameterValue (ParamIDs::cabOn)->load() == 0.0f,
               "the AMP of Modern Rhythm: LEAD, on - the CAB untouched");
        setParam (p, ParamIDs::ampGain, 8.5f);
        const auto dir = PresetManager::blockPresetsDirectory (Chain::amp);
        pm.deleteUserBlockPreset (Chain::amp, "Test Amp");
        check (pm.saveUserBlockPreset (Chain::amp, "Test Amp") && pm.getUserBlockPresets (Chain::amp).contains ("Test Amp"), "saved as a user block preset");
        setParam (p, ParamIDs::ampGain, 2.0f);
        check (pm.loadUserBlockPreset (Chain::amp, "Test Amp") && std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::ampGain)->load() - 8.5f) < 0.01f, "loaded back: GAIN 8.5");
        check (pm.deleteUserBlockPreset (Chain::amp, "Test Amp") && ! pm.getUserBlockPresets (Chain::amp).contains ("Test Amp"), "deleted");
    }

    void testOutputLimiter()
    {
        std::printf ("\nOutput limiter: a brickwall at -0.5 dBFS, transparent below it\n");
        const double sr = 48000.0;
        auto renderLevel = [&] (float amp)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::output, 0.0f);
            return render (p, makeSine (sr, 48000, 220.0, amp), sr, 256);
        };
        auto hot = renderLevel (2.0f);   // +6 dBFS in
        const float peak = hot.getMagnitude (0, 4800, 43200);
        check (peak <= 0.945f && peak > 0.9f, juce::String::formatted ("+6 dBFS sine: output peaks at %.2f dBFS", juce::Decibels::gainToDecibels (peak)));
        auto quiet = renderLevel (0.5f);
        const double thd = toneDb (quiet, sr, 660.0, 4800, 43200) - toneDb (quiet, sr, 220.0, 4800, 43200);
        check (std::abs (quiet.getMagnitude (0, 4800, 43200) - 0.5f) < 0.005f && thd < -90.0,
               juce::String::formatted ("-6 dBFS sine: untouched (peak %.3f, 3rd harmonic %.0f dB)", quiet.getMagnitude (0, 4800, 43200), thd));
    }

    void testStandaloneInput()
    {
        std::printf ("\nStandalone input: AUTO takes the one live channel of the interface\n");
        const double sr = 48000.0;
        SwarmnessAudioProcessor p;
        resetToInit (p);
        p.setStandaloneInputHandling (true);
        auto in = makeGuitar (sr, 48000);
        in.clear (1, 0, in.getNumSamples());   // the guitar on channel 1 (left) only
        auto out = render (p, in, sr, 256);
        check (nullDb (out, in, p.getLatencySamples(), 9600, 48000) > -20.0 && out.getRMSLevel (1, 9600, 38400) > 0.5f * out.getRMSLevel (0, 9600, 38400),
               "left only: both outputs carry the guitar");
        auto right = makeGuitar (sr, 48000);
        right.clear (0, 0, right.getNumSamples());
        SwarmnessAudioProcessor q;
        resetToInit (q);
        q.setStandaloneInputHandling (true);
        auto out2 = render (q, right, sr, 256);
        check (out2.getRMSLevel (0, 9600, 38400) > 0.5f * out2.getRMSLevel (1, 9600, 38400), "right only: both outputs carry the guitar");
        SwarmnessAudioProcessor r;
        resetToInit (r);
        r.setStandaloneInputHandling (true);
        r.setInputSource (SwarmnessAudioProcessor::InputSource::stereo);
        auto out3 = render (r, in, sr, 256);
        check (out3.getRMSLevel (1, 9600, 38400) < 1.0e-4f, "forced STEREO: the silent channel stays silent");
    }

    void testOutputHold()
    {
        std::printf ("\nOutput FREEZE and STOP\n");
        const double sr = 48000.0;
        OutputHold h;
        h.prepare (sr, 256);
        // a 330 Hz tone for 1 s, then silence: FREEZE at 0.8 s keeps a pad going through the silence
        juce::AudioBuffer<float> buf (2, (int) (3.0 * sr));
        buf.clear();
        for (int i = 0; i < (int) sr; ++i)
        {
            const float v = 0.3f * std::sin (2.0f * juce::MathConstants<float>::pi * 330.0f * (float) i / (float) sr);
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        for (int i = 0; i < buf.getNumSamples(); i += 256)
        {
            h.setParams (i >= (int) (0.8 * sr) && i < (int) (2.2 * sr), false, 1.0f);
            float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
            h.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
        }
        const float pad = buf.getRMSLevel (0, (int) (1.5 * sr), (int) (0.5 * sr)), after = buf.getRMSLevel (0, (int) (2.7 * sr), (int) (0.3 * sr));
        const double hz = zeroCrossingHz (buf, sr, (int) (1.5 * sr), (int) (0.4 * sr));
        check (allFinite (buf) && pad > 0.1f && std::abs (hz - 330.0) < 20.0 && after < 0.02f,
               juce::String::formatted ("FREEZE: a pad of %.2f RMS at %.0f Hz through the silence, gone %.4f after release", pad, hz, after));
        // STOP: the tone's frequency falls, the output halts, then comes back
        OutputHold s;
        s.prepare (sr, 256);
        juce::AudioBuffer<float> tone (2, (int) (4.0 * sr));
        for (int i = 0; i < tone.getNumSamples(); ++i)
        {
            const float v = 0.3f * std::sin (2.0f * juce::MathConstants<float>::pi * 330.0f * (float) i / (float) sr);
            tone.setSample (0, i, v); tone.setSample (1, i, v);
        }
        for (int i = 0; i < tone.getNumSamples(); i += 256)
        {
            s.setParams (false, i >= (int) (1.0 * sr) && i < (int) (2.5 * sr), 1.0f);
            float* ptr[2] { tone.getWritePointer (0, i), tone.getWritePointer (1, i) };
            s.process (ptr, 2, juce::jmin (256, tone.getNumSamples() - i));
        }
        const double before = zeroCrossingHz (tone, sr, (int) (0.5 * sr), (int) (0.2 * sr)), half = zeroCrossingHz (tone, sr, (int) (1.45 * sr), (int) (0.1 * sr));
        const float halted = tone.getRMSLevel (0, (int) (2.2 * sr), (int) (0.2 * sr)), back = tone.getRMSLevel (0, (int) (3.7 * sr), (int) (0.2 * sr));
        const double backHz = zeroCrossingHz (tone, sr, (int) (3.7 * sr), (int) (0.2 * sr));
        check (allFinite (tone) && std::abs (before - 330.0) < 10.0 && half < 0.8 * before && half > 0.3 * before && halted < 0.02f
               && back > 0.15f && std::abs (backHz - 330.0) < 10.0,
               juce::String::formatted ("STOP: %.0f Hz -> %.0f Hz half way, halted %.3f, back at %.0f Hz (%.2f)", before, half, halted, backHz, back));
    }

    void testLicence()
    {
        std::printf ("\nLicence: a 7-day trial, activation with a key, the dry signal after the trial\n");
        const auto dir = testFolder().getChildFile ("swarmness-licence-test");
        dir.deleteRecursively();
        dir.createDirectory();
        const auto previous = testFolder().getChildFile ("swarmness-tests-licence");
        Licence::setSettingsDirectory (dir);
        const auto t0 = juce::Time::getCurrentTime();
        auto at = [t0] (double days) { return [t0, days] { return t0 + juce::RelativeTime::days (days); }; };
        auto okJson = [] (const juce::String& endpoint, const juce::StringPairArray& form)
        {
            Licence::Response r;
            r.ok = true; r.status = 200;
            if (endpoint == "activate")
                r.body = "{\"activated\":true,\"instance\":{\"id\":\"inst-1\"},\"license_key\":{\"key\":\"" + form["license_key"] + "\"}}";
            else if (endpoint == "validate")
                r.body = "{\"valid\":true}";
            else
                r.body = "{\"deactivated\":true}";
            return r;
        };
        {
            Licence l;
            l.setClock (at (0.0));
            check (l.getState() == Licence::State::trial && l.trialDaysLeft() == 7, "first run: a 7-day trial");
            l.setClock (at (6.5));
            check (l.getState() == Licence::State::trial && l.trialDaysLeft() == 1, "day 6.5: one day left");
            l.setClock (at (7.1));
            check (l.getState() == Licence::State::expired, "day 7.1: the trial is over");
            l.setClock (at (2.0));
            check (l.getState() == Licence::State::expired, "the clock moved back: still over (the last date seen counts)");
        }
        {
            // the processor passes the dry signal once the trial is over
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            p.getLicence().setClock (at (8.0));
            const double sr = 48000.0;
            auto in = makeGuitar (sr, 48000);
            auto out = render (p, in, sr, 256);
            check (nullDb (out, in, p.getLatencySamples(), 9600, 48000) < -100.0, "trial over: SMOKE on, but the output is the dry guitar");
        }
        {
            Licence l;
            l.setTransport (okJson);
            l.setClock (at (8.0));
            l.activate ("ABCD-EFGH-1234");
            l.finishForTesting();
            check (l.getState() == Licence::State::activated && l.getKey() == "ABCD-EFGH-1234", "a key accepted by the store: activated (" + l.getMessage() + ")");
            Licence again;
            again.setClock (at (20.0));
            check (again.getState() == Licence::State::activated, "another instance / a restart reads the activation");
            // a store that says the key is no longer valid revokes it at the monthly check
            again.setTransport ([] (const juce::String& endpoint, const juce::StringPairArray&)
            {
                Licence::Response r; r.ok = true; r.status = 200;
                r.body = endpoint == "validate" ? "{\"valid\":false,\"error\":\"license_key not found\"}" : "{}";
                return r;
            });
            again.setClock (at (40.0));
            again.validateIfDue();
            again.finishForTesting();
            check (again.getState() == Licence::State::expired, "the store revokes the key: back to the (over) trial");
            // a quiet network keeps it, up to the grace period
            Licence l2;
            l2.setTransport (okJson);
            l2.setClock (at (41.0));
            l2.activate ("ABCD-EFGH-1234");
            l2.finishForTesting();
            l2.setTransport ([] (const juce::String&, const juce::StringPairArray&) { return Licence::Response {}; });
            l2.setClock (at (80.0));
            l2.validateIfDue();
            l2.finishForTesting();
            check (l2.getState() == Licence::State::activated, "no network for 39 days: still activated");
            l2.setClock (at (41.0 + 46.0));
            check (l2.getState() == Licence::State::expired, "no network for 46 days: the grace period is over");
            l2.setTransport (okJson);
            l2.deactivate();
            l2.finishForTesting();
            check (l2.getKey().isEmpty(), "deactivated: the key is gone from this machine");
        }
        Licence::setSettingsDirectory (previous);
        dir.deleteRecursively();
    }

    void testFuzzIdleNoise()
    {
        std::printf ("\nSMOKE with nothing played: no self-oscillation, interface hiss not blown up\n");
        const double sr = 48000.0;
        for (float noiseDb : { -200.0f, -90.0f, -75.0f, -68.0f, -60.0f })
        {
            juce::AudioBuffer<float> input (2, 48000 * 2);
            juce::Random rng (7);
            const float amp = juce::Decibels::decibelsToGain (noiseDb, -200.0f);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < input.getNumSamples(); ++i)
                    input.setSample (ch, i, amp * (rng.nextFloat() * 2.0f - 1.0f));

            for (const char* preset : { "Jumbo Wall", "Octave Rip", "Procession", "Velcro Riff", "Hive Collapse", "Broken Toy" })
            {
                SwarmnessAudioProcessor p;
                p.getPresetManager().loadPreset (preset);
                auto out = render (p, input, sr, 256);
                const float rms = out.getRMSLevel (0, 48000, 48000);
                const float db = juce::Decibels::gainToDecibels (rms, -200.0f);
                const float allowed = noiseDb >= -60.0f ? noiseDb + 1.0f : noiseDb - 3.0f;   // a loud floor: not blown up; a quiet one: cut
                check (db < allowed || db < -100.0f,
                       juce::String::formatted ("%-16s input noise %4.0f dBFS -> output %6.1f dBFS", preset, noiseDb, db));
            }
        }
    }

    /** Time (ms) until the output first reaches half of its steady-state level after a sine starts. */
    static double onsetMs (const juce::AudioBuffer<float>& out, double sr, int startSample)
    {
        const int n = out.getNumSamples();
        const float steady = out.getRMSLevel (0, n - (int) (0.3 * sr), (int) (0.25 * sr));
        const int win = (int) (0.004 * sr);
        for (int i = startSample; i + win < n; i += win / 2)
            if (out.getRMSLevel (0, i, win) > 0.5f * steady)
                return 1000.0 * (i - startSample) / sr;
        return -1.0;
    }

    void reportLag()
    {
        std::printf ("\nPitch engines: onset lag vs. the dry note (220 Hz sine starting at 0.5 s)\n");
        const double sr = 48000.0;
        auto input = makeSine (sr, 48000 * 2, 220.0, 0.3f);
        for (int ch = 0; ch < 2; ++ch)
            input.clear (ch, 0, 24000);
        for (bool raw : { false, true })
        {
            for (const char* sw : { ParamIDs::oct1, ParamIDs::oct2 })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::rbRaw, raw ? 1.0f : 0.0f);
                setParam (p, ParamIDs::rise, 0.0f);
                setParam (p, sw, 1.0f);
                auto out = render (p, input, sr, 256);
                std::printf ("    STING %s %s: %.1f ms\n", raw ? "RAW   " : "modern", sw, onsetMs (out, sr, 24000 + p.getLatencySamples()));
            }
            for (float tracking : { 100.0f, 80.0f, 30.0f })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::rbRaw, raw ? 1.0f : 0.0f);
                setParam (p, ParamIDs::rbOn, 1.0f);
                setParam (p, ParamIDs::rbPitch, 7.0f);
                setParam (p, ParamIDs::rbPrimary, 100.0f);
                setParam (p, ParamIDs::rbTracking, tracking);
                auto out = render (p, input, sr, 256);
                const int lat = p.getLatencySamples();
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = lat; i < out.getNumSamples(); ++i)
                        out.setSample (ch, i, out.getSample (ch, i) - input.getSample (ch, i - lat));
                std::printf ("    HIVE  %s tracking %3.0f%%: %.1f ms\n", raw ? "RAW   " : "modern", tracking, onsetMs (out, sr, 24000 + lat));
            }
        }
    }

    double toneDb (const juce::AudioBuffer<float>& b, double sr, double freq, int from, int length);

    void testFuzzSag()
    {
        std::printf ("\nSMOKE SAG: the attack sags and the note blooms back\n");
        const double sr = 48000.0;
        // one plucked note: sharp attack, 1.2 s decay
        juce::AudioBuffer<float> input (2, 48000 * 2);
        for (int i = 0; i < input.getNumSamples(); ++i)
        {
            const double t = i / sr;
            double v = 0.0;
            for (int h = 1; h <= 6; ++h)
                v += std::sin (juce::MathConstants<double>::twoPi * 110.0 * h * t) / h;
            v *= 0.4 * std::exp (-t * 2.5);
            input.setSample (0, i, (float) v);
            input.setSample (1, i, (float) v);
        }
        double bloom[2] {};
        for (int k = 0; k < 2; ++k)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::fuzz, 80.0f);
            setParam (p, ParamIDs::fuzzSag, k == 0 ? 0.0f : 100.0f);
            auto out = render (p, input, sr, 256);
            const int lat = p.getLatencySamples();
            const float attack = out.getRMSLevel (0, lat + 480, 2400);           // 10..60 ms
            const float body   = out.getRMSLevel (0, lat + 19200, 4800);         // 400..500 ms
            bloom[k] = juce::Decibels::gainToDecibels (body / attack);

        }
        check (bloom[1] > bloom[0] + 1.0,
               juce::String::formatted ("body vs attack: %+.1f dB (SAG 0) -> %+.1f dB (SAG 100)", bloom[0], bloom[1]));

        // TOUCH from the circuit (diode-feedback stages, no volume follower): picking 20 dB softer
        // cleans up a lot at low FUZZ, and at high FUZZ is still a little quieter and clearly rounder
        auto fuzzOut = [&] (float fuzzAmount, float amp)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::fuzz, fuzzAmount);
            return render (p, makeSine (sr, 24000, 110.0, amp), sr, 256);
        };
        auto levelDb = [] (const juce::AudioBuffer<float>& b) { return (double) juce::Decibels::gainToDecibels (b.getRMSLevel (0, 12000, 9600)); };
        auto edgeDb = [&] (const juce::AudioBuffer<float>& b) { return toneDb (b, sr, 550.0, 12000, 9600) - toneDb (b, sr, 110.0, 12000, 9600); };
        const auto lowHard = fuzzOut (30.0f, 0.1f), lowSoft = fuzzOut (30.0f, 0.01f);
        const auto hiHard = fuzzOut (80.0f, 0.1f), hiSoft = fuzzOut (80.0f, 0.01f);
        const double lowDrop = levelDb (lowHard) - levelDb (lowSoft), hiDrop = levelDb (hiHard) - levelDb (hiSoft);
        const double hiRound = edgeDb (hiHard) - edgeDb (hiSoft);
        check (lowDrop > 8.0, juce::String::formatted ("TOUCH at FUZZ 30: 20 dB softer picking is %.1f dB quieter (cleans up)", lowDrop));
        check (hiDrop > 0.8 && hiDrop < 6.0 && hiRound > 2.0,
               juce::String::formatted ("TOUCH at FUZZ 80: %.1f dB quieter and %.1f dB less 5th harmonic (compressed, but not a wall)", hiDrop, hiRound));
    }

    void testDetune()
    {
        std::printf ("\nDETUNE: fine offset of the STING octave\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::rbRaw, 0.0f);
        setParam (p, ParamIDs::rise, 0.0f);
        setParam (p, ParamIDs::shDetune, -30.0f);
        setParam (p, ParamIDs::oct1, 1.0f);
        const double sr = 48000.0;
        auto out = render (p, makeSine (sr, 48000 * 2, 220.0), sr, 256);
        double purity = 0.0;
        const double f = dominantFrequency (out, sr, 48000, purity);
        const double cents = 1200.0 * std::log2 (f / 440.0);
        check (std::abs (cents + 30.0) < 5.0, juce::String::formatted ("+1 OCT with DETUNE -30 ct: %.2f Hz (%+.1f cents)", f, cents));
    }

    void testMidiLearn()
    {
        std::printf ("\nFootswitch MIDI learn\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        p.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buf (2, 256);
        auto send = [&] (const juce::MidiMessage& m)
        {
            juce::MidiBuffer midi;
            midi.addEvent (m, 0);
            buf.clear();
            p.processBlock (buf, midi);
        };
        auto value = [&] (const char* id) { return p.getAPVTS().getRawParameterValue (id)->load(); };

        using namespace ParamIDs;
        p.startMidiLearn (oct1);                                        // SHIFT A footswitch
        send (juce::MidiMessage::controllerEvent (1, 80, 127));
        check (p.getMidiLearnParam().isEmpty() && p.describeMidiBinding (oct1) == "CC 80", "learned CC 80 for SHIFT A");
        send (juce::MidiMessage::controllerEvent (1, 80, 0));
        send (juce::MidiMessage::controllerEvent (1, 80, 127));
        const bool held = value (oct1) > 0.5f;
        send (juce::MidiMessage::controllerEvent (1, 80, 0));
        check (held && value (oct1) < 0.5f, "MOMENTARY: pedal down = on, up = off");

        p.startMidiLearn (bypass);                                      // ON
        send (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100));
        const float before = value (bypass);
        send (juce::MidiMessage::noteOff (1, 36));
        send (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100));
        check (std::abs (value (bypass) - before) > 0.5f, "ON toggles on each note press (" + p.describeMidiBinding (bypass) + ")");

        // One pedal (127 on press, 0 on release) for ON and WINGS together: every press toggles both
        p.startMidiLearn (bypass);
        send (juce::MidiMessage::controllerEvent (1, 70, 127));
        send (juce::MidiMessage::controllerEvent (1, 70, 0));
        p.startMidiLearn (flowOn);
        send (juce::MidiMessage::controllerEvent (1, 70, 127));
        send (juce::MidiMessage::controllerEvent (1, 70, 0));
        const float on0 = value (bypass), wings0 = value (flowOn);
        send (juce::MidiMessage::controllerEvent (1, 70, 127));
        const float on1 = value (bypass), wings1 = value (flowOn);
        send (juce::MidiMessage::controllerEvent (1, 70, 0));
        check (std::abs (on1 - on0) > 0.5f && std::abs (wings1 - wings0) > 0.5f && std::abs (value (bypass) - on1) < 0.5f,
               "one CC drives ON and WINGS: one press toggles both, the release changes nothing");

        // A knob follows the CC value; a selector steps on each press
        p.startMidiLearn (fuzz);
        send (juce::MidiMessage::controllerEvent (1, 21, 10));
        send (juce::MidiMessage::controllerEvent (1, 21, 127));
        const float fuzzTop = value (fuzz);
        send (juce::MidiMessage::controllerEvent (1, 21, 0));
        check (fuzzTop > 99.0f && value (fuzz) < 1.0f, "a knob follows the CC (0..127 -> full range)");
        p.startMidiLearn (fuzzVoice);
        send (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100));
        const float v0 = value (fuzzVoice);
        send (juce::MidiMessage::noteOff (1, 40));
        send (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100));
        check (juce::roundToInt (value (fuzzVoice)) == (juce::roundToInt (v0) + 1) % 3, "a selector steps to the next option on each press");

        {
            // while ON is off the host calls processBlockBypassed: the pedal must still switch it back on
            const float onBefore = value (bypass);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 70, 127), 0);
            buf.clear();
            p.processBlockBypassed (buf, midi);
            juce::MidiBuffer up;
            up.addEvent (juce::MidiMessage::controllerEvent (1, 70, 0), 0);
            p.processBlockBypassed (buf, up);
            check (std::abs (value (bypass) - onBefore) > 0.5f, "MIDI also works while the host has the plug-in bypassed (processBlockBypassed)");
        }

        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        SwarmnessAudioProcessor q;
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        check (q.describeMidiBinding (oct1) == "CC 80" && q.describeMidiBinding (bypass).contains ("Note") && q.describeMidiBinding (bypass).contains ("CC 70")
               && q.describeMidiBinding (flowOn) == "CC 70", "bindings saved with the session (" + q.describeMidiBinding (bypass) + ")");

        // Sessions up to beta.24: footswitch bindings as midi0..midi3
        auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        xml->removeAttribute ("midiBindings");
        xml->setAttribute ("midi2", "1:64");
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*xml, old);
        SwarmnessAudioProcessor r;
        r.setStateInformation (old.getData(), (int) old.getSize());
        check (r.describeMidiBinding (magicHold) == "CC 64", "old session: VENOM footswitch binding kept");
    }

    void testScenes()
    {
        std::printf ("\nScenes A..D\n");
        using namespace ParamIDs;
        SwarmnessAudioProcessor p;
        resetToInit (p);
        auto& pm = p.getPresetManager();
        auto v = [&p] (const char* id) { return p.getAPVTS().getRawParameterValue (id)->load(); };
        setParam (p, fuzzOn, 1.0f);
        setParam (p, fuzz, 30.0f);
        setParam (p, scene, 1.0f);                                   // B: starts as a copy of A
        const bool copied = std::abs (v (fuzz) - 30.0f) < 0.1f && v (fuzzOn) > 0.5f;
        setParam (p, fuzz, 90.0f);
        setParam (p, revOn, 1.0f);
        setParam (p, scene, 0.0f);
        const bool backToA = std::abs (v (fuzz) - 30.0f) < 0.1f && v (revOn) < 0.5f;
        setParam (p, scene, 1.0f);
        check (copied && backToA && std::abs (v (fuzz) - 90.0f) < 0.1f && v (revOn) > 0.5f && pm.getCurrentScene() == 1,
               "a new scene copies the current one; each scene keeps its own settings");

        // the chain order is shared
        setParam (p, Chain::slotIds[Chain::crypt], 5.0f);
        setParam (p, scene, 0.0f);
        check (p.getRequestedLayout().order[0] == Chain::crypt, "the chain order is shared by all scenes");
        setParam (p, Chain::slotIds[Chain::crypt], (float) Chain::defaultSlots[Chain::crypt]);

        // saved with a user preset (scene A = the preset's parameters)
        setParam (p, scene, 1.0f);
        check (pm.isDirty(), "editing a scene marks the preset as modified");
        pm.saveUserPreset ("Scene Test");
        pm.loadPreset ("Init");
        pm.loadPreset ("Scene Test");
        const bool loadedA = pm.getCurrentScene() == 0 && std::abs (v (fuzz) - 30.0f) < 0.1f;
        setParam (p, scene, 1.0f);
        check (loadedA && std::abs (v (fuzz) - 90.0f) < 0.1f && ! pm.isDirty(), "scenes saved with the user preset (loads on A, B comes back)");

        // saved with the session (current scene too)
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        SwarmnessAudioProcessor q;
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        auto qv = [&q] (const char* id) { return q.getAPVTS().getRawParameterValue (id)->load(); };
        const bool inB = q.getPresetManager().getCurrentScene() == 1 && std::abs (qv (fuzz) - 90.0f) < 0.1f;
        q.getAPVTS().getParameter (scene)->setValueNotifyingHost (0.0f);
        check (inB && std::abs (qv (fuzz) - 30.0f) < 0.1f, "scenes and the current scene saved with the session");

        // MIDI: one pedal per scene
        p.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buf (2, 256);
        auto send = [&] (const juce::MidiMessage& m) { juce::MidiBuffer midi; midi.addEvent (m, 0); buf.clear(); p.processBlock (buf, midi); };
        p.startMidiLearn (scene, 0);
        send (juce::MidiMessage::controllerEvent (1, 30, 127));
        send (juce::MidiMessage::controllerEvent (1, 30, 0));
        send (juce::MidiMessage::controllerEvent (1, 30, 127));
        check (pm.getCurrentScene() == 0 && std::abs (v (fuzz) - 30.0f) < 0.1f && p.describeMidiBinding (scene, 0) == "CC 30",
               "a pedal learned on scene A selects scene A");
        pm.deleteUserPreset ("Scene Test");
    }

    void testUnsupportedPresets()
    {
        std::printf ("\nUser bank: Swarmness 1.x presets are moved out\n");
        auto dir = testFolder().getChildFile ("swarmness-preset-test");
        dir.deleteRecursively();
        dir.createDirectory();
        dir.getChildFile ("Chainsaw Massacre.swpreset").replaceWithText (R"({"name":"Chainsaw Massacre","author":"User","version":"1.2.5","parameters":{"saturation":1.0}})");
        dir.getChildFile ("Mine.swpreset").replaceWithText (R"({"name":"Mine","plugin":"Swarmness","version":"3.0.0","parameters":{"fuzzOn":1}})");
        const int moved = PresetManager::moveUnsupportedPresets (dir);
        check (moved == 1 && ! dir.getChildFile ("Chainsaw Massacre.swpreset").exists() && dir.getChildFile ("Mine.swpreset").exists()
               && dir.getChildFile ("Old presets (unsupported)").getChildFile ("Chainsaw Massacre.swpreset").exists(),
               "old (1.x numbering) preset moved to 'Old presets (unsupported)', current presets stay");
        dir.deleteRecursively();
    }

    void testMonoToStereo()
    {
        std::printf ("\nMono guitar on a stereo output\n");
        SwarmnessAudioProcessor p;
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::mono());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());
        const bool ok = p.setBusesLayout (layout);
        check (ok, "mono in / stereo out layout accepted");
        resetToInit (p);
        setParam (p, ParamIDs::swarmOn, 1.0f);
        setParam (p, ParamIDs::swarmMix, 50.0f);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        input.clear (1, 0, input.getNumSamples());   // only the left (mono) channel carries the guitar
        auto out = render (p, input, sr, 256);
        const float l = out.getRMSLevel (0, 12000, 24000), r = out.getRMSLevel (1, 12000, 24000);
        check (r > 0.5f * l, juce::String::formatted ("both channels carry signal (L %.3f, R %.3f)", l, r));
    }

    void testSwarmBounded()
    {
        std::printf ("\nSWARM: extreme settings stay bounded\n");
        const double sr = 48000.0;
        auto input = makeGuitar (sr, 96000);
        const double inRms = juce::Decibels::gainToDecibels ((double) input.getRMSLevel (0, 24000, 72000));
        for (bool deep : { false, true })
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::swarmOn, 1.0f);
            setParam (p, ParamIDs::swarmDeep, deep ? 1.0f : 0.0f);
            setParam (p, ParamIDs::swarmDepth, 100.0f);
            setParam (p, ParamIDs::swarmRate, 8.0f);
            setParam (p, ParamIDs::swarmMix, 50.0f);
            auto out = render (p, input, sr, 256);
            const float peak = out.getMagnitude (0, out.getNumSamples());
            const double rms = juce::Decibels::gainToDecibels ((double) out.getRMSLevel (0, 24000, 72000));
            check (peak < 1.5f && std::abs (rms - inRms) < 9.0,
                   juce::String::formatted ("%s depth 100%%, mix 50%%: %+.1f dB vs input, peak %.2f", deep ? "deep   " : "classic", rms - inRms, peak));
        }
    }

    void testStateRoundTrip()
    {
        std::printf ("\nState save / restore\n");
        SwarmnessAudioProcessor a;
        a.getPresetManager().loadPreset ("Arpeggio Repeats");
        setParam (a, ParamIDs::fuzz, 42.0f);
        setParam (a, ParamIDs::oct1, 1.0f);   // momentary switch left down
        juce::MemoryBlock mb;
        a.getStateInformation (mb);

        SwarmnessAudioProcessor b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        auto value = [&b] (const char* id) { return b.getAPVTS().getRawParameterValue (id)->load(); };
        check (std::abs (value (ParamIDs::fuzz) - 42.0f) < 0.05f && std::abs (value (ParamIDs::rbMagic) - 80.0f) < 0.05f,
               "parameters restored");
        check (value (ParamIDs::oct1) < 0.5f, "momentary footswitch not restored as held");
        check (b.getPresetManager().getCurrentPresetName() == "Arpeggio Repeats", "preset name restored");
    }

    void testPresetDirtyTracking()
    {
        std::printf ("\nPreset dirty tracking\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        pm.loadPreset ("Groove Dive");
        check (! pm.isDirty(), "clean after load");
        setParam (p, ParamIDs::fuzzBlend, 12.0f);
        check (pm.isDirty(), "dirty after edit");
        pm.loadPreset ("Groove Dive");
        setParam (p, ParamIDs::oct2, 1.0f);
        setParam (p, ParamIDs::bypass, 1.0f);
        check (! pm.isDirty(), "footswitches / bypass do not affect preset state");
    }

    void testPresetBanks()
    {
        std::printf ("\nPreset banks (factory / user)\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        const auto factory = pm.getFactoryPresetNames();

        pm.loadPreset (factory[0]);
        pm.loadNextPreset (false);
        check (pm.getCurrentPresetName() == factory[1], "factory: next steps within the factory bank");
        pm.loadPreset (factory[0]);
        pm.loadPreviousPreset (false);
        check (pm.getCurrentPresetName() == factory[factory.size() - 1], "factory: previous wraps to the last factory preset");

        const juce::String a ("zz bank test A"), b ("zz bank test B");
        pm.saveUserPreset (a);
        pm.saveUserPreset (b);
        const auto user = pm.getUserPresetNames();
        bool noFactory = true;
        for (const auto& n : user)
            noFactory = noFactory && ! factory.contains (n);
        check (noFactory && user.contains (a) && user.contains (b), "user bank lists only user presets");

        pm.loadPreset (factory[factory.size() - 1]);
        pm.loadNextPreset (true);
        check (pm.getCurrentPresetName() == user[0], "user: from a factory preset, next lands on the first user preset");
        pm.loadPreset (b);
        pm.loadNextPreset (false);
        check (pm.getCurrentPresetName() == factory[0], "factory: from a user preset, next lands on the first factory preset");

        pm.loadPreset (b);
        pm.deleteUserPreset (b);
        check (pm.isUserPreset (pm.getCurrentPresetName()), "deleting a user preset moves to a neighbouring user preset");
        pm.deleteUserPreset (a);
    }

    void testPerformance()
    {
        std::printf ("\nPerformance (48 kHz, 128-sample blocks)\n");
        SwarmnessAudioProcessor p;
        p.getPresetManager().loadPreset ("Hive Collapse");
        setParam (p, ParamIDs::panic, 80.0f);
        setParam (p, ParamIDs::chaos, 50.0f);
        setParam (p, ParamIDs::speed, 50.0f);
        setParam (p, ParamIDs::rbSecondary, 50.0f);
        setParam (p, ParamIDs::swarmOn, 1.0f);
        setParam (p, ParamIDs::swarmDeep, 1.0f);
        setParam (p, ParamIDs::flowOn, 1.0f);
        setParam (p, ParamIDs::geqOn, 1.0f);
        setParam (p, ParamIDs::peqOn, 1.0f);
        setParam (p, ParamIDs::revOn, 1.0f);
        setParam (p, ParamIDs::revType, 3.0f);
        setParam (p, ParamIDs::revShimmer, 40.0f);
        setParam (p, ParamIDs::dlOn, 1.0f);
        setParam (p, ParamIDs::dlMode, 1.0f);
        setParam (p, ParamIDs::dlDiffuse, 50.0f);
        setParam (p, ParamIDs::dlMod, 40.0f);
        setParam (p, ParamIDs::oct1, 1.0f);
        setParam (p, ParamIDs::ampOn, 1.0f);
        setParam (p, ParamIDs::ampChannel, 2.0f);
        setParam (p, ParamIDs::ampGate, 30.0f);
        setParam (p, ParamIDs::cabOn, 1.0f);
        const double sr = 48000.0;
        auto input = makeGuitar (sr, (int) sr * 10);
        const auto t0 = std::chrono::steady_clock::now();
        auto out = render (p, input, sr, 128);
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double load = secs / 10.0 * 100.0;
        check (load < 40.0 * kPerfSlack, juce::String::formatted ("everything on (AMP + CAB too): %.2f%% of one core (realtime factor %.0fx)", load, 10.0 / secs));
    }

    //==========================================================================
    // Modular chain, COMB / CARVE EQs, CRYPT reverb

    void setOrder (SwarmnessAudioProcessor& p, std::initializer_list<int> blocks)
    {
        // blocks not listed keep their default place relative to each other, after the listed ones
        Chain::Order order {};
        int i = 0;
        for (int b : blocks)
            order[(size_t) i++] = b;
        for (int b : Chain::defaultOrder())
            if (std::find (blocks.begin(), blocks.end(), b) == blocks.end())
                order[(size_t) i++] = b;
        p.setChainOrder (order);
    }

    /** Gain (dB) of a sine through the plug-in, measured after it settles, latency-aligned. */
    double sineGainDb (SwarmnessAudioProcessor& p, double freq, double sr = 48000.0)
    {
        const int n = (int) sr;
        auto input = makeSine (sr, n, freq, 0.1f);
        auto out = render (p, input, sr, 256);
        const int from = n / 2;
        double eo = 0.0, ei = 0.0;
        for (int i = from; i < n; ++i)
        {
            eo += (double) out.getSample (0, i) * out.getSample (0, i);
            ei += (double) input.getSample (0, i) * input.getSample (0, i);
        }
        return 10.0 * std::log10 ((eo + 1.0e-30) / (ei + 1.0e-30));
    }

    void testChainOrder()
    {
        std::printf ("\nModular chain: order, latency, transparency, click-free reordering, migration\n");
        {
            std::array<float, Chain::numBlocks> slots {};
            for (int b = 0; b < Chain::numBlocks; ++b)
                slots[(size_t) b] = (float) Chain::defaultSlots[b];
            const auto def = Chain::orderFromSlots (slots);
            check (def[0] == Chain::honey && def[1] == Chain::smoke && def[2] == Chain::shift && def[3] == Chain::pitch && def[4] == Chain::drive
                   && def[5] == Chain::amp && def[6] == Chain::cab && def[7] == Chain::swarm && def[11] == Chain::haunt && def[12] == Chain::crypt,
                   "default order: HONEY, SMOKE, SHIFT, HIVE, WASP, AMP, CAB, SWARM, ..., HAUNT, CRYPT");
            slots.fill (0.0f);   // all tied -> default order
            check (Chain::orderFromSlots (slots) == def, "tied slots fall back to the default order");
            Chain::Order custom { Chain::crypt, Chain::comb, Chain::cab, Chain::pitch, Chain::shift, Chain::wings, Chain::smoke, Chain::amp, Chain::carve,
                                  Chain::swarm, Chain::drive, Chain::haunt, Chain::honey };
            check (Chain::orderFromSlots (Chain::slotsForOrder (custom)) == custom, "slots <-> order round trip");
            // through the parameters (0..slotMax): the last blocks must not pile up on the top slot
            SwarmnessAudioProcessor p;
            Chain::Layout l { custom, {} };
            p.setChainLayout (l);
            check (p.getRequestedLayout().order == custom, "a custom order survives the slot parameters, the last blocks too");
        }

        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.prepareToPlay (sr, 256);
            const int latencyDefault = p.getLatencySamples();
            setOrder (p, { Chain::crypt, Chain::carve, Chain::comb, Chain::wings, Chain::swarm, Chain::pitch, Chain::shift, Chain::smoke });
            auto out = render (p, input, sr, 256);
            check (p.getLatencySamples() == latencyDefault, juce::String::formatted ("latency independent of the order (%d samples)", latencyDefault));
            const double db = nullDb (out, input, p.getLatencySamples(), 4096, input.getNumSamples());
            check (db < -120.0, juce::String::formatted ("all blocks off, reversed chain: transparent (null %.1f dB)", db));
        }
        {
            // SMOKE -> CRYPT vs CRYPT -> SMOKE must sound different
            auto renderWith = [&] (std::initializer_list<int> order)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::fuzzOn, 1.0f);
                setParam (p, ParamIDs::revOn, 1.0f);
                setParam (p, ParamIDs::revMix, 50.0f);
                setOrder (p, order);
                return render (p, input, sr, 256);
            };
            auto a = renderWith ({ Chain::smoke, Chain::shift, Chain::pitch, Chain::swarm, Chain::wings, Chain::comb, Chain::carve, Chain::crypt });
            auto b = renderWith ({ Chain::crypt, Chain::shift, Chain::pitch, Chain::swarm, Chain::wings, Chain::comb, Chain::carve, Chain::smoke });
            const double diff = nullDb (a, b, 0, 4096, a.getNumSamples());
            check (diff > -6.0 && allFinite (a) && allFinite (b), juce::String::formatted ("fuzz -> reverb differs from reverb -> fuzz (%.1f dB)", diff));
        }
        {
            // Reordering while a tone plays: a short dip, no clicks
            SwarmnessAudioProcessor p;
            resetToInit (p);
            auto tone = makeSine (sr, 48000, 440.0, 0.25f);
            p.prepareToPlay (sr, 128);
            juce::AudioBuffer<float> out (tone);
            juce::MidiBuffer midi;
            for (int start = 0; start < out.getNumSamples(); start += 128)
            {
                if (start == 24064)
                    setOrder (p, { Chain::wings, Chain::swarm, Chain::shift, Chain::pitch, Chain::smoke, Chain::comb, Chain::carve, Chain::crypt });
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, 128);
                p.processBlock (view, midi);
            }
            float maxStep = 0.0f;
            int quiet = 0;
            for (int i = 1; i < out.getNumSamples(); ++i)
                maxStep = juce::jmax (maxStep, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
            for (int i = 24000; i < 26000; ++i)
                if (std::abs (out.getSample (0, i)) < 0.01f && std::abs (tone.getSample (0, i - p.getLatencySamples())) > 0.1f)
                    ++quiet;
            check (maxStep < 0.04f && quiet < 48 * 20, juce::String::formatted ("reorder mid-note: max step %.4f, dip %.1f ms", maxStep, quiet / 48.0));
            check (p.getRequestedChainOrder()[0] == Chain::wings, "the new order is active");
        }
        {
            // Sessions from beta.15: SMOKE POST -> SMOKE after SWARM
            SwarmnessAudioProcessor a;
            juce::MemoryBlock mb;
            a.getStateInformation (mb);
            auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            if (auto* slot = xml->getChildByAttribute ("id", Chain::slotIds[Chain::smoke]))
                xml->removeChildElement (slot, true);
            auto* legacy = xml->createNewChildElement ("PARAM");
            legacy->setAttribute ("id", "fuzzPost");
            legacy->setAttribute ("value", 1.0);
            juce::MemoryBlock legacyState;
            juce::AudioProcessor::copyXmlToBinary (*xml, legacyState);

            SwarmnessAudioProcessor b;
            b.setStateInformation (legacyState.getData(), (int) legacyState.getSize());
            const auto order = b.getRequestedChainOrder();
            auto pos = [&order] (int block) { return (int) (std::find (order.begin(), order.end(), block) - order.begin()); };
            check (pos (Chain::smoke) > pos (Chain::swarm) && pos (Chain::smoke) < pos (Chain::wings), "old session with SMOKE POST: SMOKE lands after SWARM");

            // ...and user presets
            auto file = juce::File::createTempFile (".swpreset");
            file.replaceWithText (R"({"name":"Legacy Post","plugin":"Swarmness","parameters":{"fuzzOn":1,"fuzzPost":1}})");
            b.getPresetManager().importPreset (file);
            const auto order2 = b.getRequestedChainOrder();
            auto pos2 = [&order2] (int block) { return (int) (std::find (order2.begin(), order2.end(), block) - order2.begin()); };
            check (pos2 (Chain::smoke) > pos2 (Chain::swarm), "old user preset with SMOKE POST: SMOKE lands after SWARM");

            // importing it again never replaces the user preset of the same name
            b.getPresetManager().importPreset (file);
            check (b.getPresetManager().isUserPreset ("Legacy Post") && b.getPresetManager().isUserPreset ("Legacy Post (2)")
                       && b.getPresetManager().getCurrentPresetName() == "Legacy Post (2)",
                   "importing a preset with an existing name keeps both (\"Legacy Post (2)\")");
            b.getPresetManager().deleteUserPreset ("Legacy Post (2)");
            b.getPresetManager().deleteUserPreset ("Legacy Post");
            file.deleteFile();
        }
        {
            // Sessions from 1.2 (no HAUNT): the delay joins right in front of CRYPT, wherever CRYPT was, on its lane
            SwarmnessAudioProcessor a;
            setParam (a, Chain::slotIds[Chain::crypt], 5.0f);
            setParam (a, Chain::laneIds[Chain::crypt], (float) Chain::pathB);
            juce::MemoryBlock mb;
            a.getStateInformation (mb);
            auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            for (auto* id : { Chain::slotIds[Chain::haunt], Chain::laneIds[Chain::haunt] })
                if (auto* e = xml->getChildByAttribute ("id", id))
                    xml->removeChildElement (e, true);
            juce::MemoryBlock old;
            juce::AudioProcessor::copyXmlToBinary (*xml, old);
            SwarmnessAudioProcessor b;
            b.setStateInformation (old.getData(), (int) old.getSize());
            const auto l = b.getRequestedLayout();
            check (l.order[0] == Chain::haunt && l.order[1] == Chain::crypt && l.lanes[Chain::haunt] == Chain::pathB,
                   "1.2 session with CRYPT first on path B: HAUNT lands right before it, on path B");
        }
    }

    void testSpliceContinuity()
    {
        // Every splice of the modern pitch engine ended with one sample of the faded-out head at full gain:
        // a click per splice (every ~20 ms on an octave up). A shifted sine must stay smooth.
        std::printf ("\nPitch engine: splices leave no clicks\n");
        const double sr = 48000.0;
        for (int semis : { 12, 7, -12 })
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::shOn, 1.0f);
            setParam (p, ParamIDs::shiftA, (float) semis);
            setParam (p, ParamIDs::stingMix, 100.0f);
            setParam (p, ParamIDs::shRaw, 0.0f);
            auto out = render (p, makeSine (sr, (int) sr * 3, 220.0, 0.3f), sr, 256);
            const int from = (int) (0.5 * sr), to = (int) (2.5 * sr);
            double sumSq = 0.0, peak = 0.0;
            std::vector<float> d2 ((size_t) (to - from));
            for (int i = from; i < to; ++i)
            {
                const float v = out.getSample (0, i + 1) - 2.0f * out.getSample (0, i) + out.getSample (0, i - 1);
                d2[(size_t) (i - from)] = v;
                sumSq += (double) v * v;
                peak = juce::jmax (peak, (double) std::abs (v));
            }
            const double rms = std::sqrt (sumSq / (double) d2.size());
            const int outliers = (int) std::count_if (d2.begin(), d2.end(), [rms] (float v) { return std::abs (v) > 6.0 * rms; });
            check (outliers == 0 && peak / rms < 10.0 * std::sqrt (2.0),
                   juce::String::formatted ("SHIFT %+d st on a sine: 2nd-difference peak / rms %.1f dB, %d outlier samples", semis,
                                            20.0 * std::log10 (peak / rms), outliers));
        }
        // HIVE's REVERSE repeats: two heads read the loop backwards and crossfade - the wow / flutter on the
        // loop delay must not make a head jump when the phase wraps (a reversed sine stays a sine)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::trDry, 1.0f);
            setParam (p, ParamIDs::rbPrimary, 0.0f);
            setParam (p, ParamIDs::rbTracking, 100.0f);
            setParam (p, ParamIDs::rbMagic, 70.0f);
            setParam (p, ParamIDs::rbTime, 300.0f);
            setParam (p, ParamIDs::rbMix, 100.0f);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            for (int k = 0; k < 8; ++k)
            {
                setParam (p, ParamIDs::trLevels[k], 100.0f);
                setParam (p, ParamIDs::trMoves[k], (float) HiveBlock::reverse);
            }
            auto out = render (p, makeSine (sr, (int) sr * 4, 220.0, 0.3f), sr, 256);
            const int from = (int) (1.0 * sr), to = (int) (3.5 * sr);
            double sumSq = 0.0, peak = 0.0;
            std::vector<float> d2 ((size_t) (to - from));
            for (int i = from; i < to; ++i)
            {
                const float v = out.getSample (0, i + 1) - 2.0f * out.getSample (0, i) + out.getSample (0, i - 1);
                d2[(size_t) (i - from)] = v;
                sumSq += (double) v * v;
                peak = juce::jmax (peak, (double) std::abs (v));
            }
            const double rms = std::sqrt (sumSq / (double) d2.size());
            const int outliers = (int) std::count_if (d2.begin(), d2.end(), [rms] (float v) { return std::abs (v) > 6.0 * rms; });
            check (outliers == 0 && peak / rms < 10.0 * std::sqrt (2.0),
                   juce::String::formatted ("HIVE REVERSE repeats of a sine: 2nd-difference peak / rms %.1f dB, %d outlier samples",
                                            20.0 * std::log10 (peak / rms), outliers));
        }
    }

    void testGates()
    {
        std::printf ("\nNoise gates (AMP / WASP): staccato, soft notes, the floor, swells\n");
        const double sr = 48000.0;
        juce::Random rng (3);
        // 1 s of floor, 16 palm-muted 16th-note chugs at 180 bpm (-10 dBFS, 12 ms mutes), 0.5 s, 8 quiet staccato
        // notes (-30 dBFS), 1 s of floor; the floor = hum + hiss at -65 dBFS rms
        const int n = (int) (4.5 * sr);
        juce::AudioBuffer<float> di (2, n);
        di.clear();
        auto note = [&] (double at, double hz, double tau, float amp, double len)
        {
            const int s0 = (int) (at * sr);
            for (int i = 0; i < (int) (len * sr) && s0 + i < n; ++i)
            {
                const double t = i / sr;
                const float v = amp * (float) ((std::sin (juce::MathConstants<double>::twoPi * hz * t) + 0.5 * std::sin (juce::MathConstants<double>::twoPi * 2.0 * hz * t)
                                                + 0.3 * std::sin (juce::MathConstants<double>::twoPi * 3.0 * hz * t)) / 1.8 * std::exp (-t / tau) * (1.0 - std::exp (-t / 0.0015)));
                for (int ch = 0; ch < 2; ++ch)
                    di.addSample (ch, s0 + i, v);
            }
        };
        std::vector<double> chugAt, quietAt;
        for (int k = 0; k < 16; ++k) { chugAt.push_back (1.0 + k * 0.0833); note (chugAt.back(), 82.41, 0.012, juce::Decibels::decibelsToGain (-10.0f), 0.06); }
        for (int k = 0; k < 8; ++k) { quietAt.push_back (2.9 + k * 0.1); note (quietAt.back(), 329.6, 0.03, juce::Decibels::decibelsToGain (-30.0f), 0.07); }
        for (int i = 0; i < n; ++i)
        {
            const float floor = juce::Decibels::decibelsToGain (-64.0f) * (float) std::sin (juce::MathConstants<double>::twoPi * 50.0 * i / sr)
                              + juce::Decibels::decibelsToGain (-68.0f) * (rng.nextFloat() * 2.0f - 1.0f) * 1.7f;
            for (int ch = 0; ch < 2; ++ch)
                di.addSample (ch, i, floor);
        }
        auto rmsDb = [] (const juce::AudioBuffer<float>& b, int from, int len) { return juce::Decibels::gainToDecibels (b.getRMSLevel (0, from, len), -200.0f); };
        auto renderGate = [&] (float gate)
        {
            SwarmnessAudioProcessor p;
            p.getPresetManager().loadPreset ("Modern Rhythm");
            setParam (p, ParamIDs::inGate, 0.0f);   // the preset's chain gate off: this is about the AMP's own
            setParam (p, ParamIDs::drvOn, 0.0f);     // (and no boost in front)
            setParam (p, ParamIDs::ampGate, gate);
            auto out = render (p, di, sr, 256);
            return std::make_pair (std::move (out), p.getLatencySamples());
        };
        auto [off, lat] = renderGate (0.0f);
        auto [on, lat2] = renderGate (45.0f);
        auto [tight, lat3] = renderGate (55.0f);
        juce::ignoreUnused (lat2, lat3);
        // the floor
        const float floorOff = rmsDb (off, (int) (0.2 * sr), (int) (0.7 * sr)), floorOn = rmsDb (on, (int) (0.2 * sr), (int) (0.7 * sr));
        check (floorOff - floorOn > 40.0f, juce::String::formatted ("GATE 45 takes a -65 dBFS floor from %.1f to %.1f dBFS out of the lead amp", floorOff, floorOn));
        {
            // the GATE after INPUT (the whole chain's gate): the same job with the AMP's own gate off
            SwarmnessAudioProcessor p;
            p.getPresetManager().loadPreset ("Modern Rhythm");
            setParam (p, ParamIDs::drvOn, 0.0f);
            setParam (p, ParamIDs::ampGate, 0.0f);
            setParam (p, ParamIDs::inGate, 45.0f);
            auto g = render (p, di, sr, 256);
            const float floorG = rmsDb (g, (int) (0.2 * sr), (int) (0.7 * sr));
            const float notesG = rmsDb (g, (int) (2.9 * sr) + p.getLatencySamples(), (int) (0.8 * sr)), notesOff = rmsDb (off, (int) (2.9 * sr) + lat, (int) (0.8 * sr));
            // gentler than the AMP's own (which also starves the amp's input): a -65 dBFS floor sits ~5 dB under the
            // threshold at 45, so it loses the expander's first 20 dB; GATE 55 takes the rest
            check (floorOff - floorG > 20.0f && std::abs (notesG - notesOff) < 1.0f,
                   juce::String::formatted ("the chain's GATE 45: floor %.1f -> %.1f dBFS, the quiet notes %.1f vs %.1f dBFS", floorOff, floorG, notesG, notesOff));
        }
        // staccato separation: in every 16th, the 5 ms RMS's drop from its peak to its dip
        auto gapDepth = [&] (const juce::AudioBuffer<float>& b)
        {
            std::vector<float> depths;
            for (double at : chugAt)
            {
                float hi = -200.0f, lo = 200.0f;
                for (int s = (int) (at * sr) + lat; s + 240 < (int) ((at + 0.0833) * sr) + lat; s += 240)
                {
                    const float v = rmsDb (b, s, 240);
                    hi = juce::jmax (hi, v); lo = juce::jmin (lo, v);
                }
                depths.push_back (hi - lo);
            }
            std::sort (depths.begin(), depths.end());
            return depths[depths.size() / 2];
        };
        const float depthOff = gapDepth (off), depthOn = gapDepth (on), depthTight = gapDepth (tight);
        // 45 lets the quiet tails through, 55 separates the chugs. (The AMP's gate sits in front of the CAB: the
        // cabinet's body rings on into the gap like a real one, so the gate deepens it by ~5 dB, not more.)
        check (depthTight - depthOff > 4.0f && depthOn >= depthOff - 0.5f,
               juce::String::formatted ("16th-note chugs: the gap between them is %.1f dB deep with GATE 55, %.1f with 45 (%.1f without)", depthTight, depthOn, depthOff));
        // the chugs' attacks and the quiet notes are untouched
        std::vector<float> atk;
        for (double at : chugAt)
            atk.push_back (rmsDb (on, (int) (at * sr) + lat, 144) - rmsDb (off, (int) (at * sr) + lat, 144));
        std::sort (atk.begin(), atk.end());
        check (std::abs (atk[atk.size() / 2]) < 2.0f, juce::String::formatted ("the chugs' first 3 ms: %+.1f dB vs no gate (lookahead)", atk[atk.size() / 2]));
        const float quietOff = rmsDb (off, (int) (2.9 * sr) + lat, (int) (0.8 * sr)), quietOn = rmsDb (on, (int) (2.9 * sr) + lat, (int) (0.8 * sr));
        check (std::abs (quietOn - quietOff) < 3.0f, juce::String::formatted ("quiet (-30 dBFS) staccato notes still come through: %.1f vs %.1f dBFS", quietOn, quietOff));
        // a swell opens the gate gently (NoiseGate alone: the gain never moves faster than 3 dB / ms)
        {
            NoiseGate g;
            g.prepare (sr, 32, 0.001);
            juce::AudioBuffer<float> swell (2, (int) (2.0 * sr));
            for (int i = 0; i < swell.getNumSamples(); ++i)
            {
                const double t = i / sr;
                const float v = (float) (std::sin (juce::MathConstants<double>::twoPi * 110.0 * t) * juce::Decibels::decibelsToGain (-70.0 + 50.0 * juce::jmin (1.0, t / 1.2)));
                for (int ch = 0; ch < 2; ++ch) swell.setSample (ch, i, v);
            }
            float last = g.currentGainDb(), worst = 0.0f;
            for (int s = 0; s + 48 <= swell.getNumSamples(); s += 48)
            {
                const float* key[2] { swell.getReadPointer (0, s), swell.getReadPointer (1, s) };
                g.compute (key, 2, 48, 0.35f);
                worst = juce::jmax (worst, std::abs (g.currentGainDb() - last));
                last = g.currentGainDb();
            }
            check (worst < 3.0f && g.isOpen(), juce::String::formatted ("a swell: the gate opens with at most %.1f dB per ms", worst));
        }
        // a volume-knob swell of a chord through the whole plug-in with GATE 40: no step. Counted where it is
        // heard (quieter than 45 dB under the full level is silence): the old gate took the swell for a pick
        // (a chord's peaks sit ~10 dB over its level) and snapped open - 16 dB in 100 ms; the guitar itself
        // rises ~2 dB per 100 ms here
        {
            const int len = (int) (6.0 * sr);
            juce::AudioBuffer<float> in (2, len);
            juce::Random rng (11);
            const double freqs[] { 82.4, 123.5, 164.8, 207.7, 246.9, 329.6 };
            for (int i = 0; i < len; ++i)
            {
                const double t = i / sr;
                double v = 0.0;
                for (double f : freqs)
                    for (int h = 1; h <= 6; ++h)
                        v += std::sin (juce::MathConstants<double>::twoPi * f * h * t + (double) h * 0.7 + f) / std::pow ((double) h, 1.3);
                const double envDb = juce::jlimit (-80.0, -12.0, -80.0 + 68.0 * (t - 0.5) / 4.0);
                const float x = (float) (v * 0.06 * std::exp (-t / 6.0) * juce::Decibels::decibelsToGain (envDb)) + 1.2e-4f * (rng.nextFloat() - 0.5f);
                in.setSample (0, i, x);
                in.setSample (1, i, x);
            }
            auto steepest = [&] (float gate)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::inGate, gate);
                auto out = render (p, in, sr, 256);
                const int w = (int) (0.02 * sr), n = len / w;
                std::vector<float> lv ((size_t) n);
                for (int k = 0; k < n; ++k)
                    lv[(size_t) k] = juce::Decibels::gainToDecibels (out.getRMSLevel (0, k * w, w) + 1.0e-7f);
                std::vector<float> tail (lv.end() - 25, lv.end());
                std::sort (tail.begin(), tail.end());
                const float full = tail[tail.size() / 2];
                float worst = 0.0f;
                for (int k = 0; k + 5 < n; ++k)
                    worst = juce::jmax (worst, juce::jmax (lv[(size_t) k + 5], full - 45.0f) - juce::jmax (lv[(size_t) k], full - 45.0f));
                return worst;
            };
            const float bare = steepest (0.0f), gated = steepest (40.0f);
            // (an expander speeds a swell up near its threshold - smoothly, ~2.5x; the step was +16 dB)
            check (gated < bare + 7.0f, juce::String::formatted ("a chord swelled in with the volume knob: at most %.1f dB in 100 ms through GATE 40, "
                                                                 "%.1f without a gate (no step)", gated, bare));
        }
        check (lat == 61 + 3 * (int) std::round (0.001 * sr), juce::String::formatted ("latency = SMOKE's oversampling + the three gates' lookahead (%d samples)", lat));
    }

    void testHoney()
    {
        std::printf ("\nHONEY: sustainer / compressor\n");
        const double sr = 48000.0;
        check (Chain::defaultOrder()[0] == Chain::honey, "HONEY sits first in the default chain");
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            auto in = makeSine (sr, (int) sr, 220.0, 0.3f);
            auto out = render (p, in, sr, 256);
            const int lat = p.getLatencySamples();
            double diff = 0.0;
            for (int i = 0; i + lat < in.getNumSamples(); ++i)
                diff = juce::jmax (diff, (double) std::abs (out.getSample (0, i + lat) - in.getSample (0, i)));
            check (diff < 1.0e-6, juce::String::formatted ("off: transparent (max diff %.1e, latency %d)", diff, lat));
        }
        auto levelDb = [&] (SwarmnessAudioProcessor& p, float amp, double from = 0.6, double to = 0.95)
        {
            auto out = render (p, makeSine (sr, (int) sr, 220.0, amp), sr, 256);
            return juce::Decibels::gainToDecibels (out.getRMSLevel (0, (int) (from * sr), (int) ((to - from) * sr)) * std::sqrt (2.0f));
        };
        auto honeyProc = [&] (float sustain, float attack, float blend)
        {
            auto p = std::make_unique<SwarmnessAudioProcessor>();
            resetToInit (*p);
            setParam (*p, ParamIDs::hnOn, 1.0f);
            setParam (*p, ParamIDs::hnSustain, sustain);
            setParam (*p, ParamIDs::hnAttack, attack);
            setParam (*p, ParamIDs::hnBlend, blend);
            return p;
        };
        // the static curve: a -10 dBFS sine at SUSTAIN 0 / 50 / 100 lands where the curve says
        for (float s : { 0.0f, 50.0f, 100.0f })
        {
            auto p = honeyProc (s, 0.0f, 100.0f);
            const float amp = juce::Decibels::decibelsToGain (-10.0f);
            const float det = juce::Decibels::gainToDecibels (HoneyBlock::detectorOfSine (amp));
            const float expected = -10.0f - HoneyBlock::gainReductionFor (det, s * 0.01f) + HoneyBlock::makeupDb (s * 0.01f);
            const float got = levelDb (*p, amp);
            check (std::abs (got - expected) < 1.0f, juce::String::formatted ("SUSTAIN %.0f: -10 dBFS sine -> %.1f dB (curve says %.1f)", s, got, expected));
        }
        // sustain: at SUSTAIN 100 a -40 dBFS note sits within 6 dB of a -10 dBFS one
        {
            auto p = honeyProc (100.0f, 0.0f, 100.0f);
            const float loud = levelDb (*p, juce::Decibels::decibelsToGain (-10.0f));
            auto q = honeyProc (100.0f, 0.0f, 100.0f);
            const float quiet = levelDb (*q, juce::Decibels::decibelsToGain (-40.0f));
            check (loud - quiet < 6.0f, juce::String::formatted ("SUSTAIN 100: a 30 dB quieter note comes out only %.1f dB quieter", loud - quiet));
        }
        // attack: a -20 dBFS burst - ATTACK 0 (1 ms) has settled 4 ms in, ATTACK 100 (40 ms) lets the first ms through
        for (float a : { 0.0f, 100.0f })
        {
            auto p = honeyProc (100.0f, a, 100.0f);
            auto in = makeSine (sr, (int) sr, 220.0, juce::Decibels::decibelsToGain (-20.0f));
            for (int i = 0; i < (int) (0.3 * sr); ++i)
                for (int ch = 0; ch < in.getNumChannels(); ++ch)
                    in.setSample (ch, i, 0.0f);
            auto out = render (*p, in, sr, 256);
            const int lat = p->getLatencySamples(), t0 = (int) (0.3 * sr) + lat;
            const float early = juce::Decibels::gainToDecibels (out.getMagnitude (0, t0 + (int) (0.004 * sr), (int) (0.005 * sr)));
            const float settled = juce::Decibels::gainToDecibels (out.getMagnitude (0, t0 + (int) (0.5 * sr), (int) (0.1 * sr)));
            if (a < 50.0f)
                check (early - settled < 3.0f, juce::String::formatted ("ATTACK 0: 4-9 ms in %.1f dB vs settled %.1f dB", early, settled));
            else
                check (early - settled > 6.0f, juce::String::formatted ("ATTACK 100: the pick gets through (4-9 ms in %.1f dB vs settled %.1f dB)", early, settled));
        }
        // no clicks: a tremolo-shaped sine through full compression stays smooth
        {
            auto p = honeyProc (100.0f, 0.0f, 100.0f);
            auto in = makeSine (sr, (int) sr * 2, 220.0, 0.5f);
            for (int i = 0; i < in.getNumSamples(); ++i)
            {
                const float env = 0.55f + 0.45f * std::sin (juce::MathConstants<float>::twoPi * 4.0f * (float) i / (float) sr);
                for (int ch = 0; ch < in.getNumChannels(); ++ch)
                    in.setSample (ch, i, in.getSample (ch, i) * env);
            }
            auto out = render (*p, in, sr, 256);
            double sumSq = 0.0, peak = 0.0;
            const int from = (int) (0.3 * sr), to = (int) (1.8 * sr);
            for (int i = from; i < to; ++i)
            {
                const float v = out.getSample (0, i + 1) - 2.0f * out.getSample (0, i) + out.getSample (0, i - 1);
                sumSq += (double) v * v;
                peak = juce::jmax (peak, (double) std::abs (v));
            }
            const double rms = std::sqrt (sumSq / (double) (to - from));
            check (peak / rms < 10.0 * std::sqrt (2.0), juce::String::formatted ("compressing a swelling sine: 2nd-difference peak / rms %.1f dB", 20.0 * std::log10 (peak / rms)));
        }
        // LIMIT: a 0 dBFS sine is held at the -6 dBFS ceiling (within 1 dB after 20 ms), off it is not
        {
            auto p = honeyProc (0.0f, 100.0f, 100.0f);
            setParam (*p, ParamIDs::hnLimit, 1.0f);
            auto out = render (*p, makeSine (sr, (int) sr, 220.0, 1.0f), sr, 256);
            const float pk = juce::Decibels::gainToDecibels (out.getMagnitude (0, (int) (0.02 * sr), (int) (0.9 * sr)));
            check (std::abs (pk - HoneyBlock::kLimitCeilingDb) < 1.0f, juce::String::formatted ("LIMIT: 0 dBFS sine held at %.1f dBFS", pk));
        }
        // BLEND 0 = dry
        {
            auto p = honeyProc (100.0f, 0.0f, 0.0f);
            const float got = levelDb (*p, juce::Decibels::decibelsToGain (-10.0f));
            check (std::abs (got + 10.0f) < 0.5f, juce::String::formatted ("BLEND 0: dry (%.1f dB)", got));
        }
    }

    void testNonFiniteInput()
    {
        std::printf ("\nNon-finite input\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        for (auto* id : { ParamIDs::fuzzOn, ParamIDs::swarmOn, ParamIDs::revOn, ParamIDs::rbOn })
            setParam (p, id, 1.0f);
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> bad (2, 256);
        bad.clear();
        bad.setSample (0, 10, std::numeric_limits<float>::quiet_NaN());
        bad.setSample (1, 20, std::numeric_limits<float>::infinity());
        p.processBlock (bad, midi);
        auto guitar = makeGuitar (48000.0, 256 * 40);
        float peak = 0.0f;
        bool finite = true;
        for (int start = 0; start < guitar.getNumSamples(); start += 256)
        {
            juce::AudioBuffer<float> b (2, 256);
            for (int ch = 0; ch < 2; ++ch)
                b.copyFrom (ch, 0, guitar, juce::jmin (ch, guitar.getNumChannels() - 1), start, 256);
            p.processBlock (b, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i)
                    finite = finite && std::isfinite (b.getSample (ch, i));
            peak = juce::jmax (peak, b.getMagnitude (0, 256));
        }
        check (finite && peak > 0.01f, juce::String::formatted ("a NaN / Inf from the host doesn't silence it (peak after: %.3f)", peak));
    }

    void testParameterOrder()
    {
        std::printf ("\nParameter order (hosts that store automation by index)\n");
        SwarmnessAudioProcessor p;
        const auto& params = p.getParameters();
        const char* expected[] { "oct1", "oct2", "shiftA", "shiftB", "rise", "fall", "shOn", "stingMix", "shStack",
                                 "panic", "chaos", "speed", "shSnap", "shRaw", "shDetune", "rbOn" };
        bool same = params.size() > (int) std::size (expected);
        for (size_t i = 0; same && i < std::size (expected); ++i)
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (params[(int) i]))
                same = r->getParameterID() == expected[i];
        check (same, "SHIFT's parameters come first, in their old order, then HIVE (" + juce::String (params.size()) + " parameters)");
    }

    void testMissingFiles()
    {
        std::printf ("\nSessions keep references to missing files\n");
        const auto gone = testFolder().getChildFile ("swarmness-gone").getChildFile ("Cab 4x12.wav");
        SwarmnessAudioProcessor a;
        juce::MemoryBlock mb;
        a.getStateInformation (mb);
        auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        xml->setAttribute ("cabIR", gone.getFullPathName());
        xml->setAttribute ("namModel", gone.withFileExtension ("nam").getFullPathName());
        juce::MemoryBlock withMissing;
        juce::AudioProcessor::copyXmlToBinary (*xml, withMissing);

        SwarmnessAudioProcessor b;
        b.setStateInformation (withMissing.getData(), (int) withMissing.getSize());
        juce::MemoryBlock saved;
        b.getStateInformation (saved);
        auto again = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
        check (again->getStringAttribute ("cabIR") == gone.getFullPathName()
                   && again->getStringAttribute ("namModel") == gone.withFileExtension ("nam").getFullPathName(),
               "a missing IR / capture stays in the session after load + save");
        check (b.getCabIRDescription().startsWith ("Missing: ") && b.getCabIRFile() == juce::File(),
               "...and the CAB shows it as missing: \"" + b.getCabIRDescription() + "\"");
        b.clearCabIR();
        juce::MemoryBlock cleared;
        b.getStateInformation (cleared);
        check (juce::AudioProcessor::getXmlFromBinary (cleared.getData(), (int) cleared.getSize())->getStringAttribute ("cabIR").isEmpty(),
               "CLEAR drops the missing reference");
    }

    void setLanes (SwarmnessAudioProcessor& p, std::initializer_list<std::pair<int, int>> lanes)
    {
        for (auto [block, lane] : lanes)
            setParam (p, Chain::laneIds[block], (float) lane);
    }

    void testParallelRouting()
    {
        std::printf ("\nParallel paths (split -> A || B -> merge)\n");
        {
            Chain::Layout l { { Chain::smoke, Chain::shift, Chain::pitch, Chain::swarm, Chain::crypt, Chain::wings, Chain::comb, Chain::carve, Chain::drive, Chain::amp, Chain::cab, Chain::honey, Chain::haunt }, {} };
            l.lanes[Chain::swarm] = Chain::pathA;
            l.lanes[Chain::crypt] = Chain::pathB;
            const auto plan = Chain::planFor (l);
            const auto& split = plan.stages[3];
            check (plan.numStages == 12 && plan.numSplits == 1 && split.parallel && split.numA == 1 && split.numB == 1
                   && split.a[0] == Chain::swarm && split.b[0] == Chain::crypt && plan.stages[4].block == Chain::wings,
                   "plan: SMOKE, SHIFT, HIVE -> [SWARM || CRYPT] -> WINGS, COMB, CARVE");

            // two splits with series blocks between: HONEY -> [SMOKE, SHIFT || HIVE] -> WASP -> AMP -> CAB -> SWARM -> [WINGS || COMB] -> CARVE -> HAUNT -> CRYPT
            Chain::Layout two { Chain::defaultOrder(), {} };
            two.lanes[Chain::smoke] = Chain::pathA;  two.lanes[Chain::shift] = Chain::pathA;  two.lanes[Chain::pitch] = Chain::pathB;
            two.lanes[Chain::wings] = Chain::pathA;  two.lanes[Chain::comb]  = Chain::pathB;
            const auto p2 = Chain::planFor (two);
            check (p2.numSplits == 2 && p2.numStages == 10 && p2.stages[0].block == Chain::honey && p2.stages[1].parallel && p2.stages[1].split == 0
                   && p2.stages[2].block == Chain::drive && p2.stages[3].block == Chain::amp && p2.stages[5].block == Chain::swarm
                   && p2.stages[6].parallel && p2.stages[6].split == 1 && p2.stages[6].a[0] == Chain::wings && p2.stages[6].b[0] == Chain::comb,
                   "two splits separated by a series block, each with its own MIX");
        }

        const double sr = 48000.0;
        auto input = makeGuitar (sr, 48000);
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setLanes (p, { { Chain::smoke, Chain::pathA }, { Chain::crypt, Chain::pathB } });
            auto out = render (p, input, sr, 256);
            const double db = nullDb (out, input, p.getLatencySamples(), 4096, input.getNumSamples());
            check (db < -120.0, juce::String::formatted ("blocks off in both paths, MIX 50%%: transparent (null %.1f dB)", db));
        }
        {
            // SMOKE on path A, B empty (dry), MIX fully to B: exactly the dry signal, latency-aligned
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setLanes (p, { { Chain::smoke, Chain::pathA } });
            setParam (p, Chain::parallelMixIds[0], 100.0f);
            auto out = render (p, input, sr, 256);
            const double db = nullDb (out, input, p.getLatencySamples(), 4096, input.getNumSamples());
            check (db < -120.0, juce::String::formatted ("dry path B is aligned with SMOKE's latency (null %.1f dB)", db));

            setParam (p, Chain::parallelMixIds[0], 50.0f);
            auto blend = render (p, input, sr, 256);
            setLanes (p, { { Chain::smoke, Chain::series } });
            auto series = render (p, input, sr, 256);
            const double diff = nullDb (blend, series, 0, 4096, input.getNumSamples());
            check (diff > -10.0 && allFinite (blend), juce::String::formatted ("fuzz || dry differs from series fuzz (%.1f dB)", diff));
        }
        {
            // Two splits, both transparent while their blocks are off
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setLanes (p, { { Chain::smoke, Chain::pathA }, { Chain::swarm, Chain::pathA }, { Chain::crypt, Chain::pathB } });
            setParam (p, Chain::slotIds[Chain::crypt], 35.0f);
            setParam (p, Chain::parallelMixIds[1], 70.0f);
            auto out = render (p, input, sr, 256);
            const double db = nullDb (out, input, p.getLatencySamples(), 4096, input.getNumSamples());
            check (db < -120.0, juce::String::formatted ("[SMOKE || dry] -> PITCH -> [SWARM || CRYPT], all off: transparent (null %.1f dB)", db));
        }
        {
            // Moving a block into a path while playing: short dip, no clicks
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::swarmOn, 1.0f);
            auto tone = makeSine (sr, 48000, 220.0, 0.25f);
            p.prepareToPlay (sr, 128);
            juce::AudioBuffer<float> out (tone);
            juce::MidiBuffer midi;
            for (int start = 0; start < out.getNumSamples(); start += 128)
            {
                if (start == 24064)
                    setLanes (p, { { Chain::swarm, Chain::pathB } });
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, 128);
                p.processBlock (view, midi);
            }
            float maxStep = 0.0f;
            for (int i = 1; i < out.getNumSamples(); ++i)
                maxStep = juce::jmax (maxStep, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
            check (maxStep < 0.04f && allFinite (out), juce::String::formatted ("series -> parallel while playing: max step %.4f", maxStep));
        }
    }

    //==========================================================================
    // Unified HIVE block

    /** Level (dB) of one frequency in a window, Goertzel. */
    double toneDb (const juce::AudioBuffer<float>& b, double sr, double freq, int from, int length)
    {
        const double w = juce::MathConstants<double>::twoPi * freq / sr, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = from; i < juce::jmin (b.getNumSamples(), from + length); ++i)
        {
            const double hann = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (i - from) / length);
            const double s0 = hann * b.getSample (0, i) + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
        return 10.0 * std::log10 (power / ((double) length * length) + 1.0e-30);
    }

    /** One plucked 220 Hz note (0.12 s) followed by silence. */
    juce::AudioBuffer<float> pluck (double sr, int numSamples)
    {
        juce::AudioBuffer<float> b (2, numSamples);
        b.clear();
        for (int i = 0; i < (int) (0.12 * sr); ++i)
        {
            const double t = i / sr;
            const float v = (float) (0.3 * std::exp (-t * 6.0) * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t));
            b.setSample (0, i + 4800, v);
            b.setSample (1, i + 4800, v);
        }
        return b;
    }

    void testHiveBlock()
    {
        std::printf ("\nHIVE: SHIFT intervals, FOLLOW, STEPS, migration\n");
        const double sr = 48000.0;
        {
            // SHIFT A as a fifth, SHIFT B wins while both are held
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::shiftA, 7.0f);
            setParam (p, ParamIDs::shiftB, -12.0f);
            setParam (p, ParamIDs::oct1, 1.0f);
            auto input = makeSine (sr, 48000 * 2, 220.0);
            double purity = 0.0;
            const double f1 = dominantFrequency (render (p, input, sr, 256), sr, 48000, purity);
            check (std::abs (1200.0 * std::log2 (f1 / 329.628)) < 5.0, juce::String::formatted ("SHIFT A = +7 (fifth): %.2f Hz (expected 329.63)", f1));
            setParam (p, ParamIDs::oct2, 1.0f);
            const double f2 = dominantFrequency (render (p, input, sr, 256), sr, 48000, purity);
            check (std::abs (1200.0 * std::log2 (f2 / 110.0)) < 5.0, juce::String::formatted ("A + B held: B wins (-12): %.2f Hz", f2));
        }
        {
            // The chain order decides what HIVE harmonises: after SHIFT (default) the shifted note,
            // with SHIFT || HIVE in parallel the played one
            auto droneAt = [&] (bool parallel)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::rbRaw, 0.0f);
                setParam (p, ParamIDs::shRaw, 0.0f);
                setParam (p, ParamIDs::rise, 0.0f);
                setParam (p, ParamIDs::oct1, 1.0f);          // SHIFT A +12 -> 440
                setParam (p, ParamIDs::rbOn, 1.0f);
                setParam (p, ParamIDs::rbPitch, 7.0f);
                setParam (p, ParamIDs::rbPrimary, 100.0f);
                setParam (p, ParamIDs::rbTracking, 100.0f);
                if (parallel)
                    setLanes (p, { { Chain::shift, Chain::pathA }, { Chain::pitch, Chain::pathB } });
                auto out = render (p, makeSine (sr, 48000 * 2, 220.0), sr, 256);
                return std::pair<double, double> { toneDb (out, sr, 329.63, 48000, 32768), toneDb (out, sr, 659.26, 48000, 32768) };
            };
            const auto par = droneAt (true), ser = droneAt (false);
            check (ser.second > ser.first + 10.0, juce::String::formatted ("SHIFT -> HIVE: DRONE on the shifted note (659 Hz %+.1f dB vs 329.6 Hz %+.1f dB)", ser.second, ser.first));
            check (par.first > par.second + 10.0, juce::String::formatted ("SHIFT || HIVE: DRONE on the played note (329.6 Hz %+.1f dB vs 659 Hz %+.1f dB)", par.first, par.second));
        }
        {
            // SHIFT power button: SHIFT A all the time (no footswitch), and the plug-in's ON still bypasses it
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::shRaw, 0.0f);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::shOn, 1.0f);
            auto input = makeSine (sr, 48000 * 2, 220.0);
            double purity = 0.0;
            const double f = dominantFrequency (render (p, input, sr, 256), sr, 48000, purity);
            check (std::abs (1200.0 * std::log2 (f / 440.0)) < 5.0, juce::String::formatted ("SHIFT on, no footswitch: +1 oct all the time (%.2f Hz)", f));
            setParam (p, ParamIDs::bypass, 1.0f);
            const double fb = dominantFrequency (render (p, input, sr, 256), sr, 48000, purity);
            check (std::abs (1200.0 * std::log2 (fb / 220.0)) < 5.0, juce::String::formatted ("plug-in bypassed: SHIFT on is bypassed too (%.2f Hz)", fb));
        }
        {
            // HIVE as a delay: DRY feeds the repeats from the note itself (DRONE at 0), HOLD steps = plain echoes
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbPrimary, 0.0f);
            setParam (p, ParamIDs::rbTracking, 100.0f);
            setParam (p, ParamIDs::rbMagic, 70.0f);
            setParam (p, ParamIDs::rbTone, 100.0f);
            setParam (p, ParamIDs::rbTime, 250.0f);
            setParam (p, ParamIDs::trDry, 1.0f);
            PresetManager::ValueMap values;
            PresetManager::writeTrailFill (values, HiveBlock::fillEcho);
            for (const auto& [id, v] : values)
                setParam (p, id.toRawUTF8(), v);
            auto out = render (p, pluck (sr, (int) (sr * 1.5)), sr, 128);
            const double echo = toneDb (out, sr, 220.0, (int) (0.37 * sr), 4096), gap = toneDb (out, sr, 220.0, (int) (0.26 * sr), 2048);
            const double note = toneDb (out, sr, 220.0, 4800, 4096);
            check (echo > note - 12.0 && echo > gap + 10.0,
                   juce::String::formatted ("DRY: an echo of the played note at TIME (%.1f dB vs the note, %.1f dB quieter just before it)", echo - note, echo - gap));
        }
        {
            // STACK: A + B held = both intervals; off = B wins
            auto stacked = [&] (bool stack)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::shRaw, 0.0f);
                setParam (p, ParamIDs::rise, 0.0f);
                setParam (p, ParamIDs::shStack, stack ? 1.0f : 0.0f);
                setParam (p, ParamIDs::oct1, 1.0f);          // +12 -> 440
                setParam (p, ParamIDs::oct2, 1.0f);          // +24 -> 880
                auto out = render (p, makeSine (sr, 48000 * 2, 220.0), sr, 256);
                return std::pair<double, double> { toneDb (out, sr, 440.0, 48000, 32768), toneDb (out, sr, 880.0, 48000, 32768) };
            };
            const auto off = stacked (false), on = stacked (true);
            check (off.second > off.first + 15.0, juce::String::formatted ("A + B, STACK off: B wins (880 Hz %+.1f dB, 440 Hz %+.1f dB)", off.second, off.first));
            check (std::abs (on.first - on.second) < 6.0 && on.first > off.first + 15.0,
                   juce::String::formatted ("A + B, STACK on: both sound (440 Hz %+.1f dB, 880 Hz %+.1f dB)", on.first, on.second));
        }
        {
            // STEPS: the first repeats of a plucked 220 Hz note, DRONE a fifth up
            auto repeats = [&] (int fill, float gate = 100.0f)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::rbRaw, 0.0f);
                setParam (p, ParamIDs::rbOn, 1.0f);
                setParam (p, ParamIDs::rbPitch, 7.0f);
                setParam (p, ParamIDs::rbPrimary, 100.0f);
                setParam (p, ParamIDs::rbTracking, 100.0f);
                setParam (p, ParamIDs::rbMix, 100.0f);
                setParam (p, ParamIDs::rbMagic, 80.0f);
                setParam (p, ParamIDs::rbTone, 100.0f);
                setParam (p, ParamIDs::rbTime, 250.0f);
                setParam (p, ParamIDs::trChop, (100.0f - gate) / 0.95f);
                PresetManager::ValueMap values;
                PresetManager::writeTrailFill (values, fill);
                for (const auto& [id, v] : values)
                    setParam (p, id.toRawUTF8(), v);
                return render (p, pluck (sr, (int) (sr * 2.5)), sr, 128);
            };
            // note at 0.1 s; repeat 1 (step 1) around 0.35..0.45 s, repeat 2 (step 2) around 0.6..0.7 s
            const int r1 = (int) (0.37 * sr), r2 = (int) (0.62 * sr), len = 4096;
            const auto ladder = repeats (HiveBlock::fillLadder);
            check (toneDb (ladder, sr, 493.88, r1, len) > toneDb (ladder, sr, 220.0, r1, len) + 6.0,
                   juce::String::formatted ("STEPS Ladder (all UP): repeat 1 one more fifth up (494 Hz %+.1f dB vs 220 Hz %+.1f dB)",
                                            toneDb (ladder, sr, 493.88, r1, len), toneDb (ladder, sr, 220.0, r1, len)));
            const auto bounceOut = repeats (HiveBlock::fillBounce);
            const double b1note = toneDb (bounceOut, sr, 220.0, r1, len), b1up = toneDb (bounceOut, sr, 493.88, r1, len);
            const double b2fifth = toneDb (bounceOut, sr, 329.63, r2, len), b2note = toneDb (bounceOut, sr, 220.0, r2, len);
            check (b1note > b1up + 6.0 && b2fifth > b2note + 3.0,
                   juce::String::formatted ("STEPS Bounce (DOWN, UP): repeat 1 back on the note (220 Hz %+.1f vs 494 Hz %+.1f dB), repeat 2 up again (330 Hz %+.1f vs 220 Hz %+.1f dB)",
                                            b1note, b1up, b2fifth, b2note));
            {
                auto side = [&] (int from) { return 20.0 * std::log10 ((bounceOut.getRMSLevel (0, from, len) + 1e-9) / (bounceOut.getRMSLevel (1, from, len) + 1e-9)); };
                const double s1 = side (r1), s2 = side (r2);
                check (s1 * s2 < 0.0 && std::abs (s1 - s2) > 6.0,
                       juce::String::formatted ("DOWN / UP steps ping-pong: repeat 1 L/R %+.1f dB, repeat 2 %+.1f dB", s1, s2));
            }
            {
                // LEVEL 0 = a silent repeat: Offbeat (0, 1) mutes repeat 1, repeat 2 still sounds (the tail runs on)
                const auto off = repeats (HiveBlock::fillOffbeat);
                const double q1 = juce::Decibels::gainToDecibels (off.getRMSLevel (0, r1, len) + 1.0e-9f);
                const double q2 = juce::Decibels::gainToDecibels (off.getRMSLevel (0, r2, len) + 1.0e-9f);
                check (q2 > q1 + 15.0, juce::String::formatted ("STEP LEVEL 0: repeat 1 silent (%.1f dB), repeat 2 sounds (%.1f dB)", q1, q2));

                // GATE chops each step: with 30% the second half of every repeat is (almost) silent
                const auto chopped = repeats (HiveBlock::fillEcho, 30.0f);
                const auto full = repeats (HiveBlock::fillEcho, 100.0f);
                const int late = (int) (0.35 * sr + 0.6 * 0.25 * sr);
                const double cut = juce::Decibels::gainToDecibels (chopped.getRMSLevel (0, late, 2400) + 1.0e-9f)
                                 - juce::Decibels::gainToDecibels (full.getRMSLevel (0, late, 2400) + 1.0e-9f);
                check (cut < -15.0, juce::String::formatted ("GATE 30%%: the end of each step is chopped (%.1f dB vs full)", cut));
            }
            for (int fill = 0; fill < HiveBlock::numFills; ++fill)
            {
                const auto out = fill == 0 ? ladder : (fill == 1 ? bounceOut : repeats (fill));
                const float tail = out.getRMSLevel (0, (int) (0.35 * sr), (int) (1.0 * sr));
                const float end  = out.getRMSLevel (0, (int) (2.2 * sr), (int) (0.3 * sr));
                check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) < 2.0f && tail > 5.0e-4f && end < tail,
                       juce::String::formatted ("FILL %s: repeats after the note (RMS %.4f), fading (%.5f later), bounded",
                                                ParamChoices::trailFills[fill].toRawUTF8(), tail, end));
            }
        }
        {
            // Old sessions / presets: DIVE -> negative SHIFT intervals, STING RAW / DETUNE -> shared
            SwarmnessAudioProcessor a;
            juce::MemoryBlock mb;
            a.getStateInformation (mb);
            auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            for (auto* id : { ParamIDs::shiftA, ParamIDs::shiftB, ParamIDs::shRaw, ParamIDs::shDetune, ParamIDs::shSnap,
                              ParamIDs::hvMangle, Chain::slotIds[Chain::shift], Chain::laneIds[Chain::shift] })
                if (auto* e = xml->getChildByAttribute ("id", id))
                    xml->removeChildElement (e, true);
            auto addLegacy = [&xml] (const char* id, double v)
            {
                auto* e = xml->createNewChildElement ("PARAM");
                e->setAttribute ("id", id);
                e->setAttribute ("value", v);
            };
            addLegacy ("noiseDown", 1.0);
            addLegacy ("stingRaw", 0.0);
            addLegacy ("stingDetune", -20.0);
            addLegacy ("hivePattern", 2.0);   // beta.20-22 SCATTER
            addLegacy ("trGate", 43.0);       // beta.23-25 GATE: 43% of each step sounds
            if (auto* e = xml->getChildByAttribute ("id", ParamIDs::trChop))
                xml->removeChildElement (e, true);
            for (auto* id : { ParamIDs::trMoves[0], ParamIDs::trMoves[5] })
                if (auto* e = xml->getChildByAttribute ("id", id))
                    xml->removeChildElement (e, true);
            juce::MemoryBlock legacy;
            juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
            SwarmnessAudioProcessor b;
            b.setStateInformation (legacy.getData(), (int) legacy.getSize());
            auto v = [&b] (const char* id) { return b.getAPVTS().getRawParameterValue (id)->load(); };
            check (v (ParamIDs::shiftA) < -11.5f && v (ParamIDs::shiftB) < -23.5f && v (ParamIDs::shRaw) < 0.5f && std::abs (v (ParamIDs::shDetune) + 20.0f) < 0.1f,
                   "old session: DIVE -> SHIFT -12 / -24, STING RAW off and DETUNE -20 ct carried over to SHIFT");
            check (b.getRequestedLayout().order[0] == Chain::honey && b.getRequestedLayout().order[1] == Chain::smoke && b.getRequestedLayout().order[2] == Chain::shift
                   && b.getRequestedLayout().order[3] == Chain::pitch, "old session: SHIFT lands right before HIVE (and HONEY, new, goes first)");
            {
                PresetManager::ValueMap beta25 { { "hvAnger", 0.0f }, { "hvFrenzy", 55.0f }, { "hvBuzz", 0.0f }, { ParamIDs::shRaw, 1.0f } };
                PresetManager::migrateLegacyValues (beta25);
                const auto m = HiveBlock::mangleFor (beta25[ParamIDs::hvMangle] * 0.01f);
                check (beta25.count ("hvFrenzy") == 0 && std::abs (m.frenzy - 0.55f) < 0.02f,
                       juce::String::formatted ("beta.25 HIVE FRENZY 55%% -> MANGLE %.0f%% (frenzy %.2f)", beta25[ParamIDs::hvMangle], m.frenzy));
            }
            check (juce::roundToInt (v (ParamIDs::trMoves[0])) == HiveBlock::random && juce::roundToInt (v (ParamIDs::trMoves[5])) == HiveBlock::random
                   && juce::roundToInt (v (ParamIDs::trSteps)) == 8,
                   "old session: PATTERN SCATTER -> 8 RANDOM steps");
            check (std::abs (v (ParamIDs::trChop) - 60.0f) < 0.5f, juce::String::formatted ("old session: GATE 43%% open -> GATE %.0f%% chop", v (ParamIDs::trChop)));

            auto file = juce::File::createTempFile (".swpreset");
            file.replaceWithText (R"({"name":"Legacy Dive","plugin":"Swarmness","parameters":{"noiseDown":1,"rise":400}})");
            b.getPresetManager().importPreset (file);
            check (v (ParamIDs::shiftA) < -11.5f && std::abs (v (ParamIDs::rise) - 400.0f) < 0.5f, "old user preset with DIVE imports as SHIFT -12");
            b.getPresetManager().deleteUserPreset ("Legacy Dive");
            file.deleteFile();
        }
    }

    void testGraphicEq()
    {
        std::printf ("\nCOMB graphic EQ\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::geqOn, 1.0f);
        setParam (p, ParamIDs::geqBands[5], 12.0f);    // 1 kHz
        setParam (p, ParamIDs::geqBands[1], -12.0f);   // 62 Hz
        const double at1k = sineGainDb (p, 1000.0), at62 = sineGainDb (p, 62.5), at8k = sineGainDb (p, 8000.0);
        check (std::abs (at1k - 12.0) < 1.0, juce::String::formatted ("1 kHz band +12 dB: %+.2f dB", at1k));
        check (std::abs (at62 + 12.0) < 1.0, juce::String::formatted ("62 Hz band -12 dB: %+.2f dB", at62));
        check (std::abs (at8k) < 1.0, juce::String::formatted ("8 kHz untouched: %+.2f dB", at8k));

        std::array<float, swarm::GraphicEq::numBands> gains {};
        gains[5] = 12.0f;
        gains[1] = -12.0f;
        const float predicted = swarm::GraphicEq::responseDb (gains, 0.0f, 48000.0, 1000.0);
        check (std::abs (predicted - (float) at1k) < 0.3f, juce::String::formatted ("editor curve matches the DSP (%.2f vs %.2f dB)", predicted, at1k));

        setParam (p, ParamIDs::geqLevel, -6.0f);
        const double lvl = sineGainDb (p, 8000.0);
        check (std::abs (lvl + 6.0) < 0.5, juce::String::formatted ("LEVEL -6 dB: %+.2f dB", lvl));
    }

    void testParametricEq()
    {
        std::printf ("\nCARVE parametric EQ\n");
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::peqOn, 1.0f);
        setParam (p, ParamIDs::peqHpFreq, 200.0f);
        const double at50 = sineGainDb (p, 50.0), at2k = sineGainDb (p, 2000.0);
        check (at50 < -40.0, juce::String::formatted ("low cut 200 Hz, 24 dB/oct: 50 Hz at %.1f dB", at50));
        check (std::abs (at2k) < 0.5, juce::String::formatted ("2 kHz passes: %+.2f dB", at2k));

        setParam (p, ParamIDs::peqHpFreq, ParamRanges::peqHpOff);
        setParam (p, ParamIDs::peqB2Freq, 800.0f);
        setParam (p, ParamIDs::peqB2Gain, 10.0f);
        setParam (p, ParamIDs::peqB2Q, 2.0f);
        setParam (p, ParamIDs::peqLpFreq, 5000.0f);
        const double bell = sineGainDb (p, 800.0), cut = sineGainDb (p, 15000.0);
        check (std::abs (bell - 10.0) < 0.5, juce::String::formatted ("bell 800 Hz +10 dB: %+.2f dB", bell));
        check (cut < -30.0, juce::String::formatted ("high cut 5 kHz: 15 kHz at %.1f dB", cut));

        swarm::ParametricEq::Settings s;
        s.bellHz[1] = 800.0f; s.bellDb[1] = 10.0f; s.bellQ[1] = 2.0f; s.lpHz = 5000.0f;
        const float predicted = swarm::ParametricEq::responseDb (s, 48000.0, 800.0);
        check (std::abs (predicted - (float) bell) < 0.3f, juce::String::formatted ("editor curve matches the DSP (%.2f vs %.2f dB)", predicted, bell));

        // Sweeping a band hard while playing stays finite and click-free-ish
        auto input = makeGuitar (48000.0, 48000);
        p.prepareToPlay (48000.0, 64);
        juce::MidiBuffer midi;
        float peak = 0.0f;
        for (int start = 0; start < input.getNumSamples(); start += 64)
        {
            setParam (p, ParamIDs::peqB1Freq, 40.0f * std::pow (400.0f, (float) (start % 12000) / 12000.0f));
            setParam (p, ParamIDs::peqB1Gain, (start / 64) % 2 == 0 ? 18.0f : -18.0f);
            juce::AudioBuffer<float> view (input.getArrayOfWritePointers(), 2, start, 64);
            p.processBlock (view, midi);
            peak = juce::jmax (peak, view.getMagnitude (0, 0, 64));
        }
        check (allFinite (input) && peak < 2.0f, juce::String::formatted ("wild automation: finite, peak %.2f", peak));
    }

    /** RT60 from the backward-integrated energy decay of an impulse response (-5..-25 dB fit). */
    double measureRt60 (const juce::AudioBuffer<float>& ir, int start, double sr)
    {
        const int n = ir.getNumSamples();
        std::vector<double> edc ((size_t) n, 0.0);
        double acc = 0.0;
        for (int i = n - 1; i >= start; --i)
        {
            const double v = 0.5 * ((double) ir.getSample (0, i) * ir.getSample (0, i) + (double) ir.getSample (1, i) * ir.getSample (1, i));
            acc += v;
            edc[(size_t) i] = acc;
        }
        const double total = edc[(size_t) start];
        int t5 = -1, t25 = -1;
        for (int i = start; i < n; ++i)
        {
            const double db = 10.0 * std::log10 (edc[(size_t) i] / total + 1.0e-30);
            if (t5 < 0 && db <= -5.0) t5 = i;
            if (t25 < 0 && db <= -25.0) { t25 = i; break; }
        }
        if (t5 < 0 || t25 < 0)
            return -1.0;
        return 3.0 * (t25 - t5) / sr;   // 20 dB span x 3 = 60 dB
    }

    juce::AudioBuffer<float> reverbImpulse (SwarmnessAudioProcessor& p, double sr, double seconds)
    {
        juce::AudioBuffer<float> in (2, (int) (sr * seconds));
        in.clear();
        in.setSample (0, 4800, 0.5f);   // after the start-up fades
        in.setSample (1, 4800, 0.5f);
        return render (p, in, sr, 256);
    }

    /** 5 ms RMS envelope (dB) of channel ch. */
    std::vector<double> envelopeDb (const juce::AudioBuffer<float>& b, int ch, double sr)
    {
        const int w = (int) (0.005 * sr);
        std::vector<double> env;
        for (int i = 0; i + w <= b.getNumSamples(); i += w)
            env.push_back (juce::Decibels::gainToDecibels ((double) b.getRMSLevel (ch, i, w) + 1.0e-9));
        return env;
    }

    /** Where (s) a band of the signal peaks within a window. */
    double bandPeakTime (const juce::AudioBuffer<float>& b, double sr, double hz, int from, int length)
    {
        juce::IIRFilter f;
        f.setCoefficients (juce::IIRCoefficients::makeBandPass (sr, hz, 2.0));
        double best = 0.0;
        int at = from;
        for (int i = from; i < juce::jmin (b.getNumSamples(), from + length); ++i)
        {
            const double y = std::abs (f.processSingleSampleRaw (b.getSample (0, i)));
            if (y > best) { best = y; at = i; }
        }
        return (at - from) / sr;
    }

    void testReverbTypes()
    {
        std::printf ("\nCRYPT: spring, chamber, bloom, reverse, gated, the SPACE controls, shimmer\n");
        const double sr = 48000.0;
        auto setup = [] (SwarmnessAudioProcessor& p, int type, float decay)
        {
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revType, (float) type);
            setParam (p, ParamIDs::revDecay, decay);
            setParam (p, ParamIDs::revTone, 80.0f);
        };
        for (int type : { (int) ReverbStage::spring, (int) ReverbStage::chamber, (int) ReverbStage::bloom })
            for (float decay : { 1.0f, 4.0f })
            {
                SwarmnessAudioProcessor p;
                setup (p, type, decay);
                auto out = reverbImpulse (p, sr, decay * 1.6 + 0.8);
                const double rt = measureRt60 (out, 4800, sr);
                check (rt > decay * 0.6 && rt < decay * 1.4 && allFinite (out),
                       juce::String::formatted ("%s, DECAY %.1f s: measured RT60 %.2f s", ParamChoices::reverbTypes[type].toRawUTF8(), decay, rt));
            }
        for (int type = 0; type < ReverbStage::numTypes; ++type)
        {
            if (type == ReverbStage::impulse)
                continue;
            SwarmnessAudioProcessor p;
            setup (p, type, 2.5f);
            setParam (p, ParamIDs::revTone, 50.0f);
            auto input = makeGuitar (sr, (int) sr * 3);
            auto out = render (p, input, sr, 256);
            const double ratio = 20.0 * std::log10 (out.getRMSLevel (0, (int) sr, (int) sr * 2) / input.getRMSLevel (0, (int) sr, (int) sr * 2));
            check (ratio > -10.0 && ratio < 4.0 && allFinite (out),
                   juce::String::formatted ("%s: wet level vs dry %+.1f dB", ParamChoices::reverbTypes[type].toRawUTF8(), ratio));
        }
        {
            // BLOOM swells: its envelope peaks well after a HALL's
            auto peakAt = [&] (int type)
            {
                SwarmnessAudioProcessor p;
                setup (p, type, 3.0f);
                auto out = reverbImpulse (p, sr, 2.0);
                const auto env = envelopeDb (out, 0, sr);
                return (double) (std::max_element (env.begin() + 20, env.end()) - env.begin()) * 0.005 - 0.1;
            };
            const double hall = peakAt (ReverbStage::hall), bloom = peakAt (ReverbStage::bloom);
            check (bloom > 0.15 && bloom > hall + 0.08, juce::String::formatted ("BLOOM swells: peak %.0f ms after the hit (HALL %.0f ms)", bloom * 1000.0, hall * 1000.0));
        }
        {
            // SPRING disperses: the lows of the first bounce come back later than the highs
            SwarmnessAudioProcessor p;
            setup (p, ReverbStage::spring, 2.0f);
            setParam (p, ParamIDs::revLowCut, 20.0f);
            setParam (p, ParamIDs::revPreDelay, 0.0f);
            auto out = reverbImpulse (p, sr, 0.6);
            const double low = bandPeakTime (out, sr, 400.0, 4800, (int) (0.07 * sr)), high = bandPeakTime (out, sr, 3000.0, 4800, (int) (0.07 * sr));
            check (low > high + 0.004, juce::String::formatted ("SPRING: 400 Hz arrives %.1f ms after the hit, 3 kHz %.1f ms (the chirp)", low * 1000.0, high * 1000.0));
        }
        {
            // REVERSE rises and stops; GATED stays full and is cut off - both end at their length
            for (int type : { (int) ReverbStage::reverse, (int) ReverbStage::gated })
            {
                SwarmnessAudioProcessor p;
                setup (p, type, 1.5f);   // 0.6 s
                setParam (p, ParamIDs::revPreDelay, 0.0f);
                setParam (p, ParamIDs::revLowCut, 20.0f);
                auto out = reverbImpulse (p, sr, 1.5);
                auto level = [&] (double from, double len) { return juce::Decibels::gainToDecibels (out.getRMSLevel (0, 4800 + (int) (from * sr), (int) (len * sr)) + 1.0e-9f); };
                const double early = level (0.03, 0.12), late = level (0.42, 0.12), after = level (0.68, 0.2);
                if (type == ReverbStage::reverse)
                    check (late > early + 6.0 && after < late - 24.0,
                           juce::String::formatted ("REVERSE: %.1f dB early, %.1f dB late, %.1f dB after its length", early, late, after));
                else
                    check (std::abs (late - early) < 4.0 && after < late - 40.0,
                           juce::String::formatted ("GATED: %.1f dB early, %.1f dB late, %.1f dB after its length", early, late, after));
            }
        }
        {
            // WIDTH 0: a mono tail; EARLY: the first 40 ms carry more with EARLY up; LOW DECAY: the lows ring longer
            SwarmnessAudioProcessor p;
            setup (p, ReverbStage::hall, 2.0f);
            setParam (p, ParamIDs::revWidth, 0.0f);
            auto out = reverbImpulse (p, sr, 1.0);
            double diff = 0.0, sum = 0.0;
            for (int i = 4800; i < out.getNumSamples(); ++i)
            {
                diff += std::pow (out.getSample (0, i) - out.getSample (1, i), 2.0);
                sum += std::pow (out.getSample (0, i), 2.0);
            }
            check (diff < sum * 1.0e-6, "WIDTH 0: left and right are the same");

            auto earlyEnergy = [&] (float early)
            {
                SwarmnessAudioProcessor q;
                setup (q, ReverbStage::room, 2.0f);
                setParam (q, ParamIDs::revPreDelay, 0.0f);
                setParam (q, ParamIDs::revEarly, early);
                auto o = reverbImpulse (q, sr, 0.3);
                return juce::Decibels::gainToDecibels (o.getRMSLevel (0, 4800, (int) (0.04 * sr)) + 1.0e-9f);
            };
            const double e0 = earlyEnergy (0.0f), e100 = earlyEnergy (100.0f);
            check (e100 > e0 + 3.0, juce::String::formatted ("EARLY: the first 40 ms %.1f dB at 0%%, %.1f dB at 100%%", e0, e100));

            auto lowDrop = [&] (float bass)
            {
                SwarmnessAudioProcessor q;
                setup (q, ReverbStage::hall, 2.0f);
                setParam (q, ParamIDs::revLowCut, 20.0f);
                setParam (q, ParamIDs::revBass, bass);
                auto o = reverbImpulse (q, sr, 2.5);
                return toneDb (o, sr, 150.0, 4800 + (int) (0.2 * sr), 8192) - toneDb (o, sr, 150.0, 4800 + (int) (1.4 * sr), 8192);
            };
            const double tight = lowDrop (0.5f), boomy = lowDrop (2.0f);
            check (tight > boomy + 8.0, juce::String::formatted ("LOW DECAY: 150 Hz falls %.1f dB at x0.5, %.1f dB at x2", tight, boomy));
        }
        {
            // SHIMMER: a held note climbs - the tail gets an octave (and two) above it
            auto octaveAbove = [&] (float shimmer)
            {
                SwarmnessAudioProcessor p;
                setup (p, ReverbStage::hall, 5.0f);
                setParam (p, ParamIDs::revShimmer, shimmer);
                auto in = makeSine (sr, (int) sr * 3, 220.0, 0.25f);
                for (int i = (int) (0.6 * sr); i < in.getNumSamples(); ++i)
                    in.setSample (0, i, 0.0f), in.setSample (1, i, 0.0f);
                auto out = render (p, in, sr, 256);
                const int at = (int) (1.8 * sr);
                return toneDb (out, sr, 880.0, at, 16384) - toneDb (out, sr, 220.0, at, 16384);
            };
            const double plain = octaveAbove (0.0f), shim = octaveAbove (100.0f);
            check (shim > plain + 10.0, juce::String::formatted ("SHIMMER +1 OCT: two octaves up vs the note in the tail %+.1f dB (off: %+.1f dB)", shim, plain));

            for (int interval : { 0, 4 })
            {
                SwarmnessAudioProcessor p;
                setup (p, ReverbStage::abyss, 20.0f);
                setParam (p, ParamIDs::revShimmer, 100.0f);
                setParam (p, ParamIDs::revShimmerPitch, (float) interval);
                setParam (p, ParamIDs::revBass, 2.0f);
                setParam (p, ParamIDs::revLowCut, 20.0f);
                auto input = makeGuitar (sr, (int) sr * 10);
                input.applyGain (3.0f);
                auto out = render (p, input, sr, 512);
                const float lateRms = out.getRMSLevel (0, (int) sr * 8, (int) sr * 2);
                check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) <= 2.0f && lateRms < 1.0f,
                       juce::String::formatted ("SHIMMER 100%% %s on a 20 s ABYSS, loud: bounded (late RMS %.2f)",
                                                ParamChoices::shimmerIntervals[interval].toRawUTF8(), lateRms));
            }
        }
        {
            // switching through every type while playing: finite, bounded, no stuck tail
            SwarmnessAudioProcessor p;
            setup (p, ReverbStage::room, 3.0f);
            setParam (p, ParamIDs::revShimmer, 50.0f);
            p.prepareToPlay (sr, 256);
            auto input = makeGuitar (sr, (int) sr * 6);
            juce::AudioBuffer<float> out (input);
            juce::MidiBuffer midi;
            int k = 0;
            for (int start = 0; start < out.getNumSamples(); start += 256, ++k)
            {
                if (k % 40 == 0)
                    setParam (p, ParamIDs::revType, (float) ((k / 40) % ReverbStage::numTypes));
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, juce::jmin (256, out.getNumSamples() - start));
                p.processBlock (view, midi);
            }
            check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) < 2.0f, "every type in turn while playing: finite and bounded");
        }
    }

    void testHaunt()
    {
        std::printf ("\nHAUNT: the delay\n");
        const double sr = 48000.0;
        auto burst = [&] (int len, double at, double hz = 1000.0)
        {
            juce::AudioBuffer<float> b (2, len);
            b.clear();
            const int n0 = (int) (at * sr), n = (int) (0.01 * sr);
            for (int i = 0; i < n; ++i)
            {
                const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n);
                const float v = 0.5f * w * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sr);
                b.setSample (0, n0 + i, v);
                b.setSample (1, n0 + i, v);
            }
            return b;
        };
        auto run = [&] (HauntBlock::Settings s, juce::AudioBuffer<float> buf, std::function<void (HauntBlock&, HauntBlock::Settings&, int)> each = nullptr)
        {
            HauntBlock h;
            h.prepare (sr, 256);
            h.setParams (s);
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                if (each) { each (h, s, i); h.setParams (s); }
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
            return buf;
        };
        auto win = [&] (const juce::AudioBuffer<float>& b, int ch, double at)
        {
            return juce::Decibels::gainToDecibels (b.getRMSLevel (ch, (int) (at * sr), (int) (0.01 * sr)) + 1.0e-9f);
        };
        HauntBlock::Settings base;
        base.on = true; base.mix = 1.0f; base.feedback = 0.5f; base.timeMs = 300.0f; base.lowCutHz = 20.0f; base.highCutHz = 20000.0f; base.mod = 0.0f;
        {
            auto out = run (base, burst ((int) sr, 0.1));
            const double dry = win (burst ((int) sr, 0.1), 0, 0.1), r1 = win (out, 0, 0.4), r2 = win (out, 0, 0.7), between = win (out, 0, 0.55);
            check (std::abs (r1 - dry) < 0.5 && std::abs (r2 - r1 - juce::Decibels::gainToDecibels (0.5)) < 0.7 && between < r1 - 60.0,
                   juce::String::formatted ("DIGITAL 300 ms: repeat 1 at %+.2f dB, repeat 2 %+.2f dB below it (FEEDBACK 50%%), silence between",
                                            r1 - dry, r2 - r1));
        }
        {
            auto s = base; s.stereo = HauntBlock::pingPong;
            auto out = run (s, burst ((int) sr, 0.1));
            check (win (out, 0, 0.4) > win (out, 1, 0.4) + 40.0 && win (out, 1, 0.7) > win (out, 0, 0.7) + 40.0,
                   "PING-PONG: the first repeat on the left, the second on the right");
            s.stereo = HauntBlock::dual;
            auto d = run (s, burst ((int) sr, 0.1));
            check (win (d, 1, 0.1 + 0.3 * HauntBlock::kDualRatio) > win (d, 1, 0.4) + 40.0 && win (d, 0, 0.4) > win (d, 0, 0.325) + 40.0,
                   "DUAL: the right side repeats at 3/4 of the time");
        }
        {
            // the whole plug-in: HAUNT repeats a note that comes after a silence (the block sleeps while nothing plays)
            for (const bool amp : { false, true })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::dlOn, 1.0f);
                setParam (p, ParamIDs::dlMix, 40.0f);
                setParam (p, ParamIDs::dlFeedback, 55.0f);
                setParam (p, ParamIDs::dlTime, 300.0f);
                if (amp)
                {
                    setParam (p, ParamIDs::ampOn, 1.0f);
                    setParam (p, ParamIDs::cabOn, 1.0f);
                }
                auto in = burst ((int) (sr * 3), 1.5);
                auto out = render (p, in, sr, 256);
                const double note = win (out, 0, 1.502), repeat = win (out, 0, 1.802);
                check (repeat > note - 20.0, juce::String::formatted ("HAUNT in the plug-in%s: a note after 1.5 s of silence comes back (%.1f dB under it)",
                                                                       amp ? " behind AMP + CAB" : "", note - repeat));
            }
        }
        {
            // SYNC: 1/8 dotted at the host tempo (120 BPM without a host = 375 ms)
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::dlOn, 1.0f);
            setParam (p, ParamIDs::dlSync, 1.0f);
            setParam (p, ParamIDs::dlDiv, 9.0f);
            render (p, makeGuitar (sr, 4800), sr, 256);
            check (std::abs (p.getMeters().delayMs.load() - 375.0f) < 0.5f, juce::String::formatted ("SYNC 1/8D at 120 BPM: %.1f ms", p.getMeters().delayMs.load()));
        }
        for (int mode = 0; mode < HauntBlock::numModes; ++mode)
        {
            // FEEDBACK 120 %, loud: it runs away into self-oscillation and stays bounded
            auto s = base; s.mode = mode; s.feedback = 1.2f; s.mod = 0.5f; s.drive = 0.5f; s.diffuse = 0.5f; s.stereo = mode % 3;
            auto in = makeGuitar (sr, (int) sr * 6);
            in.applyGain (3.0f);
            for (int i = (int) sr; i < in.getNumSamples(); ++i)
                in.setSample (0, i, 0.0f), in.setSample (1, i, 0.0f);
            auto out = run (s, in);
            const float late = out.getRMSLevel (0, (int) sr * 5, (int) sr);
            check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) < 2.5f && late > 1.0e-3f,
                   juce::String::formatted ("%s at FEEDBACK 120%%: bounded (peak %.2f), still going after 4 s (RMS %.3f)",
                                            ParamChoices::hauntModes[mode].toRawUTF8(), out.getMagnitude (0, out.getNumSamples()), late));
        }
        {
            // the modes colour the repeats: TAPE and ANALOG darker than DIGITAL after a few passes
            auto bright = [&] (int mode)
            {
                auto s = base; s.mode = mode; s.feedback = 0.7f; s.highCutHz = 20000.0f;
                juce::AudioBuffer<float> in (2, (int) sr * 2);
                in.clear();
                juce::Random rng (3);
                for (int i = 4800; i < 4800 + 480; ++i)
                {
                    const float v = 0.3f * (rng.nextFloat() * 2.0f - 1.0f);
                    in.setSample (0, i, v); in.setSample (1, i, v);
                }
                auto out = run (s, in);
                const int at = 4800 + (int) (4 * 0.3 * sr);
                return toneDb (out, sr, 6000.0, at, 1024) - toneDb (out, sr, 800.0, at, 1024);
            };
            const double dig = bright (HauntBlock::digital), tape = bright (HauntBlock::tape), ana = bright (HauntBlock::analog);
            check (tape < dig - 6.0 && ana < dig - 6.0,
                   juce::String::formatted ("4th repeat, 6 kHz vs 800 Hz: DIGITAL %+.1f, TAPE %+.1f, ANALOG %+.1f dB", dig, tape, ana));
        }
        {
            // LO-FI is gone: its old value (3) plays as TAPE, loads as TAPE (presets, scenes, sessions), no factory preset keeps it
            auto s = base; s.mode = HauntBlock::tape; s.mod = 0.4f; s.drive = 0.3f;
            auto t = run (s, burst ((int) sr, 0.1));
            s.mode = 3;
            auto old = run (s, burst ((int) sr, 0.1));
            float diff = 0.0f;
            for (int i = 0; i < t.getNumSamples(); ++i)
                diff = juce::jmax (diff, std::abs (t.getSample (0, i) - old.getSample (0, i)));
            check (diff == 0.0f, "an old LO-FI setting plays as TAPE");
            PresetManager::ValueMap v { { ParamIDs::dlMode, 3.0f } };
            PresetManager::migrateLegacyValues (v);
            check (juce::roundToInt (v[ParamIDs::dlMode]) == HauntBlock::tape, "an old preset / scene / session on LO-FI opens on TAPE");
            SwarmnessAudioProcessor p;
            bool none = true;
            for (const auto& name : p.getPresetManager().getAllPresetNames())
            {
                p.getPresetManager().loadPreset (name);
                none = none && juce::roundToInt (p.getAPVTS().getRawParameterValue (ParamIDs::dlMode)->load()) != 3;
            }
            check (none, "no factory preset uses the old LO-FI");
        }
        {
            // REVERSE: a decaying hit comes back rising, and stops
            auto s = base; s.mode = HauntBlock::reverse; s.feedback = 0.0f; s.timeMs = 400.0f;
            juce::AudioBuffer<float> in (2, (int) sr * 2);
            in.clear();
            juce::Random rng (5);
            for (int i = 0; i < (int) (0.3 * sr); ++i)
            {
                const float v = 0.5f * (rng.nextFloat() * 2.0f - 1.0f) * std::exp (-(float) i / (float) (0.05 * sr));
                in.setSample (0, (int) (0.2 * sr) + i, v); in.setSample (1, (int) (0.2 * sr) + i, v);
            }
            auto out = run (s, in);
            const auto env = envelopeDb (out, 0, sr);
            const int peak = (int) (std::max_element (env.begin(), env.end()) - env.begin());
            const double before = env[(size_t) std::max (0, peak - 12)], after = env[(size_t) std::min ((int) env.size() - 1, peak + 3)];
            check (allFinite (out) && before < env[(size_t) peak] - 6.0 && after < env[(size_t) peak] - 6.0,
                   juce::String::formatted ("REVERSE: rises %.1f dB in the 60 ms before its peak, falls %.1f dB within 15 ms after",
                                            env[(size_t) peak] - before, env[(size_t) peak] - after));
        }
        {
            // HOLD: the loop keeps what it has and takes nothing new
            auto s = base; s.feedback = 0.4f; s.timeMs = 250.0f;
            auto in = makeGuitar (sr, (int) sr * 6);
            auto out = run (s, in, [&] (HauntBlock&, HauntBlock::Settings& st, int i) { st.hold = i >= (int) (1.0 * sr); });
            auto rms = [&] (double at) { return juce::Decibels::gainToDecibels (out.getRMSLevel (0, (int) (at * sr), (int) (0.5 * sr)) + 1.0e-9f); };
            const double a = rms (2.0), b = rms (5.0);
            check (std::abs (a - b) < 2.0 && a > -40.0, juce::String::formatted ("HOLD: %.1f dB after 1 s, %.1f dB after 4 s (no decay, no growth)", a, b));
        }
        {
            // a new TIME while a note sounds: DIGITAL crossfades, TAPE glides - no clicks either way
            for (int mode : { (int) HauntBlock::digital, (int) HauntBlock::tape })
            {
                auto s = base; s.mode = mode; s.feedback = 0.5f; s.mix = 0.5f;
                auto in = makeSine (sr, (int) sr * 3, 220.0, 0.25f);
                auto out = run (s, in, [&] (HauntBlock&, HauntBlock::Settings& st, int i) { if (i >= (int) (1.5 * sr)) st.timeMs = 520.0f; });
                float maxStep = 0.0f;
                for (int i = 1; i < out.getNumSamples(); ++i)
                    maxStep = juce::jmax (maxStep, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
                check (maxStep < 0.08f, juce::String::formatted ("%s: TIME 300 -> 520 ms mid-note, max step %.3f (a 220 Hz sine moves up to ~0.05)",
                                                                 ParamChoices::hauntModes[mode].toRawUTF8(), maxStep));
            }
        }
        {
            // DUCK
            auto wet = [&] (float duck)
            {
                auto s = base; s.duck = duck;
                auto out = run (s, makeGuitar (sr, (int) sr * 2));
                return out.getRMSLevel (0, (int) sr / 2, (int) sr);
            };
            const double dip = 20.0 * std::log10 (wet (1.0f) / wet (0.0f));
            check (dip < -8.0, juce::String::formatted ("DUCK 100%%: repeats %.1f dB while playing", dip));
        }
        {
            // switched off: the repeats ring out, then the block is exactly dry again
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::dlOn, 1.0f);
            setParam (p, ParamIDs::dlTime, 200.0f);
            setParam (p, ParamIDs::dlFeedback, 20.0f);
            setParam (p, ParamIDs::dlMix, 50.0f);
            auto input = makeGuitar (sr, (int) sr * 3);
            for (int i = (int) sr; i < input.getNumSamples(); ++i)
                input.setSample (0, i, 0.0f), input.setSample (1, i, 0.0f);
            p.prepareToPlay (sr, 256);
            juce::AudioBuffer<float> out (input);
            juce::MidiBuffer midi;
            for (int start = 0; start < out.getNumSamples(); start += 256)
            {
                if (start == 47872)
                    setParam (p, ParamIDs::dlOn, 0.0f);
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, juce::jmin (256, out.getNumSamples() - start));
                p.processBlock (view, midi);
            }
            const float tail = out.getRMSLevel (0, (int) sr + 4000, 9600);
            check (tail > 1.0e-3f, juce::String::formatted ("switched off: the repeats ring out (RMS %.4f after the input stops)", tail));
            auto more = makeGuitar (sr, (int) sr);
            auto dry = more;
            for (int start = 0; start < more.getNumSamples(); start += 256)
            {
                juce::AudioBuffer<float> view (more.getArrayOfWritePointers(), 2, start, juce::jmin (256, more.getNumSamples() - start));
                p.processBlock (view, midi);
            }
            const double db = nullDb (more, dry, p.getLatencySamples(), 4096, more.getNumSamples());
            check (db < -120.0, juce::String::formatted ("after the repeats: exactly dry again (null %.1f dB)", db));
        }
    }

    void testReverb()
    {
        std::printf ("\nCRYPT reverb\n");
        const double sr = 48000.0;
        for (int type : { 0, 2, 3 })
            for (float decay : { 1.0f, 4.0f })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::revOn, 1.0f);
                setParam (p, ParamIDs::revMix, 100.0f);
                setParam (p, ParamIDs::revType, (float) type);
                setParam (p, ParamIDs::revDecay, decay);
                setParam (p, ParamIDs::revTone, 80.0f);
                auto out = reverbImpulse (p, sr, decay * 1.6 + 0.5);
                const double rt = measureRt60 (out, 4800, sr);
                check (rt > decay * 0.65 && rt < decay * 1.35 && allFinite (out),
                       juce::String::formatted ("%s, DECAY %.1f s: measured RT60 %.2f s", ParamChoices::reverbTypes[type].toRawUTF8(), decay, rt));
            }

        {
            // FREEZE: the tail is held (no growth, no decay) while frozen, decays again once released
            ReverbStage r;
            r.prepare (sr, 256);
            ReverbStage::Settings s;
            s.on = true; s.mix = 1.0f; s.type = ReverbStage::hall; s.decay = 1.0f; s.lowCutHz = 20.0f;
            r.setParams (s);
            juce::AudioBuffer<float> buf (2, (int) (sr * 9.0));
            buf.clear();
            buf.setSample (0, 4800, 0.5f);
            buf.setSample (1, 4800, 0.5f);
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                if (i == 256 * (int) (0.3 * sr / 256.0)) { s.freeze = true;  r.setParams (s); }
                if (i == 256 * (int) (6.0 * sr / 256.0)) { s.freeze = false; r.setParams (s); }
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                r.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
            auto level = [&] (double at) { return juce::Decibels::gainToDecibels (buf.getRMSLevel (0, (int) (at * sr), (int) (0.5 * sr)) + 1.0e-9f); };
            const double a = level (1.0), b = level (3.0), c = level (5.5), d = level (8.0);
            check (allFinite (buf) && std::abs (b - a) < 2.0 && std::abs (c - a) < 3.0 && d < c - 20.0,
                   juce::String::formatted ("FREEZE: tail %.1f dB at 1 s, %.1f at 3 s, %.1f at 5.5 s; released: %.1f dB at 8 s", a, b, c, d));
        }
        {
            // quality of the HALL tail: wide (decorrelated L / R), dense, highs die faster than lows with a dark TONE
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revDecay, 3.0f);
            setParam (p, ParamIDs::revTone, 20.0f);
            setParam (p, ParamIDs::revLowCut, 20.0f);
            auto out = reverbImpulse (p, sr, 3.0);
            const int from = 4800 + (int) (0.15 * sr), len = (int) (0.5 * sr);
            double lr = 0.0, ll = 0.0, rr = 0.0;
            for (int i = from; i < from + len; ++i)
            {
                const double l = out.getSample (0, i), r = out.getSample (1, i);
                lr += l * r; ll += l * l; rr += r * r;
            }
            const double corr = lr / std::sqrt (ll * rr + 1.0e-30);
            check (std::abs (corr) < 0.3, juce::String::formatted ("HALL tail: left / right correlation %.2f (wide)", corr));

            // echo density: in 50..100 ms after the hit, most 1 ms windows already carry energy
            int filled = 0;
            const float tailRms = out.getRMSLevel (0, 4800 + 2400, 2400);
            for (int w = 0; w < 50; ++w)
                if (out.getRMSLevel (0, 4800 + 2400 + w * 48, 48) > 0.2f * tailRms)
                    ++filled;
            check (filled > 40, juce::String::formatted ("HALL: dense after 50 ms (%d of 50 ms windows filled)", filled));

            // two-band decay: 4 kHz loses more between 0.2 s and 1.0 s than 250 Hz does
            auto band = [&] (double hz, double t) { return toneDb (out, sr, hz, 4800 + (int) (t * sr), 8192); };
            const double lowDrop = band (250.0, 0.2) - band (250.0, 1.0), highDrop = band (4000.0, 0.2) - band (4000.0, 1.0);
            check (highDrop > lowDrop + 6.0, juce::String::formatted ("dark TONE: 4 kHz decays faster (%.1f dB) than 250 Hz (%.1f dB)", highDrop, lowDrop));
        }
        {
            // level: noise in, 100% wet at a medium hall
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            auto input = makeGuitar (sr, (int) sr * 3);
            auto out = render (p, input, sr, 256);
            const double ratio = 10.0 * std::log10 (std::pow (out.getRMSLevel (0, (int) sr, (int) sr * 2), 2.0) / std::pow (input.getRMSLevel (0, (int) sr, (int) sr * 2), 2.0));
            check (ratio > -9.0 && ratio < 3.0, juce::String::formatted ("wet level vs dry (HALL 2.5 s): %+.1f dB", ratio));
        }
        {
            // extreme settings: 20 s ABYSS, full MOD, loud input
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revType, 3.0f);
            setParam (p, ParamIDs::revDecay, 20.0f);
            setParam (p, ParamIDs::revMod, 100.0f);
            setParam (p, ParamIDs::revTone, 100.0f);
            setParam (p, ParamIDs::revSize, 100.0f);
            auto input = makeGuitar (sr, (int) sr * 8);
            input.applyGain (3.0f);
            auto out = render (p, input, sr, 512);
            const float lateRms = out.getRMSLevel (0, (int) sr * 6, (int) sr * 2);
            check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) <= 2.0f && lateRms < 1.0f,
                   juce::String::formatted ("ABYSS 20 s, MOD 100%%: bounded (late RMS %.2f)", lateRms));
        }
        {
            // switching off: the tail rings out (spill-over), then the block goes idle and is exactly dry again
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revDecay, 0.5f);
            setParam (p, ParamIDs::revMix, 50.0f);
            auto input = makeGuitar (sr, (int) sr * 4);
            for (int i = (int) sr; i < input.getNumSamples(); ++i)
                input.setSample (0, i, 0.0f), input.setSample (1, i, 0.0f);
            p.prepareToPlay (sr, 256);
            juce::AudioBuffer<float> out (input);
            juce::MidiBuffer midi;
            for (int start = 0; start < out.getNumSamples(); start += 256)
            {
                if (start == 47872)
                    setParam (p, ParamIDs::revOn, 0.0f);
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, 256);
                p.processBlock (view, midi);
            }
            const float tail = out.getRMSLevel (0, (int) sr + 2000, 4000);
            check (tail > 1.0e-3f, juce::String::formatted ("switched off: tail rings out (RMS %.4f after the input stops)", tail));

            auto more = makeGuitar (sr, (int) sr);
            auto dry = more;
            juce::AudioBuffer<float> out2 (more);
            for (int start = 0; start < out2.getNumSamples(); start += 256)
            {
                juce::AudioBuffer<float> view (out2.getArrayOfWritePointers(), 2, start, juce::jmin (256, out2.getNumSamples() - start));
                p.processBlock (view, midi);
            }
            const double db = nullDb (out2, dry, p.getLatencySamples(), 4096, out2.getNumSamples());
            check (db < -120.0, juce::String::formatted ("after the tail: exactly dry again (null %.1f dB)", db));
        }
        {
            // DUCK: the wet dips while playing
            auto wetWhilePlaying = [&] (float duck)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::revOn, 1.0f);
                setParam (p, ParamIDs::revMix, 100.0f);
                setParam (p, ParamIDs::revDuck, duck);
                auto out = render (p, makeGuitar (sr, (int) sr * 2), sr, 256);
                return out.getRMSLevel (0, (int) sr / 2, (int) sr);
            };
            const float plain = wetWhilePlaying (0.0f), ducked = wetWhilePlaying (100.0f);
            const double dip = 20.0 * std::log10 (ducked / plain);
            check (dip < -6.0, juce::String::formatted ("DUCK 100%%: wet %.1f dB while playing", dip));
        }
        {
            // IR mode
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revType, 4.0f);
            auto silent = reverbImpulse (p, sr, 0.5);
            check (silent.getMagnitude (0, silent.getNumSamples()) < 1.0e-6f, "IR mode without an IR: silent wet");

            // write a 0.6 s decaying-noise IR
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (2, (int) (sr * 0.6));
                juce::Random rng (7);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < ir.getNumSamples(); ++i)
                        ir.setSample (ch, i, (rng.nextFloat() * 2.0f - 1.0f) * std::exp (-(float) i / (float) (sr * 0.08)));
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = irFile.createOutputStream();
                auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
                writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            const auto error = p.loadReverbIR (irFile);
            check (error.isEmpty() && p.getReverbIRDescription().contains ("0.6 s"), "IR loads: " + p.getReverbIRDescription() + error);

            // the convolution prepares the IR on a background thread: feed blocks until it answers
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            float response = 0.0f;
            for (int attempt = 0; attempt < 200 && response < 1.0e-3f; ++attempt)
            {
                juce::AudioBuffer<float> b (2, 256);
                b.clear();
                if (attempt % 20 == 0)
                    b.setSample (0, 0, 0.5f), b.setSample (1, 0, 0.5f);
                p.processBlock (b, midi);
                response = juce::jmax (response, b.getMagnitude (0, 256));
                juce::Thread::sleep (5);
            }
            check (response > 1.0e-3f, juce::String::formatted ("IR mode convolves (peak %.3f)", response));
            {
                juce::MidiBuffer m;
                auto input = makeGuitar (sr, (int) sr * 2);
                juce::AudioBuffer<float> out (input);
                for (int start = 0; start < out.getNumSamples(); start += 256)
                {
                    juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, start, juce::jmin (256, out.getNumSamples() - start));
                    p.processBlock (view, m);
                }
                const double ratio = 20.0 * std::log10 (out.getRMSLevel (0, (int) sr / 2, (int) sr) / input.getRMSLevel (0, (int) sr / 2, (int) sr));
                check (ratio > -9.0 && ratio < 3.0, juce::String::formatted ("IR wet level vs dry: %+.1f dB", ratio));
            }

            juce::MemoryBlock mb;
            p.getStateInformation (mb);
            SwarmnessAudioProcessor q;
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (q.getReverbIRFile() == irFile, "IR path saved with the session");
            p.clearReverbIR();
            check (p.getReverbIRDescription().isEmpty(), "IR cleared");
            irFile.deleteFile();
        }
    }

    /** Every factory preset to a WAV, each on a new plug-in that has settled on it (part k of n: every n-th preset). */
    void renderPresets (const juce::File& dir, int k, int n)
    {
        dir.createDirectory();
        const double sr = 48000.0;
        auto input = makeGuitar (sr, (int) sr * 4);
        const auto names = SwarmnessAudioProcessor().getPresetManager().getFactoryPresetNames();
        juce::AudioBuffer<float> silence (2, 512);
        silence.clear();
        for (int i = k - 1; i < names.size(); i += n)
        {
            const auto& name = names[i];
            SwarmnessAudioProcessor p;
            p.getPresetManager().loadPreset (name);
            setParam (p, ParamIDs::flowSync, 0.0f);
            render (p, silence, sr, 256);   // (the settings reach the blocks; the next prepare starts on them)
            auto out = renderWithFootswitch (p, input, sr, 256, ParamIDs::oct1, true);
            auto file = dir.getChildFile (juce::File::createLegalFileName (name) + ".wav");
            file.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            if (stream != nullptr)
                if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr)
                                                                                            .withNumChannels (2)
                                                                                            .withBitsPerSample (24)))
                    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
            std::printf ("  rendered %s\n", file.getFullPathName().toRawUTF8());
        }
    }
    //==============================================================================
    // Golden renders: the sound of the key presets, pinned. A change to an amp, a cabinet or a preset that moves
    // the level, the spectrum, the crest or the way quiet notes sit under loud ones fails here - on purpose or not.
    // After an intended change: SwarmnessTests --golden-update (rewrites Tests/golden/presets.json; commit it).
    const char* const goldenPresets[10] { "Wide Clean", "On the Edge", "Hard Rock Stack", "Pit Riff", "Two Amp Wall",
                                          "Modern Rhythm", "Piston", "Endless Sustain", "Jumbo Wall", "Procession" };
    const double goldenBands[18] { 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 6300 };

    juce::File goldenFile() { return juce::File (__FILE__).getSiblingFile ("golden").getChildFile ("presets.json"); }

    /** Plucks at falling levels (0, -10, -20, -30 dB): how close the quiet ones stay to the loud one. */
    juce::AudioBuffer<float> makeLegato (double sr)
    {
        juce::AudioBuffer<float> b (2, (int) (sr * 2.4));
        b.clear();
        const float levels[4] { 0.3f, 0.095f, 0.03f, 0.0095f };
        const float notes[4] { 196.0f, 220.0f, 247.0f, 220.0f };
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < (int) (0.6 * sr); ++i)
            {
                const double t = i / sr, env = std::exp (-t * 3.0);
                double v = 0.0;
                for (int h = 1; h <= 8; ++h)
                    v += std::sin (juce::MathConstants<double>::twoPi * notes[k] * h * t) / (double) h;
                const float x = (float) (levels[k] * env * v);
                const int at = (int) (k * 0.6 * sr) + i;
                b.setSample (0, at, x);
                b.setSample (1, at, x);
            }
        return b;
    }

    juce::var measureGolden (const juce::String& preset)
    {
        const double sr = 48000.0;
        auto* o = new juce::DynamicObject();
        {
            SwarmnessAudioProcessor p;
            p.getPresetManager().loadPreset (preset);
            auto out = render (p, makeGuitar (sr, (int) sr * 4), sr, 256);
            const int from = (int) (0.5 * sr), n = out.getNumSamples() - from;
            const float rms = out.getRMSLevel (0, from, n), peak = out.getMagnitude (0, from, n);
            o->setProperty ("rms", juce::Decibels::gainToDecibels (rms, -200.0f));
            o->setProperty ("crest", juce::Decibels::gainToDecibels (peak / juce::jmax (1.0e-9f, rms)));
            // long-term spectrum, 1/3-octave bands, relative to the 1 kHz band
            constexpr int order = 13, size = 1 << order;
            juce::dsp::FFT fft (order);
            juce::dsp::WindowingFunction<float> win (size, juce::dsp::WindowingFunction<float>::hann, false);
            std::vector<double> power ((size_t) size / 2, 0.0);
            std::vector<float> buf ((size_t) size * 2);
            for (int s0 = from; s0 + size <= out.getNumSamples(); s0 += size / 2)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                for (int i = 0; i < size; ++i) buf[(size_t) i] = out.getSample (0, s0 + i);
                win.multiplyWithWindowingTable (buf.data(), size);
                fft.performFrequencyOnlyForwardTransform (buf.data());
                for (int k = 0; k < size / 2; ++k) power[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
            }
            auto band = [&] (double fc)
            {
                double e = 0.0;
                for (int k = 1; k < size / 2; ++k)
                {
                    const double f = k * sr / size;
                    if (f >= fc / std::pow (2.0, 1.0 / 6.0) && f < fc * std::pow (2.0, 1.0 / 6.0)) e += power[(size_t) k];
                }
                return 10.0 * std::log10 (e + 1.0e-30);
            };
            const double ref = band (1000.0);
            juce::Array<juce::var> bands;
            for (double fc : goldenBands) bands.add (band (fc) - ref);
            o->setProperty ("bands", bands);
        }
        {
            SwarmnessAudioProcessor p;
            p.getPresetManager().loadPreset (preset);
            const auto in = makeLegato (sr);
            auto out = render (p, in, sr, 256);
            const int lat = p.getLatencySamples();
            auto level = [&] (const juce::AudioBuffer<float>& b, int k, int shift)
            {
                return juce::Decibels::gainToDecibels (b.getRMSLevel (0, (int) ((k * 0.6 + 0.01) * sr) + shift, (int) (0.15 * sr)), -200.0f);
            };
            // how many dB of each quiet note's drop the preset takes back (0 = none, like the DI)
            double held = 0.0;
            for (int k = 1; k < 4; ++k)
                held += (level (out, k, lat) - level (out, 0, lat)) - (level (in, k, 0) - level (in, 0, 0));
            o->setProperty ("legato", held / 3.0);
        }
        return juce::var (o);
    }

    void updateGolden()
    {
        auto* root = new juce::DynamicObject();
        for (auto* name : goldenPresets)
        {
            root->setProperty (name, measureGolden (name));
            std::printf ("  measured %s\n", name);
        }
        goldenFile().getParentDirectory().createDirectory();
        goldenFile().replaceWithText (juce::JSON::toString (juce::var (root)));
        std::printf ("wrote %s\n", goldenFile().getFullPathName().toRawUTF8());
    }

    juce::File namExample (const char* name);

    /** toneDb of one channel. */
    double toneDbCh (const juce::AudioBuffer<float>& b, int ch, double sr, double hz, int from, int len)
    {
        juce::AudioBuffer<float> one (1, b.getNumSamples());
        one.copyFrom (0, 0, b, ch, 0, b.getNumSamples());
        return toneDb (one, sr, hz, from, len);
    }

    void testModEngine()
    {
        std::printf ("\nSWARM modulation engine: six modes, the LFO, mode changes\n");
        constexpr double sr = 48000.0;
        static const char* names[] { "CHORUS", "FLANGER", "PHASER", "VIBE", "VIBRATO", "ROTARY" };
        auto run = [&] (ModEngine& e, juce::AudioBuffer<float>& buf, const std::function<void (int)>& perBlock = {})
        {
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                if (perBlock) perBlock (i);
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                e.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
        };
        auto render = [&] (ModEngine::Settings s, juce::AudioBuffer<float> in)
        {
            ModEngine e;
            e.setParams (s);
            e.prepare (sr, 256);
            run (e, in);
            return in;
        };
        auto rmsDb = [] (const juce::AudioBuffer<float>& b, int from, int to)
        {
            double acc = 0.0;
            for (int c = 0; c < 2; ++c)
                for (int i = from; i < to; ++i)
                    acc += (double) b.getSample (c, i) * b.getSample (c, i);
            return 10.0 * std::log10 (acc / (2.0 * (to - from)) + 1.0e-20);
        };

        // CHORUS through the engine is the chorus as it always was, sample for sample
        {
            ModEngine::Settings s;
            s.rateHz = 0.8f; s.depth = 0.7f; s.mix = 0.5f; s.deep = true; s.ring = 0.2f;
            auto viaEngine = render (s, makeGuitar (sr, 96000));
            SwarmChorus c;
            c.setParams (0.8f, 0.7f, 0.5f, true, 0.2f);
            c.prepare (sr);
            auto direct = makeGuitar (sr, 96000);
            for (int i = 0; i < 96000; i += 256)
            {
                float* ptr[2] { direct.getWritePointer (0, i), direct.getWritePointer (1, i) };
                c.process (ptr, 2, 256);
            }
            const double diff = nullDb (viaEngine, direct, 0, 0, 96000);
            check (diff < -200.0, juce::String::formatted ("CHORUS at the engine's defaults = the chorus as it was (%.1f dB)", diff));
        }

        const auto guitar = makeGuitar (sr, 192000);
        const double dryDb = rmsDb (guitar, 48000, 192000);
        for (int m = 0; m < ModEngine::numModes; ++m)
        {
            ModEngine::Settings s;
            s.mode = m; s.rateHz = 0.7f; s.depth = 0.6f;

            // MIX 0: untouched
            s.mix = 0.0f;
            const auto off = render (s, guitar);
            const double offDiff = nullDb (off, guitar, 0, 0, 192000);

            // MIX 50: about the dry's level
            s.mix = 0.5f;
            const double level = rmsDb (render (s, guitar), 48000, 192000) - dryDb;

            // the worst case: full depth, feedback both ways, RANDOM, RING
            bool bounded = true;
            float peak = 0.0f;
            for (float fb : { -1.0f, 1.0f })
            {
                s.mix = 1.0f; s.depth = 1.0f; s.feedback = fb; s.wave = modwave::random; s.ring = 0.6f; s.deep = (fb > 0.0f); s.rateHz = 6.0f;
                const auto hot = render (s, guitar);
                bounded = bounded && allFinite (hot);
                peak = juce::jmax (peak, hot.getMagnitude (0, 192000));
            }
            check (offDiff < -200.0 && std::abs (level) < (m == ModEngine::chorus ? 4.0 : 2.5) && bounded && peak < 2.5f,
                   juce::String::formatted ("%s: MIX 0 untouched (%.0f dB), MIX 50 %+.1f dB against the dry, flat out bounded (peak %.2f)",
                                            names[m], offDiff, level, peak));
        }

        // FLANGER / PHASER / VIBE sweep their notches: a band of noise rises and falls with the LFO
        for (int m : { (int) ModEngine::flanger, (int) ModEngine::phaser, (int) ModEngine::vibe })
        {
            juce::AudioBuffer<float> noise (2, 96000);
            juce::Random rng (7);
            for (int i = 0; i < 96000; ++i)
            {
                const float v = 0.2f * (rng.nextFloat() - 0.5f);
                noise.setSample (0, i, v);
                noise.setSample (1, i, v);
            }
            ModEngine::Settings s;
            s.mode = m; s.rateHz = 1.0f; s.depth = 0.8f; s.mix = 0.5f; s.feedback = 0.3f;
            const auto out = render (s, noise);
            // a 1 kHz band, in 20 ms windows over the second second
            double lo = 1.0e9, hi = -1.0e9;
            for (int w = 48000; w + 960 <= 96000; w += 960)
            {
                const double d = toneDb (out, sr, 1000.0, w, 960) - toneDb (noise, sr, 1000.0, w, 960);
                lo = juce::jmin (lo, d);
                hi = juce::jmax (hi, d);
            }
            check (hi - lo > (m == ModEngine::vibe ? 4.0 : 8.0),
                   juce::String::formatted ("%s sweeps: the 1 kHz band moves %.1f dB over a cycle", names[m], hi - lo));
        }

        // VIBRATO: the pitch wobbles around the note
        {
            ModEngine::Settings s;
            s.mode = ModEngine::vibrato; s.rateHz = 5.0f; s.depth = 0.8f; s.mix = 1.0f;
            const auto out = render (s, makeSine (sr, 96000, 440.0));
            double minHz = 1.0e9, maxHz = 0.0, sum = 0.0;
            int n = 0, last = -1;
            for (int i = 48001; i < 96000; ++i)
                if (out.getSample (0, i - 1) < 0.0f && out.getSample (0, i) >= 0.0f)
                {
                    if (last > 0)
                    {
                        const double hz = sr / (i - last);
                        minHz = juce::jmin (minHz, hz); maxHz = juce::jmax (maxHz, hz); sum += hz; ++n;
                    }
                    last = i;
                }
            const double mean = sum / juce::jmax (1, n);
            check (std::abs (mean - 440.0) < 2.0 && maxHz / minHz > 1.02,
                   juce::String::formatted ("VIBRATO: %.1f Hz on average, swinging %.1f .. %.1f Hz", mean, minHz, maxHz));
        }

        // ROTARY: FAST spins the horn up with its weight, the mics hear it swing
        {
            ModEngine e;
            ModEngine::Settings s;
            s.mode = ModEngine::rotary; s.mix = 1.0f; s.depth = 0.8f;
            e.setParams (s);
            e.prepare (sr, 256);
            auto buf = makeSine (sr, 48000 * 4, 2000.0);
            const float slow = e.getHornHz();
            float afterHalf = 0.0f;
            s.deep = true;
            run (e, buf, [&] (int i) { e.setParams (s); if (i == 24064) afterHalf = e.getHornHz(); });
            const float fast = e.getHornHz();
            // the left mic's level swings with the horn
            double lo = 1.0e9, hi = -1.0e9;
            for (int w = 48000 * 3; w + 480 <= 48000 * 4; w += 480)
            {
                const double d = toneDb (buf, sr, 2000.0, w, 480);
                lo = juce::jmin (lo, d); hi = juce::jmax (hi, d);
            }
            check (slow < 1.0f && afterHalf > 1.5f && afterHalf < 6.0f && fast > 6.4f && hi - lo > 2.0,
                   juce::String::formatted ("ROTARY: the horn %.2f Hz -> %.2f Hz half a second after FAST -> %.2f Hz; the level swings %.1f dB",
                                            slow, afterHalf, fast, hi - lo));
        }

        // WIDTH 0: both sides move together (a mono input stays mono)
        {
            ModEngine::Settings s;
            s.mode = ModEngine::flanger; s.mix = 0.5f; s.depth = 0.7f; s.width = 0.0f;
            auto in = makeGuitar (sr, 48000);
            in.copyFrom (1, 0, in, 0, 0, 48000);
            const auto out = render (s, in);
            double d = 0.0;
            for (int i = 0; i < 48000; ++i) d = juce::jmax (d, (double) std::abs (out.getSample (0, i) - out.getSample (1, i)));
            check (d < 1.0e-6, juce::String::formatted ("WIDTH 0: left and right identical (%.2g apart)", d));
        }

        // a change of mode cross-fades: no step bigger than the note's own
        {
            ModEngine e;
            ModEngine::Settings s;
            s.mix = 0.5f; s.depth = 0.5f;
            e.setParams (s);
            e.prepare (sr, 256);
            auto buf = makeSine (sr, 48000 * 3, 220.0, 0.3f);
            run (e, buf, [&] (int i)
            {
                s.mode = i < 48000 ? 0 : (i / 12000) % ModEngine::numModes;
                e.setParams (s);
            });
            float steady = 0.0f, worst = 0.0f;
            for (int i = 1; i < buf.getNumSamples(); ++i)
            {
                const float st = std::abs (buf.getSample (0, i) - buf.getSample (0, i - 1));
                if (i > 24000 && i < 48000) steady = juce::jmax (steady, st);
                if (i >= 48000) worst = juce::jmax (worst, st);
            }
            check (allFinite (buf) && worst < steady * 2.0f, juce::String::formatted ("Mode changes every 250 ms: largest step %.4f (the note: %.4f)", worst, steady));
        }

        // SYNC: with the transport running the LFO follows the bar
        {
            ModEngine e;
            ModEngine::Settings s;
            s.mode = ModEngine::phaser; s.mix = 0.5f;
            s.syncBeats = 1.0; s.rateHz = 2.0f;   // a quarter at 120 BPM
            e.setParams (s);
            e.prepare (sr, 256);
            auto buf = makeGuitar (sr, 48000);
            double ppq = 3.3;   // the song starts somewhere in the bar
            run (e, buf, [&] (int) { s.ppq = ppq; e.setParams (s); ppq += 256.0 / sr * 2.0; });
            // after the last block the transport stands at ppq (the LFO ran one block past its last lock)
            double err = std::abs (e.getPhase() - std::fmod (ppq, 1.0));
            err = juce::jmin (err, 1.0 - err);
            check (err < 0.01, juce::String::formatted ("SYNC: the LFO sits %.3f of a cycle from the beat", err));
        }
    }

    void testWingsEngine()
    {
        std::printf ("\nWINGS rhythm engine: PAN, FILTER, STUTTER actions, HOLD\n");
        constexpr double sr = 48000.0;
        // 4 steps per cycle at 2 cycles a second: a step is 6000 samples
        constexpr int stepLen = 6000;
        auto make = [&] (int mode, std::array<int, 16> acts, std::initializer_list<float> levels, int slice = 1500)
        {
            auto g = std::make_unique<FlowGate>();
            g->prepare (sr);
            swarm::StepPattern pat;
            pat.numSteps = 4;
            int k = 0;
            for (float l : levels) pat.level[(size_t) k++] = l;
            g->setPattern (pat);
            g->setRateHz (2.0f);
            g->setParams (1.0f, true);
            g->setMode (mode);
            g->setActions (acts);
            g->setSliceSamples (slice);
            g->setEngaged (true);
            return g;
        };
        auto run = [&] (FlowGate& g, juce::AudioBuffer<float>& buf, const std::function<void (int)>& perBlock = {})
        {
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                if (perBlock) perBlock (i);
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                g.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
        };
        // a signal where every sample is different: a slow chirp
        auto chirp = [&] (int n)
        {
            juce::AudioBuffer<float> b (2, n);
            double ph = 0.0;
            for (int i = 0; i < n; ++i)
            {
                ph += juce::MathConstants<double>::twoPi * (200.0 + 600.0 * i / n) / sr;
                b.setSample (0, i, 0.3f * (float) std::sin (ph));
                b.setSample (1, i, 0.3f * (float) std::sin (ph));
            }
            return b;
        };
        const int n = stepLen * 8;
        const auto in = chirp (n);
        auto errDb = [&] (const juce::AudioBuffer<float>& out, const std::function<double (int)>& expectedPos, int from, int to)
        {
            double e = 0.0, r = 0.0;
            for (int i = from; i < to; ++i)
            {
                const double pos = expectedPos (i);
                if (pos < 0.0)
                    continue;   // (a loop's seam: a cross-fade)
                const int i0 = (int) std::floor (pos);
                const double fr = pos - i0;
                const double want = (1.0 - fr) * in.getSample (0, i0) + fr * in.getSample (0, juce::jmin (n - 1, i0 + 1));
                e += juce::square (out.getSample (0, i) - want);
                r += want * want;
            }
            return 10.0 * std::log10 (e / (r + 1.0e-20) + 1.0e-20);
        };

        // STUTTER with every step on PLAY at full level: untouched
        {
            auto g = make (FlowGate::stutter, {}, { 1, 1, 1, 1 });
            auto out = in;
            run (*g, out);
            const double d = nullDb (out, in, 0, stepLen * 4, n);   // (after the pattern's levels have glided in from the default one)
            check (d < -90.0, juce::String::formatted ("STUTTER, all steps PLAY: untouched (%.0f dB; the step levels glide to 1 like the tremolo's)", d));
        }
        // the actions: step 2 of every cycle (from 6000) does the action; 2.5 ms of fade skipped at its start
        const int s0 = stepLen * 5, fadeSkip = 150;   // the second cycle's step 2
        {
            std::array<int, 16> a {};
            a[1] = FlowGate::actRepeat;
            auto g = make (FlowGate::stutter, a, { 1, 1, 1, 1 }, 1500);
            auto out = in;
            run (*g, out);
            const double e = errDb (out, [&] (int i) { const int x = (i - s0) % 1500; return x < fadeSkip ? -1.0 : (double) (s0 + x); }, s0 + 1500, s0 + stepLen);
            check (e < -40.0, juce::String::formatted ("REPEAT: the step's first slice (1500 samples) loops through the step (%.1f dB off)", e));
        }
        {
            std::array<int, 16> a {};
            a[1] = FlowGate::actReverse;
            auto g = make (FlowGate::stutter, a, { 1, 1, 1, 1 });
            auto out = in;
            run (*g, out);
            const double e = errDb (out, [&] (int i) { return (double) (s0 - 1 - (i - s0)); }, s0 + fadeSkip, s0 + stepLen);
            check (e < -40.0, juce::String::formatted ("REVERSE: the step before, backwards (%.1f dB off)", e));
        }
        {
            std::array<int, 16> a {};
            a[1] = FlowGate::actHalf;
            auto g = make (FlowGate::stutter, a, { 1, 1, 1, 1 });
            auto out = in;
            run (*g, out);
            const double e = errDb (out, [&] (int i) { return s0 + 0.5 * (i - s0); }, s0 + fadeSkip, s0 + stepLen);
            check (e < -30.0, juce::String::formatted ("HALF: half speed from the step's start, an octave down (%.1f dB off)", e));
        }
        {
            std::array<int, 16> a {};
            a[1] = FlowGate::actStop;
            auto g = make (FlowGate::stutter, a, { 1, 1, 1, 1 });
            auto out = in;
            run (*g, out);
            const double e = errDb (out, [&] (int i) { const double t = i - s0; return s0 + t - t * t / (2.0 * stepLen); }, s0 + fadeSkip, s0 + stepLen / 2);
            const float tail = out.getMagnitude (0, s0 + stepLen - 300, 250);
            check (e < -30.0 && tail < 0.02f, juce::String::formatted ("STOP: a tape stop over the step (%.1f dB off), silent at its end (%.3f)", e, tail));
        }
        // no clicks where the sources change (a steady sine through REPEAT / REVERSE / HALF / STOP)
        {
            std::array<int, 16> a {};
            a[0] = FlowGate::actRepeat; a[1] = FlowGate::actReverse; a[2] = FlowGate::actHalf; a[3] = FlowGate::actStop;
            auto g = make (FlowGate::stutter, a, { 1, 1, 1, 1 }, 1000);
            auto sine = makeSine (sr, n, 110.0, 0.3f);
            const float natural = (float) (0.3 * juce::MathConstants<double>::twoPi * 110.0 / sr);
            run (*g, sine);
            float worst = 0.0f;
            for (int i = 1; i < n; ++i)
                worst = juce::jmax (worst, std::abs (sine.getSample (0, i) - sine.getSample (0, i - 1)));
            check (allFinite (sine) && worst < natural * 2.5f, juce::String::formatted ("Source changes: largest step %.4f (the sine's own: %.4f)", worst, natural));
        }
        // HOLD with WINGS off: the last slice loops at once; let go and the live sound is back
        {
            auto g = make (FlowGate::tremolo, {}, { 1, 0, 1, 0 }, 2000);
            g->setParams (0.0f, true);
            g->setEngaged (false);
            auto out = in;
            const int press = 24064, release = 36096;
            for (int i = 0; i < n; i += 256)
            {
                g->setHold (i >= press && i < release);
                float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                if (g->isIdle())
                    g->listen (ptr, 2, juce::jmin (256, n - i));
                else
                    g->process (ptr, 2, juce::jmin (256, n - i));
            }
            const double e = errDb (out, [&] (int i) { const int x = (i - press) % 2000; return i >= press + 2000 && x < fadeSkip ? -1.0 : (double) (press - 2000 + x); },
                                    press + fadeSkip, release);
            const double back = nullDb (out, in, 0, release + 600, n);
            check (e < -40.0 && back < -200.0, juce::String::formatted ("HOLD (WINGS off): the last 2000 samples loop (%.1f dB off); released: live again (%.0f dB)", e, back));
        }
        // PAN: a step at 0 is hard left, at 1 hard right
        {
            auto g = make (FlowGate::pan, {}, { 0, 1, 0, 1 });
            auto sine = makeSine (sr, n, 440.0, 0.3f);
            run (*g, sine);
            const double l = toneDbCh (sine, 0, sr, 440.0, s0 - stepLen + 500, 4000), r = toneDbCh (sine, 1, sr, 440.0, s0 - stepLen + 500, 4000);
            const double l2 = toneDbCh (sine, 0, sr, 440.0, s0 + 500, 4000), r2 = toneDbCh (sine, 1, sr, 440.0, s0 + 500, 4000);
            check (l - r > 40.0 && r2 - l2 > 40.0, juce::String::formatted ("PAN: step 1 left (R %.0f dB under), step 2 right (L %.0f dB under)", l - r, r2 - l2));
        }
        // FILTER: a closed step darkens a 2 kHz tone, an open one leaves it
        {
            auto g = make (FlowGate::filter, {}, { 1, 0, 1, 0 });
            auto sine = makeSine (sr, n, 2000.0, 0.3f);
            const auto dry = sine;
            run (*g, sine);
            const double open = toneDb (sine, sr, 2000.0, s0 - stepLen + 1000, 4000) - toneDb (dry, sr, 2000.0, s0 - stepLen + 1000, 4000);
            const double shut = toneDb (sine, sr, 2000.0, s0 + 1000, 4000) - toneDb (dry, sr, 2000.0, s0 + 1000, 4000);
            check (std::abs (open) < 1.0 && shut < -30.0, juce::String::formatted ("FILTER: open step %+.1f dB, closed step %+.1f dB", open, shut));
        }
    }

    void testRigParams()
    {
        std::printf ("\nDUAL RIG: parameters\n");
        SwarmnessAudioProcessor p;
        auto& s = p.getAPVTS();
        bool all = true, same = true;
        for (int rig = 0; rig < 2; ++rig)
        {
            const auto& a = ParamIDs::ampIdsFor (rig);
            for (auto* id : { a.channel, a.gain, a.bass, a.mid, a.treble, a.presence, a.depth, a.master, a.gate, a.level,
                              a.namInput, a.namBass, a.namMid, a.namTreble, a.namPresence, a.namDepth, a.namOutput, a.namLite })
                all = all && s.getParameter (id) != nullptr;
            const auto& c = ParamIDs::cabIdsFor (rig);
            for (auto* id : { c.type, c.mic, c.dist, c.lowCut, c.highCut, c.level, c.irLevel, c.irMix, c.irInvB })
                all = all && s.getParameter (id) != nullptr;
        }
        for (auto [a, b] : { std::pair { ParamIDs::ampGain, ParamIDs::ampBGain }, { ParamIDs::ampMaster, ParamIDs::ampBMaster },
                             { ParamIDs::cabType, ParamIDs::cabBType }, { ParamIDs::cabMic, ParamIDs::cabBMic } })
            same = same && s.getParameter (a)->getDefaultValue() == s.getParameter (b)->getDefaultValue();
        const bool removed = s.getParameter ("ampStereo") == nullptr && s.getParameter ("cabStereo") == nullptr
                          && s.getParameter ("cabMic2") == nullptr && s.getParameter ("ampRChannel") == nullptr;
        auto* bc = s.getParameter (ParamIDs::ampBChannel);
        const float bChannel = bc->convertFrom0to1 (bc->getDefaultValue());
        check (all && same && removed && juce::roundToInt (bChannel) == 1,
               "DUAL RIG: both rigs have every parameter, B's defaults are A's (channel CRUNCH), the stop-gap STEREO ones are gone");
    }

    void testDualRig()
    {
        std::printf ("\nDUAL RIG: two rigs and the mixer\n");
        const double sr = 48000.0;
        const auto guitar = makeGuitar (sr, (int) (sr * 3.0));
        auto rig = [&] (std::function<void (SwarmnessAudioProcessor&)> set, int channels = 2)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            for (auto [id, v] : { std::pair { ParamIDs::ampOn, 1.0f }, { ParamIDs::cabOn, 1.0f }, { ParamIDs::ampChannel, 0.0f },
                                  { ParamIDs::ampBChannel, 2.0f }, { ParamIDs::cabType, 2.0f }, { ParamIDs::cabBType, 3.0f } })
                setParam (p, id, v);
            set (p);
            if (channels == 1)
            {
                juce::AudioProcessor::BusesLayout layout;
                layout.inputBuses.add (juce::AudioChannelSet::mono());
                layout.outputBuses.add (juce::AudioChannelSet::mono());
                p.setBusesLayout (layout);
            }
            juce::AudioBuffer<float> in (channels, guitar.getNumSamples());
            for (int c = 0; c < channels; ++c)
                in.copyFrom (c, 0, guitar, 0, 0, guitar.getNumSamples());
            return render (p, in, sr, 256);
        };
        // single rigs: A alone = DUAL off; B alone = DUAL off with B's settings in A's parameters
        const auto aOnly = rig ([] (SwarmnessAudioProcessor&) {});
        const auto bOnly = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::ampChannel, 2.0f); setParam (p, ParamIDs::cabType, 3.0f); });
        const auto hard = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::rigDual, 1.0f); setParam (p, ParamIDs::rigAPan, -100.0f);
                                                                 setParam (p, ParamIDs::rigBPan, 100.0f); });
        const int from = (int) sr, to = guitar.getNumSamples();
        const double lA = nullDbCh (hard, 0, aOnly, 0, from, to), rB = nullDbCh (hard, 1, bOnly, 0, from, to);
        check (lA < -60.0 && rB < -60.0, juce::String::formatted ("DUAL, PAN A -100 / B +100: left = rig A (%.0f dB), right = rig B (%.0f dB)", lA, rB));

        // both centred, B at -6 dB: each side (A + 0.5 B) / sqrt 2
        const auto centre = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::rigDual, 1.0f); setParam (p, ParamIDs::rigAPan, 0.0f);
                                                                   setParam (p, ParamIDs::rigBPan, 0.0f); setParam (p, ParamIDs::rigBLevel, -6.0f); });
        double err = 0.0, ref = 0.0;
        const double gB = juce::Decibels::decibelsToGain (-6.0);
        for (int i = from; i < to; ++i)
        {
            const double want = (aOnly.getSample (0, i) + gB * bOnly.getSample (0, i)) * std::sqrt (0.5);
            err += juce::square (centre.getSample (0, i) - want);
            ref += want * want;
        }
        const double centreDb = 10.0 * std::log10 (err / ref + 1.0e-20);
        check (centreDb < -60.0, juce::String::formatted ("DUAL, both centred, B at -6 dB: each side = (A + 0.5 B) / sqrt 2 (%.0f dB)", centreDb));

        // no CAB after the AMP: the mixer runs at AMP's output
        const auto noCab = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::cabOn, 0.0f); setParam (p, ParamIDs::rigDual, 1.0f);
                                                                  setParam (p, ParamIDs::rigAPan, 0.0f); setParam (p, ParamIDs::rigBPan, 0.0f); });
        const double sides = nullDbCh (noCab, 0, noCab, 1, from, to);
        check (sides < -100.0 && allFinite (noCab), juce::String::formatted ("DUAL with CAB off: mixed at AMP's output, both sides alike when centred (%.0f dB)", sides));

        // a mono output: DUAL does nothing
        const auto monoOff = rig ([] (SwarmnessAudioProcessor&) {}, 1);
        const auto mono = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::rigDual, 1.0f); }, 1);
        const double monoDiff = nullDbCh (mono, 0, monoOff, 0, 0, to);
        check (monoDiff < -200.0, juce::String::formatted ("DUAL on a mono output: the same as DUAL off (%.0f dB)", monoDiff));

        // DUAL switched on mid-note: no step bigger than the note's own
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::ampOn, 1.0f);
            setParam (p, ParamIDs::cabOn, 1.0f);
            auto note = makeSine (sr, (int) sr, 110.0, 0.3f);
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            float steady = 0.0f, worst = 0.0f, last = 0.0f;
            for (int i = 0; i + 256 <= note.getNumSamples(); i += 256)
            {
                if (i == 24064)
                    setParam (p, ParamIDs::rigDual, 1.0f);
                juce::AudioBuffer<float> view (note.getArrayOfWritePointers(), 2, i, 256);
                p.processBlock (view, midi);
                for (int k = 0; k < 256; ++k)
                {
                    const float v = note.getSample (1, i + k), st = std::abs (v - last);
                    last = v;
                    if (i + k > 12000 && i + k < 22000) steady = juce::jmax (steady, st);
                    if (i + k >= 24064 && i + k < 30000) worst = juce::jmax (worst, st);
                }
            }
            check (worst < steady * 1.5f + 1.0e-4f, juce::String::formatted ("DUAL switched on mid-note: largest step %.4f (the note: %.4f)", worst, steady));
        }

        // switching DUAL off mid-note, and CAB off / on while DUAL plays: no step bigger than the playing's own
        {
            auto steps = [&] (const std::function<void (SwarmnessAudioProcessor&, int)>& at, float& steady, float& worst, int from, int to)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::ampOn, 1.0f);
                setParam (p, ParamIDs::cabOn, 1.0f);
                setParam (p, ParamIDs::ampChannel, 1.0f);
                auto buf = makeGuitar (sr, (int) (sr * 2.0));
                buf.copyFrom (1, 0, buf, 0, 0, buf.getNumSamples());
                p.prepareToPlay (sr, 256);
                juce::MidiBuffer midi;
                for (int i = 0; i + 256 <= buf.getNumSamples(); i += 256)
                {
                    at (p, i);
                    juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, i, 256);
                    p.processBlock (view, midi);
                }
                // the playing's own steps before the switch and after it has settled (without a cabinet the raw amp
                // is far steppier - that is the sound changing, not a click)
                steady = 0.0f; worst = 0.0f;
                for (int c = 0; c < 2; ++c)
                    for (int i = 1; i < buf.getNumSamples(); ++i)
                    {
                        const float st = std::abs (buf.getSample (c, i) - buf.getSample (c, i - 1));
                        if ((i > 12000 && i < from) || (i >= to && i < to + 12000)) steady = juce::jmax (steady, st);
                        if (i >= from && i < to) worst = juce::jmax (worst, st);
                    }
            };
            float steadyOff = 0.0f, worstOff = 0.0f, steadyCab = 0.0f, worstCab = 0.0f;
            steps ([] (SwarmnessAudioProcessor& p, int i) { if (i == 0) setParam (p, ParamIDs::rigDual, 1.0f); if (i == 48128) setParam (p, ParamIDs::rigDual, 0.0f); },
                   steadyOff, worstOff, 48128, 52000);
            float steadyOn = 0.0f, worstOn = 0.0f;
            steps ([] (SwarmnessAudioProcessor& p, int i) { if (i == 0) setParam (p, ParamIDs::rigDual, 1.0f); if (i == 48128) setParam (p, ParamIDs::cabOn, 0.0f); },
                   steadyCab, worstCab, 48128, 52000);
            steps ([] (SwarmnessAudioProcessor& p, int i) { if (i == 0) { setParam (p, ParamIDs::rigDual, 1.0f); setParam (p, ParamIDs::cabOn, 0.0f); }
                                                            if (i == 48128) setParam (p, ParamIDs::cabOn, 1.0f); },
                   steadyOn, worstOn, 48128, 52000);
            if (worstOn / juce::jmax (1.0e-6f, steadyOn) > worstCab / juce::jmax (1.0e-6f, steadyCab))
            {
                worstCab = worstOn;
                steadyCab = steadyOn;
            }
            check (worstOff < steadyOff * 1.5f + 1.0e-4f && worstCab < steadyCab * 1.5f + 1.0e-4f,
                   juce::String::formatted ("DUAL off mid-note: largest step %.4f (the playing: %.4f); CAB off / on under DUAL: %.4f (%.4f)",
                                            worstOff, steadyOff, worstCab, steadyCab));
        }

        // AMP bypassed: DUAL (and DOUBLE) change nothing
        {
            const auto off = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::ampOn, 0.0f); });
            const auto dual = rig ([&] (SwarmnessAudioProcessor& p) { setParam (p, ParamIDs::ampOn, 0.0f); setParam (p, ParamIDs::rigDual, 1.0f);
                                                                      setParam (p, ParamIDs::rigBDouble, 1.0f); });
            const double d = juce::jmax (nullDbCh (dual, 0, off, 0, from, to), nullDbCh (dual, 1, off, 1, from, to));
            check (d < -100.0, juce::String::formatted ("AMP off: DUAL changes nothing (%.0f dB)", d));
        }

        // an IR loaded into rig B while DUAL is off: when DUAL comes on, B is faded in only once its IR plays
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::ampOn, 1.0f);
            setParam (p, ParamIDs::cabOn, 1.0f);
            setParam (p, ParamIDs::cabBType, (float) CabBlock::ir);
            const auto irFile = writeTestIr (0);
            p.prepareToPlay (sr, 256);
            p.loadCabIR (irFile, 2);
            auto buf = makeGuitar (sr, (int) sr);
            juce::MidiBuffer midi;
            bool early = false;
            for (int i = 0; i + 256 <= buf.getNumSamples(); i += 256)
            {
                if (i == 12032) setParam (p, ParamIDs::rigDual, 1.0f);
                juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, i, 256);
                p.processBlock (view, midi);
                early = early || (p.getDualMixForTesting() > 0.0f && ! p.isRigBCabReadyForTesting());
            }
            check (! early, "DUAL on with an IR in rig B: B fades in only once its IR is playing (never its model first)");
            irFile.deleteFile();
        }

        // the cabinet model's key: MIC 100 on one type is not MIC 0 on the next
        check (SwarmnessAudioProcessor::cabModelKeyFor (0, 100, 5) != SwarmnessAudioProcessor::cabModelKeyFor (1, 0, 5)
                   && SwarmnessAudioProcessor::cabModelTypeFromKey (SwarmnessAudioProcessor::cabModelKeyFor (2, 100, 100)) == 2,
               "the modelled cabinet is rebuilt for every type / MIC / DISTANCE (no key collides)");

        {
            // rig B's capture and IR are B's: loaded, saved with the session, back in B after a reload
            SwarmnessAudioProcessor p;
            resetToInit (p);
            const auto namFile = namExample ("A2.nam");
            const bool haveNam = namFile.existsAsFile();
            if (haveNam)
                p.loadNamModel (namFile, SwarmnessAudioProcessor::namAmpB);
            const auto irFile = writeTestIr (0);
            p.loadCabIR (irFile, 2);
            juce::MemoryBlock state;
            p.getStateInformation (state);
            SwarmnessAudioProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            const bool bNam = ! haveNam || (q.getNamModelDescription (SwarmnessAudioProcessor::namAmpB).isNotEmpty()
                                            && q.getNamModelDescription (SwarmnessAudioProcessor::namAmpA).isEmpty());
            const bool bIr = q.getCabIRFile (2) == irFile && q.getCabIRFile (0) == juce::File();
            check (bNam && bIr, juce::String ("DUAL: rig B's capture and IR come back into rig B after the session is reopened")
                                    + (haveNam ? "" : " (no example capture: IR only)"));

            // copy A -> B: B's knobs equal A's, A's IR is loaded into B
            setParam (p, ParamIDs::ampGain, 8.0f);
            setParam (p, ParamIDs::cabMic, 70.0f);
            p.loadCabIR (irFile, 0);
            p.copyRig (0, 1);
            auto raw = [&p] (const char* id) { return p.getAPVTS().getRawParameterValue (id)->load(); };
            const bool equal = raw (ParamIDs::ampIdsFor (0).gain) == raw (ParamIDs::ampIdsFor (1).gain)
                            && raw (ParamIDs::cabIdsFor (0).mic) == raw (ParamIDs::cabIdsFor (1).mic);
            check (equal && p.getCabIRFile (2) == irFile, "copy A -> B: B's knobs equal A's, A's IR loaded into B");
            irFile.deleteFile();
        }
    }

    template <typename T>
    T* findChildOfType (juce::Component& c)
    {
        if (auto* t = dynamic_cast<T*> (&c))
            return t;
        for (auto* ch : c.getChildren())
            if (auto* t = findChildOfType<T> (*ch))
                return t;
        return nullptr;
    }

    void testAutoPanel()
    {
        std::printf ("\nAUTO's panel\n");
        const double sr = 48000.0;
        SwarmnessAudioProcessor p;
        resetToInit (p);
        p.prepareToPlay (sr, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<AutoPanel> (*editor);
        if (panel == nullptr) { check (false, "AUTO has a panel"); return; }
        panel->open();
        auto mouse = [panel] (juce::Point<float> at)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     panel, panel, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false);
        };
        auto step = [&p] (int k) { return (int) p.getAPVTS().getRawParameterValue (ParamIDs::atStep[k])->load(); };
        panel->mouseDown (mouse (panel->cellArea (2, 1).getCentre()));
        for (int k = 2; k < 5; ++k)
            panel->mouseDrag (mouse (panel->cellArea (0, k).getCentre()));   // (the stroke stays in its row)
        panel->mouseUp (mouse ({}));
        check (step (0) == 1 && step (1) == 4 && step (2) == 5 && step (3) == 4 && step (4) == 5 && step (5) == 0, "a stroke over VENOM's row presses it on four steps");
        p.getUndo().undo();
        check (step (1) == 0 && step (2) == 1 && step (4) == 1, "...and is one undo step");
        panel->applySteps ({ 2, 0, 1 });
        check (step (0) == 2 && step (2) == 1 && step (4) == 0 && (int) p.getAPVTS().getRawParameterValue (ParamIDs::atSteps)->load() == 3, "a ready-made pattern sets steps and length");
        p.getUndo().undo();
        check (step (0) == 1 && (int) p.getAPVTS().getRawParameterValue (ParamIDs::atSteps)->load() == 8, "...one undo step too");
    }

    void testFuzzVoicing()
    {
        std::printf ("\nSMOKE picture: the voicing follows VOICE / SCOOP / TONE\n");
        // where the voicing's energy sits (log-frequency centroid, 80 Hz .. 4 kHz): MID has two equal humps (thump + mids),
        // so the single highest point would not say it
        auto centreHz = [] (int voice)
        {
            double sum = 0.0, weighted = 0.0;
            for (float hz = 80.0f; hz < 4000.0f; hz *= 1.02f)
            {
                const double pw = std::pow (10.0, FuzzStage::voicingDb (voice, 0.5f, 0.0f, hz) / 10.0);
                sum += pw;
                weighted += pw * std::log (hz);
            }
            return (float) std::exp (weighted / sum);
        };
        const float d = centreHz (0), m = centreHz (1), u = centreHz (2);
        check (d < m && m < u, juce::String::formatted ("VOICE moves the voicing up: DOWN %.0f < MID %.0f < UP %.0f Hz", d, m, u));
        const float flat = FuzzStage::voicingDb (1, 0.5f, 0.0f, 700.0f), scooped = FuzzStage::voicingDb (1, 0.5f, 1.0f, 700.0f);
        check (scooped < flat - 10.0f, juce::String::formatted ("SCOOP digs the mids (%.1f -> %.1f dB)", flat, scooped));
        const float dark = FuzzStage::voicingDb (1, 0.0f, 0.0f, 5000.0f), bright = FuzzStage::voicingDb (1, 1.0f, 0.0f, 5000.0f);
        check (bright > dark + 6.0f, juce::String::formatted ("TONE opens the top (%.1f -> %.1f dB at 5 kHz)", dark, bright));
        check (FuzzStage::transferCurve (1.0f, 1.0f) > FuzzStage::transferCurve (0.1f, 1.0f), "the clipping curve rises");
    }

    void testAmpPlates()
    {
        std::printf ("\nAMP plates: each channel's amp panel drawn as a comic plate, its knob lettering readable on it\n");
        // the WCAG contrast of the knob lettering against the plate as drawn (its average colour)
        auto lum = [] (juce::Colour c)
        {
            auto ch = [] (float v) { return v <= 0.03928f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126f * ch (c.getFloatRed()) + 0.7152f * ch (c.getFloatGreen()) + 0.0722f * ch (c.getFloatBlue());
        };
        for (int style = 0; style <= AmpFaceplate::nam; ++style)
        {
            juce::Image img (juce::Image::ARGB, 640, 200, true);
            {
                juce::Graphics g (img);
                g.fillAll (Ink::coal);
                AmpFaceplate::drawPlate (g, { 0.0f, 0.0f, 640.0f, 200.0f }, style, true);
            }
            double r = 0, gg = 0, b = 0;
            int n = 0;
            for (int y = 30; y < 170; y += 2)
                for (int x = 30; x < 610; x += 2, ++n)
                {
                    const auto c = img.getPixelAt (x, y);
                    r += c.getFloatRed(); gg += c.getFloatGreen(); b += c.getFloatBlue();
                }
            const auto plate = juce::Colour::fromFloatRGBA ((float) (r / n), (float) (gg / n), (float) (b / n), 1.0f);
            const auto text = AmpFaceplate::labelColour (style);
            const float l1 = lum (plate), l2 = lum (text);
            const float contrast = (juce::jmax (l1, l2) + 0.05f) / (juce::jmin (l1, l2) + 0.05f);
            check (contrast >= 4.5f, juce::String::formatted ("%s plate: its knob lettering reads at %.1f : 1", AmpFaceplate::styleName (style), contrast));
        }
        check (AmpFaceplate::isLight (AmpFaceplate::chrome) && AmpFaceplate::isLight (AmpFaceplate::brit)
                   && ! AmpFaceplate::isLight (AmpFaceplate::steel) && ! AmpFaceplate::isLight (AmpFaceplate::nam),
               "VELVET's cream and BRIT's gold are light plates, STEEL and NAM dark ones");

        // the page: the knobs letter in ink on a light plate, in bone on a dark one; the plate is a cached picture
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* amp = findChildOfType<AmpCabSection> (*editor);
        if (amp == nullptr) { check (false, "the AMP page exists"); return; }
        bool ok = true;
        for (int ch = 0; ch < 3; ++ch)
        {
            setParam (p, ParamIDs::ampChannel, (float) ch);
            amp->tick();
            ok = ok && amp->getGainKnob().isOnLight() == AmpFaceplate::isLight (ch);
        }
        check (ok, "the AMP knobs letter in ink on VELVET and BRIT, in bone on STEEL");
        amp->setSize (amp->getWidth() > 0 ? amp->getWidth() : 1100, amp->getHeight() > 0 ? amp->getHeight() : 400);
        {
            juce::Image img (juce::Image::ARGB, amp->getWidth(), amp->getHeight(), true);
            juce::Graphics g (img);
            amp->paintEntireComponent (g, false);
        }
        check (Ink::cachedCountForTests ("ampPlate") > 0, "the plate is drawn once into a cached picture");
    }

    void testBackdrop()
    {
        std::printf ("\nBackdrop: the night wall is drawn once per size and scale\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        auto render = [&] (float scale)
        {
            editor->setSize (juce::roundToInt (MainPanel::baseWidth * scale), juce::roundToInt (MainPanel::baseHeight * scale));
            juce::Image img (juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true);
            juce::Graphics g (img);
            editor->paintEntireComponent (g, false);
            return img;
        };
        const auto a = render (1.0f);
        const auto keyA = panel != nullptr ? panel->backdropCacheKeyForTests() : juce::String();
        render (1.0f);
        const auto keyA2 = panel != nullptr ? panel->backdropCacheKeyForTests() : juce::String();
        render (1.5f);
        const auto keyB = panel != nullptr ? panel->backdropCacheKeyForTests() : juce::String();
        check (keyA.isNotEmpty() && keyA == keyA2 && keyA != keyB, "the cached wall is kept at one size and rebuilt at another (" + keyA + ", " + keyB + ")");
        auto average = [&a] (juce::Rectangle<int> r)
        {
            float red = 0.0f, green = 0.0f, blue = 0.0f;
            for (int y = r.getY(); y < r.getBottom(); ++y)
                for (int x = r.getX(); x < r.getRight(); ++x)
                {
                    const auto c = a.getPixelAt (x, y);
                    red += c.getFloatRed(); green += c.getFloatGreen(); blue += c.getFloatBlue();
                }
            const float n = (float) (r.getWidth() * r.getHeight());
            return std::array<float, 3> { red / n, green / n, blue / n };
        };
        const auto wall = average ({ 300, 142, 500, 8 });     // between the chain and the page
        const auto corner = average ({ 0, 440, 14, 40 });     // the left edge in the lower corner, above the knobs
        const auto bare = average ({ 0, 300, 10, 60 });       // the left edge at mid height: more glow, no comb
        check (wall[0] > wall[2] + 0.05f, juce::String::formatted ("the wall glows warm behind the page (r %.2f, b %.2f)", wall[0], wall[2]));
        check (corner[0] + corner[1] > bare[0] + bare[1] + 0.05f, juce::String::formatted ("the comb shows in the bottom-left corner (%.2f against %.2f)", corner[0] + corner[1], bare[0] + bare[1]));
    }

    void testInk()
    {
        std::printf ("\nInk: the skin's drawing helpers\n");
        {
            // a cached picture at a fractional origin stays sharp: it lands on whole pixels, not resampled between two
            juce::Image img (juce::Image::ARGB, 40, 10, true);
            {
                juce::Graphics g (img);   // (scoped: Direct2D draws when the context goes)
                Ink::cached (g, "inkSharpTest", { 10.5f, 0.0f, 20.0f, 10.0f }, [] (juce::Graphics& c) { c.setColour (juce::Colours::white); c.fillRect (12, 0, 1, 10); });
            }
            int sharp = 0, soft = 0;
            for (int x = 0; x < 40; ++x)
            {
                const auto a = img.getPixelAt (x, 5).getAlpha();
                sharp += a > 240 ? 1 : 0;
                soft += a > 15 && a <= 240 ? 1 : 0;
            }
            check (sharp == 1 && soft == 0, juce::String::formatted ("a cached picture at a fractional origin stays sharp (%d sharp, %d soft)", sharp, soft));
        }
        auto coverage = [] (float tone)
        {
            juce::Image img (juce::Image::ARGB, 100, 100, true);
            {
                juce::Graphics g (img);   // (scoped: Direct2D draws when the context goes)
                juce::Path all;
                all.addRectangle (0.0f, 0.0f, 100.0f, 100.0f);
                Ink::halftone (g, all, { 0.0f, 0.0f, 100.0f, 100.0f }, juce::Colours::white, 5.0f, [tone] (juce::Point<float>) { return tone; });
            }
            int lit = 0;
            for (int y = 0; y < 100; ++y)
                for (int x = 0; x < 100; ++x)
                    lit += img.getPixelAt (x, y).getAlpha() > 128 ? 1 : 0;
            return lit;
        };
        const int none = coverage (0.0f), half = coverage (0.5f), full = coverage (1.0f);
        check (none == 0 && half > 0 && full > half, juce::String::formatted ("halftone covers more as the tone rises (%d, %d, %d px)", none, half, full));
        check (full < 100 * 100, "even full tone leaves gaps between the dots");
        const auto& a = Ink::glowSprite (16);
        check (a.isValid() && &a == &Ink::glowSprite (16), "the glow sprite is made once per radius");
        check (a.getPixelAt (a.getWidth() / 2, a.getHeight() / 2).getAlpha() > a.getPixelAt (1, 1).getAlpha(), "the glow fades out from its centre");
    }

    void testFonts()
    {
        std::printf ("\nFonts: Swarmness Sting for headings, Barlow Condensed for labels\n");
        auto realFace = [] (const juce::Font& f, const juce::String& family)
        {
            return f.getTypefacePtr() != nullptr && f.getTypefacePtr()->getName().containsIgnoreCase (family);
        };
        check (realFace (Theme::heading (20.0f), "Swarmness Sting"), "headings use Swarmness Sting Heavy");
        check (realFace (Theme::label (14.0f), "Barlow"), "labels use Barlow Condensed");
        check (realFace (Theme::font (12.0f, false), "Barlow"), "the old font() call lands on Barlow too");
        check (Theme::headingText ("Dual wall") == "DUAL WALL", "heading text is upper case");
        check (Theme::headingText (juce::CharPointer_UTF8 ("A \xc2\xb7 B & C")) == "A - B + C", "characters the font lacks are replaced");
        bool allMapped = true;
        for (auto s : { "caf\xc3\xa9", "4x12 brit", "Rig A: 100%", "Hold [x]" })
            for (auto ch : Theme::headingText (juce::CharPointer_UTF8 (s)))
                allMapped = allMapped && Theme::headingCharset().containsChar (ch);
        check (allMapped, "any text maps into the heading font's characters");
    }

    void testEqGraph()
    {
        std::printf ("\nEQ graphs: boosts in honey, cuts in umber\n");
        SwarmnessAudioProcessor p;
        EqGraph graph (p.getAPVTS(), 12.0f);
        check (EqGraph::fillSplitForTests (4.0f) == 1 && EqGraph::fillSplitForTests (-3.0f) == -1 && EqGraph::fillSplitForTests (0.0f) == 0,
               "boosts fill honey, cuts umber, a flat curve nothing");
        graph.setSize (600, 150);
        graph.response = [] (double f) { return f < 500.0 ? 6.0f : -6.0f; };
        juce::Image img (juce::Image::ARGB, 600, 150, true);
        {
            juce::Graphics g (img);
            graph.paintEntireComponent (g, false);
        }
        const float y0 = graph.yForDb (0.0f);
        const auto boost = img.getPixelAt (juce::roundToInt (graph.xForFreq (100.0)), juce::roundToInt (y0 - 6.0f));
        const auto cut = img.getPixelAt (juce::roundToInt (graph.xForFreq (5000.0)), juce::roundToInt (y0 + 6.0f));
        check (boost.getRed() > 150 && boost.getGreen() > 80,
               juce::String::formatted ("the boost area is honey (%d, %d, %d)", boost.getRed(), boost.getGreen(), boost.getBlue()));
        check (cut.getRed() < 140 && cut.getRed() > cut.getBlue() + 10,
               juce::String::formatted ("the cut area is dark umber (%d, %d, %d)", cut.getRed(), cut.getGreen(), cut.getBlue()));
    }

    void testStepGrid()
    {
        std::printf ("\nStep grids: the steps fill the width\n");
        const juce::Rectangle<float> bars (10.0f, 0.0f, 320.0f, 100.0f);
        check (std::abs (StepGraph::slot (bars, 0, 1).getWidth() - 320.0f) < 1.0e-3f, "1 step: one slot as wide as the grid");
        check (std::abs (StepGraph::slot (bars, 15, 16).getRight() - 330.0f) < 1.0e-3f, "16 steps: the last slot ends at the right edge");
        check (StepGraph::stepAt (bars, 4, 10.0f) == 0 && StepGraph::stepAt (bars, 4, 329.0f) == 3 && StepGraph::stepAt (bars, 4, 900.0f) == 3
                   && StepGraph::stepAt (bars, 4, -50.0f) == 0,
               "clicks land on the step under them, clamped to the steps there are");
        const auto hard = StepGraph::modulation ({ 1.0f, 0.0f }, 0.0f, bars, 10);
        check (hard.size() == 21 && hard.front().y < hard[15].y, "the modulation line follows the steps (high, then low)");
        const auto soft = StepGraph::modulation ({ 1.0f, 0.0f }, 0.5f, bars, 10);
        check (soft[11].y < hard[11].y - 1.0f, "a soft edge eases into the next step");

        // the real grid: 2 steps, a click low in the right half sets step 2
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        StepGrid grid (p.getAPVTS(), StepGrid::wings());
        grid.setSize (400, 140);
        setParam (p, ParamIDs::wgSteps, 2.0f);
        setParam (p, ParamIDs::wgLevels[1], 100.0f);
        const auto b = grid.barsAreaForTests();
        const juce::Point<float> at (b.getRight() - 5.0f, b.getBottom() - 2.0f);
        juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &grid, &grid, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false);
        grid.mouseDown (e);
        grid.mouseUp (e);
        check (p.getAPVTS().getRawParameterValue (ParamIDs::wgLevels[1])->load() < 10.0f, "a click near the bottom of the right half sets step 2 low");
    }

    void testCarveBands()
    {
        std::printf ("\nCARVE: up to eight bells, added and removed, and listening to a band\n");
        using namespace ParamIDs;
        SwarmnessAudioProcessor p;
        resetToInit (p);
        auto v = [&p] (const char* id) { return p.getAPVTS().getRawParameterValue (id)->load(); };
        check (v (peqBell (0).on) > 0.5f && v (peqBell (2).on) > 0.5f && v (peqBell (3).on) < 0.5f && v (peqBell (7).on) < 0.5f,
               "bells 1-3 are there as before, 4-8 wait to be added");

        // a band added plays, a band removed does not (whatever its gain)
        setParam (p, peqOn, 1.0f);
        setParam (p, peqBell (5).freq, 1000.0f);
        setParam (p, peqBell (5).gain, 12.0f);
        setParam (p, peqBell (5).q, 2.0f);
        const double off = sineGainDb (p, 1000.0);
        setParam (p, peqBell (5).on, 1.0f);
        const double on = sineGainDb (p, 1000.0);
        check (std::abs (off) < 0.3 && std::abs (on - 12.0) < 0.6, juce::String::formatted ("bell 6 plays only when added (%+.2f / %+.2f dB)", off, on));
        setParam (p, peqBell (5).on, 0.0f);
        setParam (p, peqBell (0).freq, 1000.0f);
        setParam (p, peqBell (0).gain, -12.0f);
        setParam (p, peqBell (0).on, 0.0f);
        const double removed = sineGainDb (p, 1000.0);
        check (std::abs (removed) < 0.3, juce::String::formatted ("a removed bell does nothing (%+.2f dB)", removed));

        swarm::ParametricEq::Settings s;
        s.bellOn[6] = true; s.bellHz[6] = 2000.0f; s.bellDb[6] = 8.0f; s.bellQ[6] = 1.0f;
        check (std::abs (swarm::ParametricEq::responseDb (s, 48000.0, 2000.0) - 8.0f) < 0.3f, "the curve shows bell 7");
        s.bellOn[6] = false;
        check (std::abs (swarm::ParametricEq::responseDb (s, 48000.0, 2000.0)) < 0.05f, "the curve leaves out a removed bell");

        // a session from before 1.4 has bells 1-3, even opened where they had been removed
        {
            SwarmnessAudioProcessor old;
            resetToInit (old);
            juce::MemoryBlock mb;
            old.getStateInformation (mb);
            auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            if (xml != nullptr)
            {
                for (auto* e = xml->getFirstChildElement(); e != nullptr;)
                {
                    auto* next = e->getNextElement();
                    if (e->getStringAttribute ("id").startsWith ("peqB") && e->getStringAttribute ("id").endsWith ("On"))
                        xml->removeChildElement (e, true);
                    e = next;
                }
                xml->removeAttribute ("scenes");   // (scenes came later too)
                SwarmnessAudioProcessor now;
                resetToInit (now);
                setParam (now, peqBell (1).on, 0.0f);
                juce::MemoryBlock legacy;
                juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
                now.setStateInformation (legacy.getData(), (int) legacy.getSize());
                check (now.getAPVTS().getRawParameterValue (peqBell (1).on)->load() > 0.5f, "an older session brings bells 1-3 back");
            }
            else
                check (false, "the state is XML");
        }

        // a bell added somewhere new starts there (it does not sweep in from where it was last)
        {
            swarm::ParametricEq eq;
            eq.prepare (48000.0);
            swarm::ParametricEq::Settings st;
            eq.setParams (true, st);
            juce::AudioBuffer<float> buf (2, 256);
            auto run = [&] (int blocks) { for (int k = 0; k < blocks; ++k) { buf.clear(); eq.process (buf.getArrayOfWritePointers(), 2, 256); } };
            run (20);
            st.bellOn[4] = true; st.bellHz[4] = 6000.0f; st.bellDb[4] = 9.0f;   // bell 5 rested at 500 Hz
            eq.setParams (true, st);
            run (1);
            check (std::abs (eq.bellFreqNowForTests (4) - 6000.0f) < 1.0f,
                   juce::String::formatted ("an added bell starts at its frequency (%.0f Hz after 5 ms)", eq.bellFreqNowForTests (4)));
        }

        // LISTEN: only a narrow band around the frequency is heard
        resetToInit (p);
        setParam (p, peqOn, 1.0f);
        setParam (p, peqBell (1).gain, -18.0f);   // the EQ's own setting does not matter while listening
        p.setCarveListen (1000.0f, 2.0f);
        const double centre = sineGainDb (p, 1000.0), below = sineGainDb (p, 150.0), above = sineGainDb (p, 7000.0);
        check (std::abs (centre) < 1.5 && below < -18.0 && above < -18.0,
               juce::String::formatted ("LISTEN at 1 kHz: %+.1f dB there, %+.1f dB at 150 Hz, %+.1f dB at 7 kHz", centre, below, above));
        p.setCarveListen (0.0f, 0.0f);
        const double back = sineGainDb (p, 150.0);
        swarm::ParametricEq::Settings eqNow;
        eqNow.bellDb[1] = -18.0f;
        const float expected = swarm::ParametricEq::responseDb (eqNow, 48000.0, 150.0);
        check (std::abs (back - expected) < 0.3, juce::String::formatted ("LISTEN off: the EQ's own sound is back (%+.2f dB at 150 Hz, the curve says %+.2f)", back, expected));

        // the page: double-click on the curve adds a band there, the menu removes it, LISTEN while dragging
        resetToInit (p);
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* page = findChildOfType<EqPage> (*editor);
        if (page == nullptr) { check (false, "the CARVE page exists"); return; }
        page->setView (1);
        auto& graph = page->getCarveGraph();
        graph.setSize (900, 140);
        auto mouse = [&graph] (juce::Point<float> at, juce::ModifierKeys mods = {})
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &graph, &graph, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 2, false);
        };
        const juce::Point<float> empty (graph.xForFreqForTests (1500.0), graph.yForDbForTests (6.0f));
        graph.mouseDoubleClick (mouse (empty));
        check (v (peqBell (3).on) > 0.5f && std::abs (v (peqBell (3).freq) - 1500.0f) < 40.0f && std::abs (v (peqBell (3).gain) - 6.0f) < 0.6f,
               juce::String::formatted ("double-click on the curve adds bell 4 there (%.0f Hz, %+.1f dB)", v (peqBell (3).freq), v (peqBell (3).gain)));
        check (page->getSelectedBandForTests() == 4, "the new band is picked for the knobs");
        check (p.getUndo().undoLabel() == "ADD BAND 4", "adding a band is one undo step");
        page->removeBand (3);
        check (v (peqBell (3).on) < 0.5f && ! graph.isNodeShownForTests (5), "a removed band leaves the curve");
        for (int k = 3; k < 8; ++k)
            page->addBandAt (300.0 * (k + 1), 0.0f);
        check (v (peqBell (7).on) > 0.5f, "eight bells at most");
        const int before = (int) v (peqBell (7).on);
        page->addBandAt (9000.0, 0.0f);
        check ((int) v (peqBell (7).on) == before, "a ninth double-click adds nothing");

        // LISTEN: while a node is dragged, the processor plays its band (Alt does it without the button)
        setParam (p, peqBell (1).freq, 800.0f);
        setParam (p, peqBell (1).q, 3.0f);
        const auto node = graph.nodePositionForTests (3);   // LC, L, 1, [2]
        graph.mouseDown (mouse (node));
        check (p.getCarveListenHz() <= 0.0f, "no LISTEN by itself");
        graph.mouseUp (mouse (node));
        page->setListen (true);
        graph.mouseDown (mouse (node));
        check (std::abs (p.getCarveListenHz() - 800.0f) < 1.0f, juce::String::formatted ("LISTEN on: dragging bell 2 plays 800 Hz (%.0f)", p.getCarveListenHz()));
        graph.mouseUp (mouse (node));
        check (p.getCarveListenHz() <= 0.0f, "let go: the whole sound again");
        page->setListen (false);
        graph.mouseDown (mouse (node, juce::ModifierKeys::altModifier));
        check (p.getCarveListenHz() > 0.0f, "Alt + drag listens without the button");
        graph.mouseUp (mouse (node, juce::ModifierKeys::altModifier));

        // holding a bell still with the mouse (listening) is not a long press for the menu: only a finger's is
        const int menus = graph.menuRequestsForTests();
        page->setListen (true);
        const auto held = juce::Time::getCurrentTime() - juce::RelativeTime::seconds (1.5);
        graph.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), node, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                           &graph, &graph, held, node, held, 1, false));
        graph.mouseUp (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), node, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         &graph, &graph, juce::Time::getCurrentTime(), node, held, 1, false));
        check (graph.menuRequestsForTests() == menus, "a long hold with the mouse opens no menu");
        page->setListen (false);
        graph.mouseDown (mouse (node, juce::ModifierKeys::rightButtonModifier));
        check (graph.menuRequestsForTests() == menus + 1, "a right-click on a bell opens its menu");
    }

    void testAmpChannelKnobs()
    {
        std::printf ("\nAMP: each channel keeps its own knobs\n");
        using namespace ParamIDs;
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        for (int rig = 0; rig < 2; ++rig)
        {
            const auto& ids = ampIdsFor (rig);
            setParam (p, ids.channel, 0.0f);
            setParam (p, ampKnobsFor (rig, 0).gain, 2.0f);
            setParam (p, ampKnobsFor (rig, 1).gain, 5.5f);
            setParam (p, ampKnobsFor (rig, 2).gain, 9.0f);
            setParam (p, ampKnobsFor (rig, 2).mid, 1.0f);
            const float clean = p.ampSettingsForTests (rig).gain;
            setParam (p, ids.channel, 2.0f);
            const auto lead = p.ampSettingsForTests (rig);
            setParam (p, ids.channel, 1.0f);
            const float crunch = p.ampSettingsForTests (rig).gain;
            check (std::abs (clean - 0.2f) < 1.0e-4f && std::abs (crunch - 0.55f) < 1.0e-4f && std::abs (lead.gain - 0.9f) < 1.0e-4f
                       && std::abs (lead.mid - 0.1f) < 1.0e-4f,
                   juce::String ("rig ") + (rig == 0 ? "A" : "B") + ": the amp plays the picked channel's own knobs");
        }

        // older presets and sessions had one set for all channels: every channel gets it, so they sound as before
        PresetManager::ValueMap old { { ampChannel, 2.0f }, { ampGain, 7.0f }, { ampBass, 3.0f }, { ampBGain, 4.0f } };
        PresetManager::migrateLegacyValues (old);
        check (std::abs (old[ampKnobsFor (0, 1).gain] - 7.0f) < 1.0e-4f && std::abs (old[ampKnobsFor (0, 2).gain] - 7.0f) < 1.0e-4f
                   && std::abs (old[ampKnobsFor (0, 2).bass] - 3.0f) < 1.0e-4f && std::abs (old[ampKnobsFor (1, 2).gain] - 4.0f) < 1.0e-4f,
               "an older preset's knobs go to every channel");
        PresetManager::ValueMap fresh { { ampGain, 7.0f }, { ampKnobsFor (0, 2).gain, 3.0f } };
        PresetManager::migrateLegacyValues (fresh);
        check (std::abs (fresh[ampKnobsFor (0, 2).gain] - 3.0f) < 1.0e-4f, "a new preset keeps each channel's own value");

        // a factory preset sounds as it did: its knobs on whatever channel it picks
        p.getPresetManager().loadPreset ("Two Amp Wall");
        const int ch = juce::roundToInt (p.getAPVTS().getRawParameterValue (ampChannel)->load());
        if (ch < 3)
            check (std::abs (p.ampSettingsForTests (0).gain * 10.0f - p.getAPVTS().getRawParameterValue (ampGain)->load()) < 1.0e-3f,
                   "a factory preset plays its gain on its channel");

        // a channel switch: the new channel plays its own knobs from its first sample (no glide from the old one's)
        {
            AmpBlock a;
            a.prepare (48000.0, 256);
            AmpBlock::Settings st;
            st.on = true;
            st.channel = 0; st.gain = 0.3f; st.master = 0.7f;
            juce::AudioBuffer<float> buf (2, 256);
            auto run = [&] (int blocks) { for (int k = 0; k < blocks; ++k) { buf.clear(); a.process (buf.getArrayOfWritePointers(), 2, 256); } };
            a.setParams (st);
            run (40);
            st.channel = 2; st.gain = 0.8f; st.master = 0.4f;   // LEAD with its own knobs
            a.setParams (st);
            run (2);   // ~11 ms: past the 6 ms fade
            const auto k = a.knobsForTests();
            check (std::abs (k[0] - 0.8f) < 1.0e-4f && std::abs (k[6] - 0.4f) < 1.0e-4f,
                   juce::String::formatted ("a channel switch plays the new channel's knobs at once (gain %.3f, master %.3f)", k[0], k[6]));
        }

        // factory scenes that turn amp knobs turn them on the channel they play (written before the channels split)
        p.getPresetManager().loadPreset ("Hard Rock Stack");
        p.getPresetManager().selectScene (1);   // RIFF, VERSE, SOLO, JET
        check (std::abs (p.ampSettingsForTests (0).gain * 10.0f - 3.8f) < 1.0e-3f,
               juce::String::formatted ("Hard Rock Stack's VERSE scene lowers the crunch channel's GAIN to 3.8 (%.2f)", p.ampSettingsForTests (0).gain * 10.0f));
        p.getPresetManager().loadPreset ("Modern Rhythm");
        p.getPresetManager().selectScene (1);
        check (std::abs (p.ampSettingsForTests (0).mid * 10.0f - 6.0f) < 1.0e-3f,
               juce::String::formatted ("Modern Rhythm's LEAD scene sets the lead channel's MID to 6 (%.2f)", p.ampSettingsForTests (0).mid * 10.0f));
        p.getPresetManager().selectScene (3);
        check (juce::roundToInt (p.getAPVTS().getRawParameterValue (ampChannel)->load()) == 0
                   && std::abs (p.ampSettingsForTests (0).gain * 10.0f - 2.5f) < 1.0e-3f, "a scene that picks CLEAN sets CLEAN's knobs");
        p.getPresetManager().selectScene (0);

        // COPY A > B carries every channel's knobs
        setParam (p, ampKnobsFor (0, 2).treble, 8.5f);
        p.copyRig (0, 1);
        check (std::abs (p.getAPVTS().getRawParameterValue (ampKnobsFor (1, 2).treble)->load() - 8.5f) < 1.0e-3f, "COPY A > B copies every channel");

        // an AMP block saved before 1.4 (one set of knobs) pastes onto every channel
        p.getPresetManager().pasteBlock (Chain::amp, "swarmness-block:" + juce::String (Chain::names[Chain::amp]) + "\nampGain=7.25\n");
        check (std::abs (p.getAPVTS().getRawParameterValue (ampKnobsFor (0, 2).gain)->load() - 7.25f) < 1.0e-3f
                   && std::abs (p.getAPVTS().getRawParameterValue (ampKnobsFor (0, 1).gain)->load() - 7.25f) < 1.0e-3f,
               "an older AMP block pastes onto every channel");

        // the block's parameters (copy / paste, block presets) include every channel's knobs
        check (p.getPresetManager().parameterIdsOf (Chain::amp).contains (ampKnobsFor (1, 1).presence), "AMP's block settings hold every channel");

        // the page: the knobs show the picked channel and turn its own parameter
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* amp = findChildOfType<AmpCabSection> (*editor);
        if (amp == nullptr) { check (false, "the AMP page exists"); return; }
        setParam (p, ampChannel, 0.0f);
        setParam (p, ampGain, 2.0f);
        setParam (p, ampKnobsFor (0, 2).gain, 9.0f);
        amp->tick();
        const double onClean = amp->getGainKnob().getSlider().getValue();
        setParam (p, ampChannel, 2.0f);
        amp->tick();
        const double onLead = amp->getGainKnob().getSlider().getValue();
        amp->getGainKnob().getSlider().setValue (6.0, juce::sendNotificationSync);
        check (std::abs (onClean - 2.0) < 1.0e-3 && std::abs (onLead - 9.0) < 1.0e-3, "GAIN shows the picked channel's value");
        check (std::abs (p.getAPVTS().getRawParameterValue (ampKnobsFor (0, 2).gain)->load() - 6.0f) < 1.0e-2f
                   && std::abs (p.getAPVTS().getRawParameterValue (ampGain)->load() - 2.0f) < 1.0e-3f,
               "turning GAIN on LEAD changes LEAD only");

        // each card draws its tone stack at its own channel's knobs
        setParam (p, ampBass, 1.0f);
        setParam (p, ampKnobsFor (0, 2).bass, 9.0f);
        amp->tick();
        check (std::abs (amp->getChannelCards().toneOf (0)[0] - 0.1f) < 1.0e-3f && std::abs (amp->getChannelCards().toneOf (2)[0] - 0.9f) < 1.0e-3f,
               "each channel card draws its own tone stack");
    }

    void testUndoUi()
    {
        std::printf ("\nUndo / redo in the editor: two buttons in the header, Cmd/Ctrl+Z and Shift+Cmd/Ctrl+Z\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        auto* undoButton = panel != nullptr ? dynamic_cast<juce::Button*> (panel->findChildWithID ("undoButton")) : nullptr;
        auto* redoButton = panel != nullptr ? dynamic_cast<juce::Button*> (panel->findChildWithID ("redoButton")) : nullptr;
        check (undoButton != nullptr && redoButton != nullptr, "the header has UNDO and REDO");
        if (undoButton == nullptr || redoButton == nullptr)
            return;
        panel->tick();
        check (! undoButton->isEnabled() && ! redoButton->isEnabled(), "with nothing done both are off");
        auto* gain = p.getAPVTS().getParameter (ParamIDs::ampGain);
        const float g0 = gain->getValue();
        gain->beginChangeGesture();
        gain->setValueNotifyingHost (0.9f);
        gain->endChangeGesture();
        panel->tick();
        check (undoButton->isEnabled() && undoButton->getTooltip().containsIgnoreCase ("gain"), "after an edit UNDO is on and says what: " + undoButton->getTooltip());
        if (undoButton->onClick != nullptr)
            undoButton->onClick();
        panel->tick();
        check (std::abs (gain->getValue() - g0) < 1.0e-4f && redoButton->isEnabled(), "clicking UNDO puts it back, REDO comes on");
        check (editor->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)),
               "Shift+Cmd+Z is taken");
        check (std::abs (gain->getValue() - 0.9f) < 1.0e-4f, "Shift+Cmd+Z redoes");
        check (editor->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) && std::abs (gain->getValue() - g0) < 1.0e-4f,
               "Cmd+Z undoes");
        panel->setCompact (true);
        panel->tick();
        check (undoButton->isVisible() && redoButton->isVisible() && undoButton->getRight() <= MainPanel::compactWidth, "the compact window has them too");
        panel->setCompact (false);
    }

    void testUndo()
    {
        std::printf ("\nUndo / redo: every edit of the sound, one step each; playing is not an edit\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        auto& undo = p.getUndo();
        auto value = [&p] (const char* id) { auto* prm = p.getAPVTS().getParameter (id); return prm->convertFrom0to1 (prm->getValue()); };
        auto turn = [&p] (const char* id, float v)   // a knob drag: one gesture, several values
        {
            auto* prm = p.getAPVTS().getParameter (id);
            prm->beginChangeGesture();
            for (int k = 1; k <= 3; ++k)
                prm->setValueNotifyingHost (prm->convertTo0to1 (prm->convertFrom0to1 (prm->getValue()) + (v - prm->convertFrom0to1 (prm->getValue())) * (float) k / 3.0f));
            prm->endChangeGesture();
        };
        check (! undo.canUndo() && ! undo.canRedo(), "a new instance has nothing to undo");
        const float g0 = value (ParamIDs::ampGain);
        turn (ParamIDs::ampGain, 8.0f);
        check (undo.canUndo() && undo.undoCount() == 1, "a knob drag is one step");
        check (undo.undoLabel().containsIgnoreCase ("gain"), "the step says what it was: " + undo.undoLabel());
        undo.undo();
        check (std::abs (value (ParamIDs::ampGain) - g0) < 1.0e-3f && undo.canRedo(), "undo puts the knob back");
        undo.redo();
        check (std::abs (value (ParamIDs::ampGain) - 8.0f) < 1.0e-2f, "redo turns it again");

        const int steps = undo.undoCount();
        turn (ParamIDs::oct1, 1.0f);
        turn (ParamIDs::bypass, 0.0f);
        p.getPresetManager().selectScene (1);
        check (undo.undoCount() == steps, "footswitches and a scene switch are playing, not edits");

        const auto order = p.getRequestedLayout().order;
        auto custom = order;
        std::swap (custom[0], custom[3]);
        p.setChainLayout ({ custom, {} });
        check (undo.undoCount() == steps + 1, "a new chain order is one step");
        undo.undo();
        check (p.getRequestedLayout().order == order, "undo puts the chain back");

        setParam (p, ParamIDs::ampGain, 2.0f);
        setParam (p, ParamIDs::ampBGain, 9.0f);
        const int beforeCopy = undo.undoCount();
        p.copyRig (0, 1);
        check (undo.undoCount() == beforeCopy + 1 && undo.undoLabel().containsIgnoreCase ("copy"), "COPY A > B is one step: " + undo.undoLabel());
        undo.undo();
        check (std::abs (value (ParamIDs::ampBGain) - 9.0f) < 1.0e-2f, "undo gives rig B back");

        const auto presetBefore = p.getPresetManager().getCurrentPresetName();
        turn (ParamIDs::ampGain, 4.0f);
        p.getPresetManager().loadPreset ("Hive Collapse");
        check (undo.undoLabel().containsIgnoreCase ("Hive Collapse"), "loading a preset is a step: " + undo.undoLabel());
        undo.undo();
        check (p.getPresetManager().getCurrentPresetName() == presetBefore && std::abs (value (ParamIDs::ampGain) - 4.0f) < 1.0e-2f,
               "undo of a preset load brings the sound back as it was");

        turn (ParamIDs::ampGain, 6.0f);
        undo.undo();
        turn (ParamIDs::ampMid, 7.0f);
        check (! undo.canRedo(), "a new edit after undo drops the redo");

        for (int k = 0; k < 130; ++k)
            turn (ParamIDs::ampTreble, (float) (k % 10));
        check (undo.undoCount() == 100, juce::String ("the history keeps the last 100 steps (") + juce::String (undo.undoCount()) + ")");

        const int before = undo.undoCount();
        std::thread ([&p] { auto* prm = p.getAPVTS().getParameter (ParamIDs::ampTreble); prm->beginChangeGesture(); prm->setValueNotifyingHost (0.3f); prm->endChangeGesture(); }).join();
        check (undo.undoCount() == before, "a gesture from another thread (a host, a control surface) is not recorded there");
    }

    void testGraphsFollowSettings()
    {
        std::printf ("\nCRYPT and HAUNT pictures follow every knob, in silence too\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        setParam (p, ParamIDs::revOn, 1.0f);
        setParam (p, ParamIDs::dlOn, 1.0f);
        auto render = [] (juce::Component& c)
        {
            juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true);
            juce::Graphics g (img);
            c.paintEntireComponent (g, false);
            return img;
        };
        auto differs = [] (const juce::Image& a, const juce::Image& b)
        {
            int n = 0;
            for (int y = 0; y < a.getHeight(); y += 2)
                for (int x = 0; x < a.getWidth(); x += 2)
                    n += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
            return n > 40;
        };
        TailView tail (p);
        tail.setSize (680, 150);
        for (auto [id, a, b] : { std::tuple { ParamIDs::revMix, 20.0f, 100.0f }, std::tuple { ParamIDs::revTone, 10.0f, 90.0f },
                                 std::tuple { ParamIDs::revBass, 0.5f, 2.0f }, std::tuple { ParamIDs::revMod, 0.0f, 100.0f },
                                 std::tuple { ParamIDs::revWidth, 0.0f, 100.0f }, std::tuple { ParamIDs::revDecay, 1.0f, 6.0f } })
        {
            setParam (p, id, a);
            tail.tick (0.0f, true);
            const auto before = render (tail);
            const int repaints = tail.repaintsForTests();
            setParam (p, id, b);
            tail.tick (0.0f, true);
            check (tail.repaintsForTests() > repaints, juce::String ("CRYPT: ") + id + " in silence asks for a repaint");
            check (differs (before, render (tail)), juce::String ("CRYPT: the picture shows ") + id);
        }
        EchoView echo (p);
        echo.setSize (720, 150);
        const int r0 = echo.repaintsForTests();
        setParam (p, ParamIDs::dlFeedback, 80.0f);
        echo.tick (0.0f, true);
        check (echo.repaintsForTests() > r0, "HAUNT: FEEDBACK in silence asks for a repaint");

        // a pluck while the block is off runs no cursor (nothing to draw), while it is on it does
        echo.tick (0.0f, false);
        tail.tick (0.0f, false);
        p.setUiInputPeak (0.0f);
        echo.tick (0.0f, false); tail.tick (0.0f, false);
        const int e0 = echo.repaintsForTests(), t0 = tail.repaintsForTests();
        p.setUiInputPeak (0.5f);
        for (int k = 0; k < 4; ++k) { echo.tick (0.0f, false); tail.tick (0.0f, false); }
        check (echo.repaintsForTests() == e0 && tail.repaintsForTests() == t0, "HAUNT and CRYPT: no cursor while the block is off");
        p.setUiInputPeak (0.0f);
        echo.tick (0.0f, true); tail.tick (0.0f, true);
        p.setUiInputPeak (0.5f);
        echo.tick (0.0f, true); tail.tick (0.0f, true);
        check (echo.repaintsForTests() > e0 && tail.repaintsForTests() > t0, "HAUNT and CRYPT: the cursor runs on a pluck while on");
    }

    void testReviewFixes()
    {
        std::printf ("\nNight skin review fixes\n");
        // the picture cache keeps one scale: a new scale drops the old one's pictures
        {
            juce::Image a (juce::Image::ARGB, 64, 64, true), b (juce::Image::ARGB, 128, 128, true);
            juce::Graphics ga (a), gb (b);
            gb.addTransform (juce::AffineTransform::scale (2.0f));
            Ink::cached (ga, "reviewTest", { 0.0f, 0.0f, 40.0f, 40.0f }, [] (juce::Graphics& g) { g.fillAll (juce::Colours::red); });
            const int before = Ink::cachedCountForTests ("@1.00");
            Ink::cached (gb, "reviewTest", { 0.0f, 0.0f, 40.0f, 40.0f }, [] (juce::Graphics& g) { g.fillAll (juce::Colours::red); });
            check (before > 0 && Ink::cachedCountForTests ("@1.00") == 0 && Ink::cachedCountForTests ("@2.00") > 0,
                   "the picture cache drops the old scale's pictures when the scale changes");
        }
        // HAUNT: the repeats stay inside the plot
        {
            const auto b = HauntGraph::shape (HauntBlock::tape, 6, 590.0f, 600.0f, 50.0f, 40.0f, 0, 0.5f, 20.0f, 620.0f).getBounds();
            const auto r = HauntGraph::shape (HauntBlock::reverse, 1, 22.0f, 2000.0f, 50.0f, 40.0f, 0, 0.5f, 20.0f, 620.0f).getBounds();
            check (b.getRight() <= 620.5f && r.getX() >= 19.5f, juce::String::formatted ("repeats clipped to the plot (TAPE ends at %.0f, REVERSE starts at %.0f)", b.getRight(), r.getX()));
        }
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        // HONEY held on by a stomp (its switch off): the picture still shows it
        {
            setParam (p, ParamIDs::hnOn, 0.0f);
            CompView view (p);
            view.setSize (500, 140);
            p.getMeters().honeyIn.store (0.5f);
            p.getMeters().honeyGr.store (6.0f);
            view.tick (true);
            const auto& h = view.historyForTests();
            bool seen = false;
            for (auto& x : h) seen = seen || (x.in > 0.4f && x.grDb > 5.0f);
            check (seen, "HONEY engaged by a stomp: the picture follows it, not the switch");
        }
        // HAUNT's live glow shows over the picture
        {
            setParam (p, ParamIDs::dlOn, 1.0f);
            EchoView view (p);
            view.setSize (720, 150);
            auto render = [&]
            {
                juce::Image img (juce::Image::ARGB, 720, 150, true);
                {
                    juce::Graphics g (img);   // (scoped: Direct2D draws when the context goes)
                    view.paintEntireComponent (g, false);
                }
                double sum = 0.0;
                for (int y = 0; y < 150; y += 2) for (int x = 0; x < 720; x += 2) sum += img.getPixelAt (x, y).getBrightness();
                return sum;
            };
            const double dark = render();
            view.tick (1.0f, true);
            const double lit = render();
            check (lit > dark + 5.0, juce::String::formatted ("HAUNT glows with its level (%.0f -> %.0f)", dark, lit));
        }
    }

    void testCompGraph()
    {
        std::printf ("\nHONEY graph: what comes in, what goes out\n");
        const CompGraph::Sample squeezed { 1.0f, 6.0f };
        check (CompGraph::outLevel (squeezed) < CompGraph::level (squeezed.in), "squeezed: the output sits under the input");
        check (CompGraph::outLevel ({ 2.0f, 0.0f }) <= 1.0f && CompGraph::level (2.0f) <= 1.0f, "above 0 dBFS: clamped to the top");
        check (CompGraph::level (0.0f) == 0.0f && CompGraph::outLevel ({ 0.0f, 12.0f }) == 0.0f, "silence: nothing drawn");
        check (CompGraph::level (std::numeric_limits<float>::quiet_NaN()) == 0.0f, "a NaN level draws nothing");
        check (CompGraph::thresholdLevel (1.0f) < CompGraph::thresholdLevel (0.0f), "more SUSTAIN, lower threshold line");

        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        setParam (p, ParamIDs::hnOn, 1.0f);
        setParam (p, ParamIDs::hnSustain, 80.0f);
        juce::MidiBuffer midi;
        auto in = makeGuitar (48000.0, 256);
        p.processBlock (in, midi);
        check (p.getMeters().honeyIn.load() > 0.01f, "the processor reports HONEY's input level");
        CompView view (p);
        view.setSize (500, 140);
        for (int i = 0; i < 40; ++i)
        {
            auto b = makeGuitar (48000.0, 256);
            p.processBlock (b, midi);
            view.tick (true);
        }
        bool sane = true, squeezes = false;
        for (auto& x : view.historyForTests())
        {
            sane = sane && std::isfinite (x.in) && std::isfinite (x.grDb) && x.grDb >= 0.0f;
            squeezes = squeezes || x.grDb > 1.0f;
        }
        check (sane && squeezes, "the history holds finite levels, and the squeeze shows");
        setParam (p, ParamIDs::hnOn, 0.0f);
        for (int i = 0; i < 200; ++i)
        {
            auto b = makeGuitar (48000.0, 256);
            p.processBlock (b, midi);
            view.tick (false);
        }
        bool idle = true;
        for (auto& x : view.historyForTests())
            idle = idle && x.grDb < 0.01f && x.in == 0.0f;
        check (idle, "HONEY off: the trace runs empty");
    }

    void testHauntGraph()
    {
        std::printf ("\nHAUNT graph: the repeats it draws\n");
        HauntGraph::Settings s;
        s.timeS = 0.38f;
        s.feedback = 0.55f;
        s.stereo = HauntBlock::pingPong;
        auto r = HauntGraph::repeats (s);
        check (r.size() > 2 && std::abs (r[0].t - 0.38f) < 1.0e-5f && r[0].lane == 0 && r[1].lane == 1,
               "PING-PONG: the first repeat on the left, the next on the right");
        bool falling = true;
        for (size_t i = 1; i < r.size(); ++i)
            falling = falling && r[i].gain < r[i - 1].gain;
        check (falling, "each repeat is quieter than the one before");
        check (! r.empty() && r.back().t <= HauntGraph::span (s.timeS), "nothing past the end of the time line");
        s.hold = true;
        r = HauntGraph::repeats (s);
        bool equal = r.size() > 3;
        for (auto& x : r)
            equal = equal && std::abs (x.gain - r.front().gain) < 1.0e-4f;
        check (equal, "HOLD: every repeat as loud as the first");
        s.hold = false;
        s.stereo = HauntBlock::mono;
        check (HauntGraph::repeats (s).front().lane == -1, "MONO: drawn on both sides");
        s.stereo = HauntBlock::dual;
        r = HauntGraph::repeats (s);
        bool dualOk = false;
        for (auto& x : r)
            dualOk = dualOk || (x.lane == 1 && std::abs (x.t - s.timeS * HauntBlock::kDualRatio) < 1.0e-4f);
        check (dualOk, "DUAL: the right side repeats at its own time");
        s.stereo = HauntBlock::pingPong;
        s.timeS = 0.01f;
        s.feedback = 0.98f;
        check (HauntGraph::repeats (s).size() <= 64, "10 ms at 98 %: the count stays bounded");
        s.timeS = 2.0f;
        s.feedback = 0.0f;
        r = HauntGraph::repeats (s);
        check (r.size() == 1 && std::abs (r.front().t - 2.0f) < 1.0e-5f, "2 s, no feedback: one repeat");
        check (HauntGraph::height (1.0f) > 0.99f && HauntGraph::height (juce::Decibels::decibelsToGain (-36.0f)) < 0.01f,
               "heights in dB: 0 dB full, -36 dB nothing");

        auto bounds = [] (int mode) { return HauntGraph::shape (mode, 3, 100.0f, 200.0f, 50.0f, 40.0f, 0, 0.5f).getBounds(); };
        check (bounds (HauntBlock::reverse).getRight() <= 100.5f && bounds (HauntBlock::digital).getX() >= 99.5f,
               "REVERSE swells up to its beat, the others start on it");
        check (bounds (HauntBlock::tape).getWidth() > bounds (HauntBlock::digital).getWidth(), "TAPE repeats are longer than DIGITAL ones");
        check (bounds (HauntBlock::digital).getBottom() <= 50.5f, "lane 0 stays above the centre line");

        // the clock the live graphs run from: it restarts on a pluck, not on a held note or on noise
        PluckClock clock;
        double now = 0.0;
        auto feed = [&] (float peak, int frames) { for (int i = 0; i < frames; ++i) { now += 1.0 / 30.0; clock.feed (peak, now); } };
        feed (0.001f, 10);
        check (clock.secondsSince (now) > 100.0f, "silence: no pluck yet");
        feed (0.4f, 1);
        check (clock.secondsSince (now) < 0.01f, "a pluck starts the clock");
        feed (0.35f, 15);
        check (clock.secondsSince (now) > 0.4f, "a held note does not restart it");
        feed (0.02f, 10);
        feed (0.5f, 1);
        check (clock.secondsSince (now) < 0.01f, "the next pluck restarts it");
    }

    void testMascotBrain()
    {
        std::printf ("\nMascot animation: dozes off, wakes with a yawn, jumps at the limiter, flies past now and then\n");
        using B = MascotBrain;
        B b (7);
        const float dt = 1.0f / 30.0f;
        auto run = [&] (float seconds, float peak, float limiter, bool flyAllowed = false)
        {
            std::vector<B::Look> looks;
            for (float t = 0.0f; t < seconds; t += dt)
            {
                b.update (dt, peak, limiter, flyAllowed, 1100.0f);
                looks.push_back (b.look());
            }
            return looks;
        };
        auto last = run (1.0f, 0.3f, 0.0f).back();
        check (last.sheet == B::yawnSheet && last.frame == 5, "playing: it sits, grinning");
        auto looks = run (8.0f, 0.0f, 0.0f);
        bool dozed = false;
        for (auto& l : looks) dozed = dozed || (l.sheet == B::yawnSheet && l.frame == 2);
        check (dozed && looks.back().sheet == B::yawnSheet && looks.back().frame <= 1, "a silence: it dozes off and sleeps");
        run (0.1f, 0.4f, 0.0f);   // a pluck
        looks = run (2.0f, 0.2f, 0.0f);
        std::vector<int> frames;
        for (auto& l : looks) if (frames.empty() || frames.back() != l.frame) frames.push_back (l.frame);
        check (frames.size() >= 4 && std::is_sorted (frames.begin(), frames.end()) && frames.back() == 5,
               "a pluck wakes it: the yawn plays through to sitting");
        looks = run (0.5f, 0.3f, 3.0f);
        check (looks.back().sheet == B::startleSheet, "the limiter working: it jumps");
        looks = run (2.0f, 0.3f, 0.0f);
        check (looks.back().sheet == B::yawnSheet && looks.back().frame == 5, "the limiter let go: it settles back");
        b.startFlyBy();
        looks = run (6.0f, 0.3f, 0.0f, true);
        float far = 0.0f;
        std::set<int> flyFrames;
        for (auto& l : looks)
        {
            far = juce::jmax (far, std::abs (l.offset.x));
            if (l.sheet == B::flySheet) flyFrames.insert (l.frame);
        }
        check (far > 1100.0f && flyFrames.size() >= 4, "a fly-by: it leaves the window flapping and comes back");
        check (std::abs (looks.back().offset.x) < 0.5f && looks.back().sheet == B::yawnSheet, "and lands on its seat again");
        int flights = 0;
        bool flying = false;
        for (auto& l : run (400.0f, 0.3f, 0.0f, true))
        {
            const bool f = l.sheet == B::flySheet;
            flights += (f && ! flying) ? 1 : 0;
            flying = f;
        }
        check (flights >= 1 && flights <= 6, juce::String::formatted ("now and then, not all the time: %d fly-bys in 400 s of playing", flights));
        B quiet (3);
        int none = 0;
        for (float t = 0.0f; t < 400.0f; t += dt) { quiet.update (dt, 0.3f, 0.0f, false, 1100.0f); none += quiet.look().sheet == B::flySheet ? 1 : 0; }
        check (none == 0, "no fly-bys where it may not fly");
    }

    void testMascot()
    {
        std::printf ("\nMascot: the bee on the chain, its pose following the playing\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        if (panel == nullptr) { check (false, "the panel exists"); return; }
        juce::MidiBuffer midi;
        auto play = [&] (bool loud, int ticks)
        {
            for (int i = 0; i < ticks; ++i)
            {
                auto b = loud ? makeGuitar (48000.0, 256) : juce::AudioBuffer<float> (2, 256);
                if (! loud) b.clear();
                p.processBlock (b, midi);
                panel->tick();
            }
        };
        const auto m = panel->mascotBoundsForTests();
        check (! m.isEmpty() && m.getY() > 70.0f && m.getBottom() < 160.0f, "the mascot sits on the chain");
        play (true, 10);
        check (panel->mascotLookForTests().sheet == MascotBrain::yawnSheet && panel->mascotLookForTests().frame == 5, "playing: it sits up");
        panel->setMini (true);
        panel->tick();
        check (! panel->mascotBoundsForTests().isEmpty(), "PLAY: it stays on the chain");
        panel->setMini (false);
        panel->setCompact (true);
        panel->tick();
        check (panel->mascotBoundsForTests().isEmpty(), "no mascot in the compact window");
        panel->setCompact (false);
    }

    void testArt()
    {
        std::printf ("\nArt: the night skin's artwork loads from the binary\n");
        auto& art = ArtCache::get();
        check (art.logo.isValid() && art.logo.getWidth() >= 600, "the logo loads, wide enough for 3x");
        bool frames = true;
        for (auto& sheet : art.mascot)
            for (auto& m : sheet)
                frames = frames && m.isValid() && m.hasAlphaChannel();
        check (frames, "the mascot's 18 animation frames load, transparent");
        check (art.corner.isValid() && art.corner.hasAlphaChannel(), "the corner decor loads, transparent");
        bool covers = true;
        for (auto& c : art.covers)
            covers = covers && c.isValid() && c.getWidth() > c.getHeight();
        check (covers, "the four channel covers load, landscape");
    }

    void testShellUi()
    {
        std::printf ("\nShell: header without FACTORY / USER, the deck holds the scenes and MOMENTARY / LATCH\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        auto* bar = panel != nullptr ? findChildOfType<PresetBar> (*panel) : nullptr;
        check (bar != nullptr && findChildOfType<SegmentedChoice> (*bar) == nullptr, "the preset bar has no FACTORY / USER tabs");
        auto* mode = panel != nullptr ? panel->findChildWithID ("switchMode") : nullptr;
        check (mode != nullptr && mode->getY() > 476, "MOMENTARY / LATCH sits in the deck, under the page");
        auto* scenes = panel != nullptr ? findChildOfType<SceneBar> (*panel) : nullptr;
        check (scenes != nullptr && scenes->getY() > 476 && scenes->getWidth() < 700, "the scenes sit in the deck, over the stomps");
        // MIDI learn (right-click) still finds the controls of the pages that moved into their own components
        for (auto [page, id] : { std::pair { (int) MainPanel::smokePage, ParamIDs::fuzz }, std::pair { (int) MainPanel::hivePage, ParamIDs::rbPitch },
                                 std::pair { (int) MainPanel::shiftPage, ParamIDs::shiftA }, std::pair { (int) MainPanel::wingsPage, ParamIDs::flowAmount },
                                 std::pair { (int) MainPanel::honeyPage, ParamIDs::hnSustain } })
        {
            if (panel != nullptr)
                panel->showPage (page);
            check (panel != nullptr && panel->findLearnableForTests (id) != nullptr, juce::String ("MIDI learn finds ") + id + " on its page");
        }
        if (panel != nullptr)
            panel->showPage (MainPanel::rigPage);
        for (auto* id : { ParamIDs::rigBLevel, ParamIDs::rigAPan, ParamIDs::rigDual, ParamIDs::ampChannel })
            check (panel != nullptr && panel->findLearnableForTests (id) != nullptr, juce::String ("MIDI learn finds ") + id + " on the AMP page");
    }

    void testRigBar()
    {
        std::printf ("\nRig bar: picks the rig on AMP and CAB, mixes, switches DUAL\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* amp = findChildOfType<AmpCabSection> (*editor);
        auto* cab = findChildOfType<CabPage> (*editor);
        auto* bar = amp != nullptr ? findChildOfType<RigBar> (*amp) : nullptr;
        if (bar != nullptr)
        {
            // every card's controls sit inside it, the names clear of the fader, DBL's lettering fits (at the bar's own
            // width on the page and narrower)
            const auto pageWidth = bar->getWidth();
            bool inside = true, clear = true;
            for (int w : { pageWidth, RigBar::preferredWidth, 660 })
            {
                bar->setSize (w, RigBar::preferredHeight);
                for (int k = 0; k < 2; ++k)
                {
                    const auto card = bar->cardAreaForTests (k).reduced (4, 0);
                    for (auto* c : { (juce::Component*) &bar->levelFor (k), (juce::Component*) &bar->panFor (k) })
                        inside = inside && card.contains (c->getBounds());
                    if (k == 1)
                        inside = inside && card.contains (bar->doubleButton().getBounds());
                    clear = clear && bar->namesAreaForTests (k).getRight() <= bar->levelFor (k).getX();
                }
            }
            const int dblText = juce::GlyphArrangement::getStringWidthInt (Theme::font (14.0f, true), "DBL");   // (PillToggle's lettering)
            check (inside, "the rig bar: each card's LEVEL, PAN and DBL stay inside the card");
            check (clear, "the rig bar: the amp / cabinet names stay clear of the LEVEL fader");
            check (bar->doubleButton().getWidth() >= dblText + 28, "the rig bar: DBL has room for its lettering and its lamp");
            bar->setSize (pageWidth, RigBar::preferredHeight);
        }
        setParam (p, ParamIDs::ampChannel, 0.0f);   // GAIN shows the picked channel's own knob: CLEAN on both rigs
        setParam (p, ParamIDs::ampBChannel, 0.0f);
        setParam (p, ParamIDs::ampGain, 3.0f);
        setParam (p, ParamIDs::ampBGain, 7.5f);
        setParam (p, ParamIDs::cabMic, 20.0f);
        setParam (p, ParamIDs::cabBMic, 80.0f);
        const bool ok = amp != nullptr && cab != nullptr && bar != nullptr;
        check (ok && bar->levelFor (1).getAlpha() < 0.6f && bar->levelFor (0).getAlpha() > 0.9f,
               "DUAL off: rig B's fader is faint from the moment the page opens");
        double gainB = -1.0, gainA = -1.0;
        float micB = -1.0f;
        if (ok)
        {
            bar->selectRig (1);   // DUAL is off: B can still be picked and edited
            cab->tick();
            gainB = amp->getGainKnob().getSlider().getValue();
            micB = cab->getSpeakerFace().getMic();
            bar->selectRig (0);
            gainA = amp->getGainKnob().getSlider().getValue();
        }
        check (ok && std::abs (gainB - 7.5) < 1.0e-3 && std::abs (gainA - 3.0) < 1.0e-3 && std::abs (micB - 0.8f) < 1.0e-3f,
               juce::String::formatted ("picking B shows B on AMP (%.2f) and CAB (mic %.2f); A again shows A (%.2f)", gainB, micB, gainA));
        check (std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::ampGain)->load() - 3.0f) < 1.0e-3f
                   && std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::ampBGain)->load() - 7.5f) < 1.0e-3f
                   && std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::cabMic)->load() - 20.0f) < 1.0e-3f,
               "switching rigs back and forth writes nothing");
        if (ok)
        {
            bar->levelFor (1).setValue (-12.0, juce::sendNotificationSync);
            bar->dualButton().setToggleState (true, juce::sendNotificationSync);
        }
        check (ok && std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::rigBLevel)->load() + 12.0f) < 0.1f
                   && p.getAPVTS().getRawParameterValue (ParamIDs::rigDual)->load() > 0.5f,
               "B's fader sets rig B's LEVEL, DUAL switches DUAL");

        if (ok)
        {
            auto* cards = findChildOfType<ChannelCards> (*amp);
            editor->setSize (MainPanel::baseWidth, MainPanel::baseHeight);
            juce::Image img (juce::Image::ARGB, MainPanel::baseWidth, MainPanel::baseHeight, true);
            juce::Graphics g (img);
            editor->paintEntireComponent (g, false);
            check (cards != nullptr && cards->coverCacheValidForTests(), "the channel covers are cached after the first paint");
        }

        // the channel changed from another thread (automation, a MIDI-mapped change): the next tick lays the NAM card out
        if (ok)
        {
            std::thread ([&p] { p.getAPVTS().getParameter (ParamIDs::ampChannel)->setValueNotifyingHost (1.0f); }).join();
            amp->tick();
        }
        auto* cards = amp != nullptr ? findChildOfType<ChannelCards> (*amp) : nullptr;
        juce::Component* load = nullptr;
        if (amp != nullptr)
            for (auto* c : amp->getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == "LOAD .NAM")
                    load = b;
        check (cards != nullptr && load != nullptr && cards->getSelected() == AmpBlock::nam && load->isVisible()
                   && cards->namButtonArea().contains (load->getBounds()),
               "NAM picked from another thread: the NAM card widens and its buttons sit on it at the next tick");
    }

    void testWaspPictures()
    {
        std::printf ("\nWASP page: the pictures follow CHARACTER\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        if (panel != nullptr)
            panel->showPage (MainPanel::waspPage);
        auto* wasp = panel != nullptr ? findChildOfType<WaspSection> (*panel) : nullptr;
        check (wasp != nullptr && wasp->isVisible(), "the WASP page is up");
        if (wasp == nullptr)
            return;
        setParam (p, ParamIDs::drvCharacter, (float) DriveBlock::tight);
        wasp->tick();
        check (wasp->shownForTests().character == DriveBlock::tight, "drawn for TIGHT");

        // the curves really differ between the characters, so a stale one shows the wrong pedal
        DriveBlock::Settings a = wasp->shownForTests(), b = a;
        b.character = DriveBlock::smooth;
        check (std::abs (DriveBlock::responseDb (a, 200.0) - DriveBlock::responseDb (b, 200.0)) > 0.5f
                   || std::abs (DriveBlock::transferVolts (a.drive, 0.2f, a.character) - DriveBlock::transferVolts (b.drive, 0.2f, b.character)) > 1.0e-3f,
               "TIGHT and SMOOTH draw different pictures");

        // only CHARACTER moves: the next tick redraws for it
        for (int c : { (int) DriveBlock::smooth, (int) DriveBlock::rasp, (int) DriveBlock::boost })
        {
            setParam (p, ParamIDs::drvCharacter, (float) c);
            wasp->tick();
            check (wasp->shownForTests().character == c,
                   juce::String ("picking ") + DriveBlock::characterName (c) + " redraws for it at the next tick (drawn for "
                       + DriveBlock::characterName (wasp->shownForTests().character) + ")");
        }
    }

    void testHelpMode()
    {
        std::printf ("\nHelp mode: a tap shows what a control does and changes nothing\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        p.setUiPage (MainPanel::rigPage);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        auto* help = panel != nullptr ? findChildOfType<HelpOverlay> (*panel) : nullptr;
        auto* amp = panel != nullptr ? findChildOfType<AmpCabSection> (*panel) : nullptr;
        const float before = p.getAPVTS().getRawParameterValue (ParamIDs::ampGain)->load();
        juce::String text, titleText;
        if (help != nullptr && amp != nullptr)
        {
            help->setActive (true);
            auto& knob = amp->getGainKnob();
            text = help->showHelpAt (panel->getLocalPoint (&knob, knob.getLocalBounds().getCentre()));
            titleText = help->showHelpAt (panel->getLocalPoint (amp, juce::Point<int> (60, 21)));
        }
        check (text.startsWith ("GAIN"), "tapping GAIN shows GAIN's help: " + text.substring (0, 40));
        check (titleText.startsWith ("AMP - "), "tapping the page's title shows the block's help: " + titleText.substring (0, 40));
        check (p.getAPVTS().getRawParameterValue (ParamIDs::ampGain)->load() == before, "and leaves GAIN alone");
        if (panel != nullptr && amp != nullptr && help != nullptr)
        {
            auto& knob = amp->getGainKnob();
            check (panel->getComponentAt (panel->getLocalPoint (&knob, knob.getLocalBounds().getCentre())) == help,
                   "in help mode a click on GAIN lands on the help overlay, not on the knob");
        }

        // the chain's tiles: each one explains its block, as it is now
        juce::StringArray tileTexts;
        if (auto* chain = panel != nullptr ? findChildOfType<ChainStrip> (*panel) : nullptr; chain != nullptr && help != nullptr)
            for (int x = 2; x < chain->getWidth(); x += 8)
                tileTexts.addIfNotAlreadyThere (help->showHelpAt (panel->getLocalPoint (chain, juce::Point<int> (x, 30))));
        juce::String swarmTile;
        for (auto& t : tileTexts)
            if (t.startsWith ("SWARM"))
                swarmTile = t;
        check (swarmTile.containsIgnoreCase ("modulation") && ! swarmTile.containsIgnoreCase ("SWARM: chorus"),
               "a tap on the SWARM tile explains SWARM: " + swarmTile.substring (0, 50));

        // the pictures explain themselves too
        auto pictureHelp = [&] (int page, juce::Component* (*find) (juce::Component&)) -> juce::String
        {
            if (panel == nullptr || help == nullptr)
                return {};
            panel->showPage (page);
            auto* pic = find (*panel);
            return pic == nullptr ? juce::String() : help->showHelpAt (panel->getLocalPoint (pic, pic->getLocalBounds().getCentre()));
        };
        for (auto [page, name, find] : { std::tuple { (int) MainPanel::swarmPage, "SWARM's LFO", +[] (juce::Component& c) -> juce::Component* { return findChildOfType<LfoView> (c); } },
                                         std::tuple { (int) MainPanel::cryptPage, "CRYPT's tail", +[] (juce::Component& c) -> juce::Component* { return findChildOfType<TailView> (c); } },
                                         std::tuple { (int) MainPanel::hauntPage, "HAUNT's repeats", +[] (juce::Component& c) -> juce::Component* { return findChildOfType<EchoView> (c); } },
                                         std::tuple { (int) MainPanel::combPage, "COMB's curve", +[] (juce::Component& c) -> juce::Component* { return findChildOfType<EqGraph> (c); } } })
        {
            const auto t = pictureHelp (page, find);
            check (t.isNotEmpty() && ! t.startsWith ("No help"), juce::String ("a tap on ") + name + " explains it: " + t.substring (0, 40));
        }
    }

    void testCompactUi()
    {
        std::printf ("\nCompact view: PLAY = scenes + stomps, EDIT = chain + page, overlays fit\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        p.setUiCompact (true);
        p.setUiMini (true);
        p.setUiPage (MainPanel::rigPage);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        check (panel != nullptr && panel->getWidth() == MainPanel::compactWidth && panel->getHeight() == MainPanel::compactHeight,
               "the compact panel is 844 x 390");
        check (editor->getWidth() * MainPanel::compactHeight == editor->getHeight() * MainPanel::compactWidth, "the window keeps 844 : 390");
        auto* chain = panel != nullptr ? findChildOfType<ChainStrip> (*panel) : nullptr;
        auto* stomp = panel != nullptr ? findChildOfType<Footswitch> (*panel) : nullptr;
        check (stomp != nullptr && stomp->isVisible() && chain != nullptr && ! chain->isVisible(), "PLAY: stomps, no chain");
        if (panel != nullptr)
            panel->setMini (false);
        auto* amp = panel != nullptr ? findChildOfType<AmpCabSection> (*panel) : nullptr;
        check (chain != nullptr && chain->isVisible() && stomp != nullptr && ! stomp->isVisible() && amp != nullptr && amp->isVisible(),
               "EDIT: the chain and the page, no stomps");
        check (amp != nullptr && panel != nullptr && panel->getLocalArea (amp, amp->getLocalBounds()).getRight() <= MainPanel::compactWidth
                   && panel->getLocalArea (amp, amp->getLocalBounds()).getBottom() <= MainPanel::compactHeight,
               "EDIT: the page fits the compact window");
        auto* help = panel != nullptr ? findChildOfType<HelpOverlay> (*panel) : nullptr;
        auto* tuner = panel != nullptr ? findChildOfType<TunerOverlay> (*panel) : nullptr;
        check (help != nullptr && tuner != nullptr && help->getBounds() == panel->getLocalBounds() && tuner->getBounds() == panel->getLocalBounds(),
               "the overlays cover the compact panel");
        check (panel != nullptr && panel->findLearnableForTests (ParamIDs::ampKnobsFor (0, juce::roundToInt (p.getAPVTS().getRawParameterValue (ParamIDs::ampChannel)->load())).gain) != nullptr
                   && panel->findLearnableForTests (ParamIDs::rigBLevel) != nullptr,
               "EDIT: MIDI learn finds the page's knobs and the rig bar");

        // compact -> full -> compact: sizes, transforms and the controls come back
        if (panel != nullptr)
        {
            panel->setCompact (false);
            check (panel->getWidth() == MainPanel::baseWidth && panel->getHeight() == MainPanel::baseHeight
                       && chain->getTransform().isIdentity() && amp->getTransform().isIdentity()
                       && chain->isVisible() && stomp->isVisible() && amp->isVisible(),
                   "back to the full window: 1100 x 636, no scaling left, the chain, the page and the stomps all show");
            panel->setCompact (true);
            check (panel->getWidth() == MainPanel::compactWidth && ! amp->getTransform().isIdentity() && ! stomp->isVisible(),
                   "and compact again (EDIT)");
        }
    }

    void testIrLoudness()
    {
        std::printf ("\nCAB: loaded IRs as loud as the modelled cabinets\n");
        const double sr = 48000.0;
        {
            // a loaded IR plays as loud as the modelled cabinets - whatever its length, whatever notches it has
            auto writeBuf = [] (const juce::AudioBuffer<float>& ir)
            {
                auto f = juce::File::createTempFile (".wav");
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (32)
                                                                                      .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
                w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
                return f;
            };
            const CabBlock::Settings defaults;
            const auto model = CabBlock::designIR (CabBlock::brit4x12, defaults.mic, defaults.distance, 48000.0);
            juce::AudioBuffer<float> longIr (1, 24000), combed (1, model.getNumSamples() + 480);
            longIr.clear();
            longIr.copyFrom (0, 0, model, 0, 0, model.getNumSamples());
            juce::Random noise (3);
            for (int i = model.getNumSamples(); i < 24000; ++i)
                longIr.setSample (0, i, 1.0e-4f * (noise.nextFloat() - 0.5f));   // a quiet room tail: 500 ms long
            combed.clear();
            combed.copyFrom (0, 0, model, 0, 0, model.getNumSamples());
            combed.addFrom (0, 480, model, 0, 0, model.getNumSamples(), 0.9f);  // a 10 ms reflection: deep notches
            auto loudness = [&] (const juce::File* irFile, float irLevel)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::ampOn, 1.0f);
                setParam (p, ParamIDs::cabOn, 1.0f);
                setParam (p, ParamIDs::cabType, irFile != nullptr ? (float) CabBlock::ir : (float) CabBlock::brit4x12);
                setParam (p, ParamIDs::cabIrLevel, irLevel);
                if (irFile != nullptr)
                    p.loadCabIR (*irFile, 0);
                const auto out = render (p, makeGuitar (sr, (int) (sr * 3.0)), sr, 256);
                double e = 0.0;
                for (int i = (int) sr; i < out.getNumSamples(); ++i)
                    e += juce::square ((double) out.getSample (0, i));
                return 10.0 * std::log10 (e + 1.0e-20);
            };
            const auto fModel = writeBuf (model), fLong = writeBuf (longIr), fComb = writeBuf (combed);
            const double ref = loudness (nullptr, 0.0f);
            const double same = loudness (&fModel, 0.0f) - ref, longOne = loudness (&fLong, 0.0f) - ref, notched = loudness (&fComb, 0.0f) - ref;
            const double turned = loudness (&fModel, -6.0f) - ref;
            check (std::abs (same) < 1.0 && std::abs (longOne) < 1.0 && std::abs (notched) < 2.0 && std::abs (turned + 6.0 - same) < 0.3,
                   juce::String::formatted ("IR loudness against the model: the model's own IR %+.1f dB, 500 ms long %+.1f dB, with notches %+.1f dB; "
                                            "IR LEVEL -6: %+.1f dB", same, longOne, notched, turned));
            for (auto* f : { &fModel, &fLong, &fComb })
                f->deleteFile();
        }
    }

    void testSceneNames()
    {
        std::printf ("\nScenes: names, and the factory presets' own scenes\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        const auto problems = pm.factorySceneProblems();
        check (problems.isEmpty(), "factory scenes only change scene parameters, every one is named" + (problems.isEmpty() ? juce::String() : ": " + problems.joinIntoString (", ")));

        // a factory preset with scenes: they load named and differ where they should, the preset stays clean
        pm.loadPreset ("Modern Rhythm");
        const float gateA = p.getAPVTS().getRawParameterValue (ParamIDs::inGate)->load();
        const float outA = p.getAPVTS().getRawParameterValue (ParamIDs::output)->load();
        check (pm.getSceneName (0) == "RHYTHM" && pm.getSceneName (2) == "BREAKDOWN" && pm.isSceneUsed (3) && ! pm.isDirty(),
               "Modern Rhythm loads its scenes named: " + pm.getSceneName (0) + ", " + pm.getSceneName (1) + ", " + pm.getSceneName (2) + ", " + pm.getSceneName (3));
        pm.selectScene (2);
        const float gateC = p.getAPVTS().getRawParameterValue (ParamIDs::inGate)->load();
        pm.selectScene (1);
        const float outB = p.getAPVTS().getRawParameterValue (ParamIDs::output)->load();
        const auto trimIt = PresetManager::sceneLevelTrims().find ("Modern Rhythm/B");
        const float trimB = trimIt != PresetManager::sceneLevelTrims().end() ? trimIt->second : 0.0f;
        check (gateC > gateA + 1.0f && std::abs (outB - outA - trimB) < 0.05f && ! pm.isDirty(),
               juce::String::formatted ("BREAKDOWN closes the gate harder (%.0f vs %.0f), LEAD's VOLUME carries its level trim (%+.1f dB); switching keeps it clean",
                                        gateC, gateA, outB - outA));

        // names travel with a user preset and with the session
        pm.selectScene (0);
        pm.setSceneName (3, "  outro solo with a very long name ");
        check (pm.isDirty() && pm.getSceneName (3) == juce::String ("OUTRO SOLO WITH").substring (0, PresetManager::kMaxSceneName),
               "a rename makes the preset dirty; names are trimmed, upper case, at most 14 characters: " + pm.getSceneName (3));
        pm.saveUserPreset ("Scene Name Test");
        SwarmnessAudioProcessor q;
        q.getPresetManager().loadPreset ("Scene Name Test");
        check (q.getPresetManager().getSceneName (3) == pm.getSceneName (3) && q.getPresetManager().getSceneName (2) == "BREAKDOWN",
               "a user preset keeps the scene names");
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        SwarmnessAudioProcessor r;
        r.setStateInformation (mb.getData(), (int) mb.getSize());
        check (r.getPresetManager().getSceneName (3) == pm.getSceneName (3) && r.getPresetManager().getSceneName (0) == "RHYTHM",
               "the session keeps the scene names");
        pm.deleteUserPreset ("Scene Name Test");

        // a preset without scenes: no names left over from the one before
        pm.loadPreset ("Init");
        check (pm.getSceneName (0).isEmpty() && pm.getSceneName (2).isEmpty() && ! pm.isSceneUsed (2), "Init: no scenes, no names");

        // the effects-only copies keep the scenes but never switch an amp on
        bool ampFree = true;
        for (const auto& name : pm.getFactoryPresetNames ("Effects only - no amp"))
        {
            pm.loadPreset (name);
            for (int k = 0; k < PresetManager::kScenes; ++k)
            {
                pm.selectScene (k);
                ampFree = ampFree && p.getAPVTS().getRawParameterValue (ParamIDs::ampOn)->load() < 0.5f;
            }
        }
        check (ampFree, "effects-only presets: no scene switches the amp on");

        // every named factory scene plays: finite, under the output limiter's ceiling
        {
            const double sr = 48000.0;
            auto guitar = makeGuitar (sr, (int) sr);
            int played = 0;
            juce::StringArray bad;
            for (const auto& [name, names] : pm.factoryPresetScenes())
                for (int k = 0; k < PresetManager::kScenes; ++k)
                {
                    if (names[(size_t) k].isEmpty())
                        continue;
                    SwarmnessAudioProcessor q;
                    q.getPresetManager().loadPreset (name);
                    q.getPresetManager().selectScene (k);
                    auto out = render (q, guitar, sr, 256);
                    ++played;
                    if (! allFinite (out) || out.getMagnitude (0, out.getNumSamples()) > 1.0f)
                        bad.add (name + " / " + names[(size_t) k]);
                }
            check (bad.isEmpty() && played > 60, juce::String::formatted ("all %d named factory scenes play finite and under the ceiling", played)
                                                  + (bad.isEmpty() ? juce::String() : ": " + bad.joinIntoString (", ")));
        }
    }

    void testFavourites()
    {
        std::printf ("\nPreset favourites: kept in the presets folder, only presets that exist\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        for (const auto& n : pm.getFavourites()) pm.setFavourite (n, false);
        pm.setFavourite ("Hard Rock Stack", true);
        pm.setFavourite ("Hive Collapse", true);
        pm.setFavourite ("Hard Rock Stack", true);   // twice: still once
        SwarmnessAudioProcessor q;   // another instance reads the same file
        const auto favs = q.getPresetManager().getFavourites();
        check (favs.size() == 2 && favs.contains ("Hard Rock Stack") && favs.contains ("Hive Collapse") && q.getPresetManager().isFavourite ("Hive Collapse"),
               "two favourites, stored once each, seen by another instance: " + favs.joinIntoString (", "));
        PresetManager::getPresetsDirectory().getChildFile ("favourites.txt").appendText ("No Such Preset\n");
        check (! pm.getFavourites().contains ("No Such Preset"), "a favourite that is not a preset (deleted, renamed) is not listed");
        pm.setFavourite ("Hard Rock Stack", false);
        check (! pm.isFavourite ("Hard Rock Stack") && pm.isFavourite ("Hive Collapse"), "un-starring removes just that one");
        pm.setFavourite ("Hive Collapse", false);
    }

    void testGolden()
    {
        std::printf ("\nGolden renders: the key presets sound as pinned (Tests/golden/presets.json)\n");
        const auto pinned = juce::JSON::parse (goldenFile());
        if (! check (pinned.isObject(), "the golden file is there: " + goldenFile().getFullPathName()))
            return;
        for (auto* name : goldenPresets)
        {
            const auto want = pinned[name];
            if (! check (want.isObject(), juce::String ("pinned: ") + name))
                continue;
            const auto got = measureGolden (name);
            const double dRms = (double) got["rms"] - (double) want["rms"], dCrest = (double) got["crest"] - (double) want["crest"];
            const double dLegato = (double) got["legato"] - (double) want["legato"];
            double worst = 0.0;
            int worstBand = 0;
            for (int b = 0; b < (int) std::size (goldenBands); ++b)
            {
                const double d = (double) got["bands"][b] - (double) want["bands"][b];
                if (std::abs (d) > std::abs (worst)) { worst = d; worstBand = b; }
            }
            check (std::abs (dRms) < 1.0 && std::abs (dCrest) < 1.5 && std::abs (worst) < 1.5 && std::abs (dLegato) < 2.0,
                   juce::String::formatted ("%-14s level %+.2f dB, crest %+.2f, spectrum %+.2f dB at %.0f Hz, legato %+.2f dB vs pinned",
                                            name, dRms, dCrest, worst, goldenBands[worstBand], dLegato));
        }
    }

    //==============================================================================
    /** One AMP / CAB block on its own (no chain), 48 kHz. */
    juce::AudioBuffer<float> renderAmp (const AmpBlock::Settings& s, const juce::AudioBuffer<float>& input, AmpBlock* use = nullptr)
    {
        AmpBlock local;
        AmpBlock& a = use != nullptr ? *use : local;
        if (use == nullptr)
            a.prepare (48000.0, 256);
        a.setParams (s);
        juce::AudioBuffer<float> out (input);
        for (int start = 0; start < out.getNumSamples(); start += 256)
        {
            const int n = juce::jmin (256, out.getNumSamples() - start);
            float* ptr[2] { out.getWritePointer (0, start), out.getWritePointer (1, start) };
            a.process (ptr, 2, n);
        }
        return out;
    }

    juce::File namExample (const char* name)
    {
       #ifdef SWARMNESS_NAM_EXAMPLES
        return juce::File (SWARMNESS_NAM_EXAMPLES).getChildFile (name);
       #else
        juce::ignoreUnused (name);
        return {};
       #endif
    }

    void testAmp()
    {
        std::printf ("\nAMP: channels, CHARACTER, tone stack, gain, NAM\n");
        {
            // BRIT is the British master-volume circuit built from real parts (fitted to a capture with every value held to
            // what real amps use): no 'voice' EQ, no gain ahead of the input, a cold-biased second stage, the stock-ish stack
            const auto b = ampsim::reference (1);
            auto within = [] (float v, float lo, float hi) { return v >= lo && v <= hi; };
            bool parts = b.voiceDb == 0.0f && b.inDb == 0.0f && b.st[1].fb >= 0.99f && within (b.st[1].Rk, 6.8e3f, 15e3f)
                      && within (b.R1, 150e3f, 350e3f) && within (b.R3, 15e3f, 35e3f) && within (b.R4, 22e3f, 56e3f)
                      && within (b.C1, 250e-12f, 700e-12f) && within (b.C2, 10e-9f, 47e-9f) && within (b.C3, 10e-9f, 47e-9f)
                      && b.xfLp >= 8000.0f && within (b.gridKg, 1e-4f, 1e-3f);
            for (const auto& st : b.st)
                if (st.type != 0)
                    parts = parts && within (st.Rk, 600.0f, 15e3f) && within (st.Rs, 10e3f, 500e3f) && st.lpHz >= 5000.0f
                                  && within (st.cathDb, -15.0f, 0.0f) && within (st.div, 0.1f, 1.0f);
            check (parts, juce::String::formatted ("BRIT is built from real parts (voice %+.1f dB, input %+.1f dB, V1b cathode %.0f, stack %.0fk / %.0fk / %.0fk)",
                                                   b.voiceDb, b.inDb, b.st[1].Rk, b.R1 / 1e3f, b.R3 / 1e3f, b.R4 / 1e3f));
        }
        const double sr = 48000.0;
        auto guitar = makeGuitar (sr, 48000);

        // FMV tone stack: the passive circuit's classic shape
        {
            const float lo = AmpBlock::toneStackDb (AmpBlock::clean, 0.5f, 0.5f, 0.5f, 100.0f);
            const float midDip = AmpBlock::toneStackDb (AmpBlock::clean, 0.5f, 0.5f, 0.5f, 500.0f);
            const float hi = AmpBlock::toneStackDb (AmpBlock::clean, 0.5f, 0.5f, 0.5f, 5000.0f);
            check (midDip < lo - 3.0f && midDip < hi - 3.0f,
                   juce::String::formatted ("CLEAN stack at noon: scooped mids (100 Hz %.1f, 500 Hz %.1f, 5 kHz %.1f dB)", lo, midDip, hi));
            const float bassUp = AmpBlock::toneStackDb (AmpBlock::crunch, 1.0f, 0.5f, 0.5f, 80.0f)
                               - AmpBlock::toneStackDb (AmpBlock::crunch, 0.0f, 0.5f, 0.5f, 80.0f);
            const float trebleUp = AmpBlock::toneStackDb (AmpBlock::crunch, 0.5f, 0.5f, 1.0f, 4000.0f)
                                 - AmpBlock::toneStackDb (AmpBlock::crunch, 0.5f, 0.5f, 0.0f, 4000.0f);
            const float midUp = AmpBlock::toneStackDb (AmpBlock::lead, 0.5f, 1.0f, 0.5f, 600.0f)
                              - AmpBlock::toneStackDb (AmpBlock::lead, 0.5f, 0.0f, 0.5f, 600.0f);
            check (bassUp > 6.0f && trebleUp > 6.0f && midUp > 6.0f,
                   juce::String::formatted ("BASS / TREBLE / MID ranges: %.1f / %.1f / %.1f dB", bassUp, trebleUp, midUp));
        }

        // The three channel amps (CLEAN = VELVET, CRUNCH = BRIT, LEAD = STEEL): bounded, level-matched
        double minDb = 1e9, maxDb = -1e9;
        for (int chn = 0; chn < 3; ++chn)
            {
                AmpBlock::Settings s;
                s.on = true;
                s.channel = chn;
                auto out = renderAmp (s, guitar);
                const double db = juce::Decibels::gainToDecibels (out.getRMSLevel (0, 4800, 43200));
                minDb = juce::jmin (minDb, db);
                maxDb = juce::jmax (maxDb, db);
                check (allFinite (out) && out.getMagnitude (0, 0, out.getNumSamples()) < 2.0f,
                       juce::String::formatted ("%-6s: bounded, %.1f dB RMS", AmpBlock::channelModel (chn), db));
            }
        check (maxDb - minDb < 3.0, juce::String::formatted ("the three amps at noon within %.1f dB of each other", maxDb - minDb));

        auto harmonics = [&] (int chn, float gain)
        {
            AmpBlock::Settings s;
            s.on = true;
            s.channel = chn;
            s.gain = gain;
            auto out = renderAmp (s, makeSine (sr, 24000, 110.0, 0.1f));
            return toneDb (out, sr, 330.0, 12000, 9600) - toneDb (out, sr, 110.0, 12000, 9600);
        };
        const double cleanLow = harmonics (AmpBlock::clean, 0.2f), leadHigh = harmonics (AmpBlock::lead, 0.9f);
        check (leadHigh > cleanLow + 15.0, juce::String::formatted ("3rd harmonic: CLEAN low gain %.1f dB, LEAD high gain %.1f dB", cleanLow, leadHigh));

        // The knobs act like the real circuit: PRESENCE / DEPTH take feedback away at the top / bottom,
        // MASTER pushes the power amp, MID moves the stack's scoop
        {
            auto sineDb = [&] (AmpBlock::Settings st, double hz, float amp)
            {
                auto out = renderAmp (st, makeSine (sr, 24000, hz, amp));
                return toneDb (out, sr, hz, 12000, 9600);
            };
            AmpBlock::Settings st;
            st.on = true; st.channel = AmpBlock::lead; st.gain = 0.0f;
            auto withKnob = [&] (float AmpBlock::Settings::* knob, float v) { auto t = st; t.*knob = v; return t; };
            const double pres = sineDb (withKnob (&AmpBlock::Settings::presence, 1.0f), 5000.0, 0.02f) - sineDb (withKnob (&AmpBlock::Settings::presence, 0.0f), 5000.0, 0.02f);
            const double depth = sineDb (withKnob (&AmpBlock::Settings::depth, 1.0f), 85.0, 0.02f) - sineDb (withKnob (&AmpBlock::Settings::depth, 0.0f), 85.0, 0.02f);
            const double midRef = sineDb (withKnob (&AmpBlock::Settings::mid, 1.0f), 600.0, 0.02f) - sineDb (withKnob (&AmpBlock::Settings::mid, 0.0f), 600.0, 0.02f);
            check (pres > 4.0 && depth > 4.0 && midRef > 6.0,
                   juce::String::formatted ("STEEL: PRESENCE +%.1f dB at 5 kHz, DEPTH +%.1f dB at 85 Hz, MID +%.1f dB at 600 Hz", pres, depth, midRef));
            // MASTER: the power amp breaks up as it goes up (clean preamp)
            AmpBlock::Settings cl;
            cl.on = true; cl.channel = AmpBlock::clean; cl.gain = 0.35f;
            auto h3At = [&] (float master)
            {
                auto t = cl; t.master = master;
                auto out = renderAmp (t, makeSine (sr, 24000, 110.0, 0.1f));
                return toneDb (out, sr, 330.0, 12000, 9600) - toneDb (out, sr, 110.0, 12000, 9600);
            };
            const double low = h3At (0.3f), high = h3At (1.0f);
            check (high > low + 15.0, juce::String::formatted ("VELVET: MASTER 3 -> 10 = power-amp breakup (3rd harmonic %.1f -> %.1f dB)", low, high));
            // Responsive: turning the guitar down cleans a crunch amp up
            AmpBlock::Settings cr;
            cr.on = true; cr.channel = AmpBlock::crunch; cr.gain = 0.5f;
            auto h3In = [&] (float amp)
            {
                auto out = renderAmp (cr, makeSine (sr, 24000, 110.0, amp));
                return toneDb (out, sr, 330.0, 12000, 9600) - toneDb (out, sr, 110.0, 12000, 9600);
            };
            const double hard = h3In (0.2f), soft = h3In (0.0125f);
            check (soft < hard - 15.0, juce::String::formatted ("BRIT cleans up with the guitar's volume: 3rd harmonic %.1f dB at full, %.1f dB at -24 dB", hard, soft));
        }

        // Off = untouched; on / off without clicks
        {
            AmpBlock::Settings s;
            auto out = renderAmp (s, guitar);
            const int look = (int) std::round (AmpBlock::kGateLookaheadSeconds * 48000.0);
            check (nullDb (out, guitar, look, 0, guitar.getNumSamples()) < -200.0, "off: bit-transparent (behind the gate's lookahead)");
        }

        // GATE silences the hiss between notes, keeps the notes
        {
            juce::AudioBuffer<float> in (2, 48000);
            juce::Random rng (3);
            for (int i = 0; i < in.getNumSamples(); ++i)
            {
                const float noise = 0.0005f * (rng.nextFloat() - 0.5f);
                const float note = i < 12000 ? 0.2f * (float) std::sin (juce::MathConstants<double>::twoPi * 110.0 * i / sr) : 0.0f;
                in.setSample (0, i, note + noise);
                in.setSample (1, i, note + noise);
            }
            AmpBlock::Settings s;
            s.on = true;
            s.channel = AmpBlock::lead;
            s.gain = 0.9f;
            auto open = renderAmp (s, in);
            s.gate = 0.5f;
            auto gated = renderAmp (s, in);
            const double hissOpen = juce::Decibels::gainToDecibels (open.getRMSLevel (0, 30000, 18000));
            const double hissGated = juce::Decibels::gainToDecibels (gated.getRMSLevel (0, 30000, 18000) + 1e-9f);
            const double noteLoss = juce::Decibels::gainToDecibels (gated.getRMSLevel (0, 2000, 8000) / open.getRMSLevel (0, 2000, 8000));
            check (hissGated < hissOpen - 30.0 && std::abs (noteLoss) < 1.0,
                   juce::String::formatted ("GATE: hiss %.1f -> %.1f dB, the note keeps its level (%.2f dB)", hissOpen, hissGated, noteLoss));
        }

        // NAM: the example captures load and play (48 kHz model at 44.1 kHz: resampled)
        const auto wavenet = namExample ("wavenet.nam");
        if (wavenet.existsAsFile())
        {
            for (auto* file : { "wavenet.nam", "lstm.nam", "A2.nam" })
            {
                std::string err;
                auto model = NamModel::load (namExample (file).loadFileAsString().toStdString(), err);
                check (model != nullptr, juce::String ("NAM ") + file + " loads" + (model != nullptr ? " (" + juce::String (model->getArchitecture()) + ")" : ": " + juce::String (err)));
                if (model == nullptr) continue;
                for (double rate : { 48000.0, 44100.0 })
                {
                    AmpBlock a;
                    a.prepare (rate, 256);
                    std::string e2;
                    a.setNamModel (NamModel::load (namExample (file).loadFileAsString().toStdString(), e2));
                    AmpBlock::Settings s;
                    s.on = true;
                    s.channel = AmpBlock::nam;
                    auto in = makeGuitar (rate, (int) rate);
                    auto out = renderAmp (s, in, &a);
                    const double db = juce::Decibels::gainToDecibels (out.getRMSLevel (0, (int) (rate * 0.2), (int) (rate * 0.7)));
                    check (allFinite (out) && db > -60.0 && db < 6.0,
                           juce::String::formatted ("NAM %s at %.1f kHz: plays (%.1f dB RMS)", file, rate / 1000.0, db));
                }
            }
            // a sine through a capture at 44.1 kHz comes out at its pitch (the resampling is right)
            {
                AmpBlock a;
                a.prepare (44100.0, 256);
                std::string e;
                a.setNamModel (NamModel::load (wavenet.loadFileAsString().toStdString(), e));
                AmpBlock::Settings s;
                s.on = true;
                s.channel = AmpBlock::nam;
                auto out = renderAmp (s, makeSine (44100.0, 44100, 440.0, 0.1f), &a);
                double purity = 0.0;
                const double f = dominantFrequency (out, 44100.0, 22050, purity);
                check (std::abs (f - 440.0) < 2.0, juce::String::formatted ("NAM at 44.1 kHz: 440 Hz in -> %.1f Hz out", f));
            }
            // A2: shown as A2, both sizes (Full / Lite) play
            {
                std::string e;
                auto m = NamModel::load (namExample ("A2.nam").loadFileAsString().toStdString(), e);
                check (m != nullptr && m->getArchitecture() == "A2" && m->isSlimmable(), "A2 capture: recognised as A2, slimmable");
                double lvl[2] {};
                for (int k = 0; k < 2; ++k)
                {
                    AmpBlock a;
                    a.prepare (48000.0, 256);
                    a.setNamSize (k == 0 ? 1.0 : 0.0);
                    std::string e2;
                    a.setNamModel (NamModel::load (namExample ("A2.nam").loadFileAsString().toStdString(), e2));
                    AmpBlock::Settings s;
                    s.on = true;
                    s.channel = AmpBlock::nam;
                    auto out = renderAmp (s, makeGuitar (48000.0, 48000), &a);
                    lvl[k] = allFinite (out) ? juce::Decibels::gainToDecibels (out.getRMSLevel (0, 9600, 24000)) : -999.0;
                }
                check (lvl[0] > -60.0 && lvl[1] > -60.0 && std::abs (lvl[0] - lvl[1]) < 6.0,
                       juce::String::formatted ("A2 Full %.1f dB RMS, Lite %.1f dB RMS", lvl[0], lvl[1]));
            }
            // NAM's own knobs: 5 = neutral, OUTPUT is a clean gain, INPUT drives it, the amp's knobs don't touch it
            {
                auto run = [&] (std::function<void (AmpBlock::Settings&)> f)
                {
                    AmpBlock a;
                    a.prepare (48000.0, 256);
                    std::string e;
                    a.setNamModel (NamModel::load (wavenet.loadFileAsString().toStdString(), e));
                    AmpBlock::Settings s;
                    s.on = true;
                    s.channel = AmpBlock::nam;
                    f (s);
                    auto out = renderAmp (s, makeGuitar (48000.0, 48000), &a);
                    return juce::Decibels::gainToDecibels (out.getRMSLevel (0, 9600, 24000));
                };
                const double ref = run ([] (AmpBlock::Settings&) {});
                const double ampKnobs = run ([] (AmpBlock::Settings& s) { s.gain = 0.0f; s.bass = 0.0f; s.treble = 1.0f; s.master = 0.0f; });
                const double outUp = run ([] (AmpBlock::Settings& s) { s.namOutput = 0.5f + 6.0f / 36.0f; });
                const double inDown = run ([] (AmpBlock::Settings& s) { s.namInput = 0.0f; });
                const double bassDown = run ([] (AmpBlock::Settings& s) { s.namBass = 0.0f; });
                check (std::abs (ampKnobs - ref) < 0.01, juce::String::formatted ("NAM ignores the amp models' knobs (%.2f dB)", ampKnobs - ref));
                check (std::abs (outUp - ref - 6.0) < 0.1, juce::String::formatted ("NAM OUTPUT +6 dB: %+.2f dB", outUp - ref));
                check (inDown < ref - 3.0, juce::String::formatted ("NAM INPUT at 0: %+.1f dB", inDown - ref));
                check (bassDown < ref - 0.5, juce::String::formatted ("NAM BASS at 0: %+.1f dB", bassDown - ref));
            }
            // through the processor: file, description, session round trip
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                const auto err = p.loadNamModel (wavenet);
                check (err.isEmpty(), "processor loads a .nam: " + (err.isEmpty() ? p.getNamModelDescription() : err));
                juce::MemoryBlock mb;
                p.getStateInformation (mb);
                SwarmnessAudioProcessor q;
                q.setStateInformation (mb.getData(), (int) mb.getSize());
                check (q.getNamModelFile() == wavenet, "NAM capture path saved with the session");
                check (p.loadNamModel (juce::File::createTempFile (".nam")).isNotEmpty(), "a broken .nam is refused with a message");
            }
        }
        else
        {
            std::printf ("  (NAM example captures not found - skipped)\n");
        }
        for (int chn = 0; chn < 3; ++chn)
        {
            // the circuit models in real time at 48 kHz (LEAD at full gain = the most grid current)
            AmpBlock a;
            a.prepare (48000.0, 128);
            AmpBlock::Settings s;
            s.on = true;
            s.channel = chn;
            s.gain = 0.9f;
            s.master = 0.8f;
            a.setParams (s);
            auto in = makeGuitar (48000.0, 48000 * 5);
            const auto t0 = std::chrono::steady_clock::now();
            for (int start = 0; start < in.getNumSamples(); start += 128)
            {
                float* ptr[2] { in.getWritePointer (0, start), in.getWritePointer (1, start) };
                a.process (ptr, 2, 128);
            }
            const double load = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 5.0 * 100.0;
            check (load < 20.0 * kPerfSlack, juce::String::formatted ("%s circuit model: %.1f%% of one core", ParamChoices::ampChannels[chn].toRawUTF8(), load));
        }
        {
            // TONE3000 sign-in pieces: PKCE S256 challenge, base64url, the browser's callback
            check (Tone3000::codeChallengeFor ("dBjftJeZ4CVP-mJ92IjGp3Ioq6Y0t4kEFzr1LVgsQJ0") == "_3BvrKfwzKcl7_-QgZsEYWs6xAgHEnw4Cu02jEYfy2I",
                   "TONE3000: PKCE S256 code challenge");
            const auto q = Tone3000::parseQuery ("GET /callback?code=ab%2Fc&state=xyz&tone_id=42 HTTP/1.1");
            check (q["__path"] == "/callback" && q["code"] == "ab/c" && q["state"] == "xyz" && q["tone_id"] == "42",
                   "TONE3000: callback query parsed");
            check (Tone3000::redirectUri() == "http://127.0.0.1:43167/callback", "TONE3000: loopback redirect " + Tone3000::redirectUri());
        }
        const auto a2 = namExample ("A2.nam");
        if (a2.existsAsFile())
        {
            // a full-size current capture, in real time at 48 kHz
            AmpBlock a;
            a.prepare (48000.0, 128);
            std::string e;
            a.setNamModel (NamModel::load (a2.loadFileAsString().toStdString(), e));
            AmpBlock::Settings s;
            s.on = true;
            s.channel = AmpBlock::nam;
            a.setParams (s);
            auto in = makeGuitar (48000.0, 48000 * 5);
            const auto t0 = std::chrono::steady_clock::now();
            for (int start = 0; start < in.getNumSamples(); start += 128)
            {
                float* ptr[2] { in.getWritePointer (0, start), in.getWritePointer (1, start) };
                a.process (ptr, 2, 128);
            }
            const double load = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 5.0 * 100.0;
            check (load < 20.0 * kPerfSlack, juce::String::formatted ("NAM A2 capture: %.1f%% of one core", load));
        }
    }

    void testCab()
    {
        std::printf ("\nCAB: modelled cabinets, MIC, DISTANCE, IR\n");
        // the modelled responses: a speaker's band, the mic moves the top
        for (int t = 0; t < (int) CabBlock::ir; ++t)
        {
            // a 1/3-octave average (the curve carries each speaker's breakup ripple)
            auto avg = [t] (float hz)
            {
                float sum = 0.0f;
                for (int k = -3; k <= 3; ++k) sum += CabBlock::responseDb (t, 0.3f, 0.2f, hz * std::pow (2.0f, (float) k / 18.0f));
                return sum / 7.0f;
            };
            const float low = avg (40.0f), top = avg (10000.0f), pres = avg (2200.0f);
            check (low < -3.0f && top < -20.0f && pres > -7.0f,
                   juce::String::formatted ("%s: 40 Hz %.1f dB, 2.2 kHz %.1f dB, 10 kHz %.1f dB", ParamChoices::cabTypes[t].toRawUTF8(), low, pres, top));
        }
        const float cap = CabBlock::responseDb (CabBlock::modern4x12, 0.0f, 0.2f, 4000.0f);
        const float edge = CabBlock::responseDb (CabBlock::modern4x12, 1.0f, 0.2f, 4000.0f);
        check (edge < cap - 6.0f, juce::String::formatted ("MIC: cap %.1f dB vs edge %.1f dB at 4 kHz", cap, edge));
        const float close = CabBlock::responseDb (CabBlock::modern4x12, 0.3f, 0.0f, 120.0f);
        const float far = CabBlock::responseDb (CabBlock::modern4x12, 0.3f, 1.0f, 120.0f);
        check (close > far + 2.0f, juce::String::formatted ("DISTANCE: proximity bass %.1f dB close vs %.1f dB far", close, far));

        // the minimum-phase IR: energy up front, response matches the design
        {
            auto ir = CabBlock::designIR (CabBlock::modern4x12, 0.3f, 0.0f, 48000.0);
            const double early = ir.getRMSLevel (0, 0, 96), late = ir.getRMSLevel (0, 960, ir.getNumSamples() - 960);
            check (early > late * 10.0, juce::String::formatted ("IR is minimum phase (first 2 ms %.1f dB above the rest)", juce::Decibels::gainToDecibels (early / late)));
        }

        // through the processor: AMP + CAB on the default chain
        const double sr = 48000.0;
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::cabOn, 1.0f);
            p.prepareToPlay (sr, 256);
            auto noise = juce::AudioBuffer<float> (2, 48000);
            juce::Random rng (9);
            for (int i = 0; i < noise.getNumSamples(); ++i)
            {
                const float v = 0.2f * (rng.nextFloat() - 0.5f);
                noise.setSample (0, i, v);
                noise.setSample (1, i, v);
            }
            juce::AudioBuffer<float> out;
            for (int k = 0; k < 20; ++k)   // the convolution loads the IR on its own thread
            {
                out = render (p, noise, sr, 256);
                if (toneDb (out, sr, 9000.0, 24000, 16384) < toneDb (noise, sr, 9000.0, 24000, 16384) - 15.0) break;
                juce::Thread::sleep (20);
            }
            const double top = toneDb (out, sr, 9000.0, 24000, 16384) - toneDb (noise, sr, 9000.0, 24000, 16384);
            const double mid = toneDb (out, sr, 1500.0, 24000, 16384) - toneDb (noise, sr, 1500.0, 24000, 16384);
            check (top < -15.0 && std::abs (mid) < 8.0, juce::String::formatted ("CAB on: 9 kHz %.1f dB, 1.5 kHz %.1f dB", top, mid));
        }
        {
            // a loaded IR (a short decaying click) replaces the model
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (1, 2400);
                ir.clear();
                for (int i = 0; i < 2400; ++i)
                    ir.setSample (0, i, (i % 7 == 0 ? 1.0f : -0.3f) * std::exp (-i / 200.0f));
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = irFile.createOutputStream();
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
                w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            SwarmnessAudioProcessor p;
            resetToInit (p);
            const auto err = p.loadCabIR (irFile);
            check (err.isEmpty(), "CAB IR loads: " + (err.isEmpty() ? p.getCabIRDescription() : err));
            juce::MemoryBlock mb;
            p.getStateInformation (mb);
            SwarmnessAudioProcessor q;
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (q.getCabIRFile() == irFile, "CAB IR path saved with the session");
            irFile.deleteFile();
        }
        {
            // an IR loaded while the plug-in is running (as in a DAW) takes over from the modelled cabinet
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (1, 4800);
                ir.clear();
                ir.setSample (0, 0, 1.0f);
                ir.setSample (0, 2400, 0.8f);   // a clear echo at 50 ms: nothing like a cabinet
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = irFile.createOutputStream();
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
                w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::cabOn, 1.0f);
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            auto block = [&] (bool click)
            {
                juce::AudioBuffer<float> b (2, 256);
                b.clear();
                if (click) { b.setSample (0, 0, 0.5f); b.setSample (1, 0, 0.5f); }
                p.processBlock (b, midi);
                return b;
            };
            for (int k = 0; k < 40; ++k) block (false);
            const auto err = p.loadCabIR (irFile);
            setParam (p, ParamIDs::cabType, (float) CabBlock::ir);
            for (int k = 0; k < 40; ++k) { block (false); juce::Thread::sleep (5); }
            // a click, then look for the echo 2400 samples later
            juce::AudioBuffer<float> out (2, 256 * 16);
            for (int k = 0; k < 16; ++k)
                out.copyFrom (0, k * 256, block (k == 0), 0, 0, 256);
            int at = 0;   // the plug-in's latency
            for (int i = 0; i < 256; ++i)
                if (std::abs (out.getSample (0, i)) > std::abs (out.getSample (0, at))) at = i;
            const float direct = std::abs (out.getSample (0, at)), echo = out.getMagnitude (0, at + 2400 - 4, 9);
            check (err.isEmpty() && echo > 0.3f * direct && direct > 0.0f,
                   juce::String::formatted ("IR loaded while running plays (direct %.3f, its echo at 50 ms %.3f)", direct, echo));
            irFile.deleteFile();
        }
        {
            // two IR slots: MIX blends them, B is time-aligned to A (no comb filter), INV B flips B
            juce::AudioBuffer<float> a (1, 2400), b (1, 2400);
            a.clear(); b.clear();
            juce::Random rng (3);
            for (int i = 48; i < 2400; ++i)
            {
                const float v = (rng.nextFloat() - 0.5f) * std::exp (-(i - 48) / 200.0f);
                a.setSample (0, i, v);
                if (i + 30 < 2400) b.setSample (0, i + 30, v);   // the same cabinet, 30 samples later (a mic further back)
            }
            auto run = [&] (float mix, bool inv, bool withB)
            {
                CabBlock cb;
                CabBlock::Settings st;
                st.on = true; st.type = CabBlock::ir; st.lowCutHz = 20.0f; st.highCutHz = 20000.0f;
                cb.setParams (st);
                cb.setUserIR (juce::AudioBuffer<float> (a), 48000.0, 0);
                if (withB) cb.setUserIR (juce::AudioBuffer<float> (b), 48000.0, 1);
                cb.setUserMix (mix, inv);
                cb.prepare (48000.0, 256);
                juce::AudioBuffer<float> x (2, 4096);
                x.clear();
                x.setSample (0, 0, 1.0f); x.setSample (1, 0, 1.0f);
                for (int start = 0; start < 4096; start += 256)
                {
                    float* ptr[2] { x.getWritePointer (0, start), x.getWritePointer (1, start) };
                    cb.process (ptr, 2, 256);
                }
                return x;
            };
            const auto onlyA = run (0.5f, false, false), blend = run (0.5f, false, true), allB = run (1.0f, false, true);
            const auto inverted = run (0.5f, true, true);
            // aligned and levelled, the blend of a cabinet with its own delayed copy is that cabinet
            const double blendVsA = nullDb (blend, onlyA, 0, 0, 4096);
            const double bVsA = nullDb (allB, onlyA, 0, 0, 4096);
            const double invLevel = juce::Decibels::gainToDecibels (inverted.getRMSLevel (0, 0, 4096) / (onlyA.getRMSLevel (0, 0, 4096) + 1.0e-12f));
            check (blendVsA < -40.0 && bVsA < -40.0 && invLevel < -40.0,
                   juce::String::formatted ("IR A / B: B aligned to A (blend %.0f dB, B alone %.0f dB off A), INV B cancels (%.0f dB)",
                                            blendVsA, bVsA, invLevel));
        }
        {
            // IR resampling keeps the top octave (a linear interpolator loses 1-2 dB there)
            juce::AudioBuffer<float> src (1, 4410);
            juce::Random rng (5);
            for (int i = 0; i < src.getNumSamples(); ++i)
                src.setSample (0, i, i < 64 ? 0.0f : (rng.nextFloat() - 0.5f) * std::exp (-(i - 64) / 300.0f));   // files keep ~1 ms before the sound
            auto magDb = [] (const juce::AudioBuffer<float>& h, double rate, double hz)
            {
                std::complex<double> acc;
                for (int i = 0; i < h.getNumSamples(); ++i)
                    acc += (double) h.getSample (0, i) * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * i / rate);
                return 20.0 * std::log10 (std::abs (acc) + 1.0e-12);
            };
            double worst = 0.0;
            for (double to : { 48000.0, 96000.0 })
            {
                const auto up = irtools::resample (src, 44100.0, to);
                const auto back = irtools::resample (up, to, 44100.0);
                for (double hz : { 100.0, 1000.0, 8000.0, 12000.0, 16000.0 })
                    worst = juce::jmax (worst, std::abs (magDb (up, to, hz) - magDb (src, 44100.0, hz)),
                                        std::abs (magDb (back, 44100.0, hz) - magDb (src, 44100.0, hz)));
            }
            check (worst < 0.15, juce::String::formatted ("IR resampling 44.1 <-> 48 / 96 kHz: within %.3f dB up to 16 kHz", worst));
        }
        {
            // a stereo IR plays in stereo, and a loaded IR is running from the very first block
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (2, 2205);
                for (int i = 0; i < ir.getNumSamples(); ++i)
                {
                    ir.setSample (0, i, (i % 5 == 0 ? 1.0f : -0.2f) * std::exp (-i / 150.0f));
                    ir.setSample (1, i, i < 20 ? 0.0f : (i % 3 == 0 ? 0.8f : -0.3f) * std::exp (-(i - 20) / 250.0f));
                }
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = irFile.createOutputStream();
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (24));
                w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::cabOn, 1.0f);
            setParam (p, ParamIDs::cabType, (float) CabBlock::ir);
            const auto err = p.loadCabIR (irFile);
            check (err.isEmpty() && p.getCabIRDescription().contains ("stereo"), "stereo CAB IR: " + (err.isEmpty() ? p.getCabIRDescription() : err));
            juce::AudioBuffer<float> click (2, 4800);
            click.clear();
            click.setSample (0, 100, 0.5f);
            click.setSample (1, 100, 0.5f);
            const auto out = render (p, click, sr, 256);   // no waiting for a background thread
            double diff = 0.0, tail = 0.0;
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                diff += std::pow (out.getSample (0, i) - out.getSample (1, i), 2.0);
                if (i > 400) tail += std::pow (out.getSample (0, i), 2.0);
            }
            check (diff > 1.0e-4 && tail > 1.0e-6,
                   juce::String::formatted ("stereo IR: left and right differ (%.1f dB), the IR rings from the first block (tail %.1f dB)",
                                            10.0 * std::log10 (diff + 1.0e-20), 10.0 * std::log10 (tail + 1.0e-20)));
            irFile.deleteFile();
        }
        {
            // the amp presets play at sane levels (the modelled cabinet IR loads on its own thread)
            auto guitar = makeGuitar (sr, 96000);
            double lo = 1e9, hi = -1e9;
            SwarmnessAudioProcessor probe;
            auto rigs = probe.getPresetManager().getFactoryPresetNames ("Heavy rhythm");
            rigs.addArray (probe.getPresetManager().getFactoryPresetNames ("Leads"));
            rigs.addArray (probe.getPresetManager().getFactoryPresetNames ("Clean & crunch"));
            check (rigs.size() >= 20, juce::String::formatted ("the rig presets are there (%d)", rigs.size()));
            for (const auto& name : rigs)
            {
                SwarmnessAudioProcessor p;
                p.getPresetManager().loadPreset (name);
                p.prepareToPlay (sr, 256);
                juce::Thread::sleep (60);
                auto out = render (p, guitar, sr, 256);
                const double db = juce::Decibels::gainToDecibels (out.getRMSLevel (0, 9600, 86400));
                lo = juce::jmin (lo, db); hi = juce::jmax (hi, db);
                std::printf ("    %-20s %6.1f dB RMS\n", name.toRawUTF8(), db);
            }
            check (lo > -30.0 && hi < -4.0, juce::String::formatted ("amp presets between %.1f and %.1f dB RMS", lo, hi));
        }
        {
            // old sessions / presets: AMP + CAB land right after HIVE
            PresetManager::ValueMap v { { Chain::slotIds[Chain::pitch], 50.0f } };
            PresetManager::migrateLegacyValues (v);
            check (v[Chain::slotIds[Chain::amp]] == 53.0f && v[Chain::slotIds[Chain::cab]] == 56.0f, "older presets: AMP and CAB follow HIVE");
            check (v[Chain::slotIds[Chain::drive]] == 53.0f, "older presets: WASP sits right in front of the AMP");
            PresetManager::ValueMap w { { Chain::slotIds[Chain::amp], 80.0f }, { Chain::laneIds[Chain::amp], 2.0f } };
            PresetManager::migrateLegacyValues (w);
            check (w[Chain::slotIds[Chain::drive]] == 80.0f && w[Chain::laneIds[Chain::drive]] == 2.0f, "v3.1 betas: WASP joins the AMP's slot and lane");
            std::array<float, Chain::numBlocks> slots {};
            for (int b = 0; b < Chain::numBlocks; ++b)
                slots[(size_t) b] = (float) Chain::defaultSlots[b];
            slots[Chain::amp] = slots[Chain::drive] = 80.0f;
            const auto order = Chain::orderFromSlots (slots);
            const auto at = [&] (int b) { return std::find (order.begin(), order.end(), b) - order.begin(); };
            check (at (Chain::drive) + 1 == at (Chain::amp), "same slot: WASP sorts right before the AMP");
        }
    }

    juce::AudioBuffer<float> renderWasp (const DriveBlock::Settings& s, const juce::AudioBuffer<float>& input, double sr = 48000.0)
    {
        DriveBlock d;
        d.prepare (sr, 256);
        d.setParams (s);
        d.reset();
        juce::AudioBuffer<float> out (input);
        for (int start = 0; start < out.getNumSamples(); start += 256)
        {
            const int n = juce::jmin (256, out.getNumSamples() - start);
            float* ptr[2] { out.getWritePointer (0, start), out.getWritePointer (1, start) };
            d.process (ptr, 2, n);
        }
        return out;
    }

    void testTuner()
    {
        std::printf ("\nTUNER\n");
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            float worst = 0.0f;
            for (double f : { 46.25, 55.0, 61.74, 82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 659.26 })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                p.prepareToPlay (sr, 256);
                p.getTuner().active.store (true);
                // a plucked-string-like tone: rich harmonics, a weak fundamental on the low strings
                juce::AudioBuffer<float> b (2, (int) (sr * 0.4));
                for (int i = 0; i < b.getNumSamples(); ++i)
                {
                    double v = 0.0;
                    for (int h = 1; h <= 12; ++h)
                        v += (h == 1 && f < 70.0 ? 0.3 : 1.0) / h * std::sin (juce::MathConstants<double>::twoPi * f * h * i / sr + h);
                    b.setSample (0, i, (float) (0.1 * v * std::exp (-i / sr * 2.0)));
                    b.setSample (1, i, b.getSample (0, i));
                }
                render (p, b, sr, 256);
                std::vector<float> w;
                p.getTuner().read (w, 2048);
                const auto est = TunerEstimate::estimate (w, p.getTuner().getRate());
                const auto r = TunerOverlay::read (est.hz, 440.0f);
                const auto want = TunerOverlay::read ((float) f, 440.0f);
                worst = juce::jmax (worst, r.midi == want.midi ? std::abs (r.cents - want.cents) : 999.0f);
            }
            check (worst < 1.5f, juce::String::formatted ("%.1f kHz: F#1 .. E5 read within %.2f cents", sr / 1000.0, worst));
        }
        {
            // low tunings: a real wound string - stiff (its partials run sharp), a weak fundamental, a strong 2nd / 3rd,
            // the upper partials dying first, a few cents sharp at the pick, slow beating. The note and the readout hold.
            struct Low { const char* name; double hz; int midi; };
            for (const Low low : { Low { "B0", 30.87, 23 }, Low { "E1", 41.20, 28 }, Low { "F#1", 46.25, 30 }, Low { "A1", 55.0, 33 }, Low { "B1", 61.74, 35 } })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                p.prepareToPlay (48000.0, 256);
                TunerOverlay t (p.getTuner());
                t.setBounds (0, 0, 1100, 800);
                t.open();
                juce::Random rng (5);
                const double sr = 48000.0, inharm = 2.5e-4;
                std::array<double, 24> phase {};
                int n = 0, lo = 99, hi = -99, notes = 0, ticks = 0;
                juce::MidiBuffer midi;
                for (int tick = 0; tick < 120; ++tick)   // 4 s
                {
                    juce::AudioBuffer<float> b (2, 1600);
                    for (int i = 0; i < b.getNumSamples(); ++i, ++n)
                    {
                        const double tt = n / sr;
                        const double glide = std::pow (2.0, 6.0 * std::exp (-tt / 0.25) / 1200.0);   // +6 cents at the pick
                        double v = 0.0;
                        for (int h = 1; h <= 24; ++h)
                        {
                            const double fh = low.hz * h * std::sqrt (1.0 + inharm * h * h) * glide;
                            phase[(size_t) h - 1] += juce::MathConstants<double>::twoPi * fh / sr;
                            const double amp = (h == 1 ? 0.25 : h == 2 ? 1.0 : h == 3 ? 0.8 : 1.2 / h) * std::exp (-tt * (0.3 + 0.12 * h))
                                               * (1.0 + 0.15 * std::sin (juce::MathConstants<double>::twoPi * 0.7 * h * tt));
                            v += amp * std::sin (phase[(size_t) h - 1] + h * 0.7);
                        }
                        const float sample = (float) (0.12 * v) + 0.002f * (rng.nextFloat() - 0.5f);
                        b.setSample (0, i, sample);
                        b.setSample (1, i, sample);
                    }
                    p.processBlock (b, midi);
                    t.timerCallbackForTests();
                    if (tick >= 30)   // after the first second
                    {
                        ++ticks;
                        notes += t.getMidi() == low.midi ? 1 : 0;
                        if (t.getMidi() == low.midi)
                        {
                            lo = juce::jmin (lo, t.getDisplayedCents());
                            hi = juce::jmax (hi, t.getDisplayedCents());
                        }
                    }
                }
                t.close();
                check (notes == ticks && hi - lo <= 1 && lo >= -1 && hi <= 1,
                       juce::String::formatted ("TUNER: a low %s string holds its note (%d / %d) and reads its fundamental: %+d..%+d cents", low.name, notes, ticks, lo, hi));
            }
        }
        {
            // steady: a held A2 4 cents sharp, with pick noise, read by the tuner window tick by tick
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.prepareToPlay (48000.0, 256);
            TunerOverlay t (p.getTuner());
            t.setBounds (0, 0, 1100, 800);
            t.open();
            juce::Random rng (11);
            const double f = 110.0 * std::pow (2.0, 4.0 / 1200.0);
            int n = 0, lo = 99, hi = -99, notes = 0;
            juce::MidiBuffer midi;
            for (int tick = 0; tick < 60; ++tick)
            {
                juce::AudioBuffer<float> b (2, 1600);   // 1/30 s
                for (int i = 0; i < b.getNumSamples(); ++i, ++n)
                {
                    double v = 0.0;
                    for (int h = 1; h <= 8; ++h)
                        v += 1.0 / h * std::sin (juce::MathConstants<double>::twoPi * f * h * n / 48000.0 + h);
                    const float s = (float) (0.08 * v * std::exp (-n / 48000.0 * 0.4)) + 0.004f * (rng.nextFloat() - 0.5f);
                    b.setSample (0, i, s);
                    b.setSample (1, i, s);
                }
                p.processBlock (b, midi);
                t.timerCallbackForTests();
                if (tick >= 20)
                {
                    lo = juce::jmin (lo, t.getDisplayedCents());
                    hi = juce::jmax (hi, t.getDisplayedCents());
                    notes += t.getMidi() == 45 ? 1 : 0;
                }
            }
            t.close();
            check (notes == 40 && hi - lo <= 1 && lo >= 3 && hi <= 5,
                   juce::String::formatted ("TUNER is steady: a held A2 +4 cents reads %+d..%+d cents, the note never flickers (%d / 40)", lo, hi, notes));
        }
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.getTuner().active.store (true);
            p.getTuner().mute.store (true);
            auto out = render (p, makeSine (48000.0, 24000, 220.0, 0.3f), 48000.0, 256);
            check (out.getMagnitude (0, 12000, 12000) < 1.0e-5f, "TUNER with MUTE: the output is silent");
        }
    }

    void testWasp()
    {
        std::printf ("\nWASP: overdrive (asymmetric hard clipping, ATTACK, BRIGHT, GATE)\n");
        const double sr = 48000.0;
        auto guitar = makeGuitar (sr, 48000);
       #ifdef SWARMNESS_NAM_EXAMPLES
        {
            // NAM mode: a pedal capture instead of the circuit, its own gain kept, INPUT / OUTPUT trims
            auto renderNam = [&] (DriveBlock::Settings s)
            {
                std::string e;
                DriveBlock d;
                d.prepare (sr, 256);
                d.setNamModel (NamModel::load (namExample ("A2.nam").loadFileAsString().toStdString(), e));
                d.setParams (s);
                d.reset();
                juce::AudioBuffer<float> out (guitar);
                for (int start = 0; start < out.getNumSamples(); start += 256)
                {
                    const int n = juce::jmin (256, out.getNumSamples() - start);
                    float* ptr[2] { out.getWritePointer (0, start), out.getWritePointer (1, start) };
                    d.process (ptr, 2, n);
                }
                return out;
            };
            DriveBlock::Settings s;
            s.on = true;
            s.nam = true;
            const auto base = renderNam (s);
            auto t = s; t.namOutput = 0.5f + 6.0f / 36.0f;
            const double outDb = juce::Decibels::gainToDecibels (renderNam (t).getRMSLevel (0, 9600, 38400) / base.getRMSLevel (0, 9600, 38400));
            auto w = s; w.nam = false;
            const double vsWasp = nullDb (base, renderWasp (w, guitar), 0, 9600, 38400);
            check (allFinite (base) && base.getRMSLevel (0, 9600, 38400) > 1.0e-3 && std::abs (outDb - 6.0) < 0.05 && vsWasp > -10.0,
                   juce::String::formatted ("NAM mode: the capture plays (%.1f dB), OUTPUT +6 dB = %+.2f dB, not the WASP circuit",
                                            juce::Decibels::gainToDecibels (base.getRMSLevel (0, 9600, 38400)), outDb));
            SwarmnessAudioProcessor p;
            const auto err = p.loadNamModel (namExample ("A2.nam"), true);
            juce::MemoryBlock mb;
            p.getStateInformation (mb);
            SwarmnessAudioProcessor q;
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (err.isEmpty() && q.getNamModelFile (true) == namExample ("A2.nam") && q.getNamModelFile (false) == juce::File(),
                   "NAM mode: the pedal capture is saved with the session (apart from the AMP's)");
        }
       #endif
        {
            DriveBlock::Settings s;
            auto out = renderWasp (s, guitar);
            const int look = (int) std::round (DriveBlock::kGateLookaheadSeconds * 48000.0);
            check (nullDb (out, guitar, look, 0, guitar.getNumSamples()) < -200.0, "off: bit-transparent (behind the gate's lookahead)");
        }
        DriveBlock::Settings s;
        s.on = true;
        const double inDb = juce::Decibels::gainToDecibels (guitar.getRMSLevel (0, 9600, 38400));
        for (float drive : { 0.0f, 0.3f, 0.6f, 1.0f })
        {
            auto t = s; t.drive = drive;
            auto out = renderWasp (t, guitar);
            const double db = juce::Decibels::gainToDecibels (out.getRMSLevel (0, 9600, 38400)) - inDb;
            check (allFinite (out) && std::abs (db) < 6.0, juce::String::formatted ("DRIVE %.0f, VOLUME 5: %+.1f dB vs the input", drive * 10.0f, db));
        }
        auto third = [&] (DriveBlock::Settings t, double hz, float amp)
        {
            auto out = renderWasp (t, makeSine (sr, 24000, hz, amp));
            return toneDb (out, sr, hz * 3.0, 12000, 9600) - toneDb (out, sr, hz, 12000, 9600);
        };
        {
            auto lo = s, hi = s; lo.drive = 0.0f; hi.drive = 1.0f;
            // DRIVE 0 still has gain (like the real pedal it grinds a little on a hot pick), but plays clean when soft
            const double a = third (lo, 220.0, 0.01f), b = third (hi, 220.0, 0.01f), c = third (hi, 220.0, 0.1f);
            check (a < -40.0 && b > a + 15.0 && c > -20.0,
                   juce::String::formatted ("3rd harmonic, soft: DRIVE 0 %.1f dB, DRIVE 10 %.1f dB; hot, DRIVE 10: %.1f dB", a, b, c));
        }
        auto toneAt = [&] (DriveBlock::Settings t, double hz)
        {
            auto out = renderWasp (t, makeSine (sr, 24000, hz, 0.01f));
            return toneDb (out, sr, hz, 12000, 9600);
        };
        {
            auto loose = s, tight = s; loose.attack = 0.0f; tight.attack = 1.0f;
            const double l = toneAt (loose, 80.0) - toneAt (loose, 1000.0), t = toneAt (tight, 80.0) - toneAt (tight, 1000.0);
            check (t < l - 15.0, juce::String::formatted ("ATTACK tightens the lows: 80 Hz vs 1 kHz %.1f dB -> %.1f dB", l, t));
            const double model = DriveBlock::responseDb (tight, 80.0) - DriveBlock::responseDb (tight, 1000.0);
            check (std::abs (model - t) < 1.5, juce::String::formatted ("the editor's response matches the audio (%.1f vs %.1f dB)", model, t));
        }
        {
            auto dark = s, bright = s; dark.bright = 0.0f; bright.bright = 1.0f;
            const double d = toneAt (dark, 4000.0) - toneAt (dark, 500.0), b = toneAt (bright, 4000.0) - toneAt (bright, 500.0);
            check (b > d + 12.0, juce::String::formatted ("BRIGHT: 4 kHz vs 500 Hz %.1f dB -> %.1f dB", d, b));
        }
        {
            // the four characters: one circuit, four sets of parts
            std::printf ("  characters\n");
            auto harmonic = [&] (DriveBlock::Settings t, int h, float amp)
            {
                auto out = renderWasp (t, makeSine (sr, 24000, 220.0, amp));
                return toneDb (out, sr, 220.0 * h, 12000, 9600) - toneDb (out, sr, 220.0, 12000, 9600);
            };
            std::array<juce::AudioBuffer<float>, DriveBlock::numCharacters> outs;
            for (int c = 0; c < DriveBlock::numCharacters; ++c)
            {
                auto t = s; t.character = c;
                outs[(size_t) c] = renderWasp (t, guitar);
                const double db = juce::Decibels::gainToDecibels (outs[(size_t) c].getRMSLevel (0, 9600, 38400)) - inDb;
                check (allFinite (outs[(size_t) c]) && std::abs (db) < 6.0,
                       juce::String::formatted ("%s at DRIVE 3, VOLUME 5: %+.1f dB vs the input", DriveBlock::characterName (c), db));
                if (c > 0)
                {
                    const double diff = nullDb (outs[(size_t) c], outs[0], 0, 9600, 38400);
                    check (diff > -20.0, juce::String::formatted ("%s sounds different from TIGHT (residual %.1f dB)", DriveBlock::characterName (c), diff));
                }
            }
            auto b = s; b.character = DriveBlock::boost; b.drive = 0.0f; b.attack = 0.0f;
            const double bFlat = toneAt (b, 80.0) - toneAt (b, 1000.0), bH3 = harmonic (b, 3, 0.1f);
            check (std::abs (bFlat) < 3.0 && bH3 < -60.0,
                   juce::String::formatted ("BOOST at DRIVE 0: flat (80 Hz vs 1 kHz %+.1f dB), clean (3rd harmonic %.1f dB)", bFlat, bH3));
            auto m = s; m.character = DriveBlock::smooth; m.drive = 0.5f;
            auto r = s; r.character = DriveBlock::rasp; r.drive = 0.5f;
            auto ti = s; ti.drive = 0.5f;
            const double mH2 = harmonic (m, 2, 0.1f), tH2 = harmonic (ti, 2, 0.1f), mH3 = harmonic (m, 3, 0.1f), rH3 = harmonic (r, 3, 0.1f);
            check (mH2 < tH2 - 20.0, juce::String::formatted ("SMOOTH clips symmetrically: 2nd harmonic %.1f dB (TIGHT %.1f dB)", mH2, tH2));
            check (rH3 > mH3 + 6.0, juce::String::formatted ("RASP clips harder: 3rd harmonic %.1f dB (SMOOTH %.1f dB)", rH3, mH3));
            for (int c = 1; c < DriveBlock::numCharacters; ++c)
            {
                auto t = s; t.character = c;
                const double model = DriveBlock::responseDb (t, 80.0) - DriveBlock::responseDb (t, 1000.0);
                const double audio = toneAt (t, 80.0) - toneAt (t, 1000.0);
                check (std::abs (model - audio) < 1.5,
                       juce::String::formatted ("%s: the editor's response matches the audio (%.1f vs %.1f dB)", DriveBlock::characterName (c), model, audio));
            }
            {
                // switching the character mid-note: a short fade, no click
                DriveBlock d;
                d.prepare (sr, 256);
                auto in = makeSine (sr, 48000, 220.0, 0.1f);
                juce::AudioBuffer<float> out (in);
                auto t = s; t.character = DriveBlock::smooth;
                d.setParams (t);
                for (int i = 0; i < out.getNumSamples(); i += 256)
                {
                    if (i == 24064) { t.character = DriveBlock::rasp; d.setParams (t); }
                    float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                    d.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
                }
                float worst = 0.0f;
                for (int i = 2; i < out.getNumSamples(); ++i)
                    worst = juce::jmax (worst, std::abs (out.getSample (0, i) - 2.0f * out.getSample (0, i - 1) + out.getSample (0, i - 2)));
                const float steady = out.getMagnitude (0, 40000, 8000);
                check (allFinite (out) && worst < 0.25f * steady,
                       juce::String::formatted ("SMOOTH -> RASP mid-note: largest step %.3f vs level %.3f (a fade, no click)", worst, steady));
            }
        }
        {
            auto quiet = s, loud = s; quiet.volume = 0.25f; loud.volume = 0.75f;
            const double q = toneAt (quiet, 1000.0), l = toneAt (loud, 1000.0);
            check (std::abs ((l - q) - (DriveBlock::volumeDb (0.75f) - DriveBlock::volumeDb (0.25f))) < 0.5,
                   juce::String::formatted ("VOLUME 2.5 -> 7.5: %+.1f dB", l - q));
        }
        {
            // GATE: the hiss after a note is gone, the note itself is not
            juce::AudioBuffer<float> in (2, 48000);
            juce::Random rng (3);
            for (int i = 0; i < in.getNumSamples(); ++i)
            {
                const float note = i < 12000 ? 0.3f * std::sin (2.0f * juce::MathConstants<float>::pi * 110.0f * (float) i / 48000.0f) : 0.0f;
                const float v = note + 0.0006f * (rng.nextFloat() * 2.0f - 1.0f);
                in.setSample (0, i, v); in.setSample (1, i, v);
            }
            auto open = s, gated = s; open.drive = 0.8f; gated.drive = 0.8f; gated.gate = 0.5f;
            auto a = renderWasp (open, in), b = renderWasp (gated, in);
            const double tailOpen = juce::Decibels::gainToDecibels (a.getRMSLevel (0, 30000, 16000) + 1.0e-9f);
            const double tailGated = juce::Decibels::gainToDecibels (b.getRMSLevel (0, 30000, 16000) + 1.0e-9f);
            const double noteDiff = juce::Decibels::gainToDecibels (b.getRMSLevel (0, 2000, 8000) / a.getRMSLevel (0, 2000, 8000));
            check (tailGated < tailOpen - 30.0 && std::abs (noteDiff) < 0.5,
                   juce::String::formatted ("GATE: hiss %.1f -> %.1f dB, the note %+.2f dB", tailOpen, tailGated, noteDiff));
        }
        for (double rate : { 44100.0, 96000.0, 192000.0 })
        {
            auto t = s; t.drive = 1.0f; t.volume = 1.0f; t.bright = 1.0f;
            auto hot = makeGuitar (rate, (int) rate);
            hot.applyGain (4.0f);
            auto out = renderWasp (t, hot, rate);
            check (allFinite (out) && out.getMagnitude (0, out.getNumSamples()) < 12.0f,
                   juce::String::formatted ("%.1f kHz, everything up, hot input: bounded (peak %.2f)", rate / 1000.0, out.getMagnitude (0, out.getNumSamples())));
        }
        {
            // through the processor: WASP in front of the AMP
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::drvOn, 1.0f);
            setParam (p, ParamIDs::drvDrive, 6.0f);
            setParam (p, ParamIDs::ampOn, 1.0f);
            auto out = render (p, guitar, sr, 256);
            check (allFinite (out) && out.getRMSLevel (0, 9600, 38400) > 0.001f, "processor: WASP -> AMP plays");
        }
        {
            DriveBlock d;
            d.prepare (48000.0, 256);
            DriveBlock::Settings t = s; t.drive = 0.7f;
            d.setParams (t);
            auto buf = makeGuitar (48000.0, 256 * 400);
            const auto t0 = juce::Time::getHighResolutionTicks();
            for (int start = 0; start < buf.getNumSamples(); start += 256)
            {
                float* ptr[2] { buf.getWritePointer (0, start), buf.getWritePointer (1, start) };
                d.process (ptr, 2, 256);
            }
            const double secs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            const double load = 100.0 * secs / (buf.getNumSamples() / 48000.0);
            check (load < 10.0 * kPerfSlack, juce::String::formatted ("WASP stereo at 48 kHz: %.1f%% of one core", load));
        }
    }

    void testBadImpulseResponses()
    {
        std::printf ("\nCRYPT / CAB: broken impulse responses\n");
        const double sr = 48000.0;
        auto write = [&] (std::function<float (int)> gen, bool isFloat)
        {
            auto f = juce::File::createTempFile (".wav");
            juce::AudioBuffer<float> ir (2, 48000);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 48000; ++i)
                    ir.setSample (ch, i, gen (i));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
            auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (isFloat ? 32 : 24)
                                                     .withSampleFormat (isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                                : juce::AudioFormatWriterOptions::SampleFormat::integral));
            w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            return f;
        };
        juce::Random rng (8);
        std::vector<float> noise (48000);
        for (auto& v : noise) v = rng.nextFloat() * 2.0f - 1.0f;
        auto decay = [&] (int i) { return noise[(size_t) i] * std::exp (-i / 6000.0f); };

        auto silent = write ([] (int) { return 0.0f; }, false);
        auto tiny = write ([&] (int i) { return 1.0e-9f * decay (i); }, true);
        {
            SwarmnessAudioProcessor p;
            check (p.loadReverbIR (silent).contains ("silent") && p.loadReverbIR (tiny).contains ("silent")
                   && p.loadCabIR (silent).contains ("silent"), "a silent / near-silent IR is refused with a message");
        }
        for (auto [name, gen] : { std::pair<const char*, std::function<float (int)>> { "NaN / inf samples", [&] (int i) { return i == 300 ? std::numeric_limits<float>::quiet_NaN() : (i == 301 ? std::numeric_limits<float>::infinity() : decay (i)); } },
                                  { "huge float values", [&] (int i) { return 5000.0f * decay (i); } },
                                  { "DC offset", [&] (int i) { return 0.4f + 0.3f * decay (i); } } })
        {
            auto f = write (gen, true);
            SwarmnessAudioProcessor p;
            resetToInit (p);
            const auto err = p.loadReverbIR (f);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revType, 4.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            p.prepareToPlay (sr, 256);
            juce::AudioBuffer<float> in (2, 256 * 940);   // a whole number of blocks
            in.clear();
            auto g = makeGuitar (sr, 48000);
            for (int ch = 0; ch < 2; ++ch) in.copyFrom (ch, 0, g, ch, 0, 48000);
            juce::MidiBuffer midi;
            float playing = 0.0f, after = 0.0f;
            bool finite = true;
            for (int start = 0; start < in.getNumSamples(); start += 256)
            {
                if (start == 0) juce::Thread::sleep (200);   // the convolution loads on its own thread
                if (start == 48000 * 3) setParam (p, ParamIDs::revOn, 0.0f);
                juce::AudioBuffer<float> view (in.getArrayOfWritePointers(), 2, start, 256);
                p.processBlock (view, midi);
                const float m = view.getMagnitude (0, 0, 256);
                finite = finite && std::isfinite (m);
                if (start < 48000 * 2) playing = juce::jmax (playing, m);
                if (start > 48000 * 4) after = juce::jmax (after, m);
            }
            check (err.isEmpty() && finite && playing < 1.5f && after < 1.0e-4f,
                   juce::String::formatted ("IR with %s: loads, peak %.2f while playing, silent after (%.1e)", name, playing, after));
            f.deleteFile();
        }
        silent.deleteFile();
        tiny.deleteFile();
    }

    void testShiftSync()
    {
        std::printf ("\nSHIFT SYNC: RISE / FALL as note values of the host tempo\n");
        const double sr = 48000.0;
        // at the default 120 BPM (no playhead offline): 1/4 = 500 ms, 1/16 = 125 ms
        auto semisAt = [sr] (bool sync, double riseAfter, double fallAfter)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::fall, 0.0f);
            setParam (p, ParamIDs::shSync, sync ? 1.0f : 0.0f);
            setParam (p, ParamIDs::shRiseDiv, 2.0f);   // 1/4
            setParam (p, ParamIDs::shFallDiv, 4.0f);   // 1/16
            setParam (p, ParamIDs::oct1, 1.0f);
            p.prepareToPlay (sr, 256);
            auto block = makeSine (sr, 256, 220.0);
            juce::MidiBuffer midi;
            auto run = [&] (double secs) { for (int i = 0; i < (int) (secs * sr / 256); ++i) { juce::AudioBuffer<float> b (block); p.processBlock (b, midi); } };
            run (riseAfter);
            const float rising = p.getMeters().pitchSemitones.load();
            run (1.0 - riseAfter);
            setParam (p, ParamIDs::oct1, 0.0f);
            run (fallAfter);
            return std::pair<float, float> { rising, p.getMeters().pitchSemitones.load() };
        };
        const auto synced = semisAt (true, 0.25, 0.0625), free = semisAt (false, 0.25, 0.0625);
        check (synced.first > 4.0f && synced.first < 8.0f && synced.second > 4.0f && synced.second < 8.0f,
               juce::String::formatted ("SYNC at 120 BPM: RISE 1/4 half way after 250 ms (%.1f st), FALL 1/16 half way back after 62 ms (%.1f st)",
                                        synced.first, synced.second));
        check (free.first > 11.5f && std::abs (free.second) < 0.5f, "SYNC off: the RISE / FALL knobs (0 ms) as before");
        SwarmnessAudioProcessor p;
        const auto ids = p.getPresetManager().parameterIdsOf (Chain::shift);
        check (ids.contains (ParamIDs::shSync) && ids.contains (ParamIDs::shRiseDiv) && ids.contains (ParamIDs::shFallDiv),
               "SYNC and its note values are SHIFT's (block copy, block presets)");

        // on screen: SYNC in the title row; synced, the RISE / FALL knobs show note values
        p.prepareToPlay (sr, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        bool shown = false, swapped = false;
        if (panel != nullptr)
        {
            panel->showPage (MainPanel::shiftPage);
            auto* syncButton = panel->findLearnableForTests (ParamIDs::shSync);
            shown = syncButton != nullptr && syncButton->isVisible();
            setParam (p, ParamIDs::shSync, 1.0f);
            if (auto* sp = findChildOfType<ShiftPage> (*panel))
                sp->tick();
            auto* riseDiv = panel->findLearnableForTests (ParamIDs::shRiseDiv);
            auto* riseMs = panel->findLearnableForTests (ParamIDs::rise);
            swapped = riseDiv != nullptr && riseDiv->isVisible() && (riseMs == nullptr || ! riseMs->isVisible());
        }
        check (shown && swapped, "SHIFT page: SYNC beside RAW / SNAP / STACK; synced, RISE / FALL turn into note values");
    }

    void testShiftGrit()
    {
        std::printf ("\nSHIFT GRIT / CRUSH: a broken, cheap shifter on demand (0 = the clean engine)\n");
        const double sr = 48000.0;
        auto shifted = [&] (const juce::AudioBuffer<float>& in, float grit, float crush)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::fall, 0.0f);
            setParam (p, ParamIDs::shRaw, 0.0f);
            setParam (p, ParamIDs::shGrit, grit);
            setParam (p, ParamIDs::shCrush, crush);
            setParam (p, ParamIDs::oct1, 1.0f);
            return render (p, in, sr, 256);
        };
        auto sine = [sr] (double hz, float amp)
        {
            juce::AudioBuffer<float> b (2, (int) (3.0 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
                for (int ch = 0; ch < 2; ++ch)
                    b.setSample (ch, i, amp * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sr));
            return b;
        };
        // power spectrum of a steady second
        auto spectrum = [sr] (const juce::AudioBuffer<float>& b, double from)
        {
            constexpr int order = 16, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            const int start = (int) (from * sr), len = juce::jmin (n, b.getNumSamples() - start);
            for (int i = 0; i < len; ++i)
                d[(size_t) i] = b.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len));
            fft.performFrequencyOnlyForwardTransform (d.data());
            std::vector<double> e ((size_t) n / 2);
            for (int k = 0; k < n / 2; ++k)
                e[(size_t) k] = (double) d[(size_t) k] * d[(size_t) k];
            return e;
        };
        const double binHz = sr / 65536.0;
        auto band = [&] (const std::vector<double>& e, std::function<bool (double)> take)
        {
            double sum = 1.0e-30;
            for (size_t k = 1; k < e.size(); ++k)
                if (take ((double) k * binHz))
                    sum += e[k];
            return sum;
        };
        auto nearHarmonic = [] (double hz, double f0, double tol)
        {
            const double h = std::round (hz / f0);
            return h >= 1.0 && std::abs (hz - h * f0) < tol;
        };

        const auto a3 = sine (220.0, 0.25f);
        const auto clean = shifted (a3, 0.0f, 0.0f), gritty = shifted (a3, 100.0f, 0.0f);
        // pitch per 50 ms frame: the autocorrelation peak near the octave's period, interpolated (about a cent)
        auto frameHz = [sr] (const juce::AudioBuffer<float>& b, int from)
        {
            const int len = (int) (0.05 * sr), centre = (int) std::round (sr / 440.0);
            std::vector<double> r;
            for (int lag = centre - 20; lag <= centre + 20; ++lag)
            {
                double num = 0.0, e0 = 0.0, e1 = 0.0;
                for (int i = 0; i < len; ++i)
                {
                    const double x = b.getSample (0, from + i), y = b.getSample (0, from + i + lag);
                    num += x * y; e0 += x * x; e1 += y * y;
                }
                r.push_back (num / std::sqrt (e0 * e1 + 1.0e-30));
            }
            const int k = juce::jlimit (1, (int) r.size() - 2, (int) (std::max_element (r.begin(), r.end()) - r.begin()));
            const double den = r[(size_t) k - 1] - 2.0 * r[(size_t) k] + r[(size_t) k + 1];
            const double off = std::abs (den) > 1.0e-12 ? 0.5 * (r[(size_t) k - 1] - r[(size_t) k + 1]) / den : 0.0;
            return sr / ((double) (centre - 20 + k) + off);
        };
        {
            // flutter: sidebands within 120 Hz of the octave
            auto sidebands = [&] (const juce::AudioBuffer<float>& b)
            {
                const auto e = spectrum (b, 1.0);
                return 10.0 * std::log10 (band (e, [&] (double hz) { return std::abs (hz - 440.0) > 12.0 && std::abs (hz - 440.0) < 120.0; })
                                          / band (e, [&] (double hz) { return std::abs (hz - 440.0) <= 12.0; }));
            };
            const double fc = sidebands (clean), fg = sidebands (gritty);
            check (fg > -30.0 && fg > fc + 10.0, juce::String::formatted ("GRIT: flutter sidebands %.1f dB at 100%%, %.1f dB at 0", fg, fc));

            // chords: the unaligned splices smear them (energy off the strongest lines)
            auto chordIn = sine (110.0, 0.12f);
            {
                auto fifth = sine (164.8, 0.12f);
                for (int ch = 0; ch < 2; ++ch)
                    chordIn.addFrom (ch, 0, fifth, ch, 0, chordIn.getNumSamples());
            }
            auto smear = [&] (const juce::AudioBuffer<float>& b)
            {
                auto e = spectrum (b, 1.0);
                std::vector<size_t> order (e.size());
                std::iota (order.begin(), order.end(), (size_t) 0);
                std::sort (order.begin(), order.end(), [&] (size_t x, size_t y) { return e[x] > e[y]; });
                std::vector<bool> kept (e.size(), false);
                double lines = 1.0e-30, rest = 1.0e-30;
                int found = 0;
                for (auto k : order)
                {
                    if (found >= 12) break;
                    bool near = false;
                    for (size_t j = k > 3 ? k - 3 : 0; j <= juce::jmin (e.size() - 1, k + 3); ++j) near = near || kept[j];
                    if (near) continue;
                    for (size_t j = k > 3 ? k - 3 : 0; j <= juce::jmin (e.size() - 1, k + 3); ++j) kept[j] = true;
                    ++found;
                }
                for (size_t k = 1; k < e.size(); ++k)
                {
                    const double hz = (double) k * binHz;
                    if (hz < 40.0 || hz > 16000.0) continue;
                    (kept[k] ? lines : rest) += e[k];
                }
                return 10.0 * std::log10 (rest / lines);
            };
            const double cc = smear (shifted (chordIn, 0.0f, 0.0f)), cg = smear (shifted (chordIn, 100.0f, 0.0f));
            check (cg > cc + 10.0, juce::String::formatted ("GRIT: a chord smears (%.1f dB off its lines at 100%%, %.1f dB at 0)", cg, cc));

            // the pitch wanders
            auto spreadCents = [&] (const juce::AudioBuffer<float>& b)
            {
                std::vector<double> c;
                for (int f = 0; f < 30; ++f)
                    c.push_back (1200.0 * std::log2 (frameHz (b, (int) ((1.0 + 0.05 * f) * sr)) / 440.0));
                const double mean = std::accumulate (c.begin(), c.end(), 0.0) / (double) c.size();
                double v = 0.0;
                for (auto x : c) v += (x - mean) * (x - mean);
                return std::sqrt (v / (double) c.size());
            };
            const double sc = spreadCents (clean), sg = spreadCents (gritty);
            // ...and jitters: how often it moves by more than 30 cents from one 25 ms frame to the next
            auto jumpsPerSecond = [&] (const juce::AudioBuffer<float>& b)
            {
                int jumps = 0;
                double last = 1200.0 * std::log2 (frameHz (b, (int) (1.0 * sr)) / 440.0);
                for (int f = 1; f < 60; ++f)
                {
                    const double c = 1200.0 * std::log2 (frameHz (b, (int) ((1.0 + 0.025 * f) * sr)) / 440.0);
                    jumps += std::abs (c - last) > 30.0 ? 1 : 0;
                    last = c;
                }
                return jumps / 1.5;
            };
            const double jg = jumpsPerSecond (gritty);
            check (sg > 25.0 && jg >= 5.0 && sc < 1.0,
                   juce::String::formatted ("GRIT: the pitch jitters - %.0f cents (sd), %.1f jumps a second at 100%%; %.1f cents at 0", sg, jg, sc));
        }
        {
            // CRUSH: a high note aliases; the octave is still the note
            const auto high = sine (5500.0, 0.25f);
            auto aliasing = [&] (const juce::AudioBuffer<float>& b)
            {
                const auto e = spectrum (b, 1.0);
                return 10.0 * std::log10 (band (e, [&] (double hz) { return hz > 20.0 && std::abs (hz - 11000.0) > 600.0 && ! nearHarmonic (hz, 11000.0, 15.0); })
                                          / band (e, [&] (double hz) { return std::abs (hz - 11000.0) <= 600.0; }));
            };
            const double ac = aliasing (shifted (high, 0.0f, 0.0f)), ax = aliasing (shifted (high, 0.0f, 100.0f));
            // (the strongest line between 300 and 600 Hz: the crushed stairs cross zero more often than the note)
            const auto ea3 = spectrum (shifted (a3, 0.0f, 100.0f), 1.0);
            size_t peak = (size_t) (300.0 / binHz);
            for (size_t k = peak; k < (size_t) (600.0 / binHz); ++k)
                if (ea3[k] > ea3[peak]) peak = k;
            const double hz = (double) peak * binHz;
            check (ax > -25.0 && ac < -60.0 && std::abs (1200.0 * std::log2 (hz / 440.0)) < 30.0,
                   juce::String::formatted ("CRUSH: aliasing %.1f dB at 100%%, %.1f dB at 0; A3 still lands on %.0f Hz", ax, ac, hz));
        }
        {
            // stereo: GRIT jitters each side on its own (wide), DETUNE spreads the sides (left up, right down);
            // with both at 0 a mono guitar stays exactly mono
            auto shiftedWith = [&] (const juce::AudioBuffer<float>& in, float grit, float detune)
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::rise, 0.0f);
                setParam (p, ParamIDs::fall, 0.0f);
                setParam (p, ParamIDs::shGrit, grit);
                setParam (p, ParamIDs::shDetune, detune);
                setParam (p, ParamIDs::oct1, 1.0f);
                return render (p, in, sr, 256);
            };
            auto correlation = [sr] (const juce::AudioBuffer<float>& b)
            {
                double lr = 0.0, ll = 0.0, rr = 0.0;
                for (int i = (int) (1.0 * sr); i < (int) (2.8 * sr); ++i)
                {
                    const double l = b.getSample (0, i), r = b.getSample (1, i);
                    lr += l * r; ll += l * l; rr += r * r;
                }
                return lr / std::sqrt (ll * rr + 1.0e-30);
            };
            auto sideCents = [&] (const juce::AudioBuffer<float>& b, int ch)
            {
                juce::AudioBuffer<float> one (1, b.getNumSamples());
                one.copyFrom (0, 0, b, ch, 0, b.getNumSamples());
                double sum = 0.0;
                for (int f = 0; f < 10; ++f)
                    sum += 1200.0 * std::log2 (frameHz (one, (int) ((1.0 + 0.1 * f) * sr)) / 440.0);
                return sum / 10.0;
            };
            const auto plain = shiftedWith (a3, 0.0f, 0.0f), wide = shiftedWith (a3, 100.0f, 0.0f), spread = shiftedWith (a3, 0.0f, 30.0f);
            const double cp = correlation (plain), cw = correlation (wide);
            const double left = sideCents (spread, 0), right = sideCents (spread, 1);
            check (cp > 0.99999 && cw < 0.5, juce::String::formatted ("stereo: GRIT 100%% left / right correlation %.2f (wide); GRIT 0 %.5f (mono)", cw, cp));
            check (std::abs (left - 30.0) < 5.0 && std::abs (right + 30.0) < 5.0,
                   juce::String::formatted ("DETUNE 30: left %+.1f cents, right %+.1f cents", left, right));
        }
        {
            SwarmnessAudioProcessor p;
            const auto ids = p.getPresetManager().parameterIdsOf (Chain::shift);
            check (ids.contains (ParamIDs::shGrit) && ids.contains (ParamIDs::shCrush), "GRIT and CRUSH are SHIFT's (block copy, block presets)");
            p.prepareToPlay (sr, 256);
            p.getLicence().setDeveloperBuildForTesting (true);
            std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
            auto* panel = findChildOfType<MainPanel> (*editor);
            bool shown = false;
            if (panel != nullptr)
            {
                panel->showPage (MainPanel::shiftPage);
                auto* g = panel->findLearnableForTests (ParamIDs::shGrit);
                auto* c = panel->findLearnableForTests (ParamIDs::shCrush);
                shown = g != nullptr && c != nullptr && ! g->getBounds().intersects (c->getBounds());
            }
            check (shown, "SHIFT page: GRIT and CRUSH in the strip");
        }
    }

    void testHiveStepNotes()
    {
        std::printf ("\nHIVE: a NOTE per step - the repeats play a melody\n");
        const double sr = 48000.0;
        // a 220 Hz note, then silence; DRY (the repeats start from the played note), TIME 250 ms, 4 steps
        juce::AudioBuffer<float> in (2, (int) (2.6 * sr));
        in.clear();
        for (int i = 0; i < (int) (0.12 * sr); ++i)
        {
            const double t = i / sr;
            // (a pure tone: a harmonic must not pass for a repeat an octave up)
            const double v = std::sin (juce::MathConstants<double>::twoPi * 220.0 * t);
            const float x = (float) (0.3 * v * juce::jmin (1.0, t / 0.005, (0.12 - t) / 0.02));
            for (int ch = 0; ch < 2; ++ch)
                in.setSample (ch, (int) (0.5 * sr) + i, x);
        }
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::rbOn, 1.0f);
        setParam (p, ParamIDs::rbMix, 100.0f);
        setParam (p, ParamIDs::rbRaw, 0.0f);
        setParam (p, ParamIDs::rbMagic, 60.0f);   // (the older repeats fade sooner: the regenerating loop transposes them too)
        setParam (p, ParamIDs::rbTime, 250.0f);
        setParam (p, ParamIDs::trDry, 1.0f);
        setParam (p, ParamIDs::trSteps, 4.0f);
        const int notes[4] { 12, 7, -5, 0 };
        for (int k = 0; k < 4; ++k)
        {
            setParam (p, ParamIDs::trLevels[k], 100.0f);
            setParam (p, ParamIDs::trMoves[k], 0.0f);          // HOLD - the NOTE decides
            setParam (p, ParamIDs::trNotes[k], (float) notes[k]);
        }
        const auto out = render (p, in, sr, 256);
        // the repeats' onsets (a 2 ms envelope jumping over 3x what it was 10 ms before), after the note itself
        std::vector<double> onsets;
        {
            const int w = (int) (0.002 * sr), back = 5;
            std::vector<float> env;
            for (int i2 = 0; i2 + w < out.getNumSamples(); i2 += w)
                env.push_back (out.getRMSLevel (0, i2, w));
            for (size_t k = (size_t) back; k < env.size(); ++k)
                if ((double) k * w / sr > 0.7 && env[k] > 3.0f * env[k - (size_t) back] && env[k] > 1.0e-4f
                    && (onsets.empty() || (double) k * w / sr - onsets.back() > 0.15))
                    onsets.push_back ((double) k * w / sr);
        }
        juce::String got;
        bool ok = onsets.size() >= 4;
        for (int k = 0; k < 4 && ok; ++k)
        {
            const double want = 220.0 * std::pow (2.0, notes[k] / 12.0);
            // the middle of repeat k+1
            const int from = (int) ((onsets[(size_t) k] + 0.04) * sr), len = 4096;
            constexpr int order = 14, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            for (int i = 0; i < len; ++i)
                d[(size_t) i] = out.getSample (0, from + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len));
            fft.performFrequencyOnlyForwardTransform (d.data());
            int best = 1;
            for (int b = 1; b < n / 2; ++b)
            {
                const double hz = b * sr / n;
                if (hz > want * 0.8 && hz < want * 1.25 && d[(size_t) b] > d[(size_t) best]) best = b;
            }
            const double hz = best * sr / n, cents = 1200.0 * std::log2 (hz / want);
            ok = ok && std::abs (cents) < 40.0;
            got << juce::String::formatted (" %+d st: %.0f Hz (%+.0f ct);", notes[k], hz, cents);
        }
        check (ok, "repeats on the step NOTES +12 / +7 / -5 / 0:" + got);

        // no NOTE (the default) = the old behaviour: HOLD repeats keep the pitch
        SwarmnessAudioProcessor q;
        check (q.getAPVTS().getParameter (ParamIDs::trNotes[0])->getCurrentValueAsText().trim() == juce::String::fromUTF8 ("\xe2\x80\x94")
                   && q.getPresetManager().parameterIdsOf (Chain::pitch).contains (ParamIDs::trNotes[15]),
               "a step's NOTE is off by default and belongs to HIVE");
    }

    /** HIVE with DRY on a short pure 220 Hz note: each repeat's pitch (semitones from the note), found from its onset. */
    static std::vector<double> hiveRepeatSemis (HiveBlock::Settings st, int count, double seconds = 3.0)
    {
        const double sr = 48000.0;
        HiveBlock h;
        h.prepare (sr, 256);
        h.setParams (st);
        juce::AudioBuffer<float> out (2, (int) (seconds * sr));
        out.clear();
        for (int i = 0; i < (int) (0.12 * sr); ++i)
        {
            const double t = i / sr;
            const float x = (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t) * juce::jmin (1.0, t / 0.005, (0.12 - t) / 0.02));
            for (int ch = 0; ch < 2; ++ch)
                out.setSample (ch, (int) (0.2 * sr) + i, x);
        }
        for (int i = 0; i < out.getNumSamples(); i += 256)
        {
            float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
            h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
        }
        std::vector<double> onsets;
        {
            const int w = (int) (0.002 * sr), back = 5;
            std::vector<float> env;
            for (int i = 0; i + w < out.getNumSamples(); i += w)
                env.push_back (out.getRMSLevel (0, i, w));
            for (size_t k = (size_t) back; k < env.size(); ++k)
                if ((double) k * w / sr > 0.4 && env[k] > 3.0f * env[k - (size_t) back] && env[k] > 1.0e-4f
                    && (onsets.empty() || (double) k * w / sr - onsets.back() > 0.15))
                    onsets.push_back ((double) k * w / sr);
        }
        std::vector<double> semis;
        for (size_t k = 0; k < onsets.size() && (int) k < count; ++k)
        {
            const int from = (int) ((onsets[k] + 0.03) * sr), len = 3072;
            if (from + len >= out.getNumSamples()) break;
            constexpr int order = 14, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            for (int i = 0; i < len; ++i)
                d[(size_t) i] = out.getSample (0, from + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len));
            fft.performFrequencyOnlyForwardTransform (d.data());
            int best = 1;
            for (int b = 1; b < n / 2; ++b)
            {
                const double hz = b * sr / n;
                if (hz > 100.0 && hz < 1800.0 && d[(size_t) b] > d[(size_t) best]) best = b;
            }
            // (parabolic interpolation of the peak)
            const double a = d[(size_t) best - 1], b0 = d[(size_t) best], c = d[(size_t) best + 1];
            const double off = std::abs (a - 2.0 * b0 + c) > 1.0e-12 ? 0.5 * (a - c) / (a - 2.0 * b0 + c) : 0.0;
            semis.push_back (12.0 * std::log2 ((best + off) * sr / n / 220.0));
        }
        return semis;
    }

    void testHiveScaleMoves()
    {
        std::printf ("\nHIVE SCALE: UP / DOWN steps climb the scale - PITCH is an interval in key\n");
        auto ladder = [] (int scale, float pitch)
        {
            HiveBlock::Settings st;
            st.voicesOn = true; st.snap = true; st.raw = false; st.pitchSemis = pitch; st.drone = 0.0f; st.queen = 0.0f;
            st.tracking = 1.0f; st.trails = 0.8f; st.repeatSeconds = 0.25f; st.mix = 1.0f; st.fromDry = true; st.scale = scale;
            st.steps.numSteps = 6;
            for (auto& m : st.steps.move) m = HiveBlock::up;
            return hiveRepeatSemis (st, 6);
        };
        auto expect = [] (const std::vector<double>& got, std::initializer_list<int> want, const char* what)
        {
            juce::String t;
            bool ok = got.size() >= want.size();
            size_t k = 0;
            for (int w : want)
            {
                if (k < got.size())
                {
                    t << juce::String::formatted (" %.2f", got[k]);
                    ok = ok && std::abs (got[k] - w) < 0.3;
                }
                ++k;
            }
            juce::String w2;
            for (int w : want) w2 << " " << w;
            check (ok, juce::String (what) + ": want" + w2 + ", got" + t);
        };
        expect (ladder (HiveBlock::major, 2.0f),         { 2, 4, 5, 7, 9, 11 },   "MAJOR, PITCH +2 (a second in key)");
        expect (ladder (HiveBlock::major, 4.0f),         { 4, 7, 11, 14, 17, 21 }, "MAJOR, PITCH +4 (thirds in key)");
        expect (ladder (HiveBlock::pentatonic, 3.0f),    { 3, 5, 7, 10, 12, 15 }, "PENTA, PITCH +3 (a step of the pentatonic)");
        expect (ladder (HiveBlock::fourthsFifths, 2.0f), { 2, 4, 6, 8, 10, 12 },  "4THS / 5THS (as before): plain +2 every time");
    }

    void testHiveQueenInterval()
    {
        std::printf ("\nHIVE QUEEN: its interval from the DRONE (an octave as before, or a 5th / 4th / 3rd - in key with a SCALE)\n");
        const double sr = 48000.0;
        auto queenHz = [sr] (float pitch, int interval, int scale)
        {
            HiveBlock h;
            h.prepare (sr, 256);
            HiveBlock::Settings st;
            st.voicesOn = true; st.snap = true; st.raw = false; st.pitchSemis = pitch; st.drone = 0.0f; st.queen = 1.0f;
            st.tracking = 1.0f; st.trails = 0.0f; st.mix = 1.0f; st.scale = scale; st.queenInterval = interval;
            h.setParams (st);
            auto out = makeSine (sr, (int) (1.5 * sr), 220.0);
            for (int i = 0; i < out.getNumSamples(); i += 256)
            {
                float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
            }
            constexpr int order = 15, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            const int from = (int) (0.6 * sr), len = (int) (0.8 * sr);
            for (int i = 0; i < len; ++i)
                d[(size_t) i] = out.getSample (0, from + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len));
            fft.performFrequencyOnlyForwardTransform (d.data());
            int best = 1;
            for (int b = 1; b < n / 2; ++b)
                if (b * sr / n > 60.0 && b * sr / n < 2000.0 && d[(size_t) b] > d[(size_t) best]) best = b;
            const double a = d[(size_t) best - 1], b0 = d[(size_t) best], c = d[(size_t) best + 1];
            const double off = std::abs (a - 2.0 * b0 + c) > 1.0e-12 ? 0.5 * (a - c) / (a - 2.0 * b0 + c) : 0.0;
            return 12.0 * std::log2 ((best + off) * sr / n / 220.0);
        };
        struct Case { float pitch; int interval, scale; double want; const char* what; };
        const Case cases[] {
            { 4.0f, 0, HiveBlock::fourthsFifths, 16.0, "OCT (the default, as before): DRONE +4, QUEEN +16" },
            { 4.0f, 2, HiveBlock::fourthsFifths, 11.0, "5TH: +7 from the DRONE" },
            { 4.0f, 4, HiveBlock::fourthsFifths, 8.0,  "3RD: +4 from the DRONE" },
            { 4.0f, 6, HiveBlock::fourthsFifths, -8.0, "-OCT: an octave below the DRONE" },
            { 4.0f, 4, HiveBlock::major,         7.0,  "3RD in MAJOR on a DRONE +4: the third in key is +3 (a major triad)" },
            { 11.0f, 2, HiveBlock::major,        17.0, "5TH in MAJOR on a DRONE +11: the fifth in key is +6" },
            { 3.0f, 4, HiveBlock::minor,         7.0,  "3RD in MINOR on a DRONE +3: +4 (a minor triad)" },
        };
        for (const auto& c : cases)
        {
            const double got = queenHz (c.pitch, c.interval, c.scale);
            check (std::abs (got - c.want) < 0.25, juce::String::formatted ("%s - %.2f st from the note (want %+.0f)", c.what, got, c.want));
        }
        SwarmnessAudioProcessor q;
        check (q.getPresetManager().parameterIdsOf (Chain::pitch).contains (ParamIDs::hvQueen)
                   && std::abs (q.getAPVTS().getParameter (ParamIDs::hvQueen)->getValue()) < 1.0e-6f,
               "QUEEN's interval belongs to HIVE; an octave by default");
    }

    void testHiveSpiral()
    {
        std::printf ("\nHIVE SPIRAL: UP / DOWN shift every frequency by PITCH x 10 Hz (a single-sideband shifter in the loop)\n");
        const double sr = 48000.0;
        {
            // the shifter itself: 1 kHz moved by +100 / -100 Hz, the other sideband suppressed
            auto shifted = [sr] (float hz)
            {
                FrequencyShifter f;
                f.prepare (sr);
                auto buf = makeSine (sr, (int) sr, 1000.0, 0.5f);
                for (int i = 0; i < buf.getNumSamples(); ++i)
                {
                    float frame[2] { buf.getSample (0, i), buf.getSample (1, i) };
                    f.processFrame (frame, 2, hz);
                    buf.setSample (0, i, frame[0]);
                    buf.setSample (1, i, frame[1]);
                }
                return buf;
            };
            for (float hz : { 100.0f, -100.0f })
            {
                const auto out = shifted (hz);
                const double want = toneDb (out, sr, 1000.0 + hz, 24000, 24000), other = toneDb (out, sr, 1000.0 - hz, 24000, 24000),
                             carrier = toneDb (out, sr, 1000.0, 24000, 24000);
                check (want - other > 35.0 && want - carrier > 35.0,
                       juce::String::formatted ("1 kHz %+.0f Hz: %.0f Hz %.1f dB, the other side %.1f dB, 1 kHz %.1f dB", hz, 1000.0 + hz, want, other, carrier));
            }
        }
        auto ladderHz = [] (bool spiral)
        {
            HiveBlock::Settings st;
            st.voicesOn = true; st.snap = true; st.raw = false; st.pitchSemis = 5.0f; st.drone = 0.0f; st.queen = 0.0f;
            st.tracking = 1.0f; st.trails = 0.8f; st.repeatSeconds = 0.25f; st.mix = 1.0f; st.fromDry = true; st.spiral = spiral;
            st.steps.numSteps = 4;
            for (auto& m : st.steps.move) m = HiveBlock::up;
            std::vector<double> hz;
            for (double v : hiveRepeatSemis (st, 3))
                hz.push_back (220.0 * std::pow (2.0, v / 12.0));
            return hz;
        };
        const auto sp = ladderHz (true), plain = ladderHz (false);
        check (sp.size() >= 3 && std::abs (sp[0] - 270.0) < 4.0 && std::abs (sp[1] - 320.0) < 4.0 && std::abs (sp[2] - 370.0) < 4.0,
               juce::String::formatted ("SPIRAL, PITCH +5, all UP: the repeats at %.0f / %.0f / %.0f Hz (220 + 50 Hz each time)",
                                        sp.size() > 0 ? sp[0] : 0.0, sp.size() > 1 ? sp[1] : 0.0, sp.size() > 2 ? sp[2] : 0.0));
        check (plain.size() >= 2 && std::abs (plain[0] - 293.7) < 4.0 && std::abs (plain[1] - 392.0) < 5.0,
               juce::String::formatted ("without it: transposed, %.0f / %.0f Hz (a 4th each time)", plain.size() > 0 ? plain[0] : 0.0, plain.size() > 1 ? plain[1] : 0.0));
        SwarmnessAudioProcessor q;
        check (q.getPresetManager().parameterIdsOf (Chain::pitch).contains (ParamIDs::hvSpiral), "SPIRAL belongs to HIVE");
    }

    void testHiveSlide()
    {
        std::printf ("\nHIVE SLIDE: a step glides into its repeat's pitch (from the repeat before), the loop stays on the notes\n");
        const double sr = 48000.0;
        // DRY, 3 steps: NOTE 0, then +7 sliding, then +12 (no slide); TIME 400 ms; a long 220 Hz note
        auto render = [sr] (bool slide)
        {
            HiveBlock h;
            h.prepare (sr, 256);
            HiveBlock::Settings st;
            st.voicesOn = true; st.raw = false; st.pitchSemis = 7.0f; st.drone = 0.0f; st.queen = 0.0f; st.tracking = 1.0f;
            st.trails = 0.8f; st.repeatSeconds = 0.4f; st.mix = 1.0f; st.fromDry = true;
            st.steps.numSteps = 3;
            const int notes[3] { 0, 7, 12 };
            for (int k = 0; k < 3; ++k) { st.steps.move[(size_t) k] = HiveBlock::hold; st.steps.note[(size_t) k] = notes[k]; }
            st.steps.slide[1] = slide;
            h.setParams (st);
            juce::AudioBuffer<float> out (2, (int) (2.4 * sr));
            out.clear();
            for (int i = 0; i < (int) (0.3 * sr); ++i)
            {
                const double t = i / sr;
                const float x = (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t) * juce::jmin (1.0, t / 0.005, (0.3 - t) / 0.02));
                for (int ch = 0; ch < 2; ++ch)
                    out.setSample (ch, (int) (0.2 * sr) + i, x);
            }
            for (int i = 0; i < out.getNumSamples(); i += 256)
            {
                float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
            }
            return out;
        };
        // pitch (autocorrelation, 20 ms frames) along the second repeat
        auto track = [sr] (const juce::AudioBuffer<float>& b, double from, double to)
        {
            std::vector<double> semis;
            const int len = (int) (0.02 * sr), lo = (int) (sr / 520.0), hi = (int) (sr / 180.0);
            for (double t = from; t < to; t += 0.02)
            {
                const int a = (int) (t * sr);
                std::vector<double> r ((size_t) hi + 2, 0.0);
                double best = 0.0;
                for (int lag = lo - 1; lag <= hi + 1; ++lag)
                {
                    double num = 0.0, e0 = 0.0, e1 = 0.0;
                    for (int i = 0; i < len; ++i)
                    {
                        const double x = b.getSample (0, a + i), y = b.getSample (0, a + i + lag);
                        num += x * y; e0 += x * x; e1 += y * y;
                    }
                    r[(size_t) lag] = num / std::sqrt (e0 * e1 + 1.0e-30);
                    best = juce::jmax (best, r[(size_t) lag]);
                }
                // the first peak near the best (not a multiple of the period)
                int bestLag = lo;
                for (int lag = lo; lag <= hi; ++lag)
                    if (r[(size_t) lag] > 0.95 * best && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1]) { bestLag = lag; break; }
                semis.push_back (12.0 * std::log2 (sr / bestLag / 220.0));
            }
            return semis;
        };
        // the steps: the note at 0.2 s; repeat 1 (NOTE 0) at ~0.6 s, repeat 2 (NOTE +7) ~1.0 s, repeat 3 (+12) ~1.4 s
        const auto slid = render (true), jumped = render (false);
        const auto a = track (slid, 1.06, 1.36), b = track (jumped, 1.06, 1.36);
        int between = 0, betweenJumped = 0;
        for (double v : a) between += v > 0.7 && v < 6.3 ? 1 : 0;
        for (double v : b) betweenJumped += v > 0.7 && v < 6.3 ? 1 : 0;
        juce::String ta;
        for (double v : a) ta << juce::String::formatted (" %.1f", v);
        check (between >= 3 && betweenJumped <= 1 && a.back() > 6.5,
               "SLIDE on the +7 step: the repeat glides up from 0 (" + juce::String (between) + " frames in between, without SLIDE "
                   + juce::String (betweenJumped) + "):" + ta);
        // the next repeat (+12, no slide) is on its note, not dragged along by the glide
        const auto c = track (slid, 1.5, 1.7);
        double mean = 0.0;
        for (double v : c) mean += v / (double) c.size();
        check (std::abs (mean - 12.0) < 0.4, juce::String::formatted ("the next repeat lands on +12 (%.2f st): the glide is not fed back", mean));
        SwarmnessAudioProcessor q;
        check (q.getPresetManager().parameterIdsOf (Chain::pitch).contains (ParamIDs::trSlides[15]), "SLIDE belongs to HIVE");
    }

    void testFactoryLibrary()
    {
        std::printf ("\nThe factory library: every preset has a job of its own\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        juce::StringArray incomplete, idle, silentScenes;
        std::vector<std::pair<juce::String, std::vector<float>>> sounds;
        std::vector<juce::RangedAudioParameter*> params;
        for (auto* q : p.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q))
                if (r->getParameterID() != ParamIDs::output)
                    params.push_back (r);
        auto state = [&] { std::vector<float> v; for (auto* r : params) v.push_back (r->getValue()); return v; };
        auto differing = [] (const std::vector<float>& a, const std::vector<float>& b)
        {
            int n = 0;
            for (size_t i = 0; i < a.size(); ++i) n += std::abs (a[i] - b[i]) > 0.02f ? 1 : 0;
            return n;
        };
        auto on = [&] (const char* id) { return id != nullptr && p.getAPVTS().getRawParameterValue (id)->load() > 0.5f; };
        for (const auto& c : pm.getFactoryCategories())
        {
            if (c == "Start here" || c.startsWith ("Effects only"))
                continue;   // a tour of the others; copies without the rig
            for (const auto& name : pm.getFactoryPresetNames (c))
            {
                pm.loadPreset (name);
                sounds.push_back ({ name, state() });
                // both stomps do something: a block, a hold, the output's freeze / stop / loop, a pitch pedal, AUTO
                bool venom = on (ParamIDs::venomFreeze) || on (ParamIDs::venomOutFreeze) || on (ParamIDs::venomOutStop) || on (ParamIDs::venomLoop)
                             || on (ParamIDs::venomDlHold) || on (ParamIDs::venomWgHold) || on (ParamIDs::venomSwDeep) || on (ParamIDs::linkOct1) || on (ParamIDs::linkOct2);
                bool sting = on (ParamIDs::stingFreeze) || on (ParamIDs::stingOutFreeze) || on (ParamIDs::stingOutStop) || on (ParamIDs::stingLoop)
                             || on (ParamIDs::stingDlHold) || on (ParamIDs::stingWgHold) || on (ParamIDs::stingSwDeep) || on (ParamIDs::stingShiftA) || on (ParamIDs::stingShiftB);
                for (int b = 0; b < Chain::numBlocks; ++b)
                {
                    venom = venom || on (ParamIDs::venomBlock[b]);
                    sting = sting || on (ParamIDs::stingBlock[b]);
                }
                const bool held = on (ParamIDs::atOn) && juce::roundToInt (p.getAPVTS().getRawParameterValue (ParamIDs::atRun)->load()) == 2;
                if (! (venom || held)) idle.add (name + " / VENOM");
                if (! (sting || held)) idle.add (name + " / STING");
                const auto sceneA = state();
                for (int k = 0; k < PresetManager::kScenes; ++k)
                {
                    if (pm.getSceneName (k).isEmpty()) { incomplete.add (name); break; }
                    pm.selectScene (k);
                    if (k > 0 && differing (sceneA, state()) == 0) silentScenes.add (name + " / " + pm.getSceneName (k));
                }
            }
        }
        check (sounds.size() >= 40 && incomplete.isEmpty(), juce::String::formatted ("%d sounds, each with four named scenes", (int) sounds.size())
                                                             + (incomplete.isEmpty() ? juce::String() : ": not " + incomplete.joinIntoString (", ")));
        check (idle.isEmpty(), "VENOM and STING do something in every one" + (idle.isEmpty() ? juce::String() : ": not in " + idle.joinIntoString (", ")));
        check (silentScenes.isEmpty(), "every scene differs from scene A" + (silentScenes.isEmpty() ? juce::String() : ": not " + silentScenes.joinIntoString (", ")));
        int closest = 1000;
        juce::String pair;
        for (size_t i = 0; i < sounds.size(); ++i)
            for (size_t j = 0; j < i; ++j)
                if (const int d = differing (sounds[i].second, sounds[j].second); d < closest)
                {
                    closest = d;
                    pair = sounds[j].first + " / " + sounds[i].first;
                }
        check (closest >= 12, juce::String::formatted ("no two are variations of each other: the closest pair differs in %d settings (", closest) + pair + ")");
    }

    void testStartHere()
    {
        std::printf ("\nStart here: Init and a tour of the library (the presets stay in their own categories too)\n");
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        const auto tour = pm.getFactoryPresetNames ("Start here");
        bool loads = tour.size() >= 8 && tour[0] == "Init";
        for (const auto& n : tour)
            loads = loads && pm.loadPreset (n) && pm.getCurrentPresetName() == n;
        const auto all = pm.getFactoryPresetNames();
        juce::StringArray unique (all);
        unique.removeDuplicates (false);
        int elsewhere = 0;
        for (const auto& c : pm.getFactoryCategories())
            if (c != "Start here")
                for (const auto& n : tour)
                    elsewhere += pm.getFactoryPresetNames (c).contains (n) ? 1 : 0;
        check (loads && unique.size() == all.size() && elsewhere == tour.size() - 1,
               "Start here: " + tour.joinIntoString (", ") + " - each loads, each (but Init) is in its own category too, the bank has no duplicates");
    }

    void testOutputLooper()
    {
        std::printf ("\nLOOP: a one-button looper at the end of the chain (tap: rec / play / overdub, double tap: stop, hold: clear)\n");
        const double sr = 48000.0;
        struct Press { double at; bool down; double snap = 0.0; };
        // runs the looper over `in` (in 256-sample blocks) as the plug-in does: the button's state is passed on every block
        auto run = [sr] (OutputLooper& lp, juce::AudioBuffer<float>& io, std::vector<Press> presses, double from = 0.0)
        {
            size_t next = 0;
            bool down = false;
            double snap = 0.0;
            const int start = (int) (from * sr);
            for (int i = start; i < io.getNumSamples(); i += 256)
            {
                while (next < presses.size() && presses[next].at * sr < i + 256)
                {
                    down = presses[next].down;
                    snap = presses[next].snap;
                    lp.setPressed (down, snap * sr);
                    ++next;
                }
                lp.setPressed (down, snap * sr);
                float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
                lp.process (ptr, 2, juce::jmin (256, io.getNumSamples() - i));
            }
        };
        auto tone = [sr] (juce::AudioBuffer<float>& b, double from, double to, double hz)
        {
            for (int i = (int) (from * sr); i < (int) (to * sr); ++i)
            {
                const double t = i / sr - from;
                const float x = (float) (0.2 * std::sin (juce::MathConstants<double>::twoPi * hz * t) * juce::jmin (1.0, t / 0.005, (to - from - t) / 0.005));
                for (int ch = 0; ch < 2; ++ch) b.setSample (ch, i, b.getSample (ch, i) + x);
            }
        };
        auto lapNull = [sr] (const juce::AudioBuffer<float>& b, double from, double len)
        {
            const int a = (int) (from * sr), n = (int) std::llround (len * sr);
            double e = 0.0, d = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double x = b.getSample (0, a + i), y = b.getSample (0, a + n + i);
                e += x * x; d += (x - y) * (x - y);
            }
            return 10.0 * std::log10 (d / (e + 1.0e-30) + 1.0e-30);
        };
        auto dbAt = [sr] (const juce::AudioBuffer<float>& b, double from, double len)
        {
            return juce::Decibels::gainToDecibels (b.getRMSLevel (0, (int) (from * sr), (int) (len * sr)) + 1.0e-9f, -200.0f);
        };
        // 1) tap, play a phrase, tap: the phrase loops on its own once you stop playing
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (7.0 * sr));
            io.clear();
            tone (io, 0.1, 0.6, 330.0);
            tone (io, 0.8, 1.3, 440.0);
            const double t0 = std::floor (0.05 * sr / 256) * 256 / sr, t1 = std::floor (1.55 * sr / 256) * 256 / sr;
            run (lp, io, { { 0.05, true }, { 0.15, false }, { 1.55, true }, { 1.65, false } });
            const double len = t1 - t0;
            const double n = lapNull (io, 2.5, len);
            check (lp.getState() == OutputLooper::State::playing && n < -80.0 && dbAt (io, 2.5, len) > -30.0,
                   juce::String::formatted ("REC, then PLAY: the %.2f s phrase loops, every lap the same (%.0f dB), %.1f dB", len, n, dbAt (io, 2.5, len)));
        }
        // 2) with a step to keep to (HIVE's repeats running): the loop closes on a whole number of steps
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (8.0 * sr));
            io.clear();
            tone (io, 0.1, 1.2, 330.0);
            const double t0 = std::floor (0.05 * sr / 256) * 256 / sr;
            run (lp, io, { { 0.05, true, 0.4 }, { 0.15, false, 0.4 }, { 1.47, true, 0.4 }, { 1.57, false, 0.4 } });   // 1.42 s: 4 steps of 0.4 s
            const double n = lapNull (io, 3.0, 1.6), nWrong = lapNull (io, 3.0, 1.42);
            check (n < -80.0 && nWrong > -20.0, juce::String::formatted ("tapped at 1.42 s with 0.4 s steps: the loop is 1.6 s (%.0f dB; as 1.42 s: %.0f dB)", n, nWrong));
            juce::ignoreUnused (t0);
        }
        // 3) OVERDUB: a tap while it plays adds what you play now; another tap - back to PLAY
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (9.0 * sr));
            io.clear();
            tone (io, 0.1, 0.6, 330.0);
            tone (io, 2.2, 2.6, 550.0);   // played during the overdub
            run (lp, io, { { 0.05, true }, { 0.1, false }, { 1.05, true }, { 1.1, false }, { 2.1, true }, { 2.15, false }, { 3.1, true }, { 3.15, false } });
            const double before = toneDb (io, sr, 550.0, (int) (1.2 * sr), (int) (0.9 * sr)), after = toneDb (io, sr, 550.0, (int) (5.0 * sr), (int) (2.0 * sr));
            check (lp.getState() == OutputLooper::State::playing && after > -45.0 && before < -100.0,
                   juce::String::formatted ("OVERDUB: what was played over it is in the loop now (550 Hz %.1f dB later, %.1f dB before)", after, before));
        }
        // 4) a double tap stops it (the loop is kept); a tap plays it again from the start; holding clears it
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (9.0 * sr));
            io.clear();
            tone (io, 0.1, 0.9, 330.0);
            run (lp, io, { { 0.05, true }, { 0.1, false }, { 1.05, true }, { 1.1, false },
                           { 2.5, true }, { 2.55, false }, { 2.75, true }, { 2.8, false },     // double tap: stop
                           { 4.0, true }, { 4.05, false },                                     // tap: plays again
                           { 6.0, true }, { 7.5, false } });                                  // hold 1.5 s: clear
            check (dbAt (io, 3.0, 0.9) < -120.0 && dbAt (io, 4.1, 0.8) > -30.0 && dbAt (io, 7.3, 1.5) < -120.0 && lp.getState() == OutputLooper::State::empty
                       && lp.getSeconds() == 0.0,
                   juce::String::formatted ("double tap: stopped (%.0f dB); tap: plays from the start (%.1f dB); hold: cleared (%.0f dB) and "
                                            "stays empty, no new recording (state %d)", dbAt (io, 3.0, 0.9), dbAt (io, 4.1, 0.8), dbAt (io, 7.3, 1.5), (int) lp.getState()));
        }
        // 6) in the plug-in: it records the chain, then keeps playing with HIVE off and with the whole plug-in bypassed;
        //    STING can be its button
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::stingLoop, 1.0f);
            juce::AudioBuffer<float> in (2, (int) (7.0 * sr));
            in.clear();
            tone (in, 0.1, 0.9, 330.0);
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            for (int i = 0; i < in.getNumSamples(); i += 256)
            {
                const double t = i / sr;
                const bool pressed = (t >= 0.05 && t < 0.1) || (t >= 1.05 && t < 1.1);   // STING: rec, play
                setParam (p, ParamIDs::stingHold, pressed ? 1.0f : 0.0f);
                setParam (p, ParamIDs::rbOn, t < 2.0 ? 1.0f : 0.0f);                      // HIVE off at 2 s
                setParam (p, ParamIDs::bypass, t < 4.0 ? 0.0f : 1.0f);                    // the plug-in bypassed at 4 s
                juce::AudioBuffer<float> view (in.getArrayOfWritePointers(), 2, i, juce::jmin (256, in.getNumSamples() - i));
                p.processBlock (view, midi);
            }
            const double hiveOff = dbAt (in, 2.5, 1.0), bypassed = dbAt (in, 5.0, 1.5);
            check ((int) p.getMeters().loopState.load() == (int) OutputLooper::State::playing && hiveOff > -30.0 && std::abs (bypassed - hiveOff) < 3.0,
                   juce::String::formatted ("in the plug-in (STING as its button): it loops on with HIVE off (%.1f dB) and the plug-in bypassed (%.1f dB)",
                                            hiveOff, bypassed));
            check (isPerformanceParameter (ParamIDs::outLoop),
                   "LOOP's button is a performance control (not in presets)");
            SwarmnessAudioProcessor q;
            q.prepareToPlay (sr, 256);
            q.getLicence().setDeveloperBuildForTesting (true);
            std::unique_ptr<juce::AudioProcessorEditor> editor (q.createEditor());
            auto* panel = findChildOfType<MainPanel> (*editor);
            check (panel != nullptr && panel->findLearnableForTests (ParamIDs::outLoop) != nullptr, "LOOP's button under OUT (MIDI-learnable)");
        }
        // 7) in the plug-in, LOOP's own button: held while it plays, it clears - and stays clear (no new recording)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            juce::AudioBuffer<float> in (2, (int) (5.0 * sr));
            in.clear();
            tone (in, 0.1, 0.9, 330.0);
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            for (int i = 0; i < in.getNumSamples(); i += 256)
            {
                const double t = i / sr;
                const bool pressed = (t >= 0.05 && t < 0.15) || (t >= 1.05 && t < 1.15) || (t >= 2.0 && t < 3.5);   // rec, play, hold
                setParam (p, ParamIDs::outLoop, pressed ? 1.0f : 0.0f);
                juce::AudioBuffer<float> view (in.getArrayOfWritePointers(), 2, i, juce::jmin (256, in.getNumSamples() - i));
                p.processBlock (view, midi);
            }
            check ((int) p.getMeters().loopState.load() == (int) OutputLooper::State::empty && dbAt (in, 3.6, 1.3) < -120.0,
                   juce::String::formatted ("LOOP's button held while it plays: cleared and stays clear (state %d, %.0f dB after)",
                                            (int) p.getMeters().loopState.load(), dbAt (in, 3.6, 1.3)));
        }
        // 8) a double tap that stops it does not leave what was played during it in the loop (its first tap is an overdub
        //    for a moment - that is taken back)
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (8.0 * sr));
            io.clear();
            tone (io, 0.1, 0.6, 330.0);
            tone (io, 2.45, 2.85, 550.0);   // played through the double tap
            run (lp, io, { { 0.05, true }, { 0.1, false }, { 1.05, true }, { 1.1, false },
                           { 2.5, true }, { 2.55, false }, { 2.75, true }, { 2.8, false },     // double tap: stop
                           { 4.0, true }, { 4.05, false } });                                  // tap: play again
            const double left = toneDb (io, sr, 550.0, (int) (4.2 * sr), (int) (3.0 * sr)), loop = toneDb (io, sr, 330.0, (int) (4.2 * sr), (int) (3.0 * sr));
            check (left < loop - 60.0, juce::String::formatted ("a double tap to stop leaves nothing of what was played meanwhile (550 Hz %.1f dB, the loop's 330 Hz %.1f dB)",
                                                                 left, loop));
        }
        // 5) a pedal left down from the first tap does not wipe the recording
        {
            OutputLooper lp;
            lp.prepare (sr);
            juce::AudioBuffer<float> io (2, (int) (3.0 * sr));
            io.clear();
            tone (io, 0.1, 2.0, 330.0);
            run (lp, io, { { 0.05, true } });
            check (lp.getState() == OutputLooper::State::recording && lp.getSeconds() > 2.9,
                   juce::String::formatted ("held down from the first tap: still recording (%.1f s)", lp.getSeconds()));
        }
    }

    void testHiveTrailsTiming()
    {
        std::printf ("\nHIVE TRAILS with SYNC: the repeats stay on the grid (the shifter's delay is not added on every pass)\n");
        const double sr = 48000.0;
        HiveBlock h;
        h.prepare (sr, 256);
        HiveBlock::Settings st;
        st.voicesOn = true; st.raw = false; st.pitchSemis = 7.0f; st.drone = 1.0f; st.queen = 0.0f; st.tracking = 1.0f;
        st.trails = 0.7f; st.repeatSeconds = 0.25f; st.mix = 1.0f;
        juce::AudioBuffer<float> out (2, (int) (4.0 * sr));
        out.clear();
        for (int i = 0; i < (int) (0.12 * sr); ++i)
        {
            const double t = i / sr;
            const float x = (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t) * juce::jmin (1.0, t / 0.003, (0.12 - t) / 0.02));
            for (int ch = 0; ch < 2; ++ch)
                out.setSample (ch, (int) (0.5 * sr) + i, x);
        }
        for (int i = 0; i < out.getNumSamples(); i += 256)
        {
            st.hostStep = (i / sr) / 0.25;   // the song's position in steps (what the processor passes with SYNC)
            h.setParams (st);
            float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
            h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
        }
        // repeat onsets: a 2 ms envelope jumping over 3x what it was 10 ms before
        std::vector<double> onsets;
        const int w = (int) (0.002 * sr), back = 5;
        std::vector<float> env;
        for (int i = 0; i + w < out.getNumSamples(); i += w)
            env.push_back (out.getRMSLevel (0, i, w));
        for (size_t k = (size_t) back; k < env.size(); ++k)
            if (env[k] > 3.0f * env[k - (size_t) back] && env[k] > 1.0e-3f && (onsets.empty() || (double) k * w / sr - onsets.back() > 0.15))
                onsets.push_back ((double) k * w / sr);
        bool ok = onsets.size() >= 7;
        juce::String gaps;
        double drift = 0.0;
        for (size_t k = 1; k < juce::jmin ((size_t) 7, onsets.size()); ++k)
            gaps << juce::String ((onsets[k] - onsets[k - 1]) * 1000.0, 0) << " ";
        if (onsets.size() >= 7)
            drift = ((onsets[6] - onsets[1]) / 5.0 - 0.25) * 1000.0;   // the average gap's error, after the first
        ok = ok && std::abs (drift) < 3.0;
        check (ok, juce::String::formatted ("SYNC 250 ms: the gaps between the repeats %s ms (on average %+.1f ms off the grid)", gaps.trim().toRawUTF8(), drift));
    }

    void testHiveScale()
    {
        std::printf ("\nHIVE SCALE: FRENZY's jumps land on the scale's degrees\n");
        const double sr = 48000.0;
        // the DRONE alone on a 220 Hz sine, FRENZY only (no ANGER / BUZZ), SNAP on: which semitones does it land on?
        auto landings = [sr] (int scale)
        {
            HiveBlock h;
            h.prepare (sr, 256);
            HiveBlock::Settings st;
            st.voicesOn = true; st.snap = true; st.raw = false; st.pitchSemis = 0.0f; st.drone = 1.0f; st.queen = 0.0f;
            st.tracking = 1.0f; st.trails = 0.0f; st.frenzy = 0.6f; st.mix = 1.0f; st.scale = scale;
            h.setParams (st);
            auto out = makeSine (sr, (int) (8.0 * sr), 220.0);
            for (int i = 0; i < out.getNumSamples(); i += 256)
            {
                float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
            }
            // pitch per 30 ms frame: the first autocorrelation peak (110..440 Hz), interpolated
            auto frameHz = [&] (int from)
            {
                const int len = (int) (0.03 * sr), lo = (int) (sr / 460.0), hi = (int) (sr / 100.0);
                std::vector<double> r ((size_t) (hi + 2), 0.0);
                double best = 0.0;
                for (int lag = lo; lag <= hi + 1; ++lag)
                {
                    double num = 0.0, e0 = 0.0, e1 = 0.0;
                    for (int i = 0; i < len; ++i)
                    {
                        const double x = out.getSample (0, from + i), y = out.getSample (0, from + i + lag);
                        num += x * y; e0 += x * x; e1 += y * y;
                    }
                    r[(size_t) lag] = num / std::sqrt (e0 * e1 + 1.0e-30);
                    best = juce::jmax (best, r[(size_t) lag]);
                }
                for (int lag = lo + 1; lag <= hi; ++lag)
                    if (r[(size_t) lag] > 0.95 * best && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1])
                    {
                        const double den = r[(size_t) lag - 1] - 2.0 * r[(size_t) lag] + r[(size_t) lag + 1];
                        const double off = std::abs (den) > 1.0e-12 ? 0.5 * (r[(size_t) lag - 1] - r[(size_t) lag + 1]) / den : 0.0;
                        return sr / ((double) lag + off);
                    }
                return 0.0;
            };
            std::set<int> seen;
            double last = 0.0;
            for (int f = 20; f < 260; ++f)
            {
                const double hz = frameHz ((int) (f * 0.03 * sr));
                const double semis = 12.0 * std::log2 (juce::jmax (1.0, hz) / 220.0);
                if (std::abs (semis - last) < 0.3 && std::abs (semis - std::round (semis)) < 0.3)
                    seen.insert ((((int) std::lround (semis)) % 12 + 12) % 12);
                last = semis;
            }
            return seen;
        };
        auto describe = [] (const std::set<int>& s) { juce::String t; for (int v : s) t << v << " "; return t.trim(); };
        const auto major = landings (2), fifths = landings (0);
        const std::set<int> majorDegrees { 0, 2, 4, 5, 7, 9, 11 }, fifthDegrees { 0, 5, 7 };
        bool inMajor = major.size() >= 4, inFifths = ! fifths.empty();
        for (int v : major)  inMajor = inMajor && majorDegrees.count (v) > 0;
        for (int v : fifths) inFifths = inFifths && fifthDegrees.count (v) > 0;
        check (inMajor, "MAJOR: lands on " + describe (major) + " (semitones from the note, mod 12)");
        check (inFifths, "4THS / 5THS (the default, as before): lands on " + describe (fifths));
        SwarmnessAudioProcessor q;
        check (q.getPresetManager().parameterIdsOf (Chain::pitch).contains (ParamIDs::hvScale)
                   && std::abs (q.getAPVTS().getParameter (ParamIDs::hvScale)->getDefaultValue()) < 1.0e-6f,
               "SCALE belongs to HIVE; its default is 4THS / 5THS");
        q.prepareToPlay (sr, 256);
        q.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (q.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        if (panel != nullptr)
            panel->showPage (MainPanel::hivePage);
        check (panel != nullptr && panel->findLearnableForTests (ParamIDs::hvScale) != nullptr, "HIVE page: the SCALE knob, with MANGLE");
    }

    void testHiveGrit()
    {
        std::printf ("\nHIVE GRIT / CRUSH: the cheap, broken shifter for the voices and trails too\n");
        const double sr = 48000.0;
        auto run = [sr] (float grit, float crush, double hz)
        {
            HiveBlock h;
            h.prepare (sr, 256);
            HiveBlock::Settings st;
            st.voicesOn = true; st.snap = true; st.raw = false; st.pitchSemis = 12.0f; st.drone = 1.0f; st.queen = 0.0f;
            st.tracking = 1.0f; st.trails = 0.0f; st.mix = 1.0f; st.grit = grit; st.crush = crush;
            h.setParams (st);
            auto out = makeSine (sr, (int) (3.0 * sr), hz);
            for (int i = 0; i < out.getNumSamples(); i += 256)
            {
                float* ptr[2] { out.getWritePointer (0, i), out.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, out.getNumSamples() - i));
            }
            return out;
        };
        // the octave's pitch per 50 ms frame (autocorrelation near 440 Hz, interpolated)
        auto frameCents = [sr] (const juce::AudioBuffer<float>& b, int from)
        {
            const int len = (int) (0.05 * sr), centre = (int) std::round (sr / 440.0);
            std::vector<double> r;
            for (int lag = centre - 25; lag <= centre + 25; ++lag)
            {
                double num = 0.0, e0 = 0.0, e1 = 0.0;
                for (int i = 0; i < len; ++i)
                {
                    const double x = b.getSample (0, from + i), y = b.getSample (0, from + i + lag);
                    num += x * y; e0 += x * x; e1 += y * y;
                }
                r.push_back (num / std::sqrt (e0 * e1 + 1.0e-30));
            }
            const int k = juce::jlimit (1, (int) r.size() - 2, (int) (std::max_element (r.begin(), r.end()) - r.begin()));
            const double den = r[(size_t) k - 1] - 2.0 * r[(size_t) k] + r[(size_t) k + 1];
            const double off = std::abs (den) > 1.0e-12 ? 0.5 * (r[(size_t) k - 1] - r[(size_t) k + 1]) / den : 0.0;
            return 1200.0 * std::log2 (sr / ((double) (centre - 25 + k) + off) / 440.0);
        };
        auto spread = [&] (const juce::AudioBuffer<float>& b)
        {
            std::vector<double> c;
            for (int f = 0; f < 30; ++f)
                c.push_back (frameCents (b, (int) ((1.0 + 0.05 * f) * sr)));
            const double mean = std::accumulate (c.begin(), c.end(), 0.0) / (double) c.size();
            double v = 0.0;
            for (auto x : c) v += (x - mean) * (x - mean);
            return std::sqrt (v / (double) c.size());
        };
        const double s0 = spread (run (0.0f, 0.0f, 220.0)), s1 = spread (run (1.0f, 0.0f, 220.0));
        check (s1 > 25.0 && s0 < 6.0, juce::String::formatted ("GRIT: the DRONE's pitch jitters %.0f cents (sd) at 100%%, %.1f at 0", s1, s0));

        // CRUSH: a high note (5.5 kHz up an octave) aliases; at 0 it does not
        auto aliasing = [sr] (const juce::AudioBuffer<float>& b)
        {
            constexpr int order = 16, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            for (int i = 0; i < n; ++i)
                d[(size_t) i] = b.getSample (0, (int) (1.0 * sr) + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
            fft.performFrequencyOnlyForwardTransform (d.data());
            double near = 1.0e-30, far = 1.0e-30;
            for (int k = 1; k < n / 2; ++k)
            {
                const double hz = k * sr / n, e = (double) d[(size_t) k] * d[(size_t) k];
                if (hz < 20.0) continue;
                (std::abs (hz - 11000.0) < 600.0 ? near : far) += e;
            }
            return 10.0 * std::log10 (far / near);
        };
        const double a0 = aliasing (run (0.0f, 0.0f, 5500.0)), a1 = aliasing (run (0.0f, 1.0f, 5500.0));
        check (a1 > -25.0 && a0 < -50.0, juce::String::formatted ("CRUSH: aliasing %.1f dB at 100%%, %.1f dB at 0", a1, a0));

        SwarmnessAudioProcessor q;
        const auto ids = q.getPresetManager().parameterIdsOf (Chain::pitch);
        check (ids.contains (ParamIDs::hvGrit) && ids.contains (ParamIDs::hvCrush), "GRIT and CRUSH are HIVE's too");
        q.prepareToPlay (sr, 256);
        q.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (q.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        bool shown = false;
        if (panel != nullptr)
        {
            panel->showPage (MainPanel::hivePage);
            auto* g = panel->findLearnableForTests (ParamIDs::hvGrit);
            auto* c = panel->findLearnableForTests (ParamIDs::hvCrush);
            auto* sc = panel->findLearnableForTests (ParamIDs::hvScale);
            shown = g != nullptr && c != nullptr && sc != nullptr && ! g->getBounds().intersects (c->getBounds());
        }
        check (shown, "HIVE page: GRIT and CRUSH in the strip, SCALE in the title row");
    }

    void testUpShiftAliasing()
    {
        std::printf ("\nUp-shifted voices: no aliasing (what lies above the voice's Nyquist is filtered before the shift)\n");
        const double sr = 48000.0;
        // a bright harmonic note (330 Hz, harmonics to 20 kHz), 3 s
        juce::AudioBuffer<float> note (2, (int) (3.0 * sr));
        for (int i = 0; i < note.getNumSamples(); ++i)
        {
            double v = 0.0;
            for (int h = 1; h * 330.0 < 20000.0; ++h)
                v += std::sin (juce::MathConstants<double>::twoPi * 330.0 * h * i / sr) / std::pow ((double) h, 0.8);
            for (int ch = 0; ch < 2; ++ch)
                note.setSample (ch, i, (float) (0.08 * v));
        }
        // energy well away from every harmonic of the voice (aliases fold to in-between frequencies), against the voice
        auto junkDb = [sr] (const juce::AudioBuffer<float>& b, double voiceHz)
        {
            constexpr int order = 16, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<float> d ((size_t) n * 2, 0.0f);
            const int start = (int) (1.0 * sr);
            for (int i = 0; i < n; ++i)
                d[(size_t) i] = b.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
            fft.performFrequencyOnlyForwardTransform (d.data());
            double voice = 1.0e-30, far = 1.0e-30;
            for (int k = 1; k < n / 2; ++k)
            {
                const double hz = k * sr / n;
                if (hz < 30.0 || hz > 20000.0) continue;
                const double h = std::round (hz / voiceHz), off = std::abs (hz - h * voiceHz);
                const double e = (double) d[(size_t) k] * d[(size_t) k];
                if (h >= 1.0 && off < juce::jmax (4.0, 0.003 * hz)) voice += e;
                else if (off > 0.25 * voiceHz || h < 1.0) far += e;
            }
            return 10.0 * std::log10 (far / voice);
        };
        auto hive = [&] (float pitch, float drone, float queen)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbMix, 100.0f);
            setParam (p, ParamIDs::rbMagic, 0.0f);
            setParam (p, ParamIDs::rbRaw, 0.0f);
            setParam (p, ParamIDs::rbPitch, pitch);
            setParam (p, ParamIDs::rbPrimary, drone);
            setParam (p, ParamIDs::rbSecondary, queen);
            return render (p, note, sr, 256);
        };
        auto shift = [&] (const char* sw)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::shRaw, 0.0f);
            setParam (p, sw, 1.0f);
            return render (p, note, sr, 256);
        };
        const double queen = junkDb (hive (12.0f, 0.0f, 100.0f), 1320.0), drone = junkDb (hive (12.0f, 100.0f, 0.0f), 660.0);
        const double two = junkDb (shift (ParamIDs::oct2), 1320.0), one = junkDb (shift (ParamIDs::oct1), 660.0);
        check (queen < -40.0 && drone < -45.0, juce::String::formatted ("HIVE on a bright 330 Hz note: QUEEN +24 %.1f dB of aliasing, DRONE +12 %.1f dB", queen, drone));
        check (two < -40.0 && one < -45.0, juce::String::formatted ("SHIFT on it: +2 OCT %.1f dB of aliasing, +1 OCT %.1f dB", two, one));

        // RAW: dark and lo-fi, but its converter no longer folds anything back either
        auto hiveRaw = [&]
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbMix, 100.0f);
            setParam (p, ParamIDs::rbMagic, 0.0f);
            setParam (p, ParamIDs::rbRaw, 1.0f);
            setParam (p, ParamIDs::rbPitch, 12.0f);
            setParam (p, ParamIDs::rbPrimary, 100.0f);
            setParam (p, ParamIDs::rbSecondary, 0.0f);
            return render (p, note, sr, 256);
        };
        auto shiftRaw = [&]
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rise, 0.0f);
            setParam (p, ParamIDs::shRaw, 1.0f);
            setParam (p, ParamIDs::oct1, 1.0f);
            return render (p, note, sr, 256);
        };
        const double hr = junkDb (hiveRaw(), 660.0), sraw = junkDb (shiftRaw(), 660.0);
        check (hr < -40.0 && sraw < -40.0, juce::String::formatted ("RAW: HIVE DRONE +12 %.1f dB of aliasing, SHIFT +1 OCT %.1f dB", hr, sraw));
    }

    void testDeckAlignment()
    {
        std::printf ("\nThe deck: INPUT / GATE / IN at the left, OUT / VOLUME at the right, lined up\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        if (! check (panel != nullptr, "the panel is there"))
            return;
        for (bool mini : { false, true })
        {
            panel->setMini (mini);
            const juce::String view (mini ? "PLAY view" : "full view");
            auto at = [&] (juce::Component* c) { return c == nullptr ? juce::Rectangle<int>() : panel->getLocalArea (c->getParentComponent(), c->getBounds()); };
            const auto input = at (panel->findLearnableForTests (ParamIDs::input)), gate = at (panel->findLearnableForTests (ParamIDs::inGate));
            const auto volume = at (panel->findLearnableForTests (ParamIDs::output));
            const auto freeze = at (panel->findLearnableForTests (ParamIDs::outFreeze)), stop = at (panel->findLearnableForTests (ParamIDs::outStop));
            std::vector<juce::Rectangle<int>> meters;
            juce::Rectangle<int> learn;
            for (auto* c : panel->getChildren())
            {
                if (dynamic_cast<LevelMeter*> (c) != nullptr && c->isVisible())
                    meters.push_back (c->getBounds());
                if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == "LEARN")
                    learn = b->getBounds();
            }
            if (! check (meters.size() == 2 && ! input.isEmpty() && ! volume.isEmpty() && ! learn.isEmpty(), view + ": the deck's controls are there"))
                continue;
            std::sort (meters.begin(), meters.end(), [] (auto& a, auto& b) { return a.getX() < b.getX(); });
            const auto in = meters[0], out = meters[1];
            const int W = panel->getWidth();
            check (input.getY() == gate.getY() && input.getY() == volume.getY() && input.getHeight() == volume.getHeight()
                   && input.getWidth() == volume.getWidth() && gate.getWidth() == input.getWidth(),
                   view + ": INPUT, GATE and VOLUME are one size, on one line");
            check (in.getY() == input.getY() && out.getY() == input.getY() && in.getHeight() == out.getHeight() && in.getBottom() <= learn.getY(),
                   view + ": the IN and OUT meters start on the knobs' caption line, over their buttons");
            check (learn.getY() == freeze.getY() && freeze.getY() == stop.getY() && learn.getHeight() == freeze.getHeight()
                   && freeze.getHeight() == stop.getHeight() && learn.getBottom() <= input.getBottom(),
                   view + ": LEARN, FREEZE and STOP on one row, inside the knobs' height");
            check (learn.getX() == in.getX() && learn.getRight() <= in.getRight() && freeze.getX() == out.getX() && stop.getRight() == out.getRight(),
                   view + ": the buttons sit under their meters, edge to edge");
            check (input.getX() == W - volume.getRight() && in.getRight() + out.getX() == W,
                   view + juce::String::formatted (": the two sides mirror each other (margins %d / %d, meters end %d / start %d)",
                                                   input.getX(), W - volume.getRight(), in.getRight(), out.getX()));
        }
        panel->setMini (false);
    }

    void testLogoFits()
    {
        std::printf ("\nThe logo sits in the top-left corner, clear of the chain and the preset bar\n");
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getLicence().setDeveloperBuildForTesting (true);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* panel = findChildOfType<MainPanel> (*editor);
        auto* chain = panel != nullptr ? findChildOfType<ChainStrip> (*panel) : nullptr;
        auto* bar = panel != nullptr ? findChildOfType<PresetBar> (*panel) : nullptr;
        if (! check (panel != nullptr && chain != nullptr && bar != nullptr, "the panel, the chain and the preset bar are there"))
            return;
        for (bool mini : { false, true })
        {
            panel->setMini (mini);
            const auto logo = panel->logoBoundsForTests();
            const auto chainTop = panel->getLocalArea (chain->getParentComponent(), chain->getBounds()).getY();
            check (! logo.isEmpty() && logo.getBottom() <= (float) chainTop - 2.0f && logo.getRight() <= (float) bar->getX() - 8.0f
                   && logo.getY() >= 0.0f && logo.getX() >= 0.0f && logo.getWidth() >= 140.0f,
                   juce::String::formatted ("%s: the logo %.0f x %.0f at (%.0f, %.0f), the chain from y %d, the preset bar from x %d",
                                            mini ? "PLAY view" : "full view", logo.getWidth(), logo.getHeight(), logo.getX(), logo.getY(),
                                            chainTop, bar->getX()));
        }
        panel->setMini (false);
    }

    void testTails()
    {
        std::printf ("\nTails: RELEASE, TRAILS, scenes\n");
        const double sr = 48000.0;
        auto dbAt = [sr] (const juce::AudioBuffer<float>& b, double at, double len)
        {
            return (double) juce::Decibels::gainToDecibels (b.getRMSLevel (0, (int) (at * sr), (int) (len * sr)) + 1.0e-9f, -200.0f);
        };
        auto playThenSilence = [sr] (double seconds, double playFor)
        {
            auto b = makeGuitar (sr, (int) (seconds * sr));
            for (int ch = 0; ch < 2; ++ch)
                b.clear (ch, (int) (playFor * sr), b.getNumSamples() - (int) (playFor * sr));
            return b;
        };
        auto renderSeq = [sr] (SwarmnessAudioProcessor& p, juce::AudioBuffer<float>& buf, const std::function<void (double)>& each)
        {
            p.prepareToPlay (sr, 256);
            juce::MidiBuffer midi;
            for (int start = 0; start < buf.getNumSamples(); start += 256)
            {
                if (each) each ((double) start / sr);
                juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, start, juce::jmin (256, buf.getNumSamples() - start));
                p.processBlock (view, midi);
            }
        };

        {
            // CRYPT FREEZE released: the pad goes back to DECAY over RELEASE, not at once
            auto run = [&] (float release)
            {
                ReverbStage r;
                r.prepare (sr, 256);
                ReverbStage::Settings s;
                s.on = true; s.mix = 1.0f; s.type = ReverbStage::hall; s.decay = 1.0f; s.lowCutHz = 20.0f; s.release = release;
                r.setParams (s);
                juce::AudioBuffer<float> buf (2, (int) (sr * 3.0));
                buf.clear();
                buf.setSample (0, 4800, 0.5f);
                buf.setSample (1, 4800, 0.5f);
                for (int i = 0; i < buf.getNumSamples(); i += 256)
                {
                    s.freeze = i >= (int) (0.3 * sr) && i < (int) (2.0 * sr);
                    r.setParams (s);
                    float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                    r.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
                }
                return buf;
            };
            const auto slow = run (2.0f), fast = run (0.1f);
            const double held = dbAt (slow, 1.6, 0.3), s05 = dbAt (slow, 2.5, 0.1), f05 = dbAt (fast, 2.5, 0.1);
            check (allFinite (slow) && s05 > held - 12.0 && f05 < held - 25.0,
                   juce::String::formatted ("CRYPT FREEZE released: 0.5 s later %.1f dB with RELEASE 2 s, %.1f dB with 0.1 s (held %.1f dB)",
                                            s05 - held, f05 - held, held));
        }
        {
            // HAUNT HOLD released: the loop goes back to FEEDBACK over RELEASE
            auto run = [&] (float release)
            {
                HauntBlock h;
                h.prepare (sr, 256);
                HauntBlock::Settings s;
                s.on = true; s.mix = 1.0f; s.feedback = 0.3f; s.timeMs = 120.0f; s.lowCutHz = 20.0f; s.highCutHz = 20000.0f; s.mod = 0.0f;
                s.release = release;
                auto buf = playThenSilence (3.0, 1.0);
                for (int i = 0; i < buf.getNumSamples(); i += 256)
                {
                    s.hold = i >= (int) (0.9 * sr) && i < (int) (2.0 * sr);
                    h.setParams (s);
                    float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                    h.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
                }
                return buf;
            };
            const auto slow = run (1.5f), fast = run (0.1f);
            const double held = dbAt (slow, 1.5, 0.4), s05 = dbAt (slow, 2.5, 0.1), f05 = dbAt (fast, 2.5, 0.1);
            check (allFinite (slow) && s05 > held - 12.0 && f05 < held - 25.0,
                   juce::String::formatted ("HAUNT HOLD released: 0.5 s later %.1f dB with RELEASE 1.5 s, %.1f dB with 0.1 s", s05 - held, f05 - held));
        }
        {
            // output FREEZE: the pad fades over its RELEASE
            auto run = [&] (float release)
            {
                OutputHold h;
                h.prepare (sr, 256);
                auto buf = makeSine (sr, (int) (4.0 * sr), 330.0, 0.3f);
                for (int ch = 0; ch < 2; ++ch)
                    buf.clear (ch, (int) sr, buf.getNumSamples() - (int) sr);
                for (int i = 0; i < buf.getNumSamples(); i += 256)
                {
                    h.setParams (i >= (int) (0.8 * sr) && i < (int) (1.5 * sr), false, 1.0f, 0.6f, release);
                    float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                    h.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
                }
                return buf;
            };
            const auto slow = run (2.0f), fast = run (0.3f);
            const double held = dbAt (slow, 1.2, 0.2), s04 = dbAt (slow, 1.9, 0.1), f04 = dbAt (fast, 1.9, 0.1), sEnd = dbAt (slow, 3.6, 0.2);
            check (allFinite (slow) && s04 > held - 20.0 && f04 < held - 40.0 && sEnd < held - 50.0,
                   juce::String::formatted ("output FREEZE released: 0.4 s later %.1f dB with RELEASE 2 s, %.1f dB with 0.3 s; %.1f dB after 2.1 s",
                                            s04 - held, f04 - held, sEnd - held));
        }
        for (bool trails : { true, false })
        {
            // the plug-in bypassed: TRAILS on, CRYPT rings on over the dry; off, it fades over RELEASE
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            setParam (p, ParamIDs::revDecay, 4.0f);
            setParam (p, ParamIDs::revRelease, 0.3f);
            setParam (p, ParamIDs::revTrails, trails ? 1.0f : 0.0f);
            auto buf = playThenSilence (2.0, 1.0);
            renderSeq (p, buf, [&] (double t) { if (t >= 1.0) setParam (p, ParamIDs::bypass, 1.0f); });
            const double before = dbAt (buf, 0.8, 0.2), after = dbAt (buf, 1.5, 0.2);
            if (trails)
                check (allFinite (buf) && after > before - 30.0,
                       juce::String::formatted ("bypassed, CRYPT TRAILS on: the tail rings on (%.1f dB 0.5 s later)", after - before));
            else
                check (allFinite (buf) && after < before - 60.0,
                       juce::String::formatted ("bypassed, CRYPT TRAILS off: the tail gone within RELEASE (%.1f dB 0.5 s later)", after - before));
        }
        {
            // HAUNT's repeats ring on through bypass too
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::dlOn, 1.0f);
            setParam (p, ParamIDs::dlMix, 50.0f);
            setParam (p, ParamIDs::dlFeedback, 60.0f);
            setParam (p, ParamIDs::dlTime, 300.0f);
            auto buf = playThenSilence (2.0, 1.0);
            renderSeq (p, buf, [&] (double t) { if (t >= 1.0) setParam (p, ParamIDs::bypass, 1.0f); });
            const double before = dbAt (buf, 0.8, 0.2), after = dbAt (buf, 1.4, 0.3);
            check (allFinite (buf) && after > before - 30.0,
                   juce::String::formatted ("bypassed, HAUNT TRAILS on: the repeats ring on (%.1f dB)", after - before));
        }
        {
            // a footswitch let go while bypassed: what it brought in rings out
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::bypass, 1.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            setParam (p, ParamIDs::revDecay, 4.0f);
            setParam (p, ParamIDs::stingBlock[Chain::crypt], 1.0f);   // STING: CRYPT On
            auto buf = playThenSilence (2.0, 1.0);
            renderSeq (p, buf, [&] (double t) { setParam (p, ParamIDs::stingHold, t < 1.0 ? 1.0f : 0.0f); });
            const double before = dbAt (buf, 0.8, 0.2), after = dbAt (buf, 1.4, 0.2);
            check (allFinite (buf) && after > before - 30.0,
                   juce::String::formatted ("STING (CRYPT) released while bypassed: the tail rings out (%.1f dB)", after - before));
        }
        {
            // bypassed with the input still playing: the tail rings over the dry, then the bypass is exact again
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            setParam (p, ParamIDs::revDecay, 1.0f);
            const auto input = makeGuitar (sr, (int) (8.0 * sr));
            auto buf = input;
            renderSeq (p, buf, [&] (double t) { if (t >= 1.0) setParam (p, ParamIDs::bypass, 1.0f); });
            const double ringing = nullDb (buf, input, p.getLatencySamples(), (int) (1.1 * sr), (int) (1.4 * sr));
            const double later = nullDb (buf, input, p.getLatencySamples(), (int) (5.0 * sr), buf.getNumSamples());
            check (ringing > -40.0 && later < -120.0,
                   juce::String::formatted ("bypassed while playing: the tail over the dry (%.1f dB), then a null of %.1f dB once it is gone", ringing, later));
        }
        for (bool trails : { true, false })
        {
            // the block switched off: TRAILS on = spill-over, off = the tail fades over RELEASE
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            setParam (p, ParamIDs::revDecay, 4.0f);
            setParam (p, ParamIDs::revRelease, 0.5f);
            setParam (p, ParamIDs::revTrails, trails ? 1.0f : 0.0f);
            setParam (p, ParamIDs::dlOn, 1.0f);
            setParam (p, ParamIDs::dlMix, 50.0f);
            setParam (p, ParamIDs::dlFeedback, 70.0f);
            setParam (p, ParamIDs::dlRelease, 0.5f);
            setParam (p, ParamIDs::dlTrails, trails ? 1.0f : 0.0f);
            auto buf = playThenSilence (2.5, 1.0);
            renderSeq (p, buf, [&] (double t) { if (t >= 1.0) { setParam (p, ParamIDs::revOn, 0.0f); setParam (p, ParamIDs::dlOn, 0.0f); } });
            const double before = dbAt (buf, 0.8, 0.2), after = dbAt (buf, 1.7, 0.3);
            if (trails)
                check (after > before - 30.0, juce::String::formatted ("CRYPT + HAUNT off, TRAILS on: they ring out (%.1f dB)", after - before));
            else
                check (after < before - 60.0, juce::String::formatted ("CRYPT + HAUNT off, TRAILS off: gone within RELEASE (%.1f dB)", after - before));
        }
        {
            // a scene with a shorter DECAY: the tail glides to it instead of collapsing
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            setParam (p, ParamIDs::revDecay, 8.0f);
            setParam (p, ParamIDs::scene, 1.0f);   // B: a copy of A
            setParam (p, ParamIDs::revDecay, 0.5f);
            setParam (p, ParamIDs::scene, 0.0f);
            auto buf = playThenSilence (2.0, 1.0);
            renderSeq (p, buf, [&] (double t) { if (t >= 1.05) setParam (p, ParamIDs::scene, 1.0f); });
            const double at = dbAt (buf, 1.0, 0.05), later = dbAt (buf, 1.3, 0.05);
            check (later > at - 15.0, juce::String::formatted ("scene B (DECAY 0.5 s) over an 8 s tail: %.1f dB 0.25 s later (no collapse)", later - at));
        }
        {
            // a new reverb TYPE: the old tail fades out over 0.3 s
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revDecay, 4.0f);
            auto buf = playThenSilence (2.0, 1.0);
            renderSeq (p, buf, [&] (double t) { if (t >= 1.2) setParam (p, ParamIDs::revType, (float) ReverbStage::room); });
            const double before = dbAt (buf, 1.1, 0.1), after = dbAt (buf, 1.25, 0.05);
            check (after > before - 12.0, juce::String::formatted ("a new TYPE: the old tail fades (%.1f dB 50..100 ms later)", after - before));
        }
        {
            // the new controls are CRYPT's / HAUNT's (block copy, block presets) and every scene keeps its own
            SwarmnessAudioProcessor p;
            auto& pm = p.getPresetManager();
            const auto crypt = pm.parameterIdsOf (Chain::crypt), haunt = pm.parameterIdsOf (Chain::haunt);
            auto val = [&] (const char* id) { auto* q = p.getAPVTS().getParameter (id); return q->convertFrom0to1 (q->getValue()); };
            resetToInit (p);
            setParam (p, ParamIDs::scene, 1.0f);
            setParam (p, ParamIDs::revRelease, 5.0f);
            setParam (p, ParamIDs::outFreezeRelease, 6.0f);
            setParam (p, ParamIDs::scene, 0.0f);
            const bool aKept = std::abs (val (ParamIDs::revRelease) - 2.0f) < 0.05f && std::abs (val (ParamIDs::outFreezeRelease) - 2.0f) < 0.05f;
            setParam (p, ParamIDs::scene, 1.0f);
            const bool bKept = std::abs (val (ParamIDs::revRelease) - 5.0f) < 0.05f && std::abs (val (ParamIDs::outFreezeRelease) - 6.0f) < 0.05f;
            check (crypt.contains (ParamIDs::revRelease) && crypt.contains (ParamIDs::revTrails)
                   && haunt.contains (ParamIDs::dlRelease) && haunt.contains (ParamIDs::dlTrails) && aKept && bKept,
                   "RELEASE / TRAILS belong to CRYPT and HAUNT; they and the output FREEZE release are kept per scene");
            auto def = [&] (const char* id) { auto* q = p.getAPVTS().getParameter (id); return q->convertFrom0to1 (q->getDefaultValue()); };
            check (std::abs (def (ParamIDs::revRelease) - 2.0f) < 0.01f && std::abs (def (ParamIDs::dlRelease) - 1.5f) < 0.01f
                   && std::abs (def (ParamIDs::outFreezeRelease) - 2.0f) < 0.01f && def (ParamIDs::revTrails) > 0.5f && def (ParamIDs::dlTrails) > 0.5f,
                   "defaults: CRYPT RELEASE 2 s, HAUNT 1.5 s, output FREEZE 2 s, TRAILS on");
        }
        {
            // bypassed while a hot fuzz-into-reverb tail rings: still under the limiter, no jump at the end of the ramp
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 70.0f);
            setParam (p, ParamIDs::revDecay, 8.0f);
            setParam (p, ParamIDs::fuzzOn, 1.0f);
            setParam (p, ParamIDs::output, 12.0f);
            auto buf = makeGuitar (sr, (int) (2.0 * sr));
            renderSeq (p, buf, [&] (double t) { if (t >= 1.0) setParam (p, ParamIDs::bypass, 1.0f); });
            float step = 0.0f;
            for (int i = (int) (1.0 * sr); i < (int) (1.2 * sr); ++i)
                step = juce::jmax (step, std::abs (buf.getSample (0, i) - buf.getSample (0, i - 1)));
            const float peak = buf.getMagnitude (0, (int) (1.0 * sr), (int) sr);
            check (peak < 0.95f && step < 0.6f,
                   juce::String::formatted ("bypassed over a hot tail: peak %.3f (the limiter's ceiling 0.944), largest step %.3f", peak, step));
        }
        {
            // HAUNT, TRAILS off, past 100 % FEEDBACK: once faded, the repeats are gone for good (they do not grow back)
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::dlOn, 1.0f);
            setParam (p, ParamIDs::dlMix, 50.0f);
            setParam (p, ParamIDs::dlFeedback, 110.0f);
            setParam (p, ParamIDs::dlDiffuse, 60.0f);
            setParam (p, ParamIDs::dlTrails, 0.0f);
            setParam (p, ParamIDs::dlRelease, 0.3f);
            auto buf = playThenSilence (7.0, 1.0);
            renderSeq (p, buf, [&] (double t) { setParam (p, ParamIDs::dlOn, t < 1.0 || t >= 6.0 ? 1.0f : 0.0f); });
            check (dbAt (buf, 6.1, 0.8) < -100.0, juce::String::formatted ("HAUNT 110 %%, TRAILS off: switched on again later, %.1f dB of old repeats",
                                                                         dbAt (buf, 6.1, 0.8)));
        }
        {
            // CRYPT, TRAILS off, a long PRE-DELAY: what was still in the pre-delay does not refill the cleared tail
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revDecay, 4.0f);
            setParam (p, ParamIDs::revPreDelay, 250.0f);
            setParam (p, ParamIDs::revTrails, 0.0f);
            setParam (p, ParamIDs::revRelease, 0.1f);
            auto buf = playThenSilence (3.0, 1.0);
            renderSeq (p, buf, [&] (double t) { setParam (p, ParamIDs::revOn, t < 1.0 || t >= 2.0 ? 1.0f : 0.0f); });
            check (dbAt (buf, 2.1, 0.5) < -100.0, juce::String::formatted ("CRYPT TRAILS off, PRE-DELAY 250 ms: switched on again, %.1f dB of the old tail",
                                                                         dbAt (buf, 2.1, 0.5)));
        }
        {
            // the same with an impulse response: the convolution's tail goes too
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (1, (int) (2.0 * sr));
                juce::Random rng (7);
                for (int i = 0; i < ir.getNumSamples(); ++i)
                    ir.setSample (0, i, (rng.nextFloat() * 2.0f - 1.0f) * std::exp (-3.0f * (float) i / (float) sr));
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> os (irFile.createOutputStream().release());
                if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (1).withBitsPerSample (24)))
                    w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.loadReverbIR (irFile);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revMix, 100.0f);
            setParam (p, ParamIDs::revType, (float) ReverbStage::impulse);
            setParam (p, ParamIDs::revPreDelay, 0.0f);
            setParam (p, ParamIDs::revTrails, 0.0f);
            setParam (p, ParamIDs::revRelease, 0.1f);
            auto buf = playThenSilence (2.5, 1.0);
            renderSeq (p, buf, [&] (double t) { setParam (p, ParamIDs::revOn, t < 1.0 || t >= 1.5 ? 1.0f : 0.0f); });
            check (dbAt (buf, 0.8, 0.2) > -40.0 && dbAt (buf, 1.6, 0.4) < -100.0,
                   juce::String::formatted ("IR, TRAILS off: playing %.1f dB; switched on again 0.5 s later, %.1f dB of the old tail", dbAt (buf, 0.8, 0.2), dbAt (buf, 1.6, 0.4)));
            irFile.deleteFile();
        }
        {
            // FREEZE let go while the IR type plays: back on a room, the loop decays (the release ran on)
            ReverbStage r;
            juce::AudioBuffer<float> ir (2, (int) (0.5 * sr));
            for (int i = 0; i < ir.getNumSamples(); ++i)
                for (int ch = 0; ch < 2; ++ch)
                    ir.setSample (ch, i, (i == 0 ? 1.0f : 0.0f));
            r.setImpulseResponse (std::move (ir), sr);
            r.prepare (sr, 256);
            ReverbStage::Settings s;
            s.on = true; s.mix = 1.0f; s.type = ReverbStage::hall; s.decay = 1.0f; s.lowCutHz = 20.0f; s.release = 2.0f;
            juce::AudioBuffer<float> buf (2, (int) (6.0 * sr));
            buf.clear();
            for (double at : { 0.1, 3.5 })
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, (int) (at * sr), 0.5f);
            juce::Random rng (3);
            for (int i = (int) (0.5 * sr); i < (int) (3.0 * sr); ++i)   // the IR keeps playing (not idle)
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, i, 0.01f * (rng.nextFloat() * 2.0f - 1.0f));
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                const double t = i / sr;
                s.freeze = t >= 0.2 && t < 1.2;                                          // frozen on HALL, let go on IR
                s.type = t >= 0.5 && t < 3.0 ? ReverbStage::impulse : ReverbStage::hall;
                r.setParams (s);
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                r.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
            const double early = dbAt (buf, 3.6, 0.2), late = dbAt (buf, 5.0, 0.2);
            check (late < early - 60.0, juce::String::formatted ("FREEZE released on IR, then HALL (DECAY 1 s): %.1f dB 1.4 s after a hit", late - early));
        }
        {
            // the output FREEZE pressed again while the last pad still fades: it catches what plays now
            OutputHold h;
            h.prepare (sr, 256);
            juce::AudioBuffer<float> buf (2, (int) (3.0 * sr));
            buf.clear();
            for (int i = 0; i < (int) (1.65 * sr); ++i)
            {
                const double hz = i < (int) sr ? 220.0 : 330.0;
                const float v = 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sr);
                buf.setSample (0, i, v); buf.setSample (1, i, v);
            }
            for (int i = 0; i < buf.getNumSamples(); i += 256)
            {
                const double t = i / sr;
                h.setParams ((t >= 0.5 && t < 1.0) || (t >= 1.6 && t < 2.6), false, 1.0f, 0.6f, 2.0f);
                float* ptr[2] { buf.getWritePointer (0, i), buf.getWritePointer (1, i) };
                h.process (ptr, 2, juce::jmin (256, buf.getNumSamples() - i));
            }
            const int from = (int) (1.8 * sr), len = (int) (0.6 * sr);
            const double newPad = toneDb (buf, sr, 330.0, from, len), oldPad = toneDb (buf, sr, 220.0, from, len);
            check (newPad > oldPad + 10.0, juce::String::formatted ("FREEZE again during the release: the new pad (330 Hz) %.1f dB, the old (220 Hz) %.1f dB",
                                                                    newPad, oldPad));
        }
        {
            // leaving bypass: what still sounds inside the chain (a HIVE trail) comes in on a ramp, not in one sample
            SwarmnessAudioProcessor p;
            resetToInit (p);
            setParam (p, ParamIDs::rbOn, 1.0f);
            setParam (p, ParamIDs::rbMagic, 100.0f);
            setParam (p, ParamIDs::trDry, 1.0f);
            auto buf = playThenSilence (2.0, 0.6);
            const int at = 256 * (int) std::ceil (1.5 * sr / 256.0);
            renderSeq (p, buf, [&] (double t) { setParam (p, ParamIDs::bypass, t >= 0.6 && t < 1.5 ? 1.0f : 0.0f); });
            const float first = buf.getMagnitude (0, at, 24), settled = buf.getMagnitude (0, at + (int) (0.03 * sr), (int) (0.05 * sr));
            check (settled > 1.0e-4f && first < 0.25f * settled,
                   juce::String::formatted ("leaving bypass over a HIVE trail: %.4f in the first 0.5 ms, %.4f once in", first, settled));
        }
        {
            // on screen: TRAILS in the title rows, RELEASE in the strips, the FREEZE button's menu
            SwarmnessAudioProcessor p;
            p.prepareToPlay (48000.0, 256);
            p.getLicence().setDeveloperBuildForTesting (true);
            std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
            auto* panel = findChildOfType<MainPanel> (*editor);
            auto showsWell = [&] (int page, const char* trails, const char* release, const char* neighbour)
            {
                if (panel == nullptr) return false;
                panel->showPage (page);
                auto* t = panel->findLearnableForTests (trails);
                auto* r = panel->findLearnableForTests (release);
                auto* n = panel->findLearnableForTests (neighbour);
                if (t == nullptr || r == nullptr || n == nullptr) return false;
                auto onPanel = [&] (juce::Component* c) { return panel->getLocalArea (c->getParentComponent(), c->getBounds()); };
                const auto tb = onPanel (t), rb = onPanel (r), nb = onPanel (n);
                return t->isVisible() && r->isVisible() && ! tb.intersects (nb) && panel->getLocalBounds().contains (tb)
                       && panel->getLocalBounds().contains (rb) && tb.getWidth() >= 60;
            };
            check (showsWell (MainPanel::cryptPage, ParamIDs::revTrails, ParamIDs::revRelease, ParamIDs::revFreeze),
                   "CRYPT: TRAILS beside FREEZE, RELEASE in the strip");
            check (showsWell (MainPanel::hauntPage, ParamIDs::dlTrails, ParamIDs::dlRelease, ParamIDs::dlHold),
                   "HAUNT: TRAILS beside HOLD, RELEASE in the strip");
            bool hasRelease = false;
            if (panel != nullptr)
            {
                const auto menu = panel->midiMenuForTests (ParamIDs::outFreeze);
                for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                    hasRelease = hasRelease || (it.getItem().text.startsWith ("Release") && it.getItem().subMenu != nullptr);
            }
            check (hasRelease, "the output FREEZE's right-click menu sets its RELEASE");
        }
    }

    #include "RegressionTests.inc"

    /** Every test: its name, the groups `--only` knows it by, the function. A test that is not listed here is an unused
        function - a compiler warning - so none can be written and then forgotten. */
    struct TestCase { const char* name; const char* groups; void (*run)(); };
    const std::vector<TestCase>& allTests()
    {
        static const std::vector<TestCase> tests {
            { "RegressionDsp", "regressions", testRegressionDsp },
            { "NoAllocations", "regressions", testNoAllocations },
            { "RegressionState", "regressions", testRegressionState },
            { "Tuner", "tuner", testTuner },
            { "Favourites", "favourites", testFavourites },
            { "PresetsStable44", "stable", testPresetsStable44 },
            { "PresetsStable48", "stable", testPresetsStable48 },
            { "PresetsStable96", "stable", testPresetsStable96 },
            { "BypassNull", "", testBypassNull },
            { "FootswitchesOverrideBypass", "", testFootswitchesOverrideBypass },
            { "VenomLink", "", testVenomLink },
            { "DryAlignment", "", testDryAlignment },
            { "CleanPathTransparency", "", testCleanPathTransparency },
            { "NoiseOctaves", "", testNoiseOctaves },
            { "ShiftQuality", "shiftquality", testShiftQuality },
            { "ShiftSync", "shiftquality", testShiftSync },
            { "ShiftGrit", "shiftquality", testShiftGrit },
            { "UpShiftAliasing", "shiftquality", testUpShiftAliasing },
            { "FootswitchRelease", "", testFootswitchRelease },
            { "RiseFall", "", testRiseFall },
            { "TrailsInterval", "", testTrailsInterval },
            { "MagicBounded", "magic", testMagicBounded },
            { "FuzzLevel", "", testFuzzLevel },
            { "GlareOctave", "", testGlareOctave },
            { "HiveMix", "", testHiveMix },
            { "Trails", "", testTrails },
            { "reportLag", "", reportLag },
            { "FuzzIdleNoise", "", testFuzzIdleNoise },
            { "Wings", "wings", testWings },
            { "Stomps", "stomps", testStomps },
            { "CrushAndRing", "tricks", testCrushAndRing },
            { "CrushTail", "tricks smoke shift hive", testCrushTail },
            { "Stutter", "stutter", testStutter },
            { "Licence", "licence", testLicence },
            { "ProgramChange", "program", testProgramChange },
            { "InputLearn", "learn", testInputLearn },
            { "FootswitchPattern", "auto", testFootswitchPattern },
            { "FuzzCircuits", "smoke fuzz", testFuzzCircuits },
            { "AutoPanel", "auto", testAutoPanel },
            { "BlockCopy", "copy", testBlockCopy },
            { "OutputLimiter", "limiter", testOutputLimiter },
            { "OutputHold", "hold", testOutputHold },
            { "Tails", "tails", testTails },
            { "DeckAlignment", "deck", testDeckAlignment },
            { "LogoFits", "deck", testLogoFits },
            { "BlockPresets", "blockpresets", testBlockPresets },
            { "PedalOrder", "pedalorder", testPedalOrder },
            { "StandaloneInput", "standalone", testStandaloneInput },
            { "Golden", "golden", testGolden },
            { "FuzzSag", "", testFuzzSag },
            { "MonoToStereo", "", testMonoToStereo },
            { "MidiLearn", "", testMidiLearn },
            { "UnsupportedPresets", "", testUnsupportedPresets },
            { "Scenes", "scenes", testScenes },
            { "SceneNames", "scenes", testSceneNames },
            { "RigParams", "dualrig", testRigParams },
            { "DualRig", "dualrig", testDualRig },
            { "RigBar", "rigbar", testRigBar },
            { "WaspPictures", "waspview", testWaspPictures },
            { "HelpMode", "help", testHelpMode },
            { "CompactUi", "compact", testCompactUi },
            { "ShellUi", "shell", testShellUi },
            { "Art", "art", testArt },
            { "Fonts", "fonts", testFonts },
            { "Ink", "ink", testInk },
            { "Backdrop", "backdrop", testBackdrop },
            { "AmpPlates", "ampplates", testAmpPlates },
            { "Mascot", "mascot", testMascot },
            { "MascotBrain", "mascot", testMascotBrain },
            { "HauntGraph", "hauntgraph", testHauntGraph },
            { "CompGraph", "compgraph", testCompGraph },
            { "ReviewFixes", "reviewfixes", testReviewFixes },
            { "GraphsFollowSettings", "graphsettings", testGraphsFollowSettings },
            { "Undo", "undo", testUndo },
            { "UndoUi", "undo", testUndoUi },
            { "AmpChannelKnobs", "ampchannels", testAmpChannelKnobs },
            { "StepGrid", "stepgrid", testStepGrid },
            { "EqGraph", "eqgraph", testEqGraph },
            { "FuzzVoicing", "smokeview", testFuzzVoicing },
            { "IrLoudness", "stereo", testIrLoudness },
            { "ModEngine", "swarm", testModEngine },
            { "WingsEngine", "wingsengine", testWingsEngine },
            { "Detune", "", testDetune },
            { "InputSensitivity", "", testInputSensitivity },
            { "SwarmBounded", "", testSwarmBounded },
            { "StateRoundTrip", "", testStateRoundTrip },
            { "PresetDirtyTracking", "", testPresetDirtyTracking },
            { "PresetBanks", "", testPresetBanks },
            { "HiveBlock", "hive", testHiveBlock },
            { "HiveStepNotes", "hive", testHiveStepNotes },
            { "HiveScale", "hive", testHiveScale },
            { "HiveScaleMoves", "hive scalemoves", testHiveScaleMoves },
            { "HiveQueenInterval", "hive queen", testHiveQueenInterval },
            { "HiveSpiral", "hive spiral", testHiveSpiral },
            { "HiveSlide", "hive slide", testHiveSlide },
            { "OutputLooper", "looper", testOutputLooper },
            { "StartHere", "starthere", testStartHere },
            { "FactoryLibrary", "presets library", testFactoryLibrary },
            { "HiveGrit", "hive", testHiveGrit },
            { "HiveTrailsTiming", "hive", testHiveTrailsTiming },
            { "ChainOrder", "chain", testChainOrder },
            { "ParallelRouting", "parallel", testParallelRouting },
            { "NonFiniteInput", "", testNonFiniteInput },
            { "SpliceContinuity", "splices", testSpliceContinuity },
            { "Honey", "honey", testHoney },
            { "Gates", "gates", testGates },
            { "MissingFiles", "", testMissingFiles },
            { "ParameterOrder", "", testParameterOrder },
            { "GraphicEq", "comb", testGraphicEq },
            { "ParametricEq", "carve", testParametricEq },
            { "CarveBands", "carvebands", testCarveBands },
            { "Reverb", "reverb", testReverb },
            { "ReverbTypes", "reverb", testReverbTypes },
            { "Haunt", "haunt", testHaunt },
            { "BadImpulseResponses", "reverb", testBadImpulseResponses },
            { "Amp", "amp", testAmp },
            { "Cab", "cab", testCab },
            { "Wasp", "wasp", testWasp },
            { "Performance", "", testPerformance },
        };
        return tests;
    }

    int runTests (const std::vector<TestCase>& tests)
    {
        for (const auto& t : tests)
            t.run();
        std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures, failures == 1 ? "" : "s");
        return failures == 0 ? 0 : 1;
    }
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);   // every line out at once (a crash in CI must not swallow what came before it)
    juce::ScopedJuceInitialiser_GUI juceInit;
    // the licence settings of the tests live in a temporary folder (never the user's, never a started trial)
    const auto licenceDir = testFolder().getChildFile ("swarmness-tests-licence");
    licenceDir.deleteRecursively();
    licenceDir.createDirectory();
    Licence::setSettingsDirectory (licenceDir);
    // ...and so do the user presets, block presets and favourites (the user's own folder is never touched)
    const auto presetsDir = testFolder().getChildFile ("swarmness-tests-presets");
    presetsDir.deleteRecursively();
    presetsDir.createDirectory();
    PresetManager::setPresetsDirectoryForTesting (presetsDir);

    if (argc >= 2 && juce::String (argv[1]) == "--sizeof")
    {
        std::printf ("SwarmnessAudioProcessor %zu, AmpBlock %zu, TunerTap %zu\n", sizeof (SwarmnessAudioProcessor), sizeof (AmpBlock), sizeof (TunerTap));
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--fuzz-dyn")
    {
        // SMOKE output level / brightness vs picking strength (diagnostic)
        const double sr = 48000.0;
        for (float fz : { 30.0f, 70.0f, 100.0f })
            for (int voice = 0; voice < 3; ++voice)
            {
                std::printf ("FUZZ %3.0f VOICE %d:", fz, voice);
                for (float amp : { 0.3f, 0.1f, 0.03f, 0.01f, 0.003f })
                {
                    SwarmnessAudioProcessor p;
                    resetToInit (p);
                    setParam (p, ParamIDs::fuzzOn, 1.0f);
                    setParam (p, ParamIDs::fuzz, fz);
                    setParam (p, ParamIDs::fuzzVoice, (float) voice);
                    auto out = render (p, makeSine (sr, 24000, 110.0, amp), sr, 256);
                    const double rms = juce::Decibels::gainToDecibels (out.getRMSLevel (0, 12000, 9600));
                    const double h1 = toneDb (out, sr, 110.0, 12000, 9600), h5 = toneDb (out, sr, 550.0, 12000, 9600);
                    std::printf ("  %5.1f dB (h5-h1 %+5.1f)", rms, h5 - h1);
                }
                std::printf ("\n");
            }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--amp-dyn")
    {
        // AMP models: level (guitar RMS) and 3rd-harmonic ratio (110 Hz sine at -20 dBFS) vs GAIN (diagnostic)
        const double sr = 48000.0;
        auto guitar = makeGuitar (sr, 48000);
        for (int chn = 0; chn < 3; ++chn)
            {
                std::printf ("%-6s ", AmpBlock::channelModel (chn));
                for (float gain : { 0.0f, 0.2f, 0.5f, 0.8f, 1.0f })
                {
                    AmpBlock::Settings s;
                    s.on = true; s.channel = chn; s.gain = gain;
                    auto out = renderAmp (s, guitar);
                    auto sine = renderAmp (s, makeSine (sr, 24000, 110.0, 0.1f));
                    const double rms = juce::Decibels::gainToDecibels (out.getRMSLevel (0, 4800, 43200));
                    const double h3 = toneDb (sine, sr, 330.0, 12000, 9600) - toneDb (sine, sr, 110.0, 12000, 9600);
                    const double h2 = toneDb (sine, sr, 220.0, 12000, 9600) - toneDb (sine, sr, 110.0, 12000, 9600);
                    std::printf ("  g%.1f %6.1f dB (h2 %+5.1f h3 %+5.1f)", gain, rms, h2, h3);
                }
                std::printf ("\n");
            }
        return 0;
    }

    if (argc >= 5 && juce::String (argv[1]) == "--amp-spec")
    {
        // harmonics of a 110 Hz sine: --amp-spec channel gain amplitude [master]
        const double sr = 48000.0;
        AmpBlock::Settings s;
        s.on = true; s.channel = juce::String (argv[2]).getIntValue();
        s.gain = juce::String (argv[3]).getFloatValue();
        if (argc >= 6) s.master = juce::String (argv[5]).getFloatValue();
        auto out = renderAmp (s, makeSine (sr, 48000, 110.0, juce::String (argv[4]).getFloatValue()));
        const double h1 = toneDb (out, sr, 110.0, 24000, 19200);
        std::printf ("RMS %.1f dB, fundamental %.1f dB; harmonics re fundamental:", juce::Decibels::gainToDecibels (out.getRMSLevel (0, 24000, 19200)), h1);
        for (int h = 2; h <= 9; ++h)
            std::printf (" h%d %+.1f", h, toneDb (out, sr, 110.0 * h, 24000, 19200) - h1);
        std::printf ("  | 55 Hz %+.1f, 165.7 Hz (between) %+.1f\n", toneDb (out, sr, 55.0, 24000, 19200) - h1, toneDb (out, sr, 137.0, 24000, 19200) - h1);
        std::printf ("  other:");
        for (double f : { 3.0, 8.0, 15.0, 30.0, 1000.0, 5000.0, 10000.0, 18000.0, 23000.0 })
            std::printf (" %.0fHz %+.1f", f, toneDb (out, sr, f, 24000, 19200) - h1);
        double dc = 0; for (int i = 24000; i < 43200; ++i) dc += out.getSample (0, i);
        std::printf ("  DC %.2e\n", dc / 19200.0);
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--amp-balance")
    {
        // octave-band spectrum of the guitar signal through each model at noon (dB re 1 kHz band) + aliasing check
        const double sr = 48000.0;
        juce::dsp::FFT fft (13);
        const int n = 8192;
        std::printf ("            ");
        const double bands[] { 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
        for (double b : bands) std::printf (" %6.0f", b);
        std::printf ("   alias(1.32k sine, g1)\n");
        for (int chn = 0; chn < 3; ++chn)
            {
                AmpBlock::Settings s;
                s.on = true; s.channel = chn; s.gain = 0.6f;
                // pink-ish noise in: the output's band levels show the amp's voicing (driven)
                juce::AudioBuffer<float> noise (2, 96000);
                {
                    juce::Random rng (5);
                    float b0 = 0, b1 = 0, b2 = 0;
                    for (int i = 0; i < noise.getNumSamples(); ++i)
                    {
                        const float w = rng.nextFloat() * 2.0f - 1.0f;
                        b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
                        const float v = 0.05f * (b0 + b1 + b2 + w * 0.1848f);
                        noise.setSample (0, i, v); noise.setSample (1, i, v);
                    }
                }
                auto spectrum = [&] (const juce::AudioBuffer<float>& b)
                {
                    std::vector<double> power ((size_t) n / 2, 0.0);
                    for (int start = 4800; start + n <= b.getNumSamples(); start += n / 2)
                    {
                        std::vector<float> buf ((size_t) n * 2, 0.0f);
                        for (int i = 0; i < n; ++i)
                            buf[(size_t) i] = b.getSample (0, start + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / n));
                        fft.performFrequencyOnlyForwardTransform (buf.data());
                        for (int k = 0; k < n / 2; ++k) power[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
                    }
                    return power;
                };
                auto band = [&] (const std::vector<double>& power, double centre)
                {
                    double e = 0.0;
                    for (int k = 1; k < n / 2; ++k)
                    {
                        const double f = k * sr / n;
                        if (f >= centre / std::sqrt (2.0) && f < centre * std::sqrt (2.0)) e += power[(size_t) k];
                    }
                    return 10.0 * std::log10 (e + 1e-30);
                };
                const auto pin = spectrum (noise), pout = spectrum (renderAmp (s, noise));
                const double ref = band (pout, 1000.0) - band (pin, 1000.0);
                std::printf ("%-6s ", AmpBlock::channelModel (chn));
                for (double b : bands) std::printf (" %+6.1f", band (pout, b) - band (pin, b) - ref);
                // aliasing: a 3520 Hz sine at full gain; everything that is not a harmonic of it
                s.gain = 1.0f;
                auto sine = renderAmp (s, makeSine (sr, 48000, 1318.5, 0.1f));
                std::vector<float> buf ((size_t) n * 2, 0.0f);
                for (int i = 0; i < n; ++i)
                    buf[(size_t) i] = sine.getSample (0, 24000 + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / n));
                fft.performFrequencyOnlyForwardTransform (buf.data());
                double harm = 0.0, other = 0.0;
                for (int k = 1; k < n / 2; ++k)
                {
                    const double f = k * sr / n;
                    const double m = std::fmod (f, 1318.5);
                    const bool isHarm = m < 20.0 || m > 1298.5;
                    (isHarm ? harm : other) += (double) buf[(size_t) k] * buf[(size_t) k];
                }
                std::printf ("   %+6.1f dB\n", 10.0 * std::log10 (other / harm));
            }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--knob-audit")
    {
        // every continuous parameter at min / mid / max with its block on: output level and brightness (diagnostic)
        const double sr = 48000.0;
        auto guitar = makeGuitar (sr, 48000);
        auto powerFor = [] (const juce::String& id) -> const char*
        {
            using namespace ParamIDs;
            if (id.startsWith ("fuzz")) return fuzzOn;
            if (id.startsWith ("swarm")) return swarmOn;
            if (id.startsWith ("flow")) return flowOn;
            if (id.startsWith ("geq")) return geqOn;
            if (id.startsWith ("peq")) return peqOn;
            if (id.startsWith ("rev")) return revOn;
            if (id.startsWith ("amp")) return ampOn;
            if (id.startsWith ("cab")) return cabOn;
            if (id.startsWith ("rb") || id.startsWith ("tr") || id.startsWith ("hv")) return rbOn;
            if (id.startsWith ("sh") || id == stingMix || id == panic || id == chaos || id == speed || id == shiftA || id == shiftB || id == rise || id == fall) return shOn;
            return nullptr;
        };
        // pink noise in bursts (so gates, trackers and tails all get something), brightness = highs - lows
        juce::AudioBuffer<float> pink (2, 48000);
        {
            juce::Random rng (5);
            float b0 = 0, b1 = 0, b2 = 0;
            for (int i = 0; i < pink.getNumSamples(); ++i)
            {
                const float w = rng.nextFloat() * 2.0f - 1.0f;
                b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
                const float env = (i % 12000) < 9000 ? 1.0f : 0.0f;
                const float v = 0.08f * env * (b0 + b1 + b2 + w * 0.1848f) + guitar.getSample (0, i);
                pink.setSample (0, i, v); pink.setSample (1, i, v);
            }
        }
        guitar = pink;
        auto band = [&] (const juce::AudioBuffer<float>& b, double lo, double hi)
        {
            double e = 0;
            for (double f = lo; f < hi; f *= 1.19)
                e += std::pow (10.0, toneDb (b, sr, f, 9600, 32768) / 10.0);
            return 10.0 * std::log10 (e + 1e-30);
        };
        auto centroid = [&] (const juce::AudioBuffer<float>& b) { return band (b, 2000, 8000) - band (b, 100, 400); };
        SwarmnessAudioProcessor probe;
        for (auto* param : probe.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
            if (ranged == nullptr || dynamic_cast<juce::AudioParameterBool*> (param) != nullptr || dynamic_cast<juce::AudioParameterChoice*> (param) != nullptr)
                continue;
            const auto id = ranged->paramID;
            if (id.startsWith ("chain") || id.startsWith ("lane") || id.startsWith ("trL") || id == "scene") continue;
            std::printf ("%-14s", id.toRawUTF8());
            for (float norm : { 0.0f, 0.5f, 1.0f })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                if (auto* pw = powerFor (id)) setParam (p, pw, 1.0f);
                if (id.startsWith ("rev") && id != "revMix") setParam (p, ParamIDs::revMix, 100.0f);
                p.getAPVTS().getParameter (id)->setValueNotifyingHost (norm);
                auto out = render (p, guitar, sr, 256);
                std::printf ("  [%s] %6.1f dB %+6.1f", p.getAPVTS().getParameter (id)->getCurrentValueAsText().substring (0, 9).paddedRight (' ', 9).toRawUTF8(),
                             juce::Decibels::gainToDecibels (out.getRMSLevel (0, 9600, 38400)), centroid (out));
            }
            std::printf ("\n");
        }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--rev-size")
    {
        // CRYPT: wet level and "spaciousness" vs SIZE (diagnostic)
        const double sr = 48000.0;
        for (int type : { 0, 1, 2, 3 })
            for (float size : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
            {
                SwarmnessAudioProcessor p;
                resetToInit (p);
                setParam (p, ParamIDs::revOn, 1.0f);
                setParam (p, ParamIDs::revType, (float) type);
                setParam (p, ParamIDs::revMix, 100.0f);
                setParam (p, ParamIDs::revSize, size);
                setParam (p, ParamIDs::revDecay, 2.5f);
                juce::AudioBuffer<float> in (2, 48000 * 3);
                in.clear();
                for (int i = 0; i < 480; ++i) { in.setSample (0, i, 0.5f * std::sin (i * 0.3f)); in.setSample (1, i, 0.5f * std::sin (i * 0.3f)); }
                auto out = render (p, in, sr, 256);
                std::printf ("type %d size %3.0f: 0-100 ms %6.1f dB, 100-500 ms %6.1f dB, 0.5-1.5 s %6.1f dB\n", type, size,
                             juce::Decibels::gainToDecibels (out.getRMSLevel (0, 0, 4800)),
                             juce::Decibels::gainToDecibels (out.getRMSLevel (0, 4800, 19200)),
                             juce::Decibels::gainToDecibels (out.getRMSLevel (0, 24000, 48000)));
            }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--bad-irs")
    {
        // CRYPT with pathological impulse responses: after the playing stops, the wet must die away
        const double sr = 48000.0;
        struct Case { const char* name; std::function<float (int, juce::Random&)> gen; int len; bool isFloat; };
        std::vector<Case> cases {
            { "normal decay", [] (int i, juce::Random& r) { return (r.nextFloat() * 2 - 1) * std::exp (-i / 9600.0f); }, 96000, false },
            { "NaN inside", [] (int i, juce::Random& r) { return i == 500 ? std::numeric_limits<float>::quiet_NaN() : (r.nextFloat() * 2 - 1) * std::exp (-i / 9600.0f); }, 96000, true },
            { "inf inside", [] (int i, juce::Random& r) { return i == 500 ? std::numeric_limits<float>::infinity() : (r.nextFloat() * 2 - 1) * std::exp (-i / 9600.0f); }, 96000, true },
            { "almost silent", [] (int i, juce::Random& r) { return 1.0e-9f * (r.nextFloat() * 2 - 1) * std::exp (-i / 9600.0f); }, 96000, true },
            { "huge float", [] (int i, juce::Random& r) { return 5000.0f * (r.nextFloat() * 2 - 1) * std::exp (-i / 9600.0f); }, 96000, true },
            { "DC block", [] (int, juce::Random&) { return 0.5f; }, 96000, false },
            { "silence", [] (int, juce::Random&) { return 0.0f; }, 96000, false },
            { "12 s noise", [] (int, juce::Random& r) { return 0.3f * (r.nextFloat() * 2 - 1); }, 48000 * 14, false },
        };
        for (auto& c : cases)
        {
            auto irFile = juce::File::createTempFile (".wav");
            {
                juce::AudioBuffer<float> ir (2, c.len);
                juce::Random rng (3);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < c.len; ++i)
                        ir.setSample (ch, i, c.gen (i, rng));
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = irFile.createOutputStream();
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2)
                                                          .withBitsPerSample (c.isFloat ? 32 : 24)
                                                          .withSampleFormat (c.isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                                       : juce::AudioFormatWriterOptions::SampleFormat::integral));
                w->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
            SwarmnessAudioProcessor p;
            resetToInit (p);
            const auto err = p.loadReverbIR (irFile);
            setParam (p, ParamIDs::revOn, 1.0f);
            setParam (p, ParamIDs::revType, 4.0f);
            setParam (p, ParamIDs::revMix, 50.0f);
            p.prepareToPlay (sr, 256);
            juce::Thread::sleep (300);
            juce::AudioBuffer<float> in (2, 48000 * 16);
            in.clear();
            auto g = makeGuitar (sr, 48000);
            for (int ch = 0; ch < 2; ++ch) in.copyFrom (ch, 0, g, ch, 0, 48000);
            juce::MidiBuffer midi;
            float lateOn = 0.0f, lateOff = 0.0f, playing = 0.0f;
            bool finite = true;
            for (int start = 0; start < in.getNumSamples(); start += 256)
            {
                if (start == 48000 * 14) setParam (p, ParamIDs::revOn, 0.0f);
                juce::AudioBuffer<float> view (in.getArrayOfWritePointers(), 2, start, 256);
                p.processBlock (view, midi);
                const float m = view.getMagnitude (0, 0, 256);
                finite = finite && std::isfinite (m);
                if (start < 48000) playing = juce::jmax (playing, m);
                else if (start > 48000 * 13 && start < 48000 * 14) lateOn = juce::jmax (lateOn, m);
                else if (start > 48000 * 15) lateOff = juce::jmax (lateOff, m);
            }
            std::printf ("%-14s load: %-28s playing peak %.3f  12 s after: %.2e  after OFF: %.2e  %s\n", c.name,
                         err.isEmpty() ? "ok" : err.substring (0, 28).toRawUTF8(), playing, lateOn, lateOff, finite ? "" : "NON-FINITE");
            irFile.deleteFile();
        }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--amp-tables")
    {
        const auto& t = ampsim::tables();
        for (int r = 0; r < 3; ++r)
            for (int st = 0; st < 4; ++st)
            {
                std::printf ("%-10s st%d thr %5.2f :", AmpBlock::channelModel (r), st, t[(size_t) r][(size_t) st].thr);
                for (float v : { -30.0f, -8.0f, -4.0f, -2.0f, -1.0f, -0.1f, 0.1f, 1.0f, 2.0f, 4.0f, 8.0f })
                    std::printf (" %7.1f", t[(size_t) r][(size_t) st] (v));
                std::printf ("\n");
            }
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--amp-probe")
    {
        // peak volts through the circuit for a 110 Hz sine (0.1 FS) - diagnostic
        const double sr = 48000.0;
        for (int chn = 0; chn < 3; ++chn)
            for (int once = 0; once < 1; ++once)
                for (float gain : { 0.0f, 0.5f, 1.0f })
                {
                    AmpBlock a;
                    a.prepare (sr, 256);
                    AmpBlock::Settings s;
                    s.on = true; s.channel = chn; s.gain = gain;
                    a.probing = true;
                    auto in = makeSine (sr, 24000, 110.0, 0.1f);
                    renderAmp (s, in, &a);
                    a.probeReset();
                    auto out = renderAmp (s, makeSine (sr, 24000, 110.0, 0.1f), &a);
                    const double hf = toneDb (out, sr, 21000.0, 4000, 16000);
                    std::printf ("%-10s g%.1f  st %6.1f %6.1f %6.1f %6.1f  stack %6.1f  pa %5.2f  i %5.2f  sup %4.2f  out %5.1f dB  21k %6.1f\n",
                                 AmpBlock::channelModel (chn), gain, a.probe[0], a.probe[1], a.probe[2], a.probe[3],
                                 a.probe[4], a.probe[5], a.probe[6], a.probe[7],
                                 juce::Decibels::gainToDecibels (out.getRMSLevel (0, 4000, 16000)), hf);
                }
        return 0;
    }

    if (argc >= 4 && juce::String (argv[1]) == "--painttime")
    {
        // The editor's paint cost: preset, page, scale - mean ms per frame over 90 frames while audio plays.
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        p.getPresetManager().loadPreset (argv[2]);
        p.setUiPage (juce::String (argv[3]).getIntValue());
        p.getLicence().setDeveloperBuildForTesting (true);
        const float scale = argc >= 5 ? juce::String (argv[4]).getFloatValue() : 2.0f;
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        editor->setSize (juce::roundToInt (MainPanel::baseWidth * scale), juce::roundToInt (MainPanel::baseHeight * scale));
        juce::Image img (juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true);
        auto input = makeGuitar (48000.0, 256 * 3);
        juce::MidiBuffer midi;
        double total = 0.0;
        for (int i = 0; i < 100; ++i)
        {
            juce::AudioBuffer<float> b (input);
            p.processBlock (b, midi);
            if (auto* ed = dynamic_cast<SwarmnessAudioProcessorEditor*> (editor.get()))
                ed->refresh();
            juce::Graphics g (img);
            const auto t0 = juce::Time::getHighResolutionTicks();
            editor->paintEntireComponent (g, false);
            if (i >= 10)
                total += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
        }
        std::printf ("paint %s page %s at %.1fx: %.2f ms per frame\n", argv[2], argv[3], scale, total / 90.0 * 1000.0);
        return 0;
    }

    if (argc >= 3 && juce::String (argv[1]) == "--screenshot")
    {
        // Renders the editor to PNG (useful for design review / docs).
        SwarmnessAudioProcessor p;
        p.prepareToPlay (48000.0, 256);
        if (argc >= 4)
            p.getPresetManager().loadPreset (argv[3]);
        p.getAPVTS().getParameter (ParamIDs::oct1)->setValueNotifyingHost (1.0f);
        const float scale = argc >= 5 ? juce::String (argv[4]).getFloatValue() : 1.0f;
        if (argc >= 6)
            p.setUiPage (juce::String (argv[5]).getIntValue());
        const bool mini = argc >= 7 && juce::String (argv[6]) == "mini";
        if (argc >= 7 && juce::String (argv[6]) == "nam")   // the AMP in NAM mode, with an example capture
        {
            p.getAPVTS().getParameter (ParamIDs::ampChannel)->setValueNotifyingHost (1.0f);
            p.loadNamModel (namExample ("A2.nam"));
            p.getAPVTS().getParameter (ParamIDs::cabType)->setValueNotifyingHost (1.0f);
            // and WASP in NAM mode with a capture
            p.getAPVTS().getParameter (ParamIDs::drvNam)->setValueNotifyingHost (1.0f);
            p.getAPVTS().getParameter (ParamIDs::drvOn)->setValueNotifyingHost (1.0f);
            p.loadNamModel (namExample ("A2.nam"), true);
            p.getAPVTS().getParameter (ParamIDs::cabType)->setValueNotifyingHost (1.0f);
            for (int k = 0; k < 2 && argc >= 8 + k; ++k)   // optional IRs for slots A and B
                p.loadCabIR (juce::File (argv[7 + k]), k);
        }
        for (int k = 6; k < argc; ++k)   // rig=1: the pages show rig B
            if (const juce::String arg (argv[k]); arg.startsWith ("rig="))
                p.setUiRig (arg.fromFirstOccurrenceOf ("=", false, false).getIntValue());
        for (int k = 6; k < argc; ++k)   // id=value: a parameter (plain value) for the shot
            if (const juce::String arg (argv[k]); arg.containsChar ('=') && ! arg.startsWithChar ('/') && ! arg.startsWith ("rig="))
                if (auto* prm = p.getAPVTS().getParameter (arg.upToFirstOccurrenceOf ("=", false, false)))
                    prm->setValueNotifyingHost (prm->convertTo0to1 (arg.fromFirstOccurrenceOf ("=", false, false).getFloatValue()));
        const bool compactShot = argc >= 7 && (juce::String (argv[6]) == "compact" || juce::String (argv[6]) == "compact-edit");
        p.setUiMini (mini || (compactShot && juce::String (argv[6]) == "compact"));
        p.setUiCompact (compactShot);
        if (! (argc >= 7 && juce::String (argv[6]) == "licence"))
            p.getLicence().setDeveloperBuildForTesting (true);   // like the shipped builds: no trial button
        if (argc >= 7 && juce::String (argv[6]) == "licence")   // the trial over, the activation panel open
            p.getLicence().setClock ([] { return juce::Time::getCurrentTime() + juce::RelativeTime::days (8.0); });
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        bool tunerShot = false;
        for (int k = 6; k < argc; ++k)
            tunerShot = tunerShot || juce::String (argv[k]) == "tuner";
        const bool infoShot = argc >= 7 && (juce::String (argv[6]) == "help" || juce::String (argv[6]) == "info");
        if (compactShot)
            editor->setSize (juce::roundToInt (MainPanel::compactWidth * scale), juce::roundToInt (MainPanel::compactHeight * scale));
        else
            editor->setSize (juce::roundToInt (MainPanel::baseWidth * scale), juce::roundToInt ((mini ? MainPanel::miniHeight : MainPanel::baseHeight) * scale));

        // Feed a little audio so meters and the pitch trace show activity.
        auto input = makeGuitar (48000.0, 256);
        juce::MidiBuffer midi;
        for (int i = 0; i < 120; ++i)
        {
            juce::AudioBuffer<float> b (input);
            p.processBlock (b, midi);
            if (i % 4 == 0)
                if (auto* ed = dynamic_cast<SwarmnessAudioProcessorEditor*> (editor.get()))
                    ed->refresh();
        }
        for (int k = 6; k < argc; ++k)   // live=ms: a pluck, then the live graphs after ms (their cursors mid-way)
            if (const juce::String arg (argv[k]); arg.startsWith ("live="))
                if (auto* ed = dynamic_cast<SwarmnessAudioProcessorEditor*> (editor.get()))
                {
                    juce::AudioBuffer<float> quiet (2, 256);
                    for (int i = 0; i < 12; ++i)   // a silence, then the pluck
                    {
                        quiet.clear();
                        p.processBlock (quiet, midi);
                        ed->refresh();
                    }
                    juce::AudioBuffer<float> pluck (input);
                    p.processBlock (pluck, midi);
                    ed->refresh();
                    const int ms = arg.fromFirstOccurrenceOf ("=", false, false).getIntValue();
                    for (int waited = 0; waited < ms; waited += 33)
                    {
                        juce::Thread::sleep (33);
                        juce::AudioBuffer<float> b (input);
                        b.applyGain (0.2f);
                        p.processBlock (b, midi);
                        ed->refresh();
                    }
                }

        if (tunerShot)
        {
            // open the tuner and play it an A2 a touch sharp
            std::function<TunerOverlay* (juce::Component&)> find = [&] (juce::Component& c) -> TunerOverlay*
            {
                if (auto* t = dynamic_cast<TunerOverlay*> (&c)) return t;
                for (auto* ch : c.getChildren())
                    if (auto* t = find (*ch)) return t;
                return nullptr;
            };
            if (auto* t = find (*editor))
            {
                t->open();
                auto tone = makeSine (48000.0, 9600, 110.0 * std::pow (2.0, 4.0 / 1200.0), 0.2f);
                for (int k = 0; k < 20; ++k)
                {
                    juce::AudioBuffer<float> b (tone);
                    p.processBlock (b, midi);
                }
                for (int k = 0; k < 20; ++k)
                    t->timerCallbackForTests();
            }
        }
        for (int k = 6; k < argc; ++k)   // auto: AUTO's panel open
            if (juce::String (argv[k]) == "auto")
                if (auto* a = findChildOfType<AutoPanel> (*editor))
                    a->open();
        if (infoShot)   // help mode, showing GAIN's help on the AMP page
        {
            auto* panel = findChildOfType<MainPanel> (*editor);
            auto* help = panel != nullptr ? findChildOfType<HelpOverlay> (*panel) : nullptr;
            auto* amp = panel != nullptr ? findChildOfType<AmpCabSection> (*panel) : nullptr;
            if (help != nullptr && amp != nullptr)
            {
                help->setActive (true);
                auto& knob = amp->getGainKnob();
                help->showHelpAt (panel->getLocalPoint (&knob, knob.getLocalBounds().getCentre()));
            }
        }
        auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        if (argc >= 7 && juce::String (argv[6]) == "browser")   // the preset browser on its own (argv[7]: what is typed)
        {
            p.getPresetManager().setFavourite ("Hard Rock Stack", true);
            p.getPresetManager().setFavourite ("Hive Collapse", true);
            PresetBrowser b (p.getPresetManager());
            b.setSize (460, 470);
            if (argc >= 8) b.setSearchText (argv[7]);
            image = b.createComponentSnapshot (b.getLocalBounds(), true, scale);
        }
        juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        out.deleteFile();
        juce::FileOutputStream stream (out);
        juce::PNGImageFormat().writeImageToStream (image, stream);
        std::printf ("wrote %s\n", out.getFullPathName().toRawUTF8());
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--golden-update")
    {
        updateGolden();
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--list-categories")
    {
        // the factory categories in menu order with their presets: [["Start here", ["Init", ...]], ...]
        SwarmnessAudioProcessor proc;
        auto& pm = proc.getPresetManager();
        juce::Array<juce::var> cats;
        for (const auto& c : pm.getFactoryCategories())
        {
            juce::Array<juce::var> names;
            for (const auto& n : pm.getFactoryPresetNames (c))
                names.add (n);
            cats.add (juce::Array<juce::var> { c, names });
        }
        std::printf ("%s\n", juce::JSON::toString (juce::var (cats), true).toRawUTF8());
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--dump-presets")
    {
        // every factory preset as loaded (scene A): {"Preset": {"category": .., "description": .., "values": {paramId: value}}}
        // - for auditing the library (duplicates, what a preset uses)
        SwarmnessAudioProcessor proc;
        auto& pm = proc.getPresetManager();
        auto* all = new juce::DynamicObject();
        for (const auto& c : pm.getFactoryCategories())
            for (const auto& n : pm.getFactoryPresetNames (c))
            {
                pm.loadPreset (n);
                auto* values = new juce::DynamicObject();
                for (auto* prm : proc.getParameters())
                    if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (prm))
                        values->setProperty (ranged->getParameterID(), ranged->convertFrom0to1 (ranged->getValue()));
                auto* entry = new juce::DynamicObject();
                entry->setProperty ("category", c);
                entry->setProperty ("description", pm.getPresetDescription (n));
                entry->setProperty ("values", juce::var (values));
                all->setProperty (n, juce::var (entry));
            }
        std::printf ("%s\n", juce::JSON::toString (juce::var (all), true).toRawUTF8());
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--list-scenes")
    {
        // the factory presets with named scenes: {"Preset": ["RIFF", "LEAD", ...]} (tools/amplab/scene_trims.py)
        auto* obj = new juce::DynamicObject();
        for (const auto& [name, scenes] : SwarmnessAudioProcessor().getPresetManager().factoryPresetScenes())
        {
            juce::Array<juce::var> list;
            for (const auto& sc : scenes)
                list.add (sc);
            obj->setProperty (name, list);
        }
        std::printf ("%s\n", juce::JSON::toString (juce::var (obj), true).toRawUTF8());
        return 0;
    }

    if (argc >= 2 && juce::String (argv[1]) == "--list-presets")
    {
        // the factory preset names as a JSON array (tools/amplab/trims_lufs.py)
        juce::Array<juce::var> names;
        for (const auto& n : SwarmnessAudioProcessor().getPresetManager().getFactoryPresetNames())
            names.add (n);
        std::printf ("%s\n", juce::JSON::toString (juce::var (names), true).toRawUTF8());
        return 0;
    }

    if (argc >= 3 && juce::String (argv[1]) == "--render")
    {
        renderPresets (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]),
                       argc >= 5 ? juce::jmax (1, juce::String (argv[3]).getIntValue()) : 1, argc >= 5 ? juce::jmax (1, juce::String (argv[4]).getIntValue()) : 1);
        return 0;
    }

    if (argc >= 4 && juce::String (argv[1]) == "--process")
    {
        // --process in.wav out.wav [preset=Name] [cabir=file.wav] [paramId=value ...]: the whole plug-in on a file (mono in, stereo out)
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (juce::File (argv[2])));
        if (r == nullptr) { std::printf ("cannot read %s\n", argv[2]); return 1; }
        const double sr = r->sampleRate;
        juce::AudioBuffer<float> in (2, (int) r->lengthInSamples);
        r->read (&in, 0, in.getNumSamples(), 0, true, true);
        if (r->numChannels == 1) in.copyFrom (1, 0, in, 0, 0, in.getNumSamples());
        SwarmnessAudioProcessor p;
        resetToInit (p);
        for (int i = 4; i < argc; ++i)
        {
            const juce::String kv (argv[i]);
            const auto k = kv.upToFirstOccurrenceOf ("=", false, false), v = kv.fromFirstOccurrenceOf ("=", false, false);
            if (k == "preset") { p.getPresetManager().loadPreset (v); continue; }
            if (k == "scene")  { p.getPresetManager().selectScene (v.getIntValue()); continue; }
            if (k == "cabir")
            {
                if (const auto err = p.loadCabIR (juce::File (v)); err.isNotEmpty())
                    std::printf ("%s\n", err.toRawUTF8());
                continue;
            }
            if (auto* param = p.getAPVTS().getParameter (k))
                param->setValueNotifyingHost (param->convertTo0to1 (v.getFloatValue()));
            else
                std::printf ("unknown parameter %s\n", k.toRawUTF8());
        }
        auto out = render (p, in, sr, 256);
        juce::File f (argv[3]);
        f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
        auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
        std::printf ("latency %d samples\n", p.getLatencySamples());
        return 0;
    }
    if (argc >= 4 && juce::String (argv[1]) == "--gate-probe")
    {
        // --gate-probe in.wav <knob 0..100 | auto> [fromMs toMs]: NoiseGate alone on a file, its state per ms
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (juce::File (argv[2])));
        if (r == nullptr) { std::printf ("cannot read %s\n", argv[2]); return 1; }
        juce::AudioBuffer<float> in (2, (int) r->lengthInSamples);
        r->read (&in, 0, in.getNumSamples(), 0, true, true);
        if (r->numChannels == 1) in.copyFrom (1, 0, in, 0, 0, in.getNumSamples());
        const double sr = r->sampleRate;
        NoiseGate gate;
        gate.prepare (sr, 32, 0.001);
        const bool autoMode = juce::String (argv[3]) == "auto";
        gate.setAutoThreshold (autoMode);
        const float knob = autoMode ? 1.0f : juce::String (argv[3]).getFloatValue() * 0.01f;
        const int fromMs = argc >= 5 ? juce::String (argv[4]).getIntValue() : 0, toMs = argc >= 6 ? juce::String (argv[5]).getIntValue() : 1 << 30;
        std::printf ("ms  in-peak  gate-peak  rms  slow  thr  target  gain  open\n");
        for (int start = 0; start + 32 <= in.getNumSamples(); start += 32)
        {
            const float* key[2] { in.getReadPointer (0, start), in.getReadPointer (1, start) };
            float inPk = 0.0f;
            for (int i = 0; i < 32; ++i) inPk = juce::jmax (inPk, std::abs (key[0][i]));
            gate.compute (key, 2, 32, knob);
            const int ms = (int) (start * 1000.0 / sr);
            if (ms >= fromMs && ms <= toMs && (start / 32) % (int) juce::jmax (1.0, sr / 32000.0) == 0)
                std::printf ("%5d %7.1f %9.1f %5.1f %5.1f %5.1f %6.1f %6.1f %d\n", ms, juce::Decibels::gainToDecibels (inPk, -140.0f), gate.peakDbNow(),
                             gate.rmsDbNow(), gate.slowDbNow(), gate.thresholdNowDb(), gate.lastTargetDb(), gate.currentGainDb(), (int) gate.isOpen());
        }
        return 0;
    }

    if (argc >= 4 && juce::String (argv[1]) == "--hive-probe")
    {
        // --hive-probe in.wav outdir [raw=0|1]: HIVE alone as a DRY / all-HOLD delay, every stage dumped to WAV
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (juce::File (argv[2])));
        if (r == nullptr) { std::printf ("cannot read %s\n", argv[2]); return 1; }
        juce::AudioBuffer<float> in (2, (int) r->lengthInSamples);
        r->read (&in, 0, in.getNumSamples(), 0, true, true);
        if (r->numChannels == 1) in.copyFrom (1, 0, in, 0, 0, in.getNumSamples());
        const double sr = r->sampleRate;
        HiveBlock hive;
        hive.prepare (sr, 256);
        HiveBlock::Settings s;
        s.voicesOn = true; s.drone = 0.0f; s.queen = 0.0f; s.tracking = 1.0f;
        s.trails = 0.55f; s.repeatSeconds = 0.3f; s.tone = 0.6f; s.fromDry = true; s.gate = 1.0f; s.mix = 0.5f;
        s.steps.numSteps = 8;
        for (int k = 0; k < 8; ++k) { s.steps.level[(size_t) k] = 1.0f; s.steps.move[(size_t) k] = HiveBlock::hold; }
        for (int i = 4; i < argc; ++i)   // raw=0|1  moves=0,4,0,4 (0 hold, 1 up, 2 down, 3 random, 4 reverse)
        {
            const juce::String kv (argv[i]);
            if (kv == "raw=1") s.raw = true;
            if (kv == "raw=0") s.raw = false;
            if (kv.startsWith ("moves="))
            {
                juce::StringArray m;
                m.addTokens (kv.fromFirstOccurrenceOf ("=", false, false), ",", "");
                s.steps.numSteps = juce::jlimit (1, 8, m.size());
                for (int k = 0; k < m.size() && k < 8; ++k)
                    s.steps.move[(size_t) k] = (HiveBlock::StepMove) juce::jlimit (0, HiveBlock::numStepMoves - 1, m[k].getIntValue());
            }
        }
        hive.setParams (s);
        std::map<juce::String, std::array<std::vector<float>, 2>> taps;
        hive.debugTap = [&taps] (const char* name, const float* const* data, int ch, int n)
        {
            auto& t = taps[name];
            for (int c = 0; c < 2; ++c)
                t[(size_t) c].insert (t[(size_t) c].end(), data[juce::jmin (c, ch - 1)], data[juce::jmin (c, ch - 1)] + n);
        };
        auto& out = taps["out"];
        for (int start = 0; start < in.getNumSamples(); start += 256)
        {
            const int n = juce::jmin (256, in.getNumSamples() - start);
            float* ptr[2] { in.getWritePointer (0, start), in.getWritePointer (1, start) };
            hive.process (ptr, 2, n);
            for (int c = 0; c < 2; ++c)
                out[(size_t) c].insert (out[(size_t) c].end(), ptr[c], ptr[c] + n);
        }
        const juce::File dir (argv[3]);
        dir.createDirectory();
        for (auto& [name, t] : taps)
        {
            juce::AudioBuffer<float> b (2, (int) t[0].size());
            for (int c = 0; c < 2; ++c)
                b.copyFrom (c, 0, t[(size_t) c].data(), b.getNumSamples());
            auto f = dir.getChildFile (name + ".wav");
            f.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
            if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        std::printf ("wrote %d taps\n", (int) taps.size());
        return 0;
    }

    if (argc >= 4 && juce::String (argv[1]) == "--perf-blocks")
    {
        // --perf-blocks "<preset>" <block> [paramId=value ...]: per-block processing time at 48 kHz - what a
        // live buffer sees (dropouts come from the slowest blocks, not the average)
        SwarmnessAudioProcessor p;
        p.getPresetManager().loadPreset (argv[2]);
        const int block = juce::jmax (16, juce::String (argv[3]).getIntValue());
        for (int i = 4; i < argc; ++i)
        {
            const juce::String kv (argv[i]);
            if (auto* param = p.getAPVTS().getParameter (kv.upToFirstOccurrenceOf ("=", false, false)))
                param->setValueNotifyingHost (param->convertTo0to1 (kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue()));
        }
        const double sr = 48000.0;
        p.setPlayConfigDetails (2, 2, sr, block);
        p.prepareToPlay (sr, block);
        auto input = makeGuitar (sr, (int) sr * 8);
        p.getAPVTS().getParameter (ParamIDs::oct1)->setValueNotifyingHost (1.0f);
        std::vector<double> ms;
        juce::MidiBuffer midi;
        for (int start = 0; start + block <= input.getNumSamples(); start += block)
        {
            juce::AudioBuffer<float> b (2, block);
            for (int ch = 0; ch < 2; ++ch)
                b.copyFrom (ch, 0, input, juce::jmin (ch, input.getNumChannels() - 1), start, block);
            const auto t0 = std::chrono::steady_clock::now();
            p.processBlock (b, midi);
            ms.push_back (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count());
        }
        const double budget0 = 1000.0 * block / sr;
        for (size_t i = 0; i < ms.size(); ++i)
            if (ms[i] > budget0 * 0.5)
                std::printf ("  slow block #%d at %.2f s: %.3f ms\n", (int) i, (double) i * block / sr, ms[i]);
        std::sort (ms.begin(), ms.end());
        const double budget = 1000.0 * block / sr, mean = std::accumulate (ms.begin(), ms.end(), 0.0) / (double) ms.size();
        const int over = (int) std::count_if (ms.begin(), ms.end(), [budget] (double v) { return v > budget; });
        std::printf ("%-20s block %4d (budget %.2f ms): mean %.3f ms (%.0f%%), p99 %.3f, max %.3f ms (%.0f%% of budget), %d of %d blocks over budget\n",
                     argv[2], block, budget, mean, 100.0 * mean / budget, ms[(size_t) ((double) ms.size() * 0.99)], ms.back(),
                     100.0 * ms.back() / budget, over, (int) ms.size());
        return 0;
    }

    // `--only <name or group>`; `--part k n`: every n-th test from the k-th (1..n), to share a run between processes
    std::vector<TestCase> chosen;
    if (argc >= 3 && juce::String (argv[1]) == "--only")
    {
        const juce::String which (argv[2]);
        for (const auto& t : allTests())
            if (which.equalsIgnoreCase (t.name) || juce::StringArray::fromTokens (t.groups, " ", "").contains (which))
                chosen.push_back (t);
    }
    else if (argc >= 4 && juce::String (argv[1]) == "--part")
    {
        const int k = juce::String (argv[2]).getIntValue(), n = juce::String (argv[3]).getIntValue();
        for (int i = k - 1; k >= 1 && k <= n && i < (int) allTests().size(); i += n)
            chosen.push_back (allTests()[(size_t) i]);
    }
    else if (argc < 2)
        chosen = allTests();
    if (chosen.empty())
    {
        std::printf ("No such test. Names (groups):\n");
        for (const auto& t : allTests())
            std::printf ("  %s (%s)\n", t.name, t.groups);
        return 2;
    }
    std::printf ("Swarmness DSP tests\n");
    return runTests (chosen);
}
