#pragma once

#include <JuceHeader.h>

/**
 * The Standalone app's own shell (JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP): JUCE's window and plug-in
 * holder, but Options -> Audio/MIDI Settings opens Swarmness's settings - the inputs and outputs one
 * channel at a time (a guitar sits on one input), the INPUT SOURCE choice and the feedback guard in
 * one dialog. On Windows the driver list includes ASIO when the build has the ASIO SDK.
 */
namespace StandaloneShell
{
    /** Opens the audio settings dialog (Standalone only; does nothing in a plug-in host). */
    void showAudioSettings();
}
