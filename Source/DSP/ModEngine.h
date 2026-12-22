#pragma once

#include "SwarmChorus.h"
#include "ModWave.h"
#include <optional>
#include <vector>

/**
 * SWARM: the modulation block. One LFO (WAVE, RATE or SYNC to the tempo, WIDTH = how far the right
 * side's LFO runs from the left's) drives one of six engines:
 *
 *  CHORUS  : SwarmChorus as it always was - 4 voices, DEEP = 8 voices with feedback.
 *  FLANGER : a swept short delay with feedback (negative = hollow). DEEP = through-zero: the dry is
 *            delayed too, the sweep passes it and the wet flips polarity - the jet's full cancellation
 *            (no feedback there).
 *  PHASER  : 4 all-pass stages (DEEP: 8) swept around MANUAL, feedback for the resonant peaks.
 *  VIBE    : 4 unequal stages swept by a lamp and a photocell - the lamp lags (fast to light, slow to
 *            dim), so the sweep is lopsided and throbs; DEEP = a wider sweep.
 *  VIBRATO : one delay swept in pitch (MIX 100 for the pure vibrato). DEEP = tape: a slow random
 *            wow on top and a darker wet.
 *  ROTARY  : a rotating speaker - a horn (treble) and a drum (bass) turning at their own speeds, each
 *            heard by two mics (WIDTH = how far apart): Doppler pitch, the level and brightness
 *            swinging as they face the mic. DEEP = FAST, both rotors spin up / down with their inertia.
 *            MANUAL = horn / drum balance. Its own speeds: RATE, WAVE and SYNC are not used.
 *
 * MIX: 50% = dry and wet at full level (the deepest notches), 100% = wet only. RING: the wet through
 * a ring modulator. A change of mode cross-fades the two engines over 40 ms.
 */
class ModEngine
{
public:
    enum Mode { chorus = 0, flanger, phaser, vibe, vibrato, rotary, numModes };

    struct Settings
    {
        int mode = chorus;
        float rateHz = 0.6f, depth = 0.5f, mix = 0.0f, ring = 0.0f;
        bool deep = false;
        int wave = modwave::sine;
        float feedback = 0.0f;   // -1..1
        float width = 1.0f;      // 0..1
        float manual = 0.5f;     // 0..1
        double syncBeats = 0.0;  // > 0: RATE is a note value; with a ppq the LFO is locked to the bar
        std::optional<double> ppq;
    };

    void prepare (double sr, int maxBlock)
    {
        fs = sr;
        ensemble.prepare (sr);
        const int needed = (int) std::ceil (sr * 0.05) + 8;   // flanger (TZ: 2 x 10 ms) and vibrato (16 ms), rotary
        lineSize = sw::nextPowerOfTwo (needed);
        lineMask = lineSize - 1;
        for (auto& sl : slots)
            for (auto& l : sl.lines)
                l.assign ((size_t) lineSize, 0.0f);
        fadeBuf[0].assign ((size_t) sw::jmax (1, maxBlock), 0.0f);
        fadeBuf[1].assign ((size_t) sw::jmax (1, maxBlock), 0.0f);
        mixSm.reset (sr, 0.03);
        depthSm.reset (sr, 0.05);
        fbSm.reset (sr, 0.05);
        manualSm.reset (sr, 0.08);
        ringSm.reset (sr, 0.05);
        mixSm.setCurrentAndTargetValue (settings.mix);
        depthSm.setCurrentAndTargetValue (settings.depth);
        fbSm.setCurrentAndTargetValue (settings.feedback);
        manualSm.setCurrentAndTargetValue (settings.manual);
        ringSm.setCurrentAndTargetValue (settings.ring);
        for (auto& sl : slots)
        {
            for (auto& f : sl.rotorSplit)
                f.setParams (sr, 800.0f, 0.5f);
            sl.rotorSplit[0].setType (swarm::SVF::Type::lowPass);
            sl.rotorSplit[1].setType (swarm::SVF::Type::highPass);
            for (auto& f : sl.darken)
            {
                f.setType (swarm::SVF::Type::lowPass);
                f.setParams (sr, 6000.0f, 0.6f);
            }
        }
        hornSpeed = settings.deep ? hornFast : hornSlow;
        drumSpeed = settings.deep ? drumFast : drumSlow;
        current = settings.mode;
        currentDeep = previousDeep = settings.deep;
        active = 0;
        fade = 0;
        reset();
    }

    void reset()
    {
        ensemble.reset();
        for (auto& sl : slots)
            resetSlot (sl);
        lfoPhase = 0.0;
        ringPhase = 0.0f;
    }

