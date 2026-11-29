#pragma once

#include <JuceHeader.h>
#include <functional>

#include <array>
#include <cmath>
#include <complex>
#include <vector>

/**
 * The amp models of the AMP block: circuit-level simulations of three amps - VELVET (CLEAN),
 * BRIT (CRUNCH), STEEL (LEAD) - original models, fitted to measurements of real amps.
 *
 * Preamp - up to four gain stages, each simulated from its parts:
 *   - the coupling network in front of the grid: series capacitor, source resistance, grid
 *     leak resistor, and GRID CURRENT: when the grid swings above the cathode it conducts, the
 *     source resistance soaks up the peak and the coupling cap charges, so the stage biases
 *     itself colder after a hard hit and recovers over tens of milliseconds (the bloom, the
 *     compression, the sputter of a cranked tube amp - it follows the picking);
 *   - the 12AX7 itself (Koren's triode equations) on its load line: plate supply, plate and
 *     cathode resistors, cathode bypass (fully / partially bypassed or "cold" unbypassed), solved
 *     once into a transfer table;
 *   - Miller / plate filtering and the divider / treble-peaking network to the next stage.
 * Then (per amp) a cathode follower, the passive FMV tone stack (solved from its netlist) and
 * the MASTER.
 *
 * Power amp - long-tailed-pair phase inverter, a push-pull pair of pentodes in class AB (Child
 * law, crossover, saturation) with their own grid blocking, power-supply sag, the speaker's
 * impedance as the load (the resonance bump and the voice-coil rise) and global negative
 * feedback around it all: PRESENCE and DEPTH take feedback away at the top / bottom, exactly
 * like the feedback network of the real amps. Little feedback = loose and raw, lots = tight.
 */
namespace ampsim
{
    //==============================================================================
    // Parts of one reference amp
    struct StageDef
    {
        int type = 0;                          // 0 = not there, 1 = 12AX7 triode
        float B = 300.0f, Rp = 100e3f, Rk = 1.5e3f, fb = 0.0f, Rload = 470e3f;   // triode: supply, plate, cathode, unbypassed part, AC load
        float Rs = 68e3f, Rg = 1e6f, C = 0.0f; // coupling network (C = 0: direct)
        float cathDb = 0.0f, cathHz = 100.0f;  // partial cathode bypass: gain lost below cathHz
        float lpHz = 16000.0f;                 // Miller / plate filtering
        float div = 1.0f;                      // to the next stage
        float divShelfDb = 0.0f, divShelfHz = 1500.0f;   // treble-peaking cap across the divider
    };

    struct AmpDef
    {
        std::array<StageDef, 4> st;
        int gainPotAfter = 0;                 // the GAIN pot sits after this stage
        bool stackEarly = false;              // tone stack right after stage 1 (clean-amp style)
        float brightDb = 0.0f, brightHz = 2500.0f;   // bright cap across the GAIN pot
        float cf = 0.0f;                       // cathode follower in front of the stack
        float R1, R2, R3, R4, C1, C2, C3;      // FMV tone stack
        float voiceHz = 1000.0f, voiceDb = 0.0f, voiceQ = 0.8f;
        // power amp (normalised: the output tubes cut off at a grid drive of -1)
        float piMax = 1.6f;                    // phase inverter headroom
        float bias = 0.55f;                    // class AB idle point (1 = class A-ish)
        float hard = 0.0f;                     // 0 = tubes, 1 = solid state
        float satKnee = 2.2f;                  // plate saturation of each tube
        float nfb = 2.0f;                      // loop gain of the global feedback
        float sag = 0.3f, sagMs = 60.0f;       // rectifier / supply
        float presenceHz = 3000.0f, presenceMax = 0.8f, depthHz = 90.0f, depthMax = 0.7f;
        float spkHz = 100.0f, spkQ = 1.6f, spkDb = 9.0f, coilHz = 1800.0f, coilDb = 6.0f;
        float xfHp = 40.0f, xfLp = 14000.0f;
        float paRef = 1.0f;                    // volts at the phase inverter for full power
        float outDb = 0.0f;
        float gridKg = 3.0e-4f;                // preamp grid conduction (A / V^1.5): how hard the grids clamp
        float inDb = 0.0f;                     // input sensitivity (the amp's gain ahead of the first stage)
        float paAsym = 0.0f;                   // phase-inverter imbalance (fraction of its headroom): even harmonics when the power amp is cranked
    };

