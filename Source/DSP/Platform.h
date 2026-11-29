#pragma once

/**
 * Portability layer for the Swarmness DSP engine: the DSP code uses the small set of JUCE utilities
 * below through the namespace sw:: (sw:: re-exports JUCE's own classes).
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

#include <JuceHeader.h>

namespace sw
{
    using juce::jmin;
    using juce::jmax;
    using juce::jlimit;
    using juce::nextPowerOfTwo;
    using juce::exactlyEqual;
    using juce::approximatelyEqual;
    using juce::MathConstants;
    using juce::SmoothedValue;
    using juce::AudioBuffer;
    using juce::FloatVectorOperations;
    using juce::uint32;
    namespace dsp = juce::dsp;
}

