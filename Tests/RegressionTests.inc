// Regression tests for the faults found in the December 2026 review: each failed before its fix.
// (Included by SwarmnessTests.cpp inside its namespace.)

float maxStep (const juce::AudioBuffer<float>& b, int from, int to)
{
    float m = 0.0f;
    for (int i = juce::jmax (1, from); i < to; ++i)
        m = juce::jmax (m, std::abs (b.getSample (0, i) - b.getSample (0, i - 1)));
    return m;
}

void testRegressionDsp()
{
    std::printf ("\nRegressions: the audio path\n");
    const double sr = 48000.0;

    {   // WINGS: STUTTER with one step
        FlowGate g;
        g.setMode (FlowGate::stutter);
        swarm::StepPattern p;
        p.numSteps = 1;
        p.level[0] = 1.0f;
        g.setPattern (p);
        std::array<int, FlowGate::kMaxSteps> acts {};
        acts[0] = FlowGate::actStop;
        g.setActions (acts);
        g.setEngaged (true);
        g.prepare (sr);
        g.setEngaged (true);
        g.setParams (1.0f, true);
        g.setRateHz (2.0f);
        auto io = makeSine (sr, 96000, 220.0);
        for (int i = 0; i < io.getNumSamples(); i += 256)
        {
            float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
            g.process (ptr, 2, 256);
        }
        const float late = io.getMagnitude (0, 72000, 24000);
        check (late > 0.1f, juce::String::formatted ("WINGS STUTTER: a one-step STOP starts again every round (peak %.3f)", late));
    }
    {   // WINGS: HOLD outlasts the memory
        FlowGate g;
        g.prepare (sr);
        g.setMode (FlowGate::stutter);
        g.setEngaged (true);
        g.setParams (0.0f, true);
        g.setRateHz (1.0f);
        g.setSliceSamples (12000);
        juce::AudioBuffer<float> io (2, (int) sr * 12);
        for (int i = 0; i < io.getNumSamples(); ++i)
            for (int c = 0; c < 2; ++c)
                io.setSample (c, i, i < 48000 ? 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / sr) : 0.0f);
        for (int i = 0; i + 256 <= io.getNumSamples(); i += 256)
        {
            g.setHold (i >= 47872);
            float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
            g.process (ptr, 2, 256);
        }
        const float late = io.getMagnitude (0, (int) sr * 10, (int) sr);
        check (late > 0.2f, juce::String::formatted ("WINGS HOLD still plays its slice after 10 s (peak %.3f)", late));
    }
    {   // WINGS: a short HOLD, let go before its slice has played once
        FlowGate g;
        g.prepare (sr);
        g.setMode (FlowGate::stutter);
        g.setEngaged (true);
        g.setParams (0.0f, true);
        g.setRateHz (1.0f);
        g.setSliceSamples (12000);
        auto io = makeSine (sr, 256 * 300, 220.0, 0.25f);
        const float playing = maxStep (io, 0, 48000);
        for (int b = 0; b < 300; ++b)
        {
            g.setHold (b >= 200 && b < 210);   // 53 ms of a 250 ms slice
            float* ptr[2] { io.getWritePointer (0, b * 256), io.getWritePointer (1, b * 256) };
            g.process (ptr, 2, 256);
        }
        const float at = maxStep (io, 256 * 210 - 32, 256 * 212);
        check (at < playing * 2.0f, juce::String::formatted ("WINGS: a short HOLD lets go without a click (step %.4f, playing %.4f)", at, playing));
    }
    {   // LOOP: an overdub across the seam, and its punch in / out
        OutputLooper lp;
        lp.prepare (sr);
        const int len = 48000;
        juce::AudioBuffer<float> io (2, len * 6);
        io.clear();
        // silence is recorded, then a steady 0.2 is overdubbed from the middle of a lap over the seam into the next
        for (int i = len + 4800; i < len * 5; ++i) { io.setSample (0, i, 0.2f); io.setSample (1, i, 0.2f); }
        juce::AudioBuffer<float> dry (io);
        auto press = [&lp] { lp.setPressed (true, 0.0); lp.setPressed (false, 0.0); };
        for (int i = 0; i < io.getNumSamples(); i += 240)
        {
            if (i == 0 || i == len || i == len * 5 / 2 || i == len * 13 / 4) press();
            float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
            lp.process (ptr, 2, 240);
        }
        for (int i = 0; i < io.getNumSamples(); ++i)
            io.setSample (0, i, io.getSample (0, i) - dry.getSample (0, i));   // the loop alone
        const float jump = maxStep (io, len * 7 / 2 + 480, len * 6);
        check (jump < 0.005f, juce::String::formatted ("LOOP: an overdub has no click at its ends or over the seam (largest step %.4f)", jump));
        const float dip = io.getSample (0, len * 5);
        check (dip > 0.19f, juce::String::formatted ("LOOP: an overdub does not drop out at the seam (%.3f of 0.200)", dip));
    }
    {   // SWARM: DEEP without a click
        for (int mode : { ModEngine::flanger, ModEngine::phaser, ModEngine::vibe, ModEngine::vibrato })
        {
            auto run = [&] (bool toggle)
            {
                ModEngine m;
                m.prepare (sr, 256);
                auto io = makeSine (sr, 48000, 220.0);
                for (int i = 0; i + 256 <= io.getNumSamples(); i += 256)
                {
                    ModEngine::Settings s;
                    s.mode = mode;
                    s.mix = 1.0f;
                    s.depth = 0.5f;
                    s.deep = toggle && i >= 24064;
                    m.setParams (s);
                    float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
                    m.process (ptr, 2, 256);
                }
                return maxStep (io, 24000, 24200);
            };
            const float still = run (false), moved = run (true);
            check (moved < still * 1.5f + 0.002f, juce::String::formatted ("SWARM mode %d: DEEP switches without a click (step %.4f, playing %.4f)", mode, moved, still));
        }
    }
    {   // NAM trims glide
        const auto file = namExample ("wavenet.nam");
        if (file.existsAsFile())
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.prepareToPlay (sr, 1024);
            setParam (p, ParamIDs::ampOn, 1.0f);
            setParam (p, ParamIDs::ampChannel, (float) AmpBlock::nam);
            p.loadNamModel (file, 0);
            auto io = makeSine (sr, 1024 * 60, 60.0, 0.1f);
            juce::MidiBuffer midi;
            for (int b = 0; b < 60; ++b)
            {
                if (b == 40) setParam (p, ParamIDs::namOutput, -20.0f);
                juce::AudioBuffer<float> view (io.getArrayOfWritePointers(), 2, b * 1024, 1024);
                p.processBlock (view, midi);
            }
            const float before = maxStep (io, 1024 * 30, 1024 * 39), at = maxStep (io, 1024 * 40 - 64, 1024 * 43);
            check (before > 0.0f && at < before * 1.5f, juce::String::formatted ("NAM OUTPUT glides (step %.6f, playing %.6f)", at, before));
        }
    }
    for (const bool wasp : { false, true })
    {   // back to a capture: at its level at once, not down from what it played last
        const auto file = namExample ("wavenet.nam");
        if (! file.existsAsFile())
            break;
        const char* output = wasp ? ParamIDs::drvNamOutput : ParamIDs::namOutput;
        const char* mode   = wasp ? ParamIDs::drvNam : ParamIDs::ampChannel;
        const float namOn  = wasp ? 1.0f : (float) AmpBlock::nam;
        auto run = [&] (float first)
        {
            SwarmnessAudioProcessor p;
            resetToInit (p);
            p.prepareToPlay (sr, 256);
            setParam (p, ParamIDs::ampOn, wasp ? 0.0f : 1.0f);
            setParam (p, ParamIDs::drvOn, wasp ? 1.0f : 0.0f);
            setParam (p, mode, namOn);
            setParam (p, output, first);
            p.loadNamModel (file, wasp);
            auto io = makeSine (sr, 256 * 300, 220.0, 0.05f);
            juce::MidiBuffer midi;
            for (int b = 0; b < 300; ++b)
            {
                if (b == 100) setParam (p, wasp ? ParamIDs::drvOn : ParamIDs::ampOn, 0.0f);
                if (b == 200) { setParam (p, output, -18.0f); setParam (p, wasp ? ParamIDs::drvOn : ParamIDs::ampOn, 1.0f); }
                juce::AudioBuffer<float> view (io.getArrayOfWritePointers(), 2, b * 256, 256);
                p.processBlock (view, midi);
            }
            return io;
        };
        const auto loud = run (18.0f), same = run (-18.0f);
        float worst = 0.0f;
        for (int i = 256 * 200; i < 256 * 220; ++i)
            worst = juce::jmax (worst, std::abs (loud.getSample (0, i) - same.getSample (0, i)));
        check (worst < 0.002f, juce::String::formatted ("%s NAM comes back at its own OUTPUT (off by %.4f)", wasp ? "WASP" : "AMP", worst));
    }
    {   // a new start plays no old tail; the LOOP stays
        SwarmnessAudioProcessor p;
        resetToInit (p);
        setParam (p, ParamIDs::revOn, 1.0f);
        setParam (p, ParamIDs::revMix, 100.0f);
        setParam (p, ParamIDs::revDecay, 8.0f);
        setParam (p, ParamIDs::dlOn, 1.0f);
        setParam (p, ParamIDs::dlMix, 50.0f);
        auto ignored = render (p, makeGuitar (sr, 48000), sr, 256);
        p.reset();
        juce::AudioBuffer<float> quiet (2, 256);
        juce::MidiBuffer midi;
        float peak = 0.0f;
        for (int b = 0; b < 100; ++b)
        {
            quiet.clear();
            p.processBlock (quiet, midi);
            peak = juce::jmax (peak, quiet.getMagnitude (0, 256));
        }
        check (peak < 1.0e-4f, juce::String::formatted ("reset(): no reverb / delay tail of the last take (peak %.6f)", peak));
    }
    {   // huge, but finite
        SwarmnessAudioProcessor p;
        resetToInit (p);
        for (auto* id : { ParamIDs::hnOn, ParamIDs::cabOn, ParamIDs::rbOn, ParamIDs::ampOn })
            setParam (p, id, 1.0f);
        setParam (p, ParamIDs::oct1, 1.0f);
        auto in = makeGuitar (sr, 48000 * 2);
        in.setSample (0, 5000, 1.0e30f);
        in.setSample (1, 5000, -3.0e38f);
        auto out = render (p, in, sr, 256);
        check (allFinite (out) && out.getMagnitude (0, 72000, 20000) > 0.001f, "a huge sample from the host does not silence the plug-in");
    }
    {   // the tuner after a NaN
        TunerTap tap;
        tap.prepare (sr);
        tap.active.store (true);
        std::vector<float> s ((size_t) 48000);
        for (size_t i = 0; i < s.size(); ++i) s[i] = 0.2f * (float) std::sin (juce::MathConstants<double>::twoPi * 110.0 * (double) i / sr);
        s[100] = std::numeric_limits<float>::quiet_NaN();
        const float* ptr[2] { s.data(), s.data() };
        tap.push (ptr, 2, (int) s.size());
        std::vector<float> window ((size_t) 4096);
        tap.read (window, 4096);
        const auto est = TunerEstimate::estimate (window, tap.getRate());
        check (std::abs (est.hz - 110.0f) < 0.5f, juce::String::formatted ("the tuner reads on after a NaN (%.2f Hz)", est.hz));
    }
    {   // SMOKE: the same sweep whatever the block size (the knobs' steps, not the block's last value)
        auto sweep = [&] (int block)
        {
            FuzzStage f;
            FuzzStage::Settings s;
            s.fuzz = 0.2f;
            f.setParams (true, s);
            f.prepare (sr, block);
            auto io = makeSine (sr, 8192, 220.0, 0.1f);
            s.fuzz = 0.9f;
            f.setParams (true, s);
            for (int i = 0; i < 8192; i += block)
            {
                float* ptr[2] { io.getWritePointer (0, i), io.getWritePointer (1, i) };
                f.process (ptr, 2, block);
            }
            return io;
        };
        const auto small = sweep (32), large = sweep (2048);
        const double db = nullDbCh (large, 0, small, 0, 300, 2000);
        check (db < -25.0, juce::String::formatted ("SMOKE: a knob move sounds the same in big blocks (difference %.1f dB)", db));
    }
}

