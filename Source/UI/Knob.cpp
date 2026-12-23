#include "Knob.h"
#include "VoiceControls.h"

#include "Style.h"

#include <cmath>

namespace phoqer::ui
{
namespace
{
constexpr float startAngle = -2.35619449f, sweep = 4.71238898f;   // slider angles: radians, 0 = up, clockwise
constexpr float arcStart = 2.35619449f;                           // the same start in screen angles (0 = right, y down)

const juce::Colour lite2 { 0xffdfdfdf };

// A value too wide for its box ("250 MS" in a small one) keeps the number at full size and sets
// the unit at the pixel font's half size, on the same baseline, instead of being cut off.
void drawValue(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> box, juce::Colour ink, float size = 16.0f, float margin = 4.0f)
{
    box = box.withTrimmedTop(3.0f);     // the white of the box, under its dark top edge
    const auto big = pixelFont(size, true);
    const int split = text.lastIndexOfChar(' ');
    if (split <= 0 || juce::GlyphArrangement::getStringWidth(big, text) <= box.getWidth() - margin)
        return drawText(g, text, box, big, ink, juce::Justification::centred);

    const auto small = pixelFont(size * 0.5f, true);
    const auto number = text.substring(0, split), unit = text.substring(split + 1);
    const float numberW = juce::GlyphArrangement::getStringWidth(big, number), unitW = juce::GlyphArrangement::getStringWidth(small, unit);
    const float x = std::round(box.getCentreX() - (numberW + 2.0f + unitW) * 0.5f);
    const float top = std::round(box.getCentreY() - size * 0.5f), baseline = top + big.getAscent();
    drawText(g, number, { x, top, numberW + 1.0f, size }, big, ink, juce::Justification::centredLeft);
    drawText(g, unit, { x + numberW + 2.0f, baseline - small.getAscent(), unitW + 1.0f, size * 0.5f }, small, ink, juce::Justification::centredLeft);
}
}

juce::Image renderDial98(int character, float r, float proportion)
{
    const auto& pal = paletteFor(character);
    // Chunky enough to read at 100% display scale: big dials get a 4 px arc and rim, small ones 3 px.
    const bool big = r >= 30.0f;
    const float arcGap = 2.0f, arcWidth = big ? 4.0f : 3.0f, rimOuter = 2.0f, rimInner = big ? 2.0f : 1.0f;
    const float pointerHalf = big ? 2.6f : 1.9f;
    const int n = static_cast<int>(std::ceil(r + arcGap + arcWidth)) * 2 + 4;
    const float c = static_cast<float>(n) * 0.5f;
    const float ux = std::cos(arcStart + sweep * proportion), uy = std::sin(arcStart + sweep * proportion);
    juce::Image image(juce::Image::ARGB, n, n, true);
    juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);

    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
        {
            const float dx = static_cast<float>(x) + 0.5f - c, dy = static_cast<float>(y) + 0.5f - c;
            const float d = std::hypot(dx, dy);
            const float lit = (-dx - dy) / (juce::MathConstants<float>::sqrt2 * juce::jmax(d, 1.0e-6f));
            juce::Colour px;

            // Value track outside the rim: grey, filled with the voice colour up to the value.
            if (d >= r + arcGap && d < r + arcGap + arcWidth)
            {
                const float along = std::fmod(std::atan2(dy, dx) - arcStart + juce::MathConstants<float>::twoPi * 2.0f,
                                              juce::MathConstants<float>::twoPi);
                if (along <= sweep)
                    px = (proportion > 0.0f && along <= sweep * proportion) ? (character==3 ? kyraxRamp(along / juce::jmax(sweep * proportion, 1.0e-6f)) : pal.accent) : win98::shadow;
            }
            // Face and the Win98 rim (light top-left, dark bottom-right): an outer and an inner band.
            else if (d < r - rimOuter - rimInner)
                px = win98::face;
            else if (d < r - rimOuter)
                px = lit > 0.3f ? lite2 : lit < -0.3f ? win98::shadow : win98::face;
            else if (d < r)
                px = lit > 0.3f ? win98::light : lit < -0.3f ? juce::Colours::black : win98::shadow;

            // Pointer: a solid black bar from near the centre to inside the rim.
            if (d < r - rimOuter - rimInner)
            {
                const float along = dx * ux + dy * uy, across = std::abs(-dx * uy + dy * ux);
                if (along > 3.0f && along < r - rimOuter - rimInner - 3.0f && across < pointerHalf) px = juce::Colours::black;
            }
            if (! px.isTransparent()) data.setPixelColour(x, y, px);
        }
    return image;
}

