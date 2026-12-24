#pragma once

#include "DSPUtils.h"
#include <cmath>

/**
 * SMOKE's other circuits. JUMBO (three diode stages) lives in FuzzStage; these replace those stages, between the same
 * pre-clip EQ and tone stack, one sample at a time at the oversampled rate:
 *
 *  RUST   : two leaky transistors. Little gain, one side of the wave rounds off long before the other, and the bias
 *           wanders with the note: warm and vocal, it cleans up under a light touch
 *  TORN   : a starved transistor. It only conducts over a threshold, and a hard pick charges the coupling capacitor so far
 *           that the circuit chokes and tears itself open again
 *  OCTAVE : a full-wave rectifier in front of the clipper: single notes jump an octave up, chords ring against themselves
 *  LOGIC  : a comparator and a divider. The guitar only decides when a square wave flips; an octave below comes along
 *
 * All four take their level as volts-ish guitar input (hard picking about 0.5) and give about -1 .. 1.
 */
namespace fuzzcircuits
{
    enum Type { jumbo = 0, rust, torn, octave, logic, numTypes };

    struct Knobs
    {
        float fuzz = 0.7f, gate = 0.0f, glare = 0.0f, sag = 0.4f, howl = 0.0f;   // 0..1
    };

    inline float softClip (float x) noexcept   // tanh, Pade
    {
        x = sw::jlimit (-3.0f, 3.0f, x);
        return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
    }

    inline float gainOf (float db) noexcept { return std::pow (10.0f, db * 0.05f); }

    /** One channel of the circuits. */
    class Circuit
    {
    public:
        void prepare (double rate) noexcept
        {
            fs = (float) rate;
            smooth = pole (4200.0f);
            follow = pole (900.0f);
            block = 1.0f - std::exp (-kTwoPi * 25.0f / fs);
            chargeUp = seconds (0.004f);
            bias = seconds (0.050f);
            gateOpen = seconds (0.0004f);
            gateShut = seconds (0.012f);
            reset();
        }

        void reset() noexcept
        {
            lp = lp2 = dc = cap = q = open = rc = 0.0f;
            high = divided = false;
        }

        /** What depends on the knobs only (once per control block). */
        void set (int newType, const Knobs& k) noexcept
        {
            type = newType;
            knobs = k;
            const float f = k.fuzz, g = k.gate;
            switch (type)
            {
                case rust:
                    g1 = gainOf (8.0f + 20.0f * f);
                    g2 = gainOf (2.0f + 12.0f * f);
                    trim = 0.95f + 0.35f * (1.0f - f);
                    small = g1 * g2 * trim * 0.85f;
                    break;
                case torn:
                    g1 = gainOf (22.0f + 26.0f * f);
                    // (HOWL biases it into conduction: a circuit that is shut cannot start to sing)
                    threshold = (0.008f + 0.02f * (1.0f - f)) * sw::jmax (0.0f, 1.0f - 4.0f * k.howl) + 0.16f * g * g * (1.0f - k.howl);
                    chargeDown = seconds (0.05f + 0.20f * k.sag);
                    trim = 1.7f;
                    small = g1 * trim * 0.8f;
                    break;
                case octave:
                    g1 = gainOf (10.0f + 22.0f * f);
                    g2 = gainOf (6.0f + 16.0f * f);
                    leak = sw::jmax (0.14f * (1.0f - k.glare), 0.30f * sw::jmin (1.0f, 5.0f * k.howl));   // (HOWL needs some of the note itself)
                    threshold = 0.05f * g * g;
                    trim = 0.9f;
                    small = g1 * g2 * leak * trim;
                    break;
                case logic:
                    threshold = 0.05f - 0.042f * std::sqrt (f) + 0.10f * g * g;
                    sub = sw::jlimit (0.0f, 0.75f, 0.25f + 0.6f * f);
                    trim = 0.75f * gainOf (-9.0f * (1.0f - f) * (1.0f - f));   // (SMOKE makes up for a low FUZZ; a square needs none)
                    small = 1.0f;
                    break;
                default: break;
            }
        }