    /** Development hook (the amp lab fits circuit values to measurements): edits a reference as it is built. */
    inline std::function<void (int channel, AmpDef&)>& referenceTweak()
    {
        static std::function<void (int, AmpDef&)> f;
        return f;
    }

    /** The three amps, by channel: 0 VELVET (CLEAN), 1 BRIT (CRUNCH), 2 STEEL (LEAD). */
    inline AmpDef reference (int channel)
    {
        constexpr float k = 1.0e3f, M = 1.0e6f, n = 1.0e-9f, p = 1.0e-12f;
        AmpDef a;
        auto triode = [] (float B, float Rk, float fb, float Rload, float Rs, float Rg, float C, float lpHz, float div)
        {
            StageDef s;
            s.type = 1; s.B = B; s.Rk = Rk; s.fb = fb; s.Rload = Rload; s.Rs = Rs; s.Rg = Rg; s.C = C; s.lpHz = lpHz; s.div = div;
            return s;
        };
        switch (channel)
        {
            case 0: // VELVET - tube clean / breakup: V1 -> tone stack -> volume -> V2 -> 6V6 pair, tube-rectifier sag
            {
                a.st[0] = triode (250.0f, 1.5f * k, 0.0f, 220 * k, 68 * k, 1 * M, 0.0f, 14000.0f, 1.0f);
                a.st[1] = triode (250.0f, 1.5f * k, 0.0f, 330 * k, 220 * k, 1 * M, 0.0f, 12000.0f, 0.45f);
                a.gainPotAfter = 0; a.stackEarly = true; a.brightDb = 6.0f; a.brightHz = 2200.0f;
                a.R1 = 250 * k; a.R2 = 250 * k; a.R3 = 10 * k; a.R4 = 100 * k; a.C1 = 250 * p; a.C2 = 100 * n; a.C3 = 47 * n;
                a.piMax = 1.7f; a.bias = 0.55f; a.hard = 0.0f; a.satKnee = 1.9f; a.nfb = 2.0f; a.sag = 0.35f; a.sagMs = 70.0f;
                a.presenceHz = 3500.0f; a.presenceMax = 0.5f; a.depthHz = 100.0f; a.depthMax = 0.5f;
                a.spkHz = 110.0f; a.spkQ = 1.8f; a.spkDb = 8.0f; a.coilHz = 1800.0f; a.coilDb = 5.0f;
                a.xfHp = 45.0f; a.xfLp = 13000.0f; a.paRef = 2.35f; a.outDb = -3.0f;
                // fitted to captures of real tube clean amps (SwarmnessAmpLab): the tone to clean captures, then the
                // behaviour - harmonics vs level, compression, crest, recovery - to a cranked tube clean amp at
                // GAIN 8, with the tone held: a warm second harmonic as soon as it is hit, a slow sag that keeps
                // the pick attack, breakup that grows with GAIN instead of switching on
                a.gridKg = 6.772e-5f; a.inDb = -0.551f; a.paRef = 1.946f; a.bias = 0.7587f;
                a.satKnee = 2.209f; a.nfb = 3.529f; a.piMax = 2.816f; a.sag = 0.5897f; a.sagMs = 149.8f;
                a.voiceHz = 708.7f; a.voiceDb = -4.387f; a.voiceQ = 1.347f; a.brightDb = 4.647f;
                a.brightHz = 3288.0f; a.presenceHz = 1524.0f; a.depthHz = 63.92f; a.spkHz = 76.55f; a.spkQ = 0.5621f;
                a.spkDb = 14.0f; a.coilHz = 4251.0f; a.coilDb = 10.0f; a.xfHp = 32.58f; a.xfLp = 1.587e4f;
                a.R1 = 1.338e4f; a.R2 = 1.434e6f; a.R3 = 8592.0f; a.R4 = 6.179e5f; a.C1 = 6.398e-10f;
                a.C2 = 4.363e-8f; a.C3 = 2.253e-8f;
                a.st[0].Rk = 505.0f; a.st[0].fb = 0.5839f; a.st[0].Rs = 2.736e5f; a.st[0].cathDb = -4.819f; a.st[0].cathHz = 77.42f; a.st[0].lpHz = 1.992e4f; a.st[0].div = 0.9987f;
                a.st[1].Rk = 1313.0f; a.st[1].fb = 0.0002097f; a.st[1].Rs = 1.01e4f; a.st[1].cathDb = -14.72f; a.st[1].cathHz = 109.3f; a.st[1].lpHz = 1.769e4f; a.st[1].div = 0.9584f;
                // played, the fit was still too polite: at noon it did not compress at all (quiet legato / tapping notes
                // sank under the picked ones, which reads as a gate and as "no power"; a real cranked tube clean
                // keeps them ~14 dB closer). More input, the power amp worked harder, a faster, deeper sag: ~7 dB
                // at noon with a little breakup on hard hits, still clean at GAIN 3
                a.inDb += 4.0f; a.paRef = 0.97f; a.sag = 1.0f; a.sagMs = 60.0f;
                a.outDb += -8.7f;   // level-matched to the other models at noon
                break;
            }
            case 1: // BRIT - a hot-rodded British master-volume amp: V1a, a cold-biased V1b, V2a, an added stage, a cathode follower, EL34s
            {
                // Every value is a real part (fitted to a direct capture of a modified amp of this kind with each value held to
                // what real amps and their common mods use - tools/amplab/fit_bounded.py): the cathode shelves come from Rk and
                // Ck, the divider's treble from its cap; no voicing EQ and no gain ahead of the input. The capture sits at
                // GAIN ~3 (BASS 2.5, MID 7, TREBLE 5, PRESENCE 7, MASTER 9); the knobs above and below act as the circuit does
                a.st[0].type = 1; a.st[0].B = 300.0f; a.st[0].Rk = 2619.0f; a.st[0].fb = 0.0f; a.st[0].Rload = 1e+06f; a.st[0].Rs = 4.329e+04f; a.st[0].Rg = 1e+06f; a.st[0].C = 0.0f; a.st[0].cathDb = -8.705f; a.st[0].cathHz = 300.4f; a.st[0].lpHz = 1.738e+04f; a.st[0].div = 1.0f; a.st[0].divShelfDb = 0.0f;
                a.st[1].type = 1; a.st[1].B = 300.0f; a.st[1].Rk = 1.5e+04f; a.st[1].fb = 1.0f; a.st[1].Rload = 4.7e+05f; a.st[1].Rs = 4.584e+05f; a.st[1].Rg = 1e+06f; a.st[1].C = 2.734e-08f; a.st[1].cathDb = 0.0f; a.st[1].lpHz = 1.706e+04f; a.st[1].div = 0.8502f; a.st[1].divShelfDb = 1.41f; a.st[1].divShelfHz = 1386.0f;
                a.st[2].type = 1; a.st[2].B = 300.0f; a.st[2].Rk = 682.4f; a.st[2].fb = 0.0f; a.st[2].Rload = 4.7e+05f; a.st[2].Rs = 2.484e+05f; a.st[2].Rg = 1e+06f; a.st[2].C = 3.087e-08f; a.st[2].cathDb = -3.379f; a.st[2].cathHz = 489.2f; a.st[2].lpHz = 1.512e+04f; a.st[2].div = 0.4542f; a.st[2].divShelfDb = 0.0f;
                a.st[3].type = 1; a.st[3].B = 300.0f; a.st[3].Rk = 1534.0f; a.st[3].fb = 0.0f; a.st[3].Rload = 1e+06f; a.st[3].Rs = 4.63e+05f; a.st[3].Rg = 1e+06f; a.st[3].C = 4.324e-08f; a.st[3].cathDb = -6.062f; a.st[3].cathHz = 419.3f; a.st[3].lpHz = 1.083e+04f; a.st[3].div = 1.0f; a.st[3].divShelfDb = 0.0f;
                a.gainPotAfter = 0; a.cf = 1.0f; a.voiceDb = 0.0f; a.inDb = 0.0f; a.hard = 0.0f; a.R2 = 1e+06f;
                a.presenceMax = 0.85f; a.depthHz = 100.0f; a.depthMax = 0.4f; a.outDb = 0.0f; a.brightDb = 11.97f; a.brightHz = 1627.0f;
                a.R1 = 1.823e+05f; a.R3 = 1.579e+04f; a.R4 = 2.222e+04f; a.C1 = 3.379e-10f; a.C2 = 2.601e-08f; a.C3 = 2.431e-08f;
                a.bias = 0.6995f; a.satKnee = 2.182f; a.nfb = 0.6014f; a.piMax = 1.326f; a.sag = 0.1598f; a.sagMs = 37.2f;
                a.paAsym = 0.1301f; a.paRef = 14.03f; a.presenceHz = 2763.0f; a.spkHz = 100.7f; a.spkQ = 1.318f; a.spkDb = 10.52f;
                a.coilHz = 2487.0f; a.coilDb = 9.989f; a.xfHp = 27.18f; a.xfLp = 1.997e+04f; a.gridKg = 0.000378f;
                break;
            }
            default: // STEEL - tight American high gain: bass-cut first stages, a cold clipper, 6L6s with lots of feedback
            {
                a.st[0] = triode (300.0f, 1.8f * k, 0.0f, 1 * M, 68 * k, 1 * M, 0.0f, 16000.0f, 1.0f);
                a.st[0].cathDb = -7.0f; a.st[0].cathHz = 200.0f;
                a.st[1] = triode (300.0f, 1.8f * k, 0.0f, 470 * k, 150 * k, 1 * M, 1.5f * n, 9000.0f, 0.5f);
                a.st[1].cathDb = -6.0f; a.st[1].cathHz = 250.0f; a.st[1].divShelfDb = 4.0f; a.st[1].divShelfHz = 1500.0f;
                a.st[2] = triode (300.0f, 10 * k, 1.0f, 470 * k, 100 * k, 470 * k, 22 * n, 7000.0f, 0.4f);
                a.st[3] = triode (300.0f, 1.5f * k, 0.0f, 1 * M, 100 * k, 1 * M, 22 * n, 6500.0f, 1.0f);
                a.st[3].cathDb = -4.0f; a.st[3].cathHz = 120.0f;
                a.gainPotAfter = 0; a.brightDb = 4.0f; a.brightHz = 3000.0f; a.cf = 1.0f;
                a.R1 = 250 * k; a.R2 = 1 * M; a.R3 = 25 * k; a.R4 = 47 * k; a.C1 = 250 * p; a.C2 = 47 * n; a.C3 = 22 * n;
                a.piMax = 1.6f; a.bias = 0.55f; a.hard = 0.0f; a.satKnee = 2.2f; a.nfb = 2.5f; a.sag = 0.15f; a.sagMs = 40.0f;
                a.presenceHz = 3000.0f; a.presenceMax = 0.9f; a.depthHz = 120.0f; a.depthMax = 1.0f;
                a.spkHz = 95.0f; a.spkQ = 1.6f; a.spkDb = 10.0f; a.coilHz = 1800.0f; a.coilDb = 7.0f;
                a.xfHp = 45.0f; a.xfLp = 12000.0f; a.paRef = 39.50f; a.outDb = 4.0f;
                // fitted on a real DI, through one IR, to the average of three captures of real high-gain amps (spectrum,
                // envelope, attack), with their sine / response features as a regulariser
                a.gridKg = 1.654e-5f; a.inDb = 26.08f; a.bias = 0.4413f; a.satKnee = 3.425f; a.nfb = 1.027f; a.piMax = 2.969f;
                a.sag = 0.1391f; a.R1 = 1.588e5f; a.R2 = 5.383e5f; a.R3 = 2.074e4f; a.R4 = 3.3e4f; a.C1 = 1.768e-10f;
                a.C2 = 4.156e-8f; a.C3 = 1.845e-7f; a.voiceHz = 708.4f; a.voiceDb = -6.715f; a.voiceQ = 0.4001f;
                a.brightDb = 2.351f; a.brightHz = 5035.0f; a.presenceHz = 1807.0f; a.depthHz = 157.5f; a.spkHz = 104.9f;
                a.spkQ = 1.675f; a.spkDb = 12.39f; a.coilHz = 4778.0f; a.coilDb = 0.1634f; a.xfHp = 85.22f; a.xfLp = 5615.0f;
                a.st[0].Rk = 3114.0f; a.st[0].fb = 0.91f; a.st[0].Rs = 2.368e5f; a.st[0].cathDb = -5.716f; a.st[0].cathHz = 634.0f; a.st[0].lpHz = 1.287e4f; a.st[0].div = 0.2965f;
                a.st[1].Rk = 504.4f; a.st[1].fb = 0.1686f; a.st[1].Rs = 1.0e4f; a.st[1].cathDb = -8.978f; a.st[1].cathHz = 40.83f; a.st[1].lpHz = 2610.0f; a.st[1].C = 1.923e-8f; a.st[1].div = 0.6255f;
                a.st[2].Rk = 1016.0f; a.st[2].fb = 0.3917f; a.st[2].Rs = 2.257e5f; a.st[2].cathDb = -13.11f; a.st[2].cathHz = 435.7f; a.st[2].lpHz = 1.955e4f; a.st[2].C = 6.548e-10f; a.st[2].div = 0.8463f;
                a.st[3].Rk = 470.3f; a.st[3].fb = 0.8602f; a.st[3].Rs = 4.637e5f; a.st[3].cathDb = -13.83f; a.st[3].cathHz = 35.43f; a.st[3].lpHz = 2722.0f; a.st[3].C = 9.255e-8f;
                a.outDb += 7.0f;   // level-matched to the other models at noon
                break;
            }
        }
        if (auto& tweak = referenceTweak())
            tweak (channel, a);
        return a;
    }

