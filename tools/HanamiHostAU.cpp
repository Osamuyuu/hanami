// HanamiHost, macOS only: "--reset" for a hosted Audio Unit. JUCE's Audio Unit hosting has no reset() of its own
// (the hosted instance keeps AudioProcessor::reset(), which does nothing), so HanamiHost calls AudioUnitReset on the
// Audio Unit itself; JUCE's Audio Unit wrapper hands that to the plug-in's reset() (read in the JUCE 9.0.6 sources).
// Kept apart from HanamiHost.cpp so that the Audio Toolbox headers never meet JUCE's names there.
#include <AudioToolbox/AudioToolbox.h>

int hanamiHostResetAudioUnit (void* audioUnit)
{
    return (int) AudioUnitReset (static_cast<AudioUnit> (audioUnit), kAudioUnitScope_Global, 0);
}
