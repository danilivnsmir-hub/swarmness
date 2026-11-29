#pragma once

#include "DSPUtils.h"
#include <array>
#include <cmath>
#include <vector>

/**
 * LOOP - a one-button looper at the end of the chain (before VOLUME): it records what the chain plays and plays
 * it back under whatever comes next, so switching blocks, scenes or the whole plug-in off does not touch it.
 *
 *   tap         empty -> REC; REC -> PLAY (the loop closes); PLAY -> OVERDUB; OVERDUB -> PLAY; STOPPED -> PLAY
 *   double tap  STOP (the loop is kept: the next tap plays it from the start). From PLAY its first tap starts an
 *               overdub for a moment - what that took in is put back, so nothing played meanwhile stays in the loop
 *   hold 1 s    CLEAR (empty: the next tap records a new loop)
 *
 * The loop closes on a whole number of steps of `snap` (samples) when one is given (HIVE's repeats running): a
 * tap a little early records on to the step, a little late starts already into the second lap - the pattern
 * keeps its time. At the longest loop it closes by itself. Every lap crosses into its start over 5 ms from what
 * followed its end, so the seam does not click; start, stop and clear fade over 10 ms.
 */
class OutputLooper
{
public:
    enum class State { empty, recording, playing, overdubbing, stopped };
    static constexpr double kMaxSeconds = 40.0;

    void prepare (double sr)
    {
        sampleRate = sr;
        // (at most 4 M samples a side: 40 s up to 96 kHz, 20 s at 192 kHz)
        capacity = sw::jmin ((int) std::ceil (sr * kMaxSeconds), 4000000) + (int) std::ceil (sr * 0.05);
        for (auto& b : buf)
            b.assign ((size_t) capacity, 0.0f);
        fadeStep = 1.0f / (float) (0.01 * sr);
        crossfadeLen = (int) (0.005 * sr);
        doubleTapSamples = (long long) (0.4 * sr);
        for (auto& b : undo)
            b.assign ((size_t) doubleTapSamples + 1, 0.0f);
        holdSamples = (long long) (1.0 * sr);
        clear();
    }

    /** Everything, the button too (prepare). */
    void clear() noexcept
    {
        clearLoop();
        pressedAt = -1;
        lastTapAt = -1000000;
        held = false;
    }

    State getState() const noexcept   { return state; }
    /** Where the loop is, 0..1 (0 while recording or empty). */
    float getPosition() const noexcept { return length > 0 && state != State::recording ? (float) playPos / (float) length : 0.0f; }
    /** Seconds recorded so far / the loop's length. */
    double getSeconds() const noexcept { return (double) (state == State::recording ? recorded : length) / sampleRate; }
    /** Nothing to play or record: the chain's output passes untouched. */
    bool isSilent() const noexcept     { return state == State::empty || (state == State::stopped && gain <= 0.0f); }

    /** The button (a pedal, a footswitch): true while pressed. `snapSamples` > 0: close on a whole number of those. */
    void setPressed (bool down, double snapSamples) noexcept
    {
        if (down == held)
            return;
        held = down;
        if (down)
        {
            // (a hold clears - but not the press that started a recording: a pedal left down must not wipe it)
            pressedAt = state == State::empty ? -1 : now;
            const bool doubleTap = now - lastTapAt < doubleTapSamples;
            lastTapAt = now;
            if (doubleTap && (state == State::playing || state == State::overdubbing))
            {
                if (state == State::overdubbing)
                    takeBackOverdub();
                state = State::stopped;
            }
            else
                tap (snapSamples);
        }
        else
        {
            pressedAt = -1;
        }
    }