    //==============================================================================
    // 12AX7 (Koren) and the stage transfer tables
    inline double korenIp (double vgk, double vpk) noexcept
    {
        constexpr double mu = 100.0, ex = 1.4, kg1 = 1060.0, kp = 600.0, kvb = 300.0;
        vpk = std::max (vpk, 1.0e-3);
        const double arg = kp * (1.0 / mu + vgk / std::sqrt (kvb + vpk * vpk));
        const double e1 = vpk / kp * (arg > 30.0 ? arg : std::log1p (std::exp (arg)));
        return e1 > 0.0 ? 2.0 * std::pow (e1, ex) / kg1 : 0.0;
    }

    struct Table
    {
        static constexpr float lo = -30.0f, hi = 30.0f;
        static constexpr int size = 16384;
        std::vector<float> y = std::vector<float> ((size_t) size + 3, 0.0f);   // one guard point each side
        float thr = 1000.0f;  // grid conduction starts here (the cathode's DC voltage; 1000 = never)

        static float xAt (int i) noexcept { return lo + (hi - lo) * (float) i / (float) size; }

        /** Cubic (Catmull-Rom) interpolation: smooth for the smallest signals too. */
        inline float operator() (float v) const noexcept
        {
            const float pos = (juce::jlimit (lo, hi, v) - lo) * ((float) size / (hi - lo));
            const int i = juce::jmin (size - 1, (int) pos);
            const float t = pos - (float) i;
            const float* p = y.data() + i;   // p[0] = point i - 1 (guard offset)
            const float c1 = 0.5f * (p[2] - p[0]);
            const float c2 = p[0] - 2.5f * p[1] + 2.0f * p[2] - 0.5f * p[3];
            const float c3 = 0.5f * (p[3] - p[0]) + 1.5f * (p[1] - p[2]);
            return ((c3 * t + c2) * t + c1) * t + p[1];
        }
        void set (int i, float v) noexcept { y[(size_t) i + 1] = v; }
        void finish() noexcept
        {
            y[0] = 2.0f * y[1] - y[2];
            y[(size_t) size + 2] = 2.0f * y[(size_t) size + 1] - y[(size_t) size];
        }
    };