        /** The gain for a small signal: what HOWL's loop has to work with. */
        float smallGain() const noexcept { return small; }

        /** x: the guitar; e: its envelope; droop: how far the supply sags now (0..1, SAG already in it); fed: HOWL's return. */
        float process (float x, float e, float droop, float fed, float howlHz) noexcept
        {
            switch (type)
            {
                case rust:   return processRust (x + fed, droop);
                case torn:   return processTorn (x + fed, droop);
                case octave: return processOctave (x + fed, e, droop);
                default:     return processLogic (x, e, droop, howlHz);
            }
        }

    private:
        static constexpr float kTwoPi = swarm::kTwoPi;
        float pole (float hz) const noexcept        { return 1.0f - std::exp (-kTwoPi * hz / fs); }
        float seconds (float s) const noexcept      { return 1.0f - std::exp (-1.0f / (s * fs)); }

        /** GLARE for the circuits that have no octave of their own. */
        float glare (float x) noexcept
        {
            const float r = std::abs (softClip (6.0f * x));
            q += block * (r - q);
            return r - q;
        }

        float processRust (float x, float droop) noexcept
        {
            // the first transistor: up, an exponential knee; down, almost straight until it cuts off
            const float v = x * g1 * (1.0f - 0.5f * droop);
            const float y = v >= 0.0f ? 1.0f - 1.0f / (1.0f + v + 0.5f * v * v) : -1.5f * softClip (-v / 1.5f);
            // leakage: the bias follows the note slowly, so the wave's two halves change places as it rings
            cap += bias * (y - cap);
            lp += smooth * (y - 0.85f * cap - lp);
            const float shift = 0.22f + 0.9f * cap + 0.55f * knobs.gate;
            float out = softClip (g2 * lp + shift) - softClip (shift);
            if (knobs.glare > 0.0f)
                out += 0.9f * knobs.glare * glare (x);
            dc += block * (out - dc);
            return trim * (out - dc) * (1.0f - 0.35f * droop);
        }

        float processTorn (float x, float droop) noexcept
        {
            // conducts only over its threshold, sooner on one side; what it conducts charges the capacitor, which raises it
            const float choke = threshold + (0.02f + 0.16f * knobs.sag) * cap * (1.0f + droop);
            const float up = (x - choke) * g1, down = (-x - 1.9f * choke) * g1;
            const float y = (up > 0.0f ? softClip (up) : 0.0f) - (down > 0.0f ? 0.7f * softClip (down) : 0.0f);
            const float a = std::abs (y) * sw::jmin (1.0f, 3.0f * std::abs (x));
            cap += (a > cap ? chargeUp : chargeDown) * (a - cap);
            lp += 2.0f * smooth * (y - lp);
            float out = lp;
            if (knobs.glare > 0.0f)
                out += 0.9f * knobs.glare * glare (x);
            dc += block * (out - dc);
            return trim * (out - dc);
        }

        float processOctave (float x, float e, float droop) noexcept
        {
            // the two halves of the wave folded onto each other, never quite balanced
            const float folded = std::abs (x) + leak * x;
            dc += block * (folded - dc);
            lp += 2.0f * smooth * (folded - dc - lp);
            float out = softClip (g2 * softClip (g1 * lp * (1.0f - 0.5f * droop)) + 0.2f) - 0.197f;
            if (threshold > 0.0f)
            {
                const float o = sw::jlimit (0.0f, 1.0f, 2.0f * e / threshold - 1.0f);
                out *= o * o;
            }
            cap += block * (out - cap);
            return trim * (out - cap);
        }

