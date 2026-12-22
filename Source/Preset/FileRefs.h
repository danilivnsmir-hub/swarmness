#pragma once

#include <JuceHeader.h>
#include "../Amp/Tone3000.h"

/**
 * How presets and sessions refer to captures and IRs on disk. A path is written with "~" for the home folder (a preset
 * is made to be shared: it does not carry the user's name), and one that does not exist here is looked for where
 * TONE3000 downloads go - the same tone downloaded on another computer has the same folder and file name.
 */
namespace FileRefs
{
    inline juce::File home() { return juce::File::getSpecialLocation (juce::File::userHomeDirectory); }

    inline juce::String portable (const juce::String& path)
    {
        const auto root = home().getFullPathName();
        const bool inside = path.startsWith (root + "/") || path.startsWith (root + "\\");
        return inside ? "~" + path.substring (root.length()) : path;
    }

    /** The path's parts, whichever system it was written on. */
    inline juce::StringArray partsOf (const juce::String& path)
    {
        auto parts = juce::StringArray::fromTokens (path, "/\\", "");
        parts.removeEmptyStrings();
        return parts;
    }

    inline juce::String fileNameOf (const juce::String& path)
    {
        const auto parts = partsOf (path);
        return parts.isEmpty() ? juce::String() : parts[parts.size() - 1];
    }

    /** The file, or a non-existent one when it is not on this computer. */
    inline juce::File locate (const juce::String& path)
    {
        const auto parts = partsOf (path);
        if (parts.isEmpty())
            return {};
        if (parts[0] == "~")
        {
            if (const auto f = home().getChildFile (parts.joinIntoString ("/", 1)); f.existsAsFile())
                return f;
        }
        else if (juce::File::isAbsolutePath (path))
        {
            if (const juce::File f (path); f.existsAsFile())
                return f;
        }
        if (parts.size() >= 2 && parts[parts.size() - 1] != ".." && parts[parts.size() - 2] != "..")
            return Tone3000::downloadFolder().getChildFile (parts[parts.size() - 2]).getChildFile (parts[parts.size() - 1]);
        return {};
    }
}