#if JUCE_MAC && ! (defined (__has_feature) && __has_feature (address_sanitizer))
 #define COUNTS_ALLOCATIONS 1   // (the address sanitizer has a malloc of its own, without the hook)
#endif

#if COUNTS_ALLOCATIONS
/** Counts this thread's allocations while it lives (malloc, new, JUCE's own - libmalloc's logging hook). */
struct AllocationCount
{
    AllocationCount()  { count = 0; owner = pthread_self(); malloc_logger = hook; }
    ~AllocationCount() { malloc_logger = nullptr; }
    static void hook (std::uint32_t type, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t)
    {
        if ((type & 2) != 0 && pthread_equal (pthread_self(), owner)) ++count;   // (no thread_local here: its first use allocates)
    }
    static inline pthread_t owner {};
    static inline int count = 0;
};
#endif

void testNoAllocations()
{
   #if COUNTS_ALLOCATIONS
    std::printf ("\nThe audio thread never allocates (every factory preset played, reset() too)\n");
    const double sr = 48000.0;
    const auto input = makeGuitar (sr, 256 * 40);
    juce::StringArray playing, resetting;
    SwarmnessAudioProcessor p;
    for (const auto& name : p.getPresetManager().getFactoryPresetNames())
    {
        p.getPresetManager().loadPreset (name);
        p.prepareToPlay (sr, 256);
        juce::AudioBuffer<float> io (input);
        juce::MidiBuffer midi;
        for (int b = 0; b < 40; ++b)
        {
            juce::AudioBuffer<float> view (io.getArrayOfWritePointers(), 2, b * 256, 256);
            const AllocationCount counter;
            p.processBlock (view, midi);
            if (AllocationCount::count > 0) playing.addIfNotAlreadyThere (name);
        }
        const AllocationCount counter;
        p.reset();
        if (AllocationCount::count > 0) resetting.addIfNotAlreadyThere (name);
    }
    int seen = 0;
    {
        const AllocationCount counter;
        void* volatile block = std::malloc (100);   // (volatile: or the compiler leaves the pair out)
        std::free (block);
        seen = AllocationCount::count;
    }
    check (seen > 0, "the counter counts");
    check (playing.isEmpty(), "processBlock() does not allocate " + playing.joinIntoString (", ").substring (0, 200));
    check (resetting.isEmpty(), "reset() does not allocate " + resetting.joinIntoString (", ").substring (0, 200));
   #else
    std::printf ("\nAllocations on the audio thread: skipped (counted on macOS only, without the address sanitizer)\n");
   #endif
}