    void setParams (const Settings& s) noexcept
    {
        settings = s;
        settings.mode = sw::jlimit (0, numModes - 1, s.mode);
        ensemble.setParams (s.rateHz, s.depth, s.mix, s.deep, s.ring);
        ensemble.setShape (s.wave, s.width, s.feedback, s.manual);
        mixSm.setTargetValue (s.mix);
        depthSm.setTargetValue (s.depth);
        fbSm.setTargetValue (sw::jlimit (-1.0f, 1.0f, s.feedback));
        manualSm.setTargetValue (sw::jlimit (0.0f, 1.0f, s.manual));
        ringSm.setTargetValue (sw::jlimit (0.0f, 1.0f, s.ring));
    }

    int getMode() const noexcept { return current; }
    /** The LFO for the display: phase 0..1 (the left side; the chorus' first voice) and the rotor speeds. */
    float getPhase() const noexcept { return current == chorus ? ensemble.getPhase() : (float) lfoPhase; }
    float getHornHz() const noexcept { return hornSpeed; }

    bool isSilent() const noexcept
    {
        return fade == 0 && (current == chorus ? ensemble.isSilent() : (mixSm.getCurrentValue() < 1.0e-4f && ! mixSm.isSmoothing()));
    }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = sw::jmin (numChannels, 2);
        if (settings.mode != current)
        {
            previous = current;
            previousDeep = currentDeep;
            current = settings.mode;
            currentDeep = settings.deep;
            active ^= 1;   // the old engine keeps its state in the other slot while it fades out
            if (current == chorus)
                ensemble.reset();
            else
                resetSlot (slots[(size_t) active]);
            fade = fadeLength();
        }
        else if (settings.deep != currentDeep)
        {
            // DEEP is another circuit (polarity, stages, the tape): the same cross-fade, the new side starting from the
            // old one's memory. CHORUS has its own glide, the ROTARY's speeds have their inertia
            if (current == chorus || current == rotary)
                currentDeep = settings.deep;
            else if (fade == 0)
            {
                previous = current;
                previousDeep = currentDeep;
                currentDeep = settings.deep;
                slots[(size_t) (active ^ 1)] = slots[(size_t) active];
                active ^= 1;
                fade = fadeLength();
            }
        }

        advanceLfoStart (numSamples);

        if (fade > 0)
        {
            // the old engine on a copy, the new one in place, then a linear cross-fade (the dry is in both)
            const int n = sw::jmin (numSamples, (int) fadeBuf[0].size());
            float* old[2] { fadeBuf[0].data(), fadeBuf[1].data() };
            for (int c = 0; c < 2; ++c)
                std::copy (audio[sw::jmin (c, numChannels - 1)], audio[sw::jmin (c, numChannels - 1)] + n, old[c]);
            const auto shared = sharedState();
            run (previous, previousDeep, slots[(size_t) (active ^ 1)], old, 2, n);
            restoreShared (shared);
            run (current, currentDeep, slots[(size_t) active], audio, numChannels, n);
            const int total = fadeLength();
            for (int i = 0; i < n; ++i)
            {
                const float k = sw::jmax (0, fade - i) / (float) total;   // 1 = all old
                for (int c = 0; c < numChannels; ++c)
                    audio[c][i] = audio[c][i] + k * (old[c][i] - audio[c][i]);
            }
            fade = sw::jmax (0, fade - n);
            return;
        }
        run (current, currentDeep, slots[(size_t) active], audio, numChannels, numSamples);
    }

