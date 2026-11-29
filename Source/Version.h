#pragma once

// The version players see (the window, sessions, presets): e.g. "0.1.0-beta". The plug-in formats get the plain
// numbers (CMake's project VERSION); the label comes from CMake's SWARMNESS_VERSION_LABEL.
#ifndef SWARMNESS_VERSION_LABEL
 #define SWARMNESS_VERSION_LABEL JucePlugin_VersionString
#endif

// Where players can support Swarmness (it is free): the "..." menu opens it
#define SWARMNESS_SUPPORT_URL "https://boosty.to/insectaudio"