void testRegressionState()
{
    std::printf ("\nRegressions: presets, sessions, files\n");
    const auto dir = PresetManager::getPresetsDirectory();
    dir.createDirectory();
    const auto ir = writeTestIr (0);
    const auto gone = testFolder().getChildFile ("swarmness-gone").getChildFile ("Lost.wav");
    auto saved = [&dir] (const juce::String& name) { return juce::JSON::parse (dir.getChildFile (name + PresetManager::extension)); };
    auto rewrite = [&dir, &saved] (const juce::String& name, const juce::String& key, const juce::var& v)
    {
        auto json = saved (name);
        json.getDynamicObject()->setProperty (key, v);
        dir.getChildFile (name + PresetManager::extension).replaceWithText (juce::JSON::toString (json));
    };
    {
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        pm.saveUserPreset ("Lost IR");
        rewrite ("Lost IR", "cabIR", gone.getFullPathName());
        p.loadCabIR (ir, 0);
        pm.loadPreset ("Lost IR");
        check (p.getCabIRFile (0) == juce::File() && p.getCabIRDescription().startsWith ("Missing: "),
               "a preset whose IR is gone does not play the IR loaded before (\"" + p.getCabIRDescription() + "\")");
        pm.saveUserPreset ("Lost IR");
        check (saved ("Lost IR")["cabIR"].toString().endsWith ("Lost.wav"), "...and saving it again keeps the reference");

        p.getUndo().clear();
        {
            const UndoHistory::Transaction t (&p.getUndo(), "LOAD IR");
            p.loadCabIR (ir, 0);
        }
        p.getUndo().undo();
        check (p.getCabIRDescription().startsWith ("Missing: "), "undo brings a missing reference back too");
    }
    {
        SwarmnessAudioProcessor p;
        auto& pm = p.getPresetManager();
        const auto name = juce::String::repeatedString ("x", 64);
        setParam (p, ParamIDs::output, -3.0f);
        pm.saveUserPreset (name);
        const auto original = dir.getChildFile (name + PresetManager::extension).loadFileAsString();
        const auto copy = juce::File::createTempFile (PresetManager::extension);
        copy.replaceWithText (original);
        setParam (p, ParamIDs::output, -9.0f);
        const int before = pm.getUserPresetNames().size();
        const bool ok = pm.importPreset (copy);
        check (ok && pm.getUserPresetNames().size() == before + 1 && dir.getChildFile (name + PresetManager::extension).loadFileAsString() == original,
               "importing a preset with a 64-character name makes a new one beside the old");
        copy.deleteFile();
    }
    {
        const auto broken = dir.getChildFile ("Half synced.swpreset");
        broken.replaceWithText ("{ \"name\": \"Half");
        PresetManager::moveUnsupportedPresets (dir);
        check (broken.existsAsFile(), "a preset file that cannot be read stays where it is");
        broken.deleteFile();
    }
    {
        SwarmnessAudioProcessor p;
        p.getPresetManager().saveUserPreset ("Mine");
        dir.getChildFile ("Mine.swpreset").moveFileTo (dir.getChildFile ("Rust Bucket.swpreset"));
        dir.getChildFile ("favourites.txt").replaceWithText ("Rust Bucket\n");
        SwarmnessAudioProcessor q;
        check (q.getPresetManager().getUserPresetNames().contains ("Rust Bucket (user)"), "a user preset hidden by a factory one's name is listed again");
        check (q.getPresetManager().isFavourite ("Rust Bucket (user)"), "... and keeps its star");
        dir.getChildFile ("favourites.txt").deleteFile();
    }
    {   // damaged captures: refused, not read past their end
        const auto file = namExample ("lstm.nam");
        if (file.existsAsFile())
        {
            auto json = juce::JSON::parse (file);
            std::string error;
            check (NamModel::load (file.loadFileAsString().toStdString(), error) != nullptr, "the LSTM example loads");
            json.getDynamicObject()->setProperty ("sample_rate", 1.0e-6);
            check (NamModel::load (juce::JSON::toString (json).toStdString(), error) == nullptr, "a capture with an absurd sample rate is refused");
            json.getDynamicObject()->setProperty ("sample_rate", 48000.0);
            json["weights"].getArray()->resize (10);
            check (NamModel::load (juce::JSON::toString (json).toStdString(), error) == nullptr, "a capture with too few weights is refused");
        }
    }
    {   // one bulk edit, one step
        SwarmnessAudioProcessor p;
        resetToInit (p);
        auto& pm = p.getPresetManager();
        const auto block = pm.copyBlock (Chain::pitch);
        setParam (p, ParamIDs::rbOn, 1.0f);
        setParam (p, ParamIDs::rbMix, 20.0f);
        setParam (p, ParamIDs::rbTone, 20.0f);
        p.getUndo().clear();
        pm.pasteBlock (Chain::pitch, block);
        check (p.getUndo().undoCount() == 1, "PASTE is one undo step (" + juce::String (p.getUndo().undoCount()) + ")");
        p.getUndo().undo();
        check (std::abs (p.getAPVTS().getRawParameterValue (ParamIDs::rbMix)->load() - 20.0f) < 0.1f, "...and undo takes all of it back");
    }
    {   // the editor goes with a knob held
        SwarmnessAudioProcessor p;
        auto* gain = p.getAPVTS().getParameter (ParamIDs::ampGain);
        auto* tone = p.getAPVTS().getParameter (ParamIDs::rbTone);
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
            tone->beginChangeGesture();
        }
        gain->beginChangeGesture();
        gain->setValueNotifyingHost (0.9f);
        gain->endChangeGesture();
        check (p.getUndo().undoCount() == 1, "undo works on after the editor closed with a knob held");
        tone->endChangeGesture();
    }
    {   // a double click turns a step on as well as off
        SwarmnessAudioProcessor p;
        StepGrid grid (p.getAPVTS(), StepGrid::wings());
        grid.setSize (400, 140);
        setParam (p, ParamIDs::wgSteps, 2.0f);
        const auto b = grid.barsAreaForTests();
        const juce::Point<float> at (b.getRight() - 5.0f, b.getCentreY());
        auto click = [&] (int n)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &grid, &grid,
                                     juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), n, false);
        };
        auto twice = [&] { grid.mouseDown (click (1)); grid.mouseUp (click (1)); grid.mouseDown (click (2)); grid.mouseDoubleClick (click (2)); grid.mouseUp (click (2)); };
        auto level = [&p] { return p.getAPVTS().getRawParameterValue (ParamIDs::wgLevels[1])->load(); };
        setParam (p, ParamIDs::wgLevels[1], 0.0f);
        twice();
        const float on = level();
        twice();
        check (on > 99.0f && level() < 1.0f, juce::String::formatted ("a double click turns a step on (%.0f), another off (%.0f)", on, level()));
    }
   #ifndef SWARMNESS_TESTS_BEFORE_REVIEW   // (new functions: nothing to run them against before)
    {
        juce::StringArray used;
        const auto a = Tone3000::uniqueName ("Crunch", "11", used), b = Tone3000::uniqueName ("crunch", "12", used);
        check (a == "Crunch" && b == "crunch (12)", "two models of one name download to two files: " + a + ", " + b);
        const juce::String cut ("{ \"version\": \"0.5\", \"architecture\": \"WaveNet\", \"weights\": [0.1, 0.");
        check (! Tone3000::looksComplete (cut.toRawUTF8(), cut.getNumBytesAsUTF8(), juce::File ("/tmp/a.nam")), "a cut-off capture download is not kept");
        juce::MemoryBlock wav;
        ir.loadFileAsData (wav);
        check (Tone3000::looksComplete (wav.getData(), wav.getSize(), juce::File ("/tmp/a.wav")) && ! Tone3000::looksComplete ("<html>an error page</html>", 26, juce::File ("/tmp/a.wav")),
               "an IR download is kept, an error page is not");
        const auto inHome = FileRefs::home().getChildFile ("Tones/a.nam").getFullPathName();
        check (FileRefs::portable (inHome) == "~" + inHome.substring (FileRefs::home().getFullPathName().length()) && FileRefs::fileNameOf ("C:\\Tones\\b.nam") == "b.nam",
               "presets refer to files without the user's name in the path");
    }
   #endif
    ir.deleteFile();
}
