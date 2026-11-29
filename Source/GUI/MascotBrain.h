#pragma once

#include <JuceHeader.h>

/**
 * What the mascot bee does, frame by frame (pure: no drawing, no clock of its own - the editor's timer drives it).
 *  - playing: it sits, grinning;
 *  - a silence of a few seconds: it dozes off (the yawn sheet backwards) and sleeps;
 *  - a pluck while it sleeps: it wakes - opens an eye, yawns, stretches, sits up;
 *  - the output limiter working: it jumps up snarling, lightning round it, and settles once it lets go;
 *  - now and then while you play: it flies off across the window and comes back to its seat.
 * Frames come from three six-frame sheets (Source/Assets/Art/mascot_{fly,yawn,startle}_N.png).
 */
class MascotBrain
{
public:
    enum Sheet { flySheet = 0, yawnSheet, startleSheet };
    struct Look
    {
        int sheet = yawnSheet, frame = 5;
        juce::Point<float> offset;     // from its seat, in panel units (a fly-by goes off the window and back)
    };

    explicit MascotBrain (int seed = 0) : rng (seed) { nextFlyIn = pickFlyGap(); }

    /** dt seconds; the input's peak, the limiter's reduction (dB); fly-bys allowed; the panel's width. */
    void update (float dt, float inputPeak, float limiterDb, bool flyAllowed, float panelWidth)
    {
        width = panelWidth;
        if (! std::isfinite (inputPeak)) inputPeak = 0.0f;
        quietFor = inputPeak < 0.003f ? quietFor + dt : 0.0f;
        const bool pluck = inputPeak > 0.04f;
        const bool limiting = std::isfinite (limiterDb) && limiterDb > 0.5f;
        t += dt;

        switch (state)
        {
            case State::sit:
                if (limiting) enter (State::startle);
                else if (quietFor > 5.0f) enter (State::doze);
                else if (flyAllowed && (nextFlyIn -= dt) <= 0.0f) enter (State::fly);
                break;
            case State::doze:
                if (pluck) enter (State::wake);
                else if (t > 0.9f) enter (State::sleep);
                break;
            case State::sleep:
                if (limiting) enter (State::startle);
                else if (pluck) enter (State::wake);
                break;
            case State::wake:
                if (t > 1.25f) enter (State::sit);
                break;
            case State::startle:
                if (limiting) calmFor = 0.0f; else calmFor += dt;
                if (t > 0.6f && calmFor > 0.6f) enter (State::sit);
                break;
            case State::fly:
                if (t > flyDuration) enter (State::sit);
                break;
        }
    }

    /** Tests: a fly-by now. */
    void startFlyBy() { enter (State::fly); }

    Look look() const
    {
        Look l;
        switch (state)
        {
            case State::sit:     l = { yawnSheet, 5, {} }; break;
            case State::sleep:   l = { yawnSheet, std::fmod (t, 5.0f) < 0.25f ? 1 : 0, {} }; break;   // a peek now and then
            case State::doze:    l = { yawnSheet, juce::jlimit (0, 2, 2 - (int) (t / 0.3f)), {} }; break;
            case State::wake:    l = { yawnSheet, juce::jlimit (1, 5, 1 + (int) (t / 0.25f)), {} }; break;
            case State::startle:
            {
                // up with a start (1, 2), then snarling with lightning and buzzing wings (3, 4) while it lasts
                const int f = t < 0.15f ? 1 : t < 0.3f ? 2 : 3 + ((int) ((t - 0.3f) / 0.12f) % 2);
                l = { startleSheet, f, { 0.0f, f == 3 ? -6.0f : 0.0f } };
                break;
            }
            case State::fly:
                l = { flySheet, (int) (t * 12.0f) % 6, flyOffset() };
                break;
        }
        return l;
    }

private:
    enum class State { sit, doze, sleep, wake, startle, fly };

    void enter (State s)
    {
        state = s;
        t = 0.0f;
        calmFor = 0.0f;
        if (s == State::fly)
            nextFlyIn = pickFlyGap();
    }

    float pickFlyGap() { return 90.0f + 150.0f * rng.nextFloat(); }

    /** Up off the seat, out to the right past the window's edge, back in from the left, down onto the seat. */
    juce::Point<float> flyOffset() const
    {
        const float out = width + 120.0f, bob = 6.0f * std::sin (t * 9.0f);
        if (t < 0.3f)  return { 0.0f, -40.0f * t / 0.3f };
        if (t < 1.9f)  return { out * smooth ((t - 0.3f) / 1.6f), -40.0f + bob };
        if (t < 2.0f)  return { -out, -40.0f };
        if (t < 3.7f)  return { -out * (1.0f - smooth ((t - 2.0f) / 1.7f)), -40.0f + bob };
        return { 0.0f, -40.0f * (1.0f - juce::jmin (1.0f, (t - 3.7f) / 0.3f)) };
    }
    static float smooth (float u) { u = juce::jlimit (0.0f, 1.0f, u); return u * u * (3.0f - 2.0f * u); }

    static constexpr float flyDuration = 4.0f;
    juce::Random rng;
    State state = State::sit;
    float t = 0.0f, quietFor = 0.0f, calmFor = 0.0f, nextFlyIn = 120.0f, width = 1100.0f;
};