PixelKnob::PixelKnob(Spec s) : spec(std::move(s))
{
    setSliderStyle(juce::Slider::RotaryVerticalDrag);
    setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    setRotaryParameters(juce::MathConstants<float>::twoPi + startAngle, juce::MathConstants<float>::twoPi + startAngle + sweep, true);
    setMouseDragSensitivity(220);
    setVelocityBasedMode(false);
    setName(spec.name);
    setTooltip(spec.name + (spec.description.isNotEmpty() ? " - " + spec.description : juce::String()));
}

void PixelKnob::mouseDown(const juce::MouseEvent& e)
{
    lastMouse = dragMouse = e.position;
    juce::Slider::mouseDown(e);
}

void PixelKnob::mouseDrag(const juce::MouseEvent& e)
{
    // Only each step's movement is scaled, so pressing or letting go of Shift mid-drag never makes the knob jump.
    const auto step = e.position - lastMouse;
    lastMouse = e.position;
    dragMouse += e.mods.isShiftDown() ? step * fineDragScale : step;
    juce::Slider::mouseDrag(e.withNewPosition(dragMouse));
}

// With a rest position, value 0 is drawn and dragged from there. Back on that spot (within half a pixel of travel, so a
// plain click changes nothing) it is 0 again; everywhere else the value is the position, never 0.
double PixelKnob::valueToProportionOfLength(double value)
{
    return spec.restPosition && value < 0.0005 ? spec.restPosition() : juce::Slider::valueToProportionOfLength(value);
}

double PixelKnob::proportionOfLengthToValue(double proportion)
{
    if (! spec.restPosition) return juce::Slider::proportionOfLengthToValue(proportion);
    return std::abs(proportion - spec.restPosition()) < 0.5 / 220.0 ? 0.0 : juce::jmax(0.001, juce::Slider::proportionOfLengthToValue(proportion));
}

void PixelKnob::setCharacter(int c)
{
    if (c == character) return;
    character = c;
    repaint();
}

void PixelKnob::paint(juce::Graphics& g)
{
    const auto& pal = paletteFor(character);
    const float r = spec.radius;
    const juce::Point<float> c = spec.layout == Layout::output ? juce::Point<float>(r + 10.0f, std::round(getHeight() * 0.5f))
                                                              : juce::Point<float>(std::round(getWidth() * 0.5f), spec.centreY);

    // The dial, one bitmap pixel per UI unit, scaled without smoothing.
    const auto dial = renderDial98(character, r, static_cast<float>(valueToProportionOfLength(getValue())));
    g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
    g.setOpacity(1.0f);
    g.drawImage(dial, juce::Rectangle<float>(static_cast<float>(dial.getWidth()), static_cast<float>(dial.getHeight())).withCentre(c));

    const auto valueText = spec.format ? spec.format(getValue()) : juce::String(getValue(), 2);
    const auto valueInk = character==3?approvedHoloColour(paletteFor(2).accent.darker(.6f)):pal.accent.darker(.6f);
    if (spec.layout == Layout::mixer)
    {
        const float w = static_cast<float>(getWidth());
        if (spec.big)
            drawText(g, spec.name, { 0.0f, 10.0f, w, 16.0f }, pixelFont(16.0f, true), juce::Colours::black, juce::Justification::centred);
        else
            drawText(g, spec.name, { 0.0f, spec.nameY, w, 10.0f }, pixelFont(8.0f, true), juce::Colours::black, juce::Justification::centred);
        const float boxW = spec.big ? 68.0f : juce::jmin(58.0f, w - 4.0f);     // small boxes keep a gap between them
        const juce::Rectangle<float> box { std::round((w - boxW) * 0.5f), spec.boxY, boxW, spec.boxH };
        sunken(g, box);
        drawValue(g, valueText, box, valueInk, spec.valueSize, spec.big ? 10.0f : 4.0f);     // ATTACK's "620 MS" keeps clear of the frame
    }
    else
    {
        const float x = c.x + r + 12.0f;
        drawText(g, spec.name, { x, 4.0f, getWidth() - x, 14.0f }, pixelFont(9.0f, true), juce::Colours::black);
        const juce::Rectangle<float> box { x, 20.0f, juce::jmin(84.0f, getWidth() - x - 2.0f), 22.0f };
        sunken(g, box);
        drawValue(g, valueText, box, valueInk);
    }
}
}