    /** Adds the loop to `audio` (and records it, while recording / overdubbing). */
    void process (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = sw::jmin (numChannels, 2);
        for (int i = 0; i < numSamples; ++i, ++now)
        {
            // hold 1 s: clear
            if (held && pressedAt >= 0 && now - pressedAt >= holdSamples && state != State::empty)
            {
                state = State::empty;
                clearing = true;
                pressedAt = -1;
            }
            if (state == State::recording)
            {
                for (int ch = 0; ch < 2; ++ch)
                    buf[(size_t) ch][(size_t) recorded] = audio[ch < numChannels ? ch : 0][i];
                ++recorded;
                if (closeAt >= 0 && recorded >= closeAt)
                    startPlaying (closeAt);
                else if (recorded >= capacity - crossfadeLen - 1)
                    startPlaying (recorded - crossfadeLen - 1);   // the longest loop: it closes by itself
                continue;
            }
            // the tail after the loop's end (for the seam), recorded just after it closed
            if (tailToRecord > 0)
            {
                for (int ch = 0; ch < 2; ++ch)
                    buf[(size_t) ch][(size_t) (length + crossfadeLen - tailToRecord)] = audio[ch < numChannels ? ch : 0][i];
                --tailToRecord;
            }
            const bool sounding = state == State::playing || state == State::overdubbing;
            gain = sounding && ! clearing ? sw::jmin (1.0f, gain + fadeStep) : sw::jmax (0.0f, gain - fadeStep);
            if (length <= 0 || (gain <= 0.0f && ! sounding))
            {
                if (clearing && gain <= 0.0f) { clearLoop(); clearing = false; }
                continue;
            }
            const bool keepForUndo = state == State::overdubbing && undoCount < (int) undo[0].size();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float v = read (ch);
                if (state == State::overdubbing && ! clearing)
                {
                    if (keepForUndo)
                        undo[(size_t) ch][(size_t) undoCount] = buf[(size_t) ch][(size_t) playPos];
                    buf[(size_t) ch][(size_t) playPos] += audio[ch][i];   // (what is played now, added under the loop)
                }
                audio[ch][i] += gain * v;
            }
            if (keepForUndo)
                ++undoCount;
            if (++playPos >= length)
            {
                playPos = 0;
                firstLap = false;
            }
            if (state == State::stopped && gain <= 0.0f)
                playPos = 0;   // the next tap plays it from the start
        }
    }

private:
    /** The loop only: the button keeps its state - the hold that cleared it is still down, and must not count as a new
        press (it would start a recording) when the button is passed on again. */
    void clearLoop() noexcept
    {
        state = State::empty;
        length = playPos = tailToRecord = 0;
        recorded = 0;
        closeAt = -1;
        gain = 0.0f;
        firstLap = true;
    }

    void tap (double snapSamples) noexcept
    {
        switch (state)
        {
            case State::empty:
                recorded = 0;
                closeAt = -1;
                clearing = false;
                state = State::recording;
                break;
            case State::recording:
            {
                // close: on a whole number of steps when there is a step to keep to
                long long len = recorded;
                if (snapSamples > 1.0)
                    len = sw::jmax ((long long) std::llround (snapSamples), (long long) std::llround (std::round ((double) recorded / snapSamples) * snapSamples));
                len = sw::jmin (len, (long long) capacity - crossfadeLen - 1);
                if (len > recorded) closeAt = len;           // a little early: record on to the step
                else                startPlaying (len);      // late (or exact): already into the second lap
                break;
            }
            case State::playing:
                state = State::overdubbing;
                undoFrom = playPos;   // (kept for a double tap's worth, to take back if this tap is the first of one)
                undoCount = 0;
                break;
            case State::overdubbing: state = State::playing;     break;
            case State::stopped:
                playPos = 0;
                firstLap = true;
                state = State::playing;
                break;
        }
    }

    void startPlaying (long long len) noexcept
    {
        length = (int) sw::jmax (1LL, len);
        // what was recorded past the end is the start of the second lap; the seam wants crossfadeLen of it, recorded
        // from here on if there is not that much yet
        const long long over = recorded - length;
        playPos = (int) (over % length);
        firstLap = over < length;
        tailToRecord = (int) sw::jmax (0LL, (long long) crossfadeLen - over);
        // (samples past the end already recorded are in place at length .. length + over)
        state = State::playing;   // (it comes in over 10 ms, under the live signal that goes on)
    }

    /** A double tap from PLAY: its first tap overdubbed for a moment - put the loop back as it was. */
    void takeBackOverdub() noexcept
    {
        for (size_t ch = 0; ch < 2; ++ch)
            for (int k = 0; k < undoCount; ++k)
                buf[ch][(size_t) ((undoFrom + k) % length)] = undo[ch][(size_t) k];
        undoCount = 0;
    }

    float read (int ch) const noexcept
    {
        const auto& b = buf[(size_t) ch];
        float v = b[(size_t) playPos];
        if (! firstLap && playPos < crossfadeLen)
        {
            const float w = 0.5f - 0.5f * std::cos (swarm::kPi * (float) playPos / (float) crossfadeLen);
            v = w * v + (1.0f - w) * b[(size_t) (length + playPos)];
        }
        return v;
    }

    double sampleRate = 48000.0;
    std::array<std::vector<float>, 2> buf, undo;
    int undoFrom = 0, undoCount = 0;
    int capacity = 1, length = 0, playPos = 0, crossfadeLen = 240, tailToRecord = 0;
    long long recorded = 0, closeAt = -1, now = 0, pressedAt = -1, lastTapAt = -1000000, doubleTapSamples = 19200, holdSamples = 48000;
    State state = State::empty;
    float gain = 0.0f, fadeStep = 0.002f;
    bool firstLap = true, held = false, clearing = false;
};
