#pragma once

#include <JuceHeader.h>

#include <functional>
#include <vector>

namespace phoqer::ui
{
// Undo / redo for the knobs, voice and mode. A step is recorded when a gesture made in the UI ends
// (a knob drag, a button click); performAsOne() records several changes (a preset load, a reset) as
// one step. Gestures from other threads, like host automation, are not recorded.
class ParamHistory final : private juce::AudioProcessorParameter::Listener
{
public:
    // State beside the parameters (the loaded preset's name, the ARP's steps, the voice).
    struct Extra { std::function<juce::String()> save; std::function<void(const juce::String&)> restore; };
    ParamHistory(juce::AudioProcessor&, std::vector<Extra>);
    ~ParamHistory() override;

    void performAsOne(const std::function<void()>&);
    bool canUndo() const noexcept { return ! undoSteps.empty(); }
    bool canRedo() const noexcept { return ! redoSteps.empty(); }
    void undo();
    void redo();

private:
    struct Snapshot
    {
        std::vector<float> values;                         // normalised value of every parameter
        juce::StringArray extras;
        bool operator==(const Snapshot& o) const { return values == o.values && extras == o.extras; }
    };
    struct Step { Snapshot before, after; };
    Snapshot capture() const;
    // Only what the step itself changed: a setting the DAW has moved since stays where it is.
    void restore(const Snapshot& from, const Snapshot& to);
    void record(Snapshot before, Snapshot after);
    void parameterValueChanged(int, float) override {}
    void parameterGestureChanged(int, bool starting) override;

    static constexpr size_t maxSteps = 100;
    juce::Array<juce::AudioProcessorParameter*> parameters;
    std::vector<Extra> extras;
    std::vector<Step> undoSteps, redoSteps;
    Snapshot beforeGesture;
    std::vector<bool> touched;                              // by the gesture going on
    int openGestures = 0;
    bool busy = false;
};
}