    /** Plate voltage swing (AC) vs grid voltage, on the stage's AC load line. */
    inline Table makeTable (const StageDef& s)
    {
        Table t;
        if (s.type != 1)
        {
            for (int i = 0; i <= Table::size; ++i)
                t.set (i, Table::xAt (i));
            t.finish();
            return t;
        }

        const double B = s.B, Rp = s.Rp, Rk = s.Rk;
        // DC operating point (grid at 0 V, cathode self-bias)
        double lo = 0.0, hi = B / Rp;
        for (int it = 0; it < 60; ++it)
        {
            const double I = 0.5 * (lo + hi);
            (korenIp (-I * Rk, B - I * (Rp + Rk)) > I ? lo : hi) = I;
        }
        const double I0 = 0.5 * (lo + hi), Vk0 = I0 * Rk, Vp0 = B - I0 * Rp;
        const double Rac = Rp * s.Rload / (Rp + s.Rload);
        t.thr = (float) Vk0;
        // Ip on the AC load line; the cathode follows Ip by its unbypassed part fb.
        // h(I) = Koren (I) - I falls with I: Newton from the neighbouring point, bisection as a fallback.
        auto h = [&] (double vg, double I)
        {
            const double vk = Vk0 + s.fb * (I - I0) * Rk;
            const double vp = std::max (1.0, Vp0 - (I - I0) * Rac);
            return korenIp (vg - vk, vp - vk) - I;
        };
        const double iMax = 4.0 * B / Rp;
        auto solve = [&] (double vg, double guess)
        {
            double I = guess;
            for (int it = 0; it < 12; ++it)
            {
                const double f = h (vg, I);
                if (std::abs (f) < 1.0e-12) return I;
                const double d = (h (vg, I + 1.0e-9) - f) / 1.0e-9;
                if (! (d < 0.0)) break;
                const double next = I - f / d;
                if (next < 0.0 || next > iMax) break;
                I = next;
            }
            if (std::abs (h (vg, I)) < 1.0e-10) return I;
            double a = 0.0, b = iMax;
            for (int it = 0; it < 60; ++it)
            {
                const double m = 0.5 * (a + b);
                (h (vg, m) > 0.0 ? a : b) = m;
            }
            return 0.5 * (a + b);
        };
        // walk out from the operating point both ways, so every guess is close
        const int zeroIndex = (int) std::lround ((0.0 - Table::lo) / (Table::hi - Table::lo) * Table::size);
        auto plate = [&] (double I) { return (float) (std::max (1.0, Vp0 - (I - I0) * Rac) - Vp0); };
        double guess = I0;
        for (int i = zeroIndex; i <= Table::size; ++i)
        {
            guess = solve (Table::xAt (i), guess);
            t.set (i, plate (guess));
        }
        guess = I0;
        for (int i = zeroIndex - 1; i >= 0; --i)
        {
            guess = solve (Table::xAt (i), guess);
            t.set (i, plate (guess));
        }
        t.finish();
        // relative to the quiescent point: 0 V in -> 0 V out
        const float zero = t (0.0f);
        for (auto& v : t.y) v -= zero;
        return t;
    }