private:
    static constexpr float hornSlow = 0.83f, hornFast = 6.7f, drumSlow = 0.7f, drumFast = 5.9f;

    int fadeLength() const noexcept { return (int) (0.04 * fs); }

    //==============================================================================
    /** What both engines advance in a cross-fade block: the LFO, the smoothed controls, RING. */
    struct Shared
    {
        double lfoPhase; std::array<modwave::RandomWalk, 2> walks; std::array<float, 2> lastFrac; swarm::FastRandom rng;
        sw::SmoothedValue<float> mix, depth, fb, manual, ring; float ringPhase;
    };
    Shared sharedState() const noexcept { return { lfoPhase, walks, lastFrac, rng, mixSm, depthSm, fbSm, manualSm, ringSm, ringPhase }; }
    void restoreShared (const Shared& s) noexcept
    {
        lfoPhase = s.lfoPhase; walks = s.walks; lastFrac = s.lastFrac; rng = s.rng;
        mixSm = s.mix; depthSm = s.depth; fbSm = s.fb; manualSm = s.manual; ringSm = s.ring; ringPhase = s.ringPhase;
    }

    // the LFO: one phase for the left, the right runs WIDTH x half a cycle away
    void advanceLfoStart (int) noexcept
    {
        lfoInc = settings.rateHz / fs;
        // SYNC with a playing transport: the phase follows the bar (a small drift is pulled in, a jump is taken)
        if (settings.syncBeats > 0.0 && settings.ppq.has_value())
        {
            double target = *settings.ppq / settings.syncBeats;
            target -= std::floor (target);
            double err = target - lfoPhase;
            err -= std::round (err);
            lfoPhase += std::abs (err) > 0.05 ? err : 0.1 * err;
            lfoPhase -= std::floor (lfoPhase);
        }
    }

    /** Steps the LFO one sample and returns its value for each side. */
    void nextLfo (float& left, float& right) noexcept
    {
        lfoPhase += lfoInc;
        lfoPhase -= std::floor (lfoPhase);
        const float off = 0.5f * settings.width;
        float ph[2] { (float) lfoPhase, (float) lfoPhase + off };
        ph[1] -= std::floor (ph[1]);
        float out[2];
        for (int c = 0; c < 2; ++c)
        {
            if (settings.wave == modwave::random)
            {
                if (ph[c] < lastFrac[(size_t) c])
                    walks[(size_t) c].next (rng);
                lastFrac[(size_t) c] = ph[c];
                out[c] = walks[(size_t) c].process (modwave::RandomWalk::coeffFor (settings.rateHz, fs));
            }
            else
                out[c] = modwave::shape (settings.wave, ph[c]);
        }
        left = out[0];
        right = out[1];
    }

    //==============================================================================
    /** One engine's memory. Two of them: a change of mode fades from one to the other. */
    struct Slot
    {
        std::array<std::vector<float>, 2> lines;
        int writePos = 0;
        std::array<std::array<float, 8>, 2> allpass {};
        std::array<float, 2> fbState {}, lamp {};
        std::array<swarm::SVF, 2> rotorSplit, darken;
        modwave::RandomWalk wow;
        float wowPhase = 0.0f;
    };

    void resetSlot (Slot& sl) noexcept
    {
        for (auto& l : sl.lines)
            std::fill (l.begin(), l.end(), 0.0f);
        sl.writePos = 0;
        for (auto& ch : sl.allpass)
            ch.fill (0.0f);
        sl.fbState = { 0.0f, 0.0f };
        sl.lamp = { 0.0f, 0.0f };
        for (auto& f : sl.rotorSplit) f.reset();
        for (auto& f : sl.darken) f.reset();
        sl.wow.reset();
        sl.wowPhase = 0.0f;
    }

    float readLine (const Slot& sl, int c, float delay) const noexcept
    {
        const float pos = (float) sl.writePos - delay;
        const float fl = std::floor (pos);
        const int i1 = (int) fl;
        const float frac = pos - fl;
        const auto& b = sl.lines[(size_t) c];
        return swarm::hermite (b[(size_t) ((i1 - 1) & lineMask)], b[(size_t) (i1 & lineMask)],
                               b[(size_t) ((i1 + 1) & lineMask)], b[(size_t) ((i1 + 2) & lineMask)], frac);
    }

    static float allpassCoeff (float hz, double rate) noexcept
    {
        const float t = std::tan (swarm::kPi * sw::jlimit (20.0f, (float) (rate * 0.45), hz) / (float) rate);
        return (t - 1.0f) / (t + 1.0f);
    }

    void run (int mode, bool deep, Slot& sl, float* const* audio, int numChannels, int numSamples) noexcept
    {
        if (mode == chorus)
        {
            ensemble.process (audio, numChannels, numSamples);
            return;
        }

        // off: only the delay lines keep listening (so coming back on is seamless)
        if (mixSm.getCurrentValue() < 1.0e-4f && ! mixSm.isSmoothing() && settings.mix < 1.0e-4f)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                sl.lines[0][(size_t) sl.writePos] = audio[0][i];
                sl.lines[1][(size_t) sl.writePos] = audio[numChannels > 1 ? 1 : 0][i];
                sl.writePos = (sl.writePos + 1) & lineMask;
            }
            for (int i = 0; i < numSamples; ++i) { float l, r; nextLfo (l, r); }
            return;
        }

        // the rotors' speeds glide to SLOW / FAST with their inertia
        const float hornTarget = deep ? hornFast : hornSlow, drumTarget = deep ? drumFast : drumSlow;
        const float hornK = 1.0f - std::exp (-1.0f / ((hornTarget > hornSpeed ? 0.7f : 1.5f) * (float) fs));
        const float drumK = 1.0f - std::exp (-1.0f / ((drumTarget > drumSpeed ? 3.5f : 4.5f) * (float) fs));
        const float ringHzNow = SwarmChorus::ringHz (ringSm.getTargetValue());

        for (int i = 0; i < numSamples; ++i)
        {
            const float in[2] { audio[0][i], audio[numChannels > 1 ? 1 : 0][i] };
            float lfo[2];
            nextLfo (lfo[0], lfo[1]);
            const float depth = depthSm.getNextValue();
            const float fb = fbSm.getNextValue();
            const float manual = manualSm.getNextValue();
            const float mix = mixSm.getNextValue();
            const float ring = ringSm.getNextValue();
            float wet[2] { 0.0f, 0.0f };
            float dry[2] { in[0], in[1] };

            switch (mode)
            {
                case flanger:
                {
                    // MANUAL = the shortest delay (0.1 .. 4.5 ms), DEPTH = how far up it sweeps (an even, log sweep)
                    const float dMin = 0.1f * std::exp2 (manual * 5.5f) * 0.001f * (float) fs;
                    const float ratio = 1.0f + 15.0f * depth * std::sqrt (depth);
                    const float g = 0.95f * fb;
                    for (int c = 0; c < 2; ++c)
                    {
                        float d;
                        if (deep)
                        {
                            // through-zero: the dry waits at the middle of the sweep, the wet passes it
                            const float centre = dMin * std::sqrt (ratio) + 2.0f;
                            d = centre * std::pow (ratio, 0.5f * lfo[c]);
                            dry[c] = readLine (sl, c, centre);
                        }
                        else
                            d = dMin * std::pow (ratio, 0.5f + 0.5f * lfo[c]);
                        d = sw::jlimit (1.0f, (float) (lineSize - 4), d);
                        const float w = readLine (sl, c, d);
                        // (through-zero reads its dry from the same line, so that line stays dry: no feedback there)
                        sl.lines[(size_t) c][(size_t) sl.writePos] = deep ? in[c] : in[c] + std::tanh (g * w);
                        wet[c] = (deep ? -w : w) * (1.0f - 0.4f * std::abs (fb));
                    }
                    break;
                }
                case phaser:
                {
                    const int stages = deep ? 8 : 4;
                    const float centre = 180.0f * std::exp2 (manual * 4.5f);
                    const float span = depth * 2.5f;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float a = allpassCoeff (centre * std::exp2 (span * lfo[c]), fs);
                        float x = in[c] + 0.85f * fb * sl.fbState[(size_t) c];
                        x = std::tanh (x * 0.7f) / 0.7f;
                        auto& st = sl.allpass[(size_t) c];
                        for (int k = 0; k < stages; ++k)
                        {
                            const float y = a * x + st[(size_t) k];
                            st[(size_t) k] = x - a * y;
                            x = y;
                        }
                        sl.fbState[(size_t) c] = x;
                        wet[c] = x * (1.0f - 0.35f * std::abs (fb));
                    }
                    break;
                }
                case vibe:
                {
                    // the lamp lights fast and dims slow; the photocells follow it unevenly
                    static constexpr float stageHz[4] { 75.0f, 250.0f, 900.0f, 2400.0f };
                    const float upK = 1.0f - std::exp (-1.0f / (0.004f * (float) fs));
                    const float downK = 1.0f - std::exp (-1.0f / (0.014f * (float) fs));
                    const float scale = std::exp2 ((manual - 0.5f) * 2.0f);
                    const float span = (deep ? 14.0f : 7.0f) * depth;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float bright = 0.5f + 0.5f * lfo[c];
                        auto& l = sl.lamp[(size_t) c];
                        l += (bright > l ? upK : downK) * (bright - l);
                        const float cell = std::pow (sw::jlimit (0.0f, 1.0f, l), 0.7f);
                        float x = in[c] + 0.6f * fb * sl.fbState[(size_t) c];
                        auto& st = sl.allpass[(size_t) c];
                        for (int k = 0; k < 4; ++k)
                        {
                            const float a = allpassCoeff (stageHz[k] * scale * std::pow (1.0f + span, cell), fs);
                            const float y = a * x + st[(size_t) k];
                            st[(size_t) k] = x - a * y;
                            x = y;
                        }
                        sl.fbState[(size_t) c] = x;
                        wet[c] = x * (1.0f - 0.18f * depth * (1.0f - cell)) * (1.0f - 0.3f * std::abs (fb));
                    }
                    break;
                }
                case vibrato:
                {
                    const float base = std::pow (10.0f, manual) * 0.001f * (float) fs;   // 1 .. 10 ms
                    const float sweep = 6.0f * depth * depth * 0.001f * (float) fs;
                    float wowNow = 0.0f;
                    if (deep)
                    {
                        sl.wowPhase += 0.6f / (float) fs;
                        if (sl.wowPhase >= 1.0f) { sl.wowPhase -= 1.0f; sl.wow.next (rng); }
                        wowNow = sl.wow.process (modwave::RandomWalk::coeffFor (0.6f, fs)) * 0.0007f * (float) fs;
                    }
                    for (int c = 0; c < 2; ++c)
                    {
                        sl.lines[(size_t) c][(size_t) sl.writePos] = in[c];
                        const float d = sw::jlimit (1.0f, (float) (lineSize - 4), base + sweep * (0.5f + 0.5f * lfo[c]) + wowNow + 0.5f * std::abs (wowNow));
                        const float w = readLine (sl, c, d);
                        wet[c] = deep ? sl.darken[(size_t) c].process (w) : w;
                    }
                    break;
                }
                case rotary:
                {
                    hornSpeed += hornK * (hornTarget - hornSpeed);
                    drumSpeed += drumK * (drumTarget - drumSpeed);
                    hornPhase += hornSpeed / (float) fs;  hornPhase -= std::floor (hornPhase);
                    drumPhase += drumSpeed / (float) fs;  drumPhase -= std::floor (drumPhase);
                    const float mono = 0.5f * (in[0] + in[1]);
                    const float lo = sl.rotorSplit[0].process (mono), hi = sl.rotorSplit[1].process (mono);
                    sl.lines[0][(size_t) sl.writePos] = hi;
                    sl.lines[1][(size_t) sl.writePos] = lo;
                    const float hornG = std::exp2 ((manual - 0.5f) * 2.0f), drumG = 1.0f / hornG;
                    const float ms = 0.001f * (float) fs;
                    for (int c = 0; c < 2; ++c)
                    {
                        // the mics sit WIDTH x 90 degrees either side of the front
                        const float micAngle = (c == 0 ? -0.25f : 0.25f) * settings.width;
                        const float ch = std::cos (swarm::kTwoPi * (hornPhase - micAngle));
                        const float cd = std::cos (swarm::kTwoPi * (drumPhase - micAngle));
                        const float h = readLine (sl, 0, 1.2f * ms + 0.5f * ms * depth * ch) * (1.0f - 0.5f * depth * (0.5f - 0.5f * ch));
                        const float d = readLine (sl, 1, 1.2f * ms + 0.15f * ms * depth * cd) * (1.0f - 0.3f * depth * (0.5f - 0.5f * cd));
                        wet[c] = hornG * h + drumG * d;
                    }
                    break;
                }
                default:
                    break;
            }
            sl.writePos = (sl.writePos + 1) & lineMask;

            // RING: the wet through a ring modulator
            if (ring > 1.0e-4f)
            {
                ringPhase += ringHzNow / (float) fs;
                ringPhase -= std::floor (ringPhase);
                const float carrier = std::sin (swarm::kTwoPi * ringPhase);
                const float amount = sw::jmin (1.0f, 4.0f * ring);
                for (auto& w : wet)
                    w += amount * (w * carrier - w);
            }

            // 50% = both at full level; the sum is kept at about the dry's power
            const float dryG = sw::jmin (1.0f, 2.0f * (1.0f - mix)), wetG = sw::jmin (1.0f, 2.0f * mix);
            const float norm = 1.0f / std::sqrt (dryG * dryG + wetG * wetG);
            audio[0][i] = (dryG * dry[0] + wetG * wet[0]) * norm;
            if (numChannels > 1)
                audio[1][i] = (dryG * dry[1] + wetG * wet[1]) * norm;
        }
    }

    Settings settings;
    double fs = 44100.0;
    SwarmChorus ensemble;
    int current = chorus, previous = chorus, fade = 0;
    bool currentDeep = false, previousDeep = false;
    std::array<std::vector<float>, 2> fadeBuf;

    std::array<Slot, 2> slots;
    int active = 0, lineSize = 0, lineMask = 0;
    float hornSpeed = hornSlow, drumSpeed = drumSlow, hornPhase = 0.0f, drumPhase = 0.25f;

    double lfoPhase = 0.0, lfoInc = 0.0;
    std::array<modwave::RandomWalk, 2> walks {};
    std::array<float, 2> lastFrac {};
    swarm::FastRandom rng { 0x5A4Du };
    float ringPhase = 0.0f;
    sw::SmoothedValue<float> mixSm, depthSm, fbSm, manualSm, ringSm;
};
