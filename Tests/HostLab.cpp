/*
 * Host lab: runs any VST3 / AU plug-in offline, so a reference effect and ours can be measured the same way
 * (development tool, never shipped). Black-box only: audio in, audio out, its public parameters.
 *
 *   SwarmnessHostLab list <plugin>
 *       the parameters: index, name, default, a few values as the plug-in prints them; the latency
 *   SwarmnessHostLab render <plugin> <in.wav> <out.wav> [sr=48000] [block=256] [tail=1.0] [settings...]
 *       settings:  <param>=<v>          before the start (v normalised 0..1; <param> = index or name)
 *                  <param>:=<text>      before the start, by the plug-in's own text for the value
 *                  <seconds>@<param>=<v> at a time (footswitch presses and releases)
 *       writes 32-bit float stereo; prints the latency it reports
 */

#include <JuceHeader.h>
#include <cstdio>

namespace
{
    std::unique_ptr<juce::AudioPluginInstance> load (const juce::String& path, double sr, int block)
    {
        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);
        juce::OwnedArray<juce::PluginDescription> types;
        for (auto* f : formats.getFormats())
            if (f->fileMightContainThisPluginType (path))
                f->findAllTypesForFile (types, path);
        if (types.isEmpty())
        {
            std::fprintf (stderr, "no plug-in in %s\n", path.toRawUTF8());
            return nullptr;
        }
        juce::String error;
        auto p = formats.createPluginInstance (*types[0], sr, block, error);
        if (p == nullptr)
            std::fprintf (stderr, "cannot load: %s\n", error.toRawUTF8());
        return p;
    }

    juce::AudioProcessorParameter* findParam (juce::AudioPluginInstance& p, const juce::String& key)
    {
        const auto& params = p.getParameters();
        if (key.containsOnly ("0123456789"))
        {
            const int i = key.getIntValue();
            return juce::isPositiveAndBelow (i, params.size()) ? params[i] : nullptr;
        }
        for (auto* q : params)
            if (q->getName (100).equalsIgnoreCase (key))
                return q;
        return nullptr;
    }

    struct Event { double t; juce::AudioProcessorParameter* param; float value; };

    bool parseSetting (juce::AudioPluginInstance& p, const juce::String& arg, std::vector<Event>& events)
    {
        double t = 0.0;
        auto rest = arg;
        if (arg.containsChar ('@'))
        {
            t = arg.upToFirstOccurrenceOf ("@", false, false).getDoubleValue();
            rest = arg.fromFirstOccurrenceOf ("@", false, false);
        }
        const bool byText = rest.contains (":=");
        const auto key = rest.upToFirstOccurrenceOf (byText ? ":=" : "=", false, false).trim();
        const auto val = rest.fromFirstOccurrenceOf (byText ? ":=" : "=", false, false).trim();
        auto* q = findParam (p, key);
        if (q == nullptr)
        {
            std::fprintf (stderr, "no parameter '%s'\n", key.toRawUTF8());
            return false;
        }
        events.push_back ({ t, q, byText ? q->getValueForText (val) : val.getFloatValue() });
        return true;
    }

    int list (const juce::String& path)
    {
        auto p = load (path, 48000.0, 256);
        if (p == nullptr) return 1;
        p->prepareToPlay (48000.0, 256);
        std::printf ("%s: %d in / %d out, latency %d samples\n", p->getName().toRawUTF8(), p->getTotalNumInputChannels(),
                     p->getTotalNumOutputChannels(), p->getLatencySamples());
        const auto& params = p->getParameters();
        for (int i = 0; i < params.size(); ++i)
        {
            auto* q = params[i];
            juce::String values;
            for (float v : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
                values << q->getText (v, 24) << (v < 1.0f ? " | " : "");
            std::printf ("%3d  %-28s default %.3f (%s)  steps %d   [%s]\n", i, q->getName (100).toRawUTF8(), q->getDefaultValue(),
                         q->getText (q->getDefaultValue(), 24).toRawUTF8(), q->getNumSteps(), values.toRawUTF8());
        }
        p->releaseResources();
        return 0;
    }

    int render (const juce::StringArray& args)
    {
        double sr = 48000.0, tail = 1.0;
        int block = 256;
        juce::StringArray settings;
        for (int i = 4; i < args.size(); ++i)
        {
            if (args[i].startsWith ("sr="))         sr = args[i].fromFirstOccurrenceOf ("=", false, false).getDoubleValue();
            else if (args[i].startsWith ("block=")) block = args[i].fromFirstOccurrenceOf ("=", false, false).getIntValue();
            else if (args[i].startsWith ("tail="))  tail = args[i].fromFirstOccurrenceOf ("=", false, false).getDoubleValue();
            else settings.add (args[i]);
        }

        juce::AudioFormatManager audioFormats;
        audioFormats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (audioFormats.createReaderFor (juce::File (args[2])));
        if (reader == nullptr) { std::fprintf (stderr, "cannot read %s\n", args[2].toRawUTF8()); return 1; }
        if (std::abs (reader->sampleRate - sr) > 0.5)
            std::fprintf (stderr, "note: the input is %.0f Hz, rendering at %.0f Hz without resampling\n", reader->sampleRate, sr);
        const int inLen = (int) reader->lengthInSamples, total = inLen + (int) (tail * sr);
        juce::AudioBuffer<float> input (2, total);
        input.clear();
        reader->read (&input, 0, inLen, 0, true, true);
        if (reader->numChannels == 1)
            input.copyFrom (1, 0, input, 0, 0, inLen);

        auto p = load (args[1], sr, block);
        if (p == nullptr) return 1;
        p->enableAllBuses();
        p->setRateAndBufferSizeDetails (sr, block);
        std::vector<Event> events;
        for (auto& s : settings)
            if (! parseSetting (*p, s, events))
                return 1;
        std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.t < b.t; });
        p->prepareToPlay (sr, block);
        size_t next = 0;
        for (; next < events.size() && events[next].t <= 0.0; ++next)
            events[next].param->setValueNotifyingHost (events[next].value);

        const int chans = juce::jmax (2, juce::jmax (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels()));
        juce::AudioBuffer<float> io (chans, block), out (2, total);
        juce::MidiBuffer midi;
        for (int start = 0; start < total; start += block)
        {
            const double now = (double) start / sr;
            for (; next < events.size() && events[next].t <= now; ++next)
                events[next].param->setValueNotifyingHost (events[next].value);
            const int n = juce::jmin (block, total - start);
            io.setSize (chans, n, false, false, true);
            io.clear();
            for (int ch = 0; ch < juce::jmin (2, p->getTotalNumInputChannels()); ++ch)
                io.copyFrom (ch, 0, input, ch, start, n);
            if (p->getTotalNumInputChannels() == 1)
                io.copyFrom (0, 0, input, 0, start, n);
            p->processBlock (io, midi);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, start, io, juce::jmin (ch, p->getTotalNumOutputChannels() - 1), 0, n);
        }
        std::printf ("latency %d samples\n", p->getLatencySamples());
        p->releaseResources();

        juce::File (args[3]).deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (juce::File (args[3]).createOutputStream().release());
        if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                                               .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint)))
            w->writeFromAudioSampleBuffer (out, 0, total);
        return 0;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));
    if (args.size() >= 2 && args[0] == "list")
        return list (args[1]);
    if (args.size() >= 4 && args[0] == "render")
        return render (args);
    std::fprintf (stderr, "usage:\n  SwarmnessHostLab list <plugin>\n"
                          "  SwarmnessHostLab render <plugin> <in.wav> <out.wav> [sr=] [block=] [tail=] [param=v] [param:=text] [t@param=v]\n");
    return 2;
}