    /** All stage tables, built once: [channel][stage]. */
    using TableSet = std::array<std::array<Table, 4>, 3>;
    inline TableSet buildTables()
    {
        TableSet t;
        for (int r = 0; r < 3; ++r)
        {
            const auto def = reference (r);
            for (int s = 0; s < 4; ++s)
                t[(size_t) r][(size_t) s] = makeTable (def.st[(size_t) s]);
        }
        return t;
    }
    inline TableSet& tableStore()
    {
        static TableSet built = buildTables();
        return built;
    }
    inline const TableSet& tables() { return tableStore(); }
    /** Amp lab only (after referenceTweak changed): rebuild in place, before any AmpBlock is prepared. */
    inline void rebuildTables() { tableStore() = buildTables(); }

    //==============================================================================
    // Small filters
    struct OnePole
    {
        float G = 0.0f, s = 0.0f;
        void set (double hz, double sr) noexcept
        {
            const double g = std::tan (juce::MathConstants<double>::pi * juce::jlimit (1.0, sr * 0.49, hz) / sr);
            G = (float) (g / (1.0 + g));
        }
        inline float lp (float x) noexcept
        {
            const float v = (x - s) * G;
            const float y = v + s;
            s = y + v;
            return y;
        }
        inline float hp (float x) noexcept { return x - lp (x); }
    };

    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void peak (double hz, double q, double db, double sr) noexcept
        {
            const double A = std::pow (10.0, db / 40.0), w = 2.0 * juce::MathConstants<double>::pi * juce::jlimit (5.0, sr * 0.45, hz) / sr;
            const double al = std::sin (w) / (2.0 * q), cw = std::cos (w);
            norm (1 + al * A, -2 * cw, 1 - al * A, 1 + al / A, -2 * cw, 1 - al / A);
        }
        void norm (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
        {
            b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
        }
        inline float process (float xf) noexcept
        {
            const double x = xf, y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return (float) y;
        }
    };

