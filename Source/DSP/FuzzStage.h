#pragma once

#include "DSPUtils.h"
#include <array>
#include <cstdint>
#include <cstring>
#include "NoiseGate.h"
#include "FuzzCircuits.h"
#include "CrushSteps.h"

/**
 * SMOKE: a fuzz with five circuits (CIRCUIT: JUMBO, described here, and the ones in FuzzCircuits.h),
 * oversampled to ~176-192 kHz (linear-phase FIR half-band filters).
 *
 *  VOICE : pre-clip EQ. DOWN = doom low-mids with the full bottom end, MID = classic
 *          jumbo fuzz, UP = tight low end and screaming upper mids
 *  FUZZ  : from dirty crunch to wall-of-fuzz sustain (three cascaded clipping stages
 *          with inter-stage low-passes, like the transistor/diode stages of a classic jumbo fuzz)
 *  TONE  : tilt around 800 Hz plus a fizz low-pass that opens with the tone
 *  SCOOP : mid cut depth (0 = flat mids, max = deep scoop); the centre follows VOICE
 *  GLARE : rectified octave-up mixed between the gain stages, gated so it only rips
 *          through on hard picking
 *  GATE  : starves the fuzz - bias shift plus an envelope gate that makes decays sputter
 *  BLEND : clean (latency-aligned) signal added under the fuzz for pick attack and low end
 *  SAG   : how much the circuit "breathes": supply sag compresses and darkens the attack, then
 *          the note blooms back as the supply recovers (longer recovery at higher settings)
 *
 *  HOWL  : the output fed back into the input through a resonance. The circuit starts to sing by itself: under a dying
 *          note at first, between the notes further up, over them at the top; playing pushes it aside. FUZZ and GATE
 *          move its pitch. (After the noise gate: that one cannot shut it up)
 *
 * Living-circuit behaviour (always on, scaled by SAG): the coupling capacitor between the
 * stages charges with the note, so its asymmetry changes as it rings out; the tone is brighter
 * on the pick and darker in the decay; and the parts drift slowly and independently per channel.
 *
 * Touch comes from the circuit itself, not from a volume follower: both clipping stages are
 * diode-feedback stages whose output keeps growing with the logarithm of the input, so a lighter
 * touch is rounder, less fizzy and a little quieter - a lot at low FUZZ (it cleans up), only a
 * little at full FUZZ (a jumbo fuzz at max sustain is compressed; there the touch is in the texture).
 * The input also loads the pickup like a real fuzz input does (damped resonance, earlier roll-off).
 *
 * Built-in noise gate (always on, like the gate every high-gain rig needs; NoiseGate with an
 * automatic threshold that follows the noise floor): a soft
 * downward expander on the fuzz input. Around 50 dB of fuzz gain would otherwise turn
 * interface hiss and pickup hum into a roar between notes. It opens instantly on a pick,
 * holds briefly and fades smoothly, so note decays are not chopped.
 *
 * Oversampling adapts to the host rate (4x / 2x / none, always ~176-192 kHz inside). When off,
 * the stage outputs a latency-matched clean path and skips all processing, so the reported
 * latency never changes and "off" is bit-transparent.
 */
