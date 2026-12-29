#include "RoomView98.h"

#include "../RoomReverb.h"
#include "Knob.h"
#include "Settings.h"

#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#elif JUCE_MAC
 #include <objc/message.h>
 #include <objc/runtime.h>
#endif

namespace phoqer::ui
{
namespace
{
constexpr float lineHeight = 15.0f, tableHeight = 26.0f, tableArrow = 16.0f;
const juce::Colour stripColour { juce::Colour(10, 2, 6).withAlpha(0.74f) }, softText { 196, 192, 206 }, divider { 92, 84, 98 };
constexpr RoomView98::Part values[] { RoomView98::Part::space, RoomView98::Part::length, RoomView98::Part::tone, RoomView98::Part::width, RoomView98::Part::duck };
const char* const valueNames[] { "SPACE", "LENGTH", "TONE", "WIDTH", "DUCK" };

juce::Font lineFont() { return pixelFont(crispPixelPoints); }
juce::Font titleFont() { return pixelFont(10.0f, true); }
float textWidth(const juce::String& t, const juce::Font& font) { return juce::GlyphArrangement::getStringWidth(font, t); }

#if JUCE_MAC
bool macSays(const char* className, const char* theOne, const char* question)     // no, where this macOS doesn't know the question
{
    const auto type = reinterpret_cast<id>(objc_getClass(className));
    const auto one = type != nullptr ? reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(type, sel_registerName(theOne)) : nullptr;
    const auto asked = sel_registerName(question);
    return one != nullptr && class_respondsToSelector(object_getClass(one), asked) && reinterpret_cast<BOOL (*)(id, SEL)>(objc_msgSend)(one, asked);
}
#endif

bool wantsLessMovement()     // the battery is being saved, or the system is set to show no animations
{
   #if JUCE_WINDOWS
    SYSTEM_POWER_STATUS power {};
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    return animations == FALSE || (GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1);
   #elif JUCE_MAC
    return macSays("NSProcessInfo", "processInfo", "isLowPowerModeEnabled") || macSays("NSWorkspace", "sharedWorkspace", "accessibilityDisplayShouldReduceMotion");
   #else
    return false;
   #endif
}

void triangle(juce::Graphics& g, float x, float y, int direction)     // 0 left, 1 right, 2 down; the 5 px arrows of the preset box
{
    juce::Path shape;     // one shape: separate rectangles show seams at zooms like 150 %
    for (int k = 0; k < 5; ++k)
    {
        const auto f = static_cast<float>(k);
        if (direction == 2) shape.addRectangle(x + f, y - 2.0f + f, 9.0f - 2.0f * f, 1.0f);
        else shape.addRectangle(direction == 0 ? x + f : x + 4.0f - f, y - f, 1.0f, 1.0f + 2.0f * f);
    }
    g.setColour(juce::Colours::white);
    g.fillPath(shape);
}
}

RoomView98::RoomView98(juce::AudioProcessorValueTreeState& s, std::function<Sung()> l) : state(s), listen(std::move(l))
{
    setComponentID("roomView");
}

int RoomView98::room() const { return juce::roundToInt(state.getRawParameterValue("room")->load()); }

void RoomView98::place(juce::Rectangle<int> bar, juce::Rectangle<int> pictureArea)
{
    const auto whole = bar.getUnion(pictureArea);
    titleBar = (bar - whole.getPosition()).toFloat();
    frame = (pictureArea - whole.getPosition()).toFloat();
    setBounds(whole);
}

void RoomView98::setOpen(bool shouldBeOpen)
{
    if (open == shouldBeOpen) return;
    open = shouldBeOpen;
    if (open)
    {
        // A PC that was too slow the last time starts gently; after ten seconds, or when the room is opened again, it tries the full movement.
        static bool opened = false;
        pace.open(! std::exchange(opened, true) && UiSettings::get().roomsWereSlow());
        frames = goodSeconds = 0;
        ownTime = secondFrom = 0.0;
        savesPower = wantsLessMovement();
        moving.load(juce::jlimit(0, 3, room()), juce::jlimit(0, 3, character), false);
    }
    else { stopTimer(); moving.clear(); }
    repaint();
}

juce::RangedAudioParameter* RoomView98::parameterOf(Part p) const
{
    switch (p)
    {
        case Part::space:  return state.getParameter("space");
        case Part::length: return state.getParameter("roomLength");
        case Part::tone:   return state.getParameter("roomTone");
        case Part::width:  return state.getParameter("roomWidth");
        case Part::duck:   return state.getParameter("roomDuck");
        default:           return nullptr;
    }
}

juce::String RoomView98::textOf(Part p) const
{
    auto* parameter = parameterOf(p);
    if (parameter == nullptr) return {};
    const float v = parameter->convertFrom0to1(parameter->getValue());
    if (p == Part::length) return juce::String(RoomReverb::seconds(room(), v, state.getRawParameterValue("space")->load()), 1) + " S";
    const auto percent = juce::String(juce::roundToInt(v * 100.0f));
    if (p == Part::tone) return v > 0.0f ? "+" + percent : percent;
    return percent + "%";
}

juce::Rectangle<float> RoomView98::area(Part p) const
{
    const auto line = frame.withTop(frame.getBottom() - lineHeight), table = frame.withTop(frame.getBottom() - tableHeight);
    if (! open)
    {
        const float amount = textWidth("SPACE " + textOf(Part::space), lineFont());
        return p == Part::space ? line.withX(line.getRight() - 22.0f - amount).withWidth(amount + 6.0f) : p == Part::toggle ? line : juce::Rectangle<float>();
    }
    if (p == Part::previous) return titleBar.withWidth(13.0f);
    if (p == Part::next) return titleBar.withX(titleBar.getX() + 13.0f).withWidth(textWidth(RoomReverb::name(room()), titleFont()) + 15.0f);     // the name steps on too
    if (p == Part::toggle) return table.withLeft(table.getRight() - tableArrow);
    const float column = (table.getWidth() - 2.0f - tableArrow) / static_cast<float>(std::size(values));
    for (size_t i = 0; i < std::size(values); ++i)
        if (values[i] == p) return table.withX(table.getX() + 2.0f + static_cast<float>(i) * column).withWidth(column);
    return {};
}

RoomView98::Part RoomView98::partAt(juce::Point<float> at) const
{
    for (auto p : { Part::previous, Part::next, Part::space, Part::length, Part::tone, Part::width, Part::duck, Part::toggle })
        if (area(p).contains(at)) return p;
    return Part::none;
}

bool RoomView98::hitTest(int x, int y)
{
    const auto at = juce::Point<int>(x, y).toFloat();
    return open ? titleBar.contains(at) || frame.contains(at) : area(Part::toggle).contains(at);
}

RoomMotion::Amount RoomView98::movement() const
{
    switch (UiSettings::get().roomMovement())
    {
        case 1:  return RoomMotion::Amount::full;
        case 2:  return RoomMotion::Amount::minimal;
        case 3:  return RoomMotion::Amount::off;
        default: return savesPower || pace.level == Pace::minimal ? RoomMotion::Amount::minimal : RoomMotion::Amount::full;
    }
}

void RoomView98::watch(bool quiet, double load)
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastFrame > 1000.0) { secondFrom = now; frames = 0; ownTime = 0.0; }     // just opened, minimised or behind a dialog: that second says nothing
    lastFrame = now;
    ++frames;
    const double passed = now - secondFrom;
    if (passed < 1000.0) return;
    constexpr double withTheSystem = 2.0;     // Windows' own part of the drawing comes on top of what can be timed here
    const auto before = pace.level;
    share = withTheSystem * ownTime / passed / juce::SystemStats::getNumCpus();
    pace.second(share, juce::jmin(1.0, 1000.0 * frames / (30.0 * passed)), quiet && ! juce::Component::isMouseButtonDownAnywhere(), load > 0.9);
    goodSeconds = pace.level == Pace::full ? goodSeconds + 1 : 0;
    if (before == Pace::full && pace.level == Pace::minimal) UiSettings::get().setRoomsWereSlow(true);
    else if (goodSeconds == 15) UiSettings::get().setRoomsWereSlow(false);
    savesPower = wantsLessMovement();
    secondFrom = now;
    frames = 0;
    ownTime = 0.0;
}