    /** Third-order IIR from the FMV stack (bilinear), double precision. */
    struct ToneStack
    {
        double B[4] {}, A[4] {}, z[3] {};
        void set (const double* b, const double* a, double fs) noexcept
        {
            const double c = 2.0 * fs, c2 = c * c, c3 = c2 * c;
            double nb[4], na[4];
            nb[0] = b[0] + b[1]*c + b[2]*c2 + b[3]*c3;       na[0] = a[0] + a[1]*c + a[2]*c2 + a[3]*c3;
            nb[1] = 3*b[0] + b[1]*c - b[2]*c2 - 3*b[3]*c3;   na[1] = 3*a[0] + a[1]*c - a[2]*c2 - 3*a[3]*c3;
            nb[2] = 3*b[0] - b[1]*c - b[2]*c2 + 3*b[3]*c3;   na[2] = 3*a[0] - a[1]*c - a[2]*c2 + 3*a[3]*c3;
            nb[3] = b[0] - b[1]*c + b[2]*c2 - b[3]*c3;       na[3] = a[0] - a[1]*c + a[2]*c2 - a[3]*c3;
            for (int i = 0; i < 4; ++i) { B[i] = nb[i] / na[0]; A[i] = na[i] / na[0]; }
        }
        inline float process (float xf) noexcept
        {
            const double x = xf, y = B[0] * x + z[0];
            z[0] = B[1] * x - A[1] * y + z[1];
            z[1] = B[2] * x - A[2] * y + z[2];
            z[2] = B[3] * x - A[3] * y;
            return (float) y;
        }
    };