        float processLogic (float x, float e, float droop, float howlHz) noexcept
        {
            // HOWL: the comparator's own output through a resistor and a capacitor back into its input - it runs by itself,
            // and the guitar pulls it along
            const float returned = 0.45f * knobs.howl * knobs.howl * (1.0f - (1.0f - knobs.howl) * sw::jmin (1.0f, 4.0f * e));
            rc += sw::jmin (0.5f, 1.2f * howlHz / fs) * ((high ? 1.0f : -1.0f) - rc);
            lp += follow * (x - lp);
            lp2 += follow * (lp - lp2);
            const float in = lp2 - returned * rc, level = sw::jmax (e, returned);
            // it flips at a share of the note's level, so the overtones do not make it chatter - much
            const float at = sw::jmax (threshold * 0.5f, 0.25f * sw::jmin (level, 0.5f)) * (1.0f + droop);
            if (high ? in < -at : in > at)
            {
                high = ! high;
                if (high)
                    divided = ! divided;
            }
            const float wanted = level > threshold ? 1.0f : 0.0f;
            open += (wanted > open ? gateOpen : gateShut) * (wanted - open);
            float y = (1.0f - 0.5f * sub) * (high ? 1.0f : -1.0f) + sub * (divided ? 1.0f : -1.0f);
            if (knobs.glare > 0.0f)
                y += 0.9f * knobs.glare * (high == divided ? 1.0f : -1.0f) + 1.4f * knobs.glare * glare (x);
            cap += 1.6f * smooth * (y * open * (1.0f - 0.4f * droop) - cap);
            dc += block * (cap - dc);
            return trim * (cap - dc);
        }

        int type = rust;
        Knobs knobs;
        float fs = 192000.0f;
        float g1 = 1.0f, g2 = 1.0f, trim = 1.0f, threshold = 0.0f, leak = 0.0f, sub = 0.0f, small = 1.0f;
        float smooth = 0.1f, follow = 0.1f, block = 0.001f, chargeUp = 0.01f, chargeDown = 0.0001f, bias = 0.001f, gateOpen = 0.1f, gateShut = 0.01f;
        float lp = 0.0f, lp2 = 0.0f, dc = 0.0f, cap = 0.0f, q = 0.0f, open = 0.0f, rc = 0.0f;
        bool high = false, divided = false;
    };

    /** HOWL: the output rings a resonance and comes back into the input, so the fuzz feeds itself. */
    class Howl
    {
    public:
        void prepare (double rate) noexcept { fs = (float) rate; reset(); }
        void reset() noexcept               { band = low = 0.0f; }

        /** How much comes back, for a circuit with this small-signal gain: the loop's gain goes from too little to sing, over
            just enough (a quarter of the way) to sixty times that, whatever the circuit and FUZZ. */
        static float amount (float howl, float smallGain) noexcept
        {
            return sw::jmin (0.6f, 0.35f * std::pow (170.0f, howl) * sw::jmin (1.0f, howl * 10.0f) / sw::jmax (1.0f, smallGain));
        }

        /** Where it sings: the guitar's own low and middle register, up with FUZZ, down with GATE. A loud note pushes it up
            and it sinks back as the note dies: a groan, never a whistle left hanging over the tail. */
        static float pitchHz (float fuzz, float gate, float sag, float level) noexcept
        {
            return 90.0f * std::exp2 (2.4f * fuzz - 1.2f * gate) * (1.0f + (0.15f + 0.35f * sag) * sw::jmin (1.0f, 2.5f * level));
        }

        /** The pitch, now and then (it is steady enough to follow every few samples). */
        void tune (float hz) noexcept { g = 2.0f * std::sin (swarm::kPi * sw::jmin (hz, fs * 0.1f) / fs); }

        float process (float out) noexcept
        {
            low += g * band;
            band += g * (kDamp * (out - band) - low);
            return band;
        }

    private:
        static constexpr float kDamp = 0.30f;
        float fs = 192000.0f, g = 0.03f, band = 0.0f, low = 0.0f;
    };
}