void RoomView98::move(double now, RoomMotion::Amount amount)
{
    movedAt = now;
    const auto clock = juce::Time::getCurrentTime();
    const float ring = RoomReverb::seconds(juce::jlimit(0, 3, room()), state.getRawParameterValue("roomLength")->load(), state.getRawParameterValue("space")->load());
    const auto sung = listen();
    const auto dots = moving.advance({ now, sung.loud, ring, clock.getHours() * 60 + clock.getMinutes(), sung.calls, sung.velocity }, amount);
    if (! dots.isEmpty()) repaint((dots.toFloat() * 0.5f + frame.getPosition()).expanded(3.0f).getSmallestIntegerContainer());     // the smoothing reaches that far around a dot
}

void RoomView98::timerCallback()
{
    const auto amount = movement();
    if (! open || ! isShowing() || amount == RoomMotion::Amount::off) { stopTimer(); return; }
    const auto from = juce::Time::getHighResolutionTicks();
    move(juce::Time::getMillisecondCounterHiRes() * 0.001, amount);
    ownTime += 1000.0 * juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - from);
}

void RoomView98::refresh(int c, double now, double load)
{
    const bool changed = std::exchange(character, c) != c;
    const int r = juce::jlimit(0, 3, room()), seal = juce::jlimit(0, 3, c);
    juce::String texts = RoomReverb::name(r);
    for (auto p : values) texts << '|' << textOf(p);
    if (texts != shownTexts || changed) { shownTexts = texts; repaint(); }
    if (! open) return;
    const auto from = juce::Time::getHighResolutionTicks();
    moving.load(r, seal, false);
    const auto amount = movement();
    if (! isTimerRunning() && std::abs(now - movedAt) > 0.095) move(now, amount);     // off: ten times a second is enough
    const int rate = amount == RoomMotion::Amount::full ? 60 : 30;     // the seal sings in the small version too
    if (amount != RoomMotion::Amount::off && isShowing() && getTimerInterval() != 1000 / rate) startTimerHz(rate);
    ownTime += 1000.0 * juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - from);
    watch(listen().loud <= 0.0f, load);
}

