#pragma once

#include <JuceHeader.h>

#include "Pace.h"
#include "RoomMotion.h"
#include "Style.h"

namespace phoqer::ui
{
// The dark line on the seal's picture: SPACE's room and how much of it. A click opens the room in the picture's place:
// its name between two arrows takes the window's title bar, and the dark strip holds SPACE, LENGTH, TONE, WIDTH and DUCK
// in one row. Values change by dragging up or down, a double-click sets one back, as with the knobs. The strip never
// changes its colour, only the arrow turns.
class RoomView98 final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    RoomView98(juce::AudioProcessorValueTreeState&, std::function<Sung()> listen);     // listen: what sounds right now

    void place(juce::Rectangle<int> titleBar, juce::Rectangle<int> picture);     // both in the parent's own coordinates
    bool isOpen() const noexcept { return open; }
    void setOpen(bool);
    int room() const;
    // Each UI frame: follows the host, presets and undo, and lets the open room move. now runs in seconds; load is how much
    // of its time the sound needs (1 = all of it).
    void refresh(int character, double now, double load);
    RoomMotion::Amount movement() const;            // VIEW > ROOM MOVEMENT, and on AUTO what this PC can take
    const RoomMotion& motion() const noexcept { return moving; }
    double cost() const noexcept { return share; }  // the last second's drawing, as a share of the whole PC

    bool hitTest(int x, int y) override;
    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    enum class Part { none, toggle, previous, next, space, length, tone, width, duck };
    juce::Rectangle<float> area(Part) const;        // public for the checks

private:
    Part partAt(juce::Point<float>) const;
    juce::RangedAudioParameter* parameterOf(Part) const;
    juce::String textOf(Part) const;
    static void change(juce::RangedAudioParameter&, float value);     // 0..1, as one step for undo
    void step(int delta);
    void timerCallback() override;                  // 60 times a second while a room is open, 30 in the small version: the mouth opens with the note, not a moment later
    void move(double now, RoomMotion::Amount);
    void watch(bool quiet, double load);            // once a second: does the PC keep up with the moving room?

    juce::AudioProcessorValueTreeState& state;
    juce::Rectangle<float> titleBar, frame;         // the window's title bar and the picture, in here
    std::function<Sung()> listen;
    RoomMotion moving;
    Pace pace;
    double movedAt = 0.0, secondFrom = 0.0, lastFrame = 0.0, ownTime = 0.0, share = 0.0;     // milliseconds, except movedAt and share
    int frames = 0, goodSeconds = 0;
    bool savesPower = false;                        // the battery saver is on, or the system shows no animations
    juce::String shownTexts;
    int character = 0;
    bool open = false;
    Part held = Part::none;
    float heldFrom = 0.0f, travel = 0.0f, lastY = 0.0f;
    bool dragging = false, turned = false;          // turned: this click opened or closed the room
};
}
