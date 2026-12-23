#pragma once

#include <JuceHeader.h>

#include <functional>

namespace phoqer::ui
{
// Win98-style pixel dial: grey face with a 2 px 3D rim, a black pointer, and a value arc around it
// that fills in the voice colour. Drawn at one pixel per UI unit with hard edges.
class PixelKnob final : public juce::Slider
{
public:
    enum class Layout
    {
        mixer,    // name above (big) or below (small) the dial, value field underneath
        output    // dial on the left, name + value field on the right
    };

    struct Spec
    {
        juce::String name, description;
        float radius = 34.0f;
        float centreY = 82.0f;          // dial centre, from the top of the component
        bool big = true;                // big dials carry their name above, in the large font
        Layout layout = Layout::mixer;
        std::function<juce::String(double)> format;
        std::function<double()> restPosition;     // ATTACK: value 0 means the seal's own time, and the dial rests there (0..1)
        float nameY = 111.0f, boxY = 134.0f, boxH = 26.0f, valueSize = 16.0f;     // small mixer dials: name and value field
    };

    explicit PixelKnob(Spec);

    void setCharacter(int character);
    void paint(juce::Graphics&) override;
    // Shift held while dragging: the knob follows the mouse at fineDragScale speed, for exact values.
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    double valueToProportionOfLength(double) override;
    double proportionOfLengthToValue(double) override;
    static constexpr float fineDragScale = 0.15f;

private:
    Spec spec;
    int character = 0;
    juce::Point<float> lastMouse, dragMouse;     // the real pointer, and the scaled one the slider sees
};

// The dial bitmap: a square centred on the dial, value arc included. 'proportion' is 0..1.
juce::Image renderDial98(int character, float radius, float proportion);
}