void RoomView98::paint(juce::Graphics& g)
{
    const juce::String name = RoomReverb::name(room());
    if (! open)
    {
        const auto font = lineFont();
        const auto line = area(Part::toggle), words = line.withTrimmedBottom(1.0f);     // an even height keeps the letters on whole pixels, level with the arrow
        g.setColour(stripColour);
        g.fillRect(line);
        drawText(g, name, words.withTrimmedLeft(6.0f), font, juce::Colours::white, juce::Justification::centredLeft);
        drawText(g, "SPACE " + textOf(Part::space), words.withTrimmedRight(18.0f), font, juce::Colours::white, juce::Justification::centredRight);
        triangle(g, line.getRight() - 12.0f, std::floor(line.getCentreY()), 1);
        return;
    }
    const auto began = juce::Time::getHighResolutionTicks();
    if (g.clipRegionIntersects(titleBar.getSmallestIntegerContainer()))     // the words only when they are really drawn again: most of the time it is just the picture that moves
    {
        g.setGradientFill(titleBarGradient(paletteFor(character), titleBar, false));     // as dark as the other windows inside
        g.fillRect(titleBar);
        drawText(g, name, titleBar.withTrimmedLeft(15.0f), titleFont(), juce::Colours::white);
        triangle(g, titleBar.getX() + 5.0f, titleBar.getY() + 7.0f, 0);     // level with the letters, and 6 px from them on both sides
        triangle(g, titleBar.getX() + 20.0f + std::ceil(textWidth(name, titleFont())), titleBar.getY() + 7.0f, 1);
    }

    g.setColour(juce::Colours::black);
    g.fillRect(frame);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImage(moving.picture(), frame);
    const auto table = frame.withTop(frame.getBottom() - tableHeight);
    if (g.clipRegionIntersects(table.getSmallestIntegerContainer()))
    {
        const auto font = lineFont();
        g.setColour(stripColour);
        g.fillRect(table);
        for (size_t i = 0; i < std::size(values); ++i)
        {
            const auto cell = area(values[i]);
            drawText(g, valueNames[i], cell.withHeight(11.0f).translated(0.0f, 2.0f), font, softText, juce::Justification::centred);
            drawText(g, textOf(values[i]), cell.withHeight(11.0f).translated(0.0f, 12.5f), font, juce::Colours::white, juce::Justification::centred);
            if (i == 0) continue;
            g.setColour(divider);
            g.fillRect(std::round(cell.getX()), cell.getY() + 5.0f, 1.0f, 16.0f);
        }
        triangle(g, table.getRight() - 13.0f, table.getY() + 13.0f, 2);     // in the middle, as the dividers
    }
    ownTime += 1000.0 * juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - began);
}

