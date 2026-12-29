#pragma once

#include <JuceHeader.h>

#include "../Core/FaceTelemetry.h"
#include "Style.h"

#include <array>
#include <vector>

namespace phoqer::ui
{
juce::Image loadImage(const char* originalFilename);     // a picture from PHOQER's own resources

// What the portrait shows: the engine's face telemetry plus the manic grin amount (0..1).
struct Expression
{
    FaceTelemetry face;
    float grin = 0.0f;
    float smile = 0.0f;       // fed: lip corners lifted, mouth closed (0..1)
    float happyEyes = 0.0f;   // fed: eyes squeezed into ^ ^ crescents (0..1)
    float gulp = -1.0f;       // fed: a lump travelling down the throat, 0 at the mouth to 1 low down; < 0 none
};

// SEAL.BMP: the approved painted portraits, warped live into facial expressions and reduced to
// a dithered palette bitmap in the character's colours.
class PortraitRenderer
{
public:
    PortraitRenderer();

    // Renders a width x height palette bitmap (one bitmap pixel per image pixel).
    juce::Image render(int character, const Expression&, int width, int height) const;

private:
    struct Rgb { float r = 0, g = 0, b = 0; };
    struct Painting
    {
        int width = 0, height = 0;
        std::vector<Rgb> pixels;
        Rgb sample(float x, float y) const noexcept;
    };
    struct Eye { juce::Point<float> centre; float rx, ry; };
    struct Landmarks
    {
        std::array<Eye, 2> eyes;
        juce::Point<float> nose, mouth;
        float mouthHalf;
        std::array<juce::Point<float>, 2> pads;
        juce::Point<float> pivot;
    };

    static const Landmarks& landmarksFor(int character) noexcept;
    Rgb expressive(const Painting&, const Landmarks&, const Expression&, float x, float y) const noexcept;

    std::array<Painting, 4> paintings;     // BURP, SQUEAL, GROAN, KYRAX (GROAN's seal without the ice)
};
}