class FuzzStage
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kControlBlock = 32;
    // (the input gate follows the noise floor - NoiseGate with the automatic threshold)

    struct Settings
    {
        float fuzz = 0.7f, tone = 0.5f, scoop = 0.4f, glare = 0.0f, gate = 0.0f, blend = 0.0f, sag = 0.4f;
        float crush = 0.0f;   // CRUSH: bit depth 16 -> 4 and sample rate 48 -> 4 kHz together (the aliasing is the point)
        int voice = 1;   // 0 = down, 1 = mid, 2 = up
        float howl = 0.0f;
        int circuit = fuzzcircuits::jumbo;
    };

    FuzzStage()
    {
        for (auto& f : preHp)     f.setType (swarm::SVF::Type::highPass);
        for (auto& f : preBoost)  f.setType (swarm::SVF::Type::bell);
        for (auto& f : scoopBell) f.setType (swarm::SVF::Type::bell);
        for (auto& f : thump)     f.setType (swarm::SVF::Type::bell);
        for (auto& f : fizzLp)    f.setType (swarm::SVF::Type::lowPass);
        for (auto& f : loadLp)    f.setType (swarm::SVF::Type::lowPass);
        for (auto& f : loadBell)  f.setType (swarm::SVF::Type::bell);
    }

    void prepare (double sr, int maxBlockSize)
    {
        sampleRate = sr;
        // Oversample to ~176-192 kHz: 4x at 44.1/48 kHz, 2x at 88.2/96 kHz, none at 176.4/192 kHz
        osFactorLog2 = sr < 60000.0 ? 2 : (sr < 120000.0 ? 1 : 0);
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            kMaxChannels, (size_t) osFactorLog2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        oversampler->initProcessing ((size_t) maxBlockSize);
        oversampler->reset();

        cleanDelay.setMaximumDelayInSamples (getLatencySamples() + 4);
        cleanDelay.prepare ({ sr, (juce::uint32) maxBlockSize, (juce::uint32) kMaxChannels });
        cleanDelay.setDelay ((float) getLatencySamples());
        cleanCopy.setSize (kMaxChannels, maxBlockSize, false, false, true);
        controls.assign ((size_t) (maxBlockSize / kControlBlock + 1), {});

        onMix.reset (sr, 0.02);
        onMix.setCurrentAndTargetValue (isOn ? 1.0f : 0.0f);

        const double osRate = sr * (double) (1 << osFactorLog2);
        osSampleRate = osRate;
        gateEnvRelease  = (float) (1.0 - std::exp (-1.0 / (0.03 * sr)));
        inputGate.prepare (sr, kControlBlock);
        inputGate.setAutoThreshold (true);
        sagAttack  = (float) (1.0 - std::exp (-1.0 / (0.002 * osRate)));
        slowAttack  = (float) (1.0 - std::exp (-1.0 / (0.04 * osRate)));
        slowRelease = (float) (1.0 - std::exp (-1.0 / (0.5 * osRate)));
        capCoeff   = (float) (1.0 - std::exp (-1.0 / (0.025 * osRate)));
        for (auto& d : driftGain) d.setTime (sr / kControlBlock, 0.8);
        envAttack  = (float) (1.0 - std::exp (-1.0 / (0.0007 * osRate)));
        envRelease = (float) (1.0 - std::exp (-1.0 / (0.04 * osRate)));
        lp1Coeff   = (float) std::exp (-swarm::kTwoPi * 5500.0 / osRate);
        lp2Coeff   = (float) std::exp (-swarm::kTwoPi * 8000.0 / osRate);
        octHpCoeff = (float) std::exp (-swarm::kTwoPi * 90.0 / osRate);
        tiltCoeff  = (float) std::exp (-swarm::kTwoPi * 800.0 / sr);

        // Control smoothing, advanced once per control block
        const double controlRate = sr / kControlBlock;
        for (auto* s : { &sFuzz, &sGate, &sGlare, &sTone, &sScoop, &sBlend, &sSag, &sCrush, &sHowl,
                         &sHpFreq, &sBoostFreq, &sBoostDb, &sScoopFreq, &sThumpDb, &sTrimDb })
            s->setTime (controlRate, 0.03);
        snapControls();

        for (auto& d : dc) d.prepare (sr);
        for (auto& d : preDc) d.prepare (osRate);
        for (auto& x : circuits) x.prepare (osRate);
        for (auto& h : howls) h.prepare (osRate);
        swap.prepare (sr);
        // Pickup loading: a DI sees the pickup through ~1 MOhm, a fuzz input only through a few
        // tens of kOhm - the pickup's resonant peak is damped and the top end rolls off earlier.
        for (auto& f : loadBell) f.setParams (sr, 3500.0f, 1.0f, -3.5f);
        for (auto& f : loadLp)   f.setParams (sr, 6500.0f, 0.6f);
        reset();
    }

    void reset()
    {
        if (oversampler != nullptr) oversampler->reset();
        cleanDelay.reset();
        for (auto& d : dc) d.reset();
        crushCount = {};
        crushHeld = {};
        for (auto& c : crushSteps) c.prepare (sampleRate);
        for (auto& d : preDc) d.reset();
        for (auto* bank : { &preHp, &preBoost, &scoopBell, &thump, &fizzLp, &loadLp, &loadBell })
            for (auto& f : *bank) f.reset();
        env = lp1 = lp2 = octHpState = octHpIn = tiltLp = { 0.0f, 0.0f };
        gateEnv = 0.0f;
        inputGate.reset();
        resetCircuit();
        circuit = target.circuit;
        swap.reset (1.0f);
        for (auto& d : driftGain) d.reset (1.0f);
    }

    /** The clipping's own memory (a new CIRCUIT starts from rest). */
    void resetCircuit() noexcept
    {
        sagEnv = slowEnv = capState = fedBack = { 0.0f, 0.0f };
        for (auto& x : circuits) x.reset();
        for (auto& h : howls) h.reset();
    }

    int getLatencySamples() const { return oversampler != nullptr ? (int) std::round (oversampler->getLatencyInSamples()) : 0; }

    void setParams (bool on, const Settings& s) noexcept
    {
        isOn = on;
        target = s;
        onMix.setTargetValue (on ? 1.0f : 0.0f);
    }

    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = juce::jmin (numChannels, kMaxChannels);
        juce::dsp::AudioBlock<float> sub (audio, (size_t) numChannels, (size_t) numSamples);

        for (int c = 0; c < numChannels; ++c)
        {
            float* dst = cleanCopy.getWritePointer (c);
            for (int i = 0; i < numSamples; ++i)
            {
                cleanDelay.pushSample (c, audio[c][i]);
                dst[i] = cleanDelay.popSample (c);
            }
        }

        const bool active = isOn || onMix.isSmoothing() || onMix.getCurrentValue() > 0.0f;
        if (! active)
        {
            // Off: just the latency-aligned clean signal (no oversampling, no CPU).
            for (int c = 0; c < numChannels; ++c)
                juce::FloatVectorOperations::copy (audio[c], cleanCopy.getReadPointer (c), numSamples);
            wasIdle = true;
            return;
        }
        if (wasIdle)
        {
            // Waking up: start the oversampler from silence (the on/off crossfade hides the start).
            oversampler->reset();
            wasIdle = false;
            if (circuit != target.circuit)
            {
                circuit = target.circuit;
                resetCircuit();
            }
            swap.reset (1.0f);
        }

        // ---- noise gate + pre-clip EQ (base rate), per control block so VOICE changes glide
        for (int start = 0; start < numSamples; start += kControlBlock)
        {
            const int n = juce::jmin (kControlBlock, numSamples - start);
            advanceControls();
            // the later stages run over the whole block again: they follow the same steps, not the block's last value
            controls[(size_t) (start / kControlBlock)] = { sFuzz.get(), sGate.get(), sGlare.get(), sTone.get(), sScoop.get(), sBlend.get(),
                                                           sSag.get(), sCrush.get(), sScoopFreq.get(), sThumpDb.get(), sTrimDb.get(), sHowl.get() };

            // the pick envelope (tone dynamics below) and the input gate, keyed from the fuzz's input
            for (int i = start; i < start + n; ++i)
            {
                float a = 0.0f;
                for (int c = 0; c < numChannels; ++c)
                    a = juce::jmax (a, std::abs (audio[c][i]));
                gateEnv = a > gateEnv ? a : gateEnv + gateEnvRelease * (a - gateEnv);
            }
            {
                float* sub[2] { audio[0] + start, audio[numChannels > 1 ? 1 : 0] + start };
                if (const float* curve = inputGate.compute (sub, numChannels, n, 1.0f))
                    for (int c = 0; c < numChannels; ++c)
                        juce::FloatVectorOperations::multiply (audio[c] + start, curve, n);
            }

            for (int c = 0; c < numChannels; ++c)
            {
                preHp[(size_t) c].setParams (sampleRate, sHpFreq.get(), 0.7071f);
                preBoost[(size_t) c].setParams (sampleRate, sBoostFreq.get(), 0.75f, sBoostDb.get());
                float* d = audio[c] + start;
                for (int i = 0; i < n; ++i)
                    d[i] = preBoost[(size_t) c].process (preHp[(size_t) c].process (
                               loadLp[(size_t) c].process (loadBell[(size_t) c].process (d[i]))));
            }
        }

        // ---- a new CIRCUIT: the old one fades out (6 ms), the new one starts from rest and fades in
        if (circuit != target.circuit && swap.get() <= 0.0f)
        {
            circuit = target.circuit;
            resetCircuit();
        }
        swap.setTarget (circuit == target.circuit ? 1.0f : 0.0f, 0.006f);

        // ---- clipping stages (4x oversampled)
        auto up = oversampler->processSamplesUp (sub);
        {
            // slow thermal drift of the parts, independent per channel
            driftCounter += numSamples;
            if (driftCounter >= (int) (0.6 * sampleRate))
            {
                driftCounter = 0;
                for (int c = 0; c < kMaxChannels; ++c)
                {
                    driftGainTarget[(size_t) c] = 1.0f + 0.05f * rng.nextBipolar();
                }
            }

            for (int c = 0; c < numChannels; ++c)
            {
                float* data = up.getChannelPointer ((size_t) c);
                const float dGain = driftGain[(size_t) c].advance (driftGainTarget[(size_t) c], numSamples / kControlBlock + 1);
                auto& se = sagEnv[(size_t) c];
                auto& slow = slowEnv[(size_t) c];
                auto& cap = capState[(size_t) c];
                auto& e = env[(size_t) c];
                auto& l1 = lp1[(size_t) c];
                auto& l2 = lp2[(size_t) c];
                auto& ohs = octHpState[(size_t) c];
                auto& ohi = octHpIn[(size_t) c];

                const int upSamples = (int) up.getNumSamples(), upStep = kControlBlock << osFactorLog2;
                for (int from = 0; from < upSamples; from += upStep)
                {
                const auto& k = controls[(size_t) (from / upStep)];
                const float f = k.fuzz, g = k.gate;
                auto& howler = howls[(size_t) c];
                auto& fed = fedBack[(size_t) c];
                auto& other = circuits[(size_t) c];
                float howlHz = 0.0f;
                if (circuit != fuzzcircuits::jumbo)
                    other.set (circuit, { f, g, k.glare, k.sag, k.howl });
                const float gain1 = juce::Decibels::decibelsToGain (4.0f + 30.0f * f);
                const float gain2 = juce::Decibels::decibelsToGain (6.0f + 22.0f * f);
                const float drive3 = 1.0f + 1.5f * f;                  // output stage: squares the peaks more at high FUZZ
                const float norm3 = 1.0f / std::tanh (drive3 * kStage3In * kStage3Nominal);
                const float bias = 0.45f * g;
                const float threshold = 0.06f * g * g;
                const float glareAmt = 2.2f * k.glare;
                const float sag = k.sag;
                // supply recovery: longer at high SAG -> slower bloom
                const float sagRelease = (float) (1.0 - std::exp (-1.0 / ((0.04 + 0.16 * sag) * osSampleRate)));
                const float capDepth = 0.35f + 0.65f * sag;   // coupling-cap memory, always a little
                const float smallGain = circuit == fuzzcircuits::jumbo ? gain1 * gain2 * drive3 * kStage3In * norm3 : other.smallGain();
                const float howl = k.howl > 1.0e-4f ? fuzzcircuits::Howl::amount (k.howl, smallGain) : 0.0f;

                for (int i = from; i < juce::jmin (from + upStep, upSamples); ++i)
                {
                    float x = data[i];
                    if (howl > 0.0f)
                    {
                        if (((i - from) & 15) == 0)
                        {
                            howlHz = fuzzcircuits::Howl::pitchHz (f, g, k.sag, slowEnv[(size_t) c]);
                            howler.tune (howlHz);
                        }
                        fed = howl * fed + 2.0e-6f * howlNoise[(size_t) c].nextBipolar();   // (the hiss that starts it, the same on both sides: a mono guitar howls in mono)
                        if (circuit == fuzzcircuits::jumbo)
                            x += fed;
                    }

                    const float a = std::abs (x);
                    e += (a > e ? envAttack : envRelease) * (a - e);

                    // Supply sag: the pick's current spike (fast vs. slow envelope) pulls the supply
                    // down; it recovers while the note sustains -> the note blooms back.
                    slow += (a > slow ? slowAttack : slowRelease) * (a - slow);
                    const float spike = juce::jlimit (0.0f, 1.0f, (e - slow) / (e + 1.0e-4f) * 1.6f);
                    se += (spike > se ? sagAttack : sagRelease) * (spike - se);
                    const float droop = sag * se;

                    if (circuit != fuzzcircuits::jumbo)
                    {
                        const float y = other.process (x, e, droop, howl > 0.0f ? fed : 0.0f, howlHz);
                        if (howl > 0.0f)
                            fed = howler.process (y);
                        data[i] = y;
                        continue;
                    }

                    // Stage 1: gain stage with a diode pair in its feedback (+ starve bias). Once the
                    // diodes conduct the output keeps growing with the logarithm of the input instead
                    // of hitting a wall, so a harder pick is still louder and edgier. Asymmetric, and
                    // the transistor's own collector swing limits the peaks.
                    const float v1 = x * gain1 * dGain * (1.0f - 0.55f * droop) + bias + 0.15f * droop;
                    float y = rail (v1 >= 0.0f ? diodeLaw (v1, kDiode1) : 1.2f * diodeLaw (0.75f * v1, kDiode1), 2.6f, 2.1f);
                    l1 = y + lp1Coeff * (l1 - y);
                    y = l1;

                    // Coupling capacitor: charges with the note's DC, so the next stage's
                    // asymmetry (and its "blat") changes as the note rings out
                    cap += capCoeff * (y - cap);
                    y -= capDepth * cap;

                    // GLARE: full-wave rectified octave, DC-free, only on hard notes
                    if (glareAmt > 0.0f)
                    {
                        const float r = std::abs (std::tanh (x * 6.0f));
                        ohs = octHpCoeff * (ohs + r - ohi);
                        ohi = r;
                        const float open = juce::jlimit (0.0f, 1.0f, (e - 0.04f) * 12.0f);
                        y += glareAmt * open * ohs;
                    }

                    // Stage 2: the second diode-feedback stage (same law, symmetric)
                    const float v2 = rail (diodeLaw (y * gain2 * (1.0f - 0.3f * droop), kDiode2), 2.6f, 2.6f);
                    l2 = v2 + lp2Coeff * (l2 - v2);

                    // Stage 3: squaring; the sagging supply also pulls the output down a little
                    float out = norm3 * std::tanh (drive3 * kStage3In * l2) * (1.0f - 0.4f * droop);

                    if (howl > 0.0f)
                        fed = howler.process (out);

                    // Starve gate: sputters as the note decays
                    if (threshold > 0.0f)
                    {
                        const float open = juce::jlimit (0.0f, 1.0f, (e - 0.5f * threshold) / (0.5f * threshold));
                        out *= open * open;
                    }

                    data[i] = preDc[(size_t) c].process (out);
                }
                }
            }
        }
        oversampler->processSamplesDown (sub);

        // ---- tone stack, scoop, output (base rate)
        for (int start = 0; start < numSamples; start += kControlBlock)
        {
            const int n = juce::jmin (kControlBlock, numSamples - start);
            const auto& k = controls[(size_t) (start / kControlBlock)];
            const float t = 2.0f * k.tone - 1.0f;                        // -1 dark .. +1 bright
            const float lowG  = juce::Decibels::decibelsToGain (-5.0f * t);
            const float highG = juce::Decibels::decibelsToGain (9.0f * t - 2.0f);
            // brighter on the pick, darker in the decay (more so with SAG)
            const float pick = juce::jlimit (0.0f, 1.0f, gateEnv * 5.0f);
            const float dyn = 0.35f + 0.5f * k.sag;
            const float fizzHz = 3200.0f * std::pow (3.5f, k.tone) * (1.0f - dyn * 0.45f + dyn * 0.55f * pick);
            const float scoopDb = -20.0f * k.scoop;
            const float blend = k.blend;
            // Voice trim, plus make-up at low FUZZ where the clippers do not compress yet
            const float lowFuzz = 1.0f - k.fuzz;
            const float level = 0.42f * juce::Decibels::decibelsToGain (k.trimDb + 10.0f * lowFuzz * lowFuzz);
            // CRUSH: fewer bits and a sample-and-hold on the fuzz (the clean signal underneath stays clean)
            const float crush = k.crush;
            const int holdN = 1 + (int) std::round (11.0f * crush * crush);
            const float quantum = crush > 0.001f ? std::exp2 (1.0f - (16.0f - 12.0f * crush)) : 0.0f;

            for (int c = 0; c < numChannels; ++c)
            {
                scoopBell[(size_t) c].setParams (sampleRate, k.scoopFreq, 0.7f, scoopDb);
                thump[(size_t) c].setParams (sampleRate, 110.0f, 0.8f, k.thumpDb);
                fizzLp[(size_t) c].setParams (sampleRate, fizzHz, 0.7071f);
            }

            for (int i = start; i < start + n; ++i)
            {
                const float mixNow = onMix.getNextValue(), swapNow = swap.next();
                for (int c = 0; c < numChannels; ++c)
                {
                    const float clean = cleanCopy.getSample (c, i);
                    float x = dc[(size_t) c].process (audio[c][i]);

                    // Tilt: complementary one-pole split around 800 Hz
                    auto& tl = tiltLp[(size_t) c];
                    tl = x + tiltCoeff * (tl - x);
                    x = lowG * tl + highG * (x - tl);

                    x = scoopBell[(size_t) c].process (x);
                    x = thump[(size_t) c].process (x);
                    x = fizzLp[(size_t) c].process (x);

                    if (quantum > 0.0f)
                    {
                        crushSteps[(size_t) c].follow (x);
                        if (++crushCount[(size_t) c] >= holdN)
                        {
                            crushCount[(size_t) c] = 0;
                            crushHeld[(size_t) c] = crushSteps[(size_t) c].quantise (x, quantum);
                        }
                        x = crushHeld[(size_t) c];
                    }

                    const float fx = level * swapNow * x + blend * clean;
                    audio[c][i] = clean + mixNow * (fx - clean);
                }
            }
        }
    }

    //==============================================================================
    /** The voicing as the editor draws it (dB at hz): VOICE's pre-clip EQ, then TONE's tilt, SCOOP's bell and the fizz
        low-pass - the DSP's filters as analog prototypes, the pick dynamics left out. tone / scoop 0..1. */
    static float voicingDb (int voice, float tone, float scoop, float hz)
    {
        const auto v = voiceShape (voice);
        auto hp2 = [] (float f, float fc, float q) { const float w = f / fc; return w * w / std::sqrt ((1.0f - w * w) * (1.0f - w * w) + (w / q) * (w / q)); };
        auto lp2 = [] (float f, float fc, float q) { const float w = f / fc; return 1.0f / std::sqrt ((1.0f - w * w) * (1.0f - w * w) + (w / q) * (w / q)); };
        auto bell = [] (float f, float fc, float q, float db)
        {
            const float a = std::pow (10.0f, db / 40.0f), w = f / fc, d = (1.0f - w * w) * (1.0f - w * w);
            return std::sqrt ((d + (w * a / q) * (w * a / q)) / (d + (w / (a * q)) * (w / (a * q))));
        };
        const float t = 2.0f * tone - 1.0f;
        const float lowG = juce::Decibels::decibelsToGain (-5.0f * t), highG = juce::Decibels::decibelsToGain (9.0f * t - 2.0f);
        const float wt = hz / 800.0f;
        const float tilt = std::sqrt (lowG * lowG + highG * highG * wt * wt) / std::sqrt (1.0f + wt * wt);
        const float fizzHz = 3200.0f * std::pow (3.5f, tone);
        const float mag = hp2 (hz, v.hpHz, 0.7071f) * bell (hz, v.boostHz, 0.75f, v.boostDb) * tilt
                        * bell (hz, v.scoopHz, 0.7f, -20.0f * scoop) * bell (hz, 110.0f, 0.8f, v.thumpDb) * lp2 (hz, fizzHz, 0.7071f);
        return 20.0f * std::log10 (juce::jmax (1.0e-6f, mag));
    }

    /** The clipping as the editor draws it: input -1..1 (full scale) to output -1..1, harder with FUZZ (0..1). */
    static float transferCurve (float x, float fuzz, int circuit = fuzzcircuits::jumbo)
    {
        const float drive = 2.0f + 14.0f * fuzz * fuzz, a = std::abs (x);
        switch (circuit)
        {
            case fuzzcircuits::rust:   return x > 0.0f ? 0.72f * fuzzcircuits::softClip (0.7f * drive * x) : -fuzzcircuits::softClip (0.35f * drive * a);
            case fuzzcircuits::torn:   return x > 0.0f ? fuzzcircuits::softClip (3.0f * drive * juce::jmax (0.0f, x - 0.12f))
                                                       : -0.7f * fuzzcircuits::softClip (3.0f * drive * juce::jmax (0.0f, a - 0.23f));
            case fuzzcircuits::octave: return 1.7f * fuzzcircuits::softClip (0.6f * drive * a) - 0.85f;
            case fuzzcircuits::logic:  return x > 0.1f ? 1.0f : -1.0f;
            default: break;
        }
        const float g = 1.0f + 30.0f * fuzz * fuzz;
        return diodeLaw (x * g, kDiode1) / diodeLaw (g, kDiode1);
    }