void RoomView98::change(juce::RangedAudioParameter& p, float value)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost(p.convertTo0to1(p.convertFrom0to1(juce::jlimit(0.0f, 1.0f, value))));
    p.endChangeGesture();
}

void RoomView98::step(int delta)
{
    auto& p = *state.getParameter("room");
    change(p, p.convertTo0to1(static_cast<float>((room() + delta + RoomReverb::count) % RoomReverb::count)));
}

void RoomView98::mouseMove(const juce::MouseEvent& e)
{
    const auto p = partAt(e.position);
    setMouseCursor(parameterOf(p) != nullptr ? juce::MouseCursor::UpDownResizeCursor
                   : p == Part::none ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    setTooltip(p == Part::space ? "SPACE: HOW MUCH OF THE ROOM. DRAG UP / DOWN"
             : p == Part::length ? "LENGTH: HOW LONG THE ROOM RINGS. DRAG UP / DOWN"
             : p == Part::tone ? "TONE: DARK TO BRIGHT. DRAG UP / DOWN"
             : p == Part::width ? "WIDTH: HOW WIDE THE ROOM IS. DRAG UP / DOWN"
             : p == Part::duck ? "DUCK: THE ROOM STEPS BACK WHILE THE SEAL SINGS. DRAG UP / DOWN"
             : p == Part::previous || p == Part::next ? "ANOTHER ROOM"
             : p == Part::toggle ? (open ? "BACK TO THE SEAL" : "OPEN THE ROOM") : "");
}

void RoomView98::mouseDown(const juce::MouseEvent& e)
{
    held = e.mods.isPopupMenu() ? Part::none : partAt(e.position);
    dragging = false;
    if (e.getNumberOfClicks() < 2) turned = false;
    travel = 0.0f;
    lastY = e.position.y;
    if (auto* p = parameterOf(held)) heldFrom = p->getValue();
}

void RoomView98::mouseDrag(const juce::MouseEvent& e)
{
    auto* p = parameterOf(held);
    if (p == nullptr) return;
    const float moved = std::exchange(lastY, e.position.y) - e.position.y;     // as the knobs: 220 px from end to end, Shift for exact values
    travel += e.mods.isShiftDown() ? moved * PixelKnob::fineDragScale : moved;
    if (! dragging)
    {
        if (std::abs(e.getDistanceFromDragStartY()) < 3) return;
        dragging = true;
        p->beginChangeGesture();
    }
    p->setValueNotifyingHost(p->convertTo0to1(p->convertFrom0to1(juce::jlimit(0.0f, 1.0f, heldFrom + travel / 220.0f))));
}

void RoomView98::mouseUp(const juce::MouseEvent& e)
{
    const auto was = std::exchange(held, Part::none);
    if (std::exchange(dragging, false)) { parameterOf(was)->endChangeGesture(); return; }
    if (partAt(e.position) != was) return;
    if (was == Part::previous) step(-1);
    else if (was == Part::next) step(1);
    else if (was == Part::toggle || (was == Part::space && ! open)) { turned = true; setOpen(! open); }
}

void RoomView98::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (auto* p = parameterOf(partAt(e.position)); p != nullptr && ! turned) change(*p, p->getDefaultValue());
}

void RoomView98::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (auto* p = parameterOf(partAt(e.position)); p != nullptr && ! dragging)
        change(*p, p->getValue() + 0.15f * (wheel.isReversed ? -wheel.deltaY : wheel.deltaY));
}
}