    // FMV tone stack: treble pot (wiper = output) fed by C1, slope resistor R4 feeding C2 (treble pot
    // bottom) and C3 (mid pot top), bass pot between them, mid pot to ground. Solved symbolically.
    inline void toneStackAnalog (double R1, double R2, double R3, double R4, double C1, double C2, double C3,
                                 float bass, float mid, float treble, double* b, double* a) noexcept
    {
        const double t = juce::jlimit (0.001, 0.999, (double) treble);
        const double m = juce::jlimit (0.002, 1.0, (double) mid);
        const double l = juce::jlimit (0.0005, 1.0, (std::exp (3.4 * (double) bass) - 1.0) / (std::exp (3.4) - 1.0));   // log taper
        b[0] = 0.0;
        b[1] = C1*R1*t + C1*R2*l + C1*R3*m + C2*R2*l + C2*R3*m + C3*R3*m;
        b[2] = C1*C2*R1*R2*l + C1*C2*R1*R3*m + C1*C2*R1*R4*t + C1*C2*R2*R4*l + C1*C2*R3*R4*m + C1*C3*R1*R3*m
             + C1*C3*R1*R4*t + C1*C3*R2*R3*l*m + C1*C3*R2*R4*l + C1*C3*R3*R4*m + C2*C3*R2*R3*l*m;
        b[3] = C1*C2*C3*R1*R2*R3*l*m + C1*C2*C3*R1*R2*R4*l*t + C1*C2*C3*R2*R3*R4*l*m;
        a[0] = 1.0;
        a[1] = C1*R1 + C1*R2*l + C1*R3*m + C2*R2*l + C2*R3*m + C2*R4 + C3*R3*m + C3*R4;
        a[2] = C1*C2*R1*R2*l + C1*C2*R1*R3*m + C1*C2*R1*R4 + C1*C2*R2*R4*l + C1*C2*R3*R4*m + C1*C3*R1*R3*m + C1*C3*R1*R4
             + C1*C3*R2*R3*l*m + C1*C3*R2*R4*l + C1*C3*R3*R4*m + C2*C3*R2*R3*l*m + C2*C3*R2*R4*l;
        a[3] = C1*C2*C3*R1*R2*R3*l*m + C1*C2*C3*R1*R2*R4*l + C1*C2*C3*R2*R3*R4*l*m;
    }