private:
    // Diode-feedback stage: v -> asinh (k v) / k. Linear for small signals; once the diodes conduct,
    // the output grows with the logarithm of the input (the diode's exponential I-V curve), so
    // every 20 dB more input still gives a few dB more output and more harmonics.
    static float diodeLaw (float v, float k) noexcept
    {
        const float a = std::abs (k * v);
        if (a < 0.02f)
            return v;   // asinh (a) = a - a^3 / 6 + ...: linear here (fastLn's ~3e-4 error floor would turn a -160 dBFS floor into -80 dBFS of grit)
        const float y = fastLn (a + std::sqrt (a * a + 1.0f)) / k;   // asinh
        return v < 0.0f ? -y : y;
    }
    /** ln(x) for x >= 1: exponent from the float bits + a cubic on the mantissa (error < 3e-4). */
    static float fastLn (float x) noexcept
    {
        std::uint32_t bits;
        std::memcpy (&bits, &x, sizeof (bits));
        const float e = (float) ((int) ((bits >> 23) & 0xff) - 127);
        bits = (bits & 0x007fffffu) | 0x3f800000u;   // mantissa in [1, 2)
        float m;
        std::memcpy (&m, &bits, sizeof (m));
        const float log2m = (((-0.07915816f * m + 0.62887362f) * m - 2.08121416f) * m + 4.02854794f) * m - 2.49684606f;
        return 0.69314718f * (e + log2m);
    }
    // Collector swing: the transistor saturates / cuts off softly at its own (asymmetric) limits.
    static float rail (float v, float pos, float neg) noexcept
    {
        const float lim = v >= 0.0f ? pos : neg;
        const float x = juce::jlimit (-3.0f, 3.0f, v / lim);
        return lim * x * (27.0f + x * x) / (27.0f + 9.0f * x * x);   // tanh, Pade
    }
    /** The smoothed knobs of one control block. */
    struct Controls { float fuzz = 0, gate = 0, glare = 0, tone = 0, scoop = 0, blend = 0, sag = 0, crush = 0, scoopFreq = 0, thumpDb = 0, trimDb = 0, howl = 0; };
    std::vector<Controls> controls;

    static constexpr float kDiode1 = 3.0f, kDiode2 = 2.5f;
    static constexpr float kStage3In = 0.35f;       // how hard the stage-2 swing drives the output stage
    static constexpr float kStage3Nominal = 1.6f;  // typical stage-2 peak (sets the output normalisation)

    struct VoiceShape { float hpHz, boostHz, boostDb, scoopHz, thumpDb, trimDb; };

    static VoiceShape voiceShape (int voice) noexcept
    {
        switch (voice)
        {
            case 0:  return { 30.0f,  200.0f, 7.0f, 900.0f, 5.0f, -3.5f };   // DOWN: doom, low-mid growl
            case 2:  return { 150.0f, 1500.0f, 9.0f, 450.0f, 0.0f, 2.5f };  // UP: tight, screaming upper mids
            default: return { 60.0f,  650.0f, 3.0f, 700.0f, 3.0f, -1.5f };   // MID: jumbo fuzz
        }
    }

    void setControlTargets (bool snap) noexcept
    {
        const auto v = voiceShape (target.voice);
        auto set = [snap] (swarm::OnePole& s, float value) { if (snap) s.reset (value); else s.process (value); };
        set (sFuzz, target.fuzz);   set (sGate, target.gate);     set (sGlare, target.glare);
        set (sTone, target.tone);   set (sScoop, target.scoop);   set (sBlend, target.blend);
        set (sSag, target.sag);     set (sCrush, target.crush);     set (sHowl, target.howl);
        set (sHpFreq, v.hpHz);      set (sBoostFreq, v.boostHz);  set (sBoostDb, v.boostDb);
        set (sScoopFreq, v.scoopHz); set (sThumpDb, v.thumpDb); set (sTrimDb, v.trimDb);
    }

    void snapControls() noexcept    { setControlTargets (true); }
    void advanceControls() noexcept { setControlTargets (false); }

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
    int osFactorLog2 = 2;
    bool wasIdle = true;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> cleanDelay { 1 };
    juce::AudioBuffer<float> cleanCopy;
    juce::SmoothedValue<float> onMix;

    swarm::OnePole sFuzz, sGate, sGlare, sTone, sScoop, sBlend, sSag, sCrush, sHowl, sHpFreq, sBoostFreq, sBoostDb, sScoopFreq, sThumpDb, sTrimDb;

    std::array<swarm::DCBlocker, kMaxChannels> dc, preDc;
    std::array<swarm::SVF, kMaxChannels> preHp, preBoost, scoopBell, thump, fizzLp, loadLp, loadBell;
    std::array<float, kMaxChannels> env {}, lp1 {}, lp2 {}, octHpState {}, octHpIn {}, tiltLp {};

    double sampleRate = 44100.0, osSampleRate = 176400.0;
    bool isOn = false;
    Settings target;
    std::array<float, kMaxChannels> sagEnv {}, slowEnv {}, capState {}, driftGainTarget { 1.0f, 1.0f };
    std::array<swarm::OnePole, kMaxChannels> driftGain;
    swarm::FastRandom rng { 0xF022F022u };
    std::array<swarm::FastRandom, kMaxChannels> howlNoise { swarm::FastRandom { 0x40714071u }, swarm::FastRandom { 0x40714071u } };
    std::array<fuzzcircuits::Circuit, kMaxChannels> circuits;
    std::array<fuzzcircuits::Howl, kMaxChannels> howls;
    std::array<float, kMaxChannels> fedBack {};
    swarm::Ramp swap;                     // 1, down to 0 and back while CIRCUIT changes
    int circuit = fuzzcircuits::jumbo;    // the one that sounds
    int driftCounter = 0;
    float sagAttack = 0.001f, capCoeff = 0.0001f, slowAttack = 0.0001f, slowRelease = 0.00001f;
    float gateEnv = 0.0f, gateEnvRelease = 0.001f;
    NoiseGate inputGate;
    std::array<int, kMaxChannels> crushCount {};
    std::array<float, kMaxChannels> crushHeld {};
    std::array<CrushSteps, kMaxChannels> crushSteps;
    float envAttack = 0.1f, envRelease = 0.001f, lp1Coeff = 0.9f, lp2Coeff = 0.9f, octHpCoeff = 0.99f, tiltCoeff = 0.9f;
};
