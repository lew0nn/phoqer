#pragma once

#include <JuceHeader.h>

#include <map>
#include <vector>

class PhoqerAudioProcessor;

namespace phoqer::ui
{
// A sound: voice, mode and every knob except OUTPUT (loading a preset never changes your level).
struct Preset
{
    juce::String name;
    std::map<juce::String, float> values;      // parameter ID -> real value
    juce::String voiceSelection;
    juce::String arpLanes;                     // ARP's step lanes, canonical (PhoqerAudioProcessor::canonicalArpLanes)
    juce::File file;                           // empty for the built-ins
};

// Built-in presets plus the user's own (Documents/PHOQER/Presets/*.phqpreset), and which one is
// loaded. The loaded preset's name is kept in the plugin state so it comes back with the session.
class PresetLibrary
{
public:
    explicit PresetLibrary(PhoqerAudioProcessor&);

    static juce::File folder();
    static juce::StringArray parameterIds();

    void refresh();
    const std::vector<Preset>& all() const noexcept { return presets; }
    int currentIndex() const noexcept { return current; }

    void load(int index);                      // applies it to the parameters
    bool loadFile(const juce::File&);          // a preset file from anywhere
    void revert();                             // the loaded preset again, also one opened from a file
    juce::String loadedName() const;           // empty when nothing is loaded
    void select(const juce::String& name);     // marks a preset as loaded without applying it (undo)
    bool save(const juce::String& name);       // the current sound, into the presets folder
    bool isDirty() const;                      // changed since it was loaded or saved
    juce::String displayName() const;          // "002  BRP FISH DEMAND" (+ " *" when changed)
    static juce::String numbered(int index, const juce::String& name);
    static juce::String cleanName(const juce::String&);   // upper case, letters, digits, space - _
    int find(const juce::String& name) const;          // -1 when there is none
    bool isBuiltIn(int index) const;
    Preset capture(const juce::String& name) const;    // the current sound
    void apply(const Preset&);                         // a sound that isn't in the list (PASTE SETTINGS)

private:
    void remember(const juce::String& name);

    PhoqerAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    std::vector<Preset> presets;
    Preset loaded;                             // what "unchanged" means for the star
    bool hasLoaded = false;
    mutable juce::String parsedSelection, parsedHash;     // isDirty's cache of the loaded preset's voice
    mutable bool parsedSelected = false;
    int current = -1;
};
}