    inline std::complex<double> evalAnalog (const double* b, const double* a, double hz) noexcept
    {
        const std::complex<double> s (0.0, 2.0 * juce::MathConstants<double>::pi * hz);
        return (b[0] + s * (b[1] + s * (b[2] + s * b[3]))) / (a[0] + s * (a[1] + s * (a[2] + s * a[3])));
    }

    /**
     * Grid node: the source (through Rs) against the grid leak Rg and the grid-cathode diode
     * (Ig = kg (v - thr)^1.5). Above the threshold, with Req = Rs || Rg and c = Req kg, the excess
     * u = v - thr solves  u + c u^1.5 = a  (a = the linear solution's excess). Scaled by c^2 this
     * is one universal curve  z + z^1.5 = A,  tabulated once as w = sqrt (z) over s = sqrt (A).
     */
    struct GridCurve
    {
        static constexpr float sMax = 64.0f;
        static constexpr int size = 4096;
        std::array<float, (size_t) size + 3> w {};
        GridCurve()
        {
            for (int i = 0; i <= size; ++i)
            {
                const double sv = sMax * i / size, A = sv * sv;
                double x = std::min (sv, std::cbrt (A));     // w: w^2 + w^3 = A
                for (int it = 0; it < 40; ++it)
                    x -= (x * x + x * x * x - A) / std::max (1.0e-12, 2.0 * x + 3.0 * x * x);
                w[(size_t) i + 1] = (float) std::max (0.0, x);
            }
            w[0] = -w[2];
            w[(size_t) size + 2] = 2.0f * w[(size_t) size + 1] - w[(size_t) size];
        }
        inline float operator() (float A) const noexcept
        {
            const float sv = std::sqrt (A);
            if (sv >= sMax)
            {
                float x = std::cbrt (A);                     // far into conduction: two Newton steps
                for (int it = 0; it < 2; ++it)
                    x -= (x * x + x * x * x - A) / (2.0f * x + 3.0f * x * x);
                return x;
            }
            const float pos = sv * ((float) size / sMax);
            const int i = (int) pos;
            const float t = pos - (float) i;
            const float* p = w.data() + i;
            const float c1 = 0.5f * (p[2] - p[0]);
            const float c2 = p[0] - 2.5f * p[1] + 2.0f * p[2] - 0.5f * p[3];
            const float c3 = 0.5f * (p[3] - p[0]) + 1.5f * (p[1] - p[2]);
            return ((c3 * t + c2) * t + c1) * t + p[1];
        }
    };

    inline const GridCurve& gridCurve()
    {
        static const GridCurve curve;
        return curve;
    }

    /** The same with the per-stage constants precomputed: k = Rg / (Rs + Rg), c2 = (Req kg)^2. */
    inline float solveGridFast (float vin, float k, float thr, float c2, float invC2) noexcept
    {
        const float lin = vin * k;
        if (lin <= thr)
            return lin;
        static const GridCurve& curve = gridCurve();
        const float w = curve ((lin - thr) * c2);
        return thr + w * w * invC2;
    }

    inline float solveGrid (float vin, float Rs, float Rg, float thr, float kg) noexcept
    {
        const float lin = vin * Rg / (Rs + Rg);
        if (lin <= thr)
            return lin;
        const float c = Rs * Rg / (Rs + Rg) * kg, c2 = c * c;
        const float w = gridCurve() ((lin - thr) * c2);
        return thr + w * w / c2;
    }
}
