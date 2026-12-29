#pragma once

#include <JuceHeader.h>

// PHOQER's "Pure 98" editor.
// Shared palette, fonts and Win98 drawing helpers.
namespace phoqer::ui
{
// Per-character palette: synthwave colours on classic Win98 material.
struct Palette
{
    juce::Colour accent;      // title bars, selections, LEDs, traces
    juce::Colour secondary;   // highlight partner of the accent
    juce::Colour sky;         // desktop and darkest bitmap tone
};

juce::Colour approvedHoloColour(juce::Colour source, bool pinkEnd = false) noexcept;
// KYRAX's colours, the website wordmark's: violet to rose, then cream. Every KYRAX colour comes from this list.
inline constexpr juce::uint32 kyraxStops[] { 0xff9660ff, 0xffb057e7, 0xffca4ed0, 0xffe545b8, 0xffff6db8, 0xfff1588e, 0xffe4757d, 0xffe4e2a2 };
inline constexpr int kyraxRose = 6, kyraxCream = 7;
juce::Colour kyraxRamp(float t) noexcept;     // KYRAX knob arcs: violet to rose
const Palette& paletteFor(int character) noexcept;     // 0 burp, 1 squeal, 2 groan

namespace win98
{
inline const juce::Colour face { 0xffc0c0c0 }, light { 0xffffffff }, shadow { 0xff808080 }, dark { 0xff0a0a0a };
}

struct Fonts
{
    juce::Typeface::Ptr pixel, pixelBold, logo, roboto;
    static const Fonts& get();
};

constexpr float crispPixelPoints = 8.0f;     // the pixel font's own grid: small text is set at exactly this
juce::Font pixelFont(float height, bool bold = false);
juce::Font logoFont(float height);

void bevel(juce::Graphics&, juce::Rectangle<float>, bool raised);
void button98(juce::Graphics&, juce::Rectangle<float>, bool pressed);
void sunken(juce::Graphics&, juce::Rectangle<float>, juce::Colour fill = juce::Colours::white);

// Draws a Win98 window (frame and title bar) and returns its client area. Caption buttons are real
// components (TitleButton98), placed by the editor only where they do something.
inline constexpr float defaultTitleHeight = 16.0f;
juce::Rectangle<float> windowTitleBar(juce::Rectangle<float> bounds, float titleHeight = defaultTitleHeight) noexcept;
// The title bar fades between the voice's two colours, as Win98's did: bright on the main window (active),
// deeper and dimmer on the windows inside it.
juce::Rectangle<float> window98(juce::Graphics&, juce::Rectangle<float> bounds, const juce::String& title,
                                const Palette& palette, bool active, float titleHeight = defaultTitleHeight);
juce::Rectangle<float> windowClient(juce::Rectangle<float> bounds, float titleHeight = defaultTitleHeight) noexcept;

// Status bar fields in the crisp 8 px pixel font. The last field can take another colour (the update notice).
void statusBar(juce::Graphics&, juce::Rectangle<float>, const juce::StringArray& fields, juce::Colour lastColour = juce::Colours::black);
// The same fields with nothing to show: what each is for, in Win98's grey text.
void emptyStatusBar(juce::Graphics&, juce::Rectangle<float>, const juce::StringArray& names);
// The voice's top title bar colour at t (0 left .. 1 right): the UPDATE.EXE disk wears it top to bottom.
juce::ColourGradient titleBarGradient(const Palette&, juce::Rectangle<float> bar, bool active);     // what window98 fills its title bar with
juce::Colour titleBarColour(int character, float t) noexcept;
// The ink of the numbers in the knob boxes, per voice.
juce::Colour valueInkFor(int character) noexcept;

void drawText(juce::Graphics&, const juce::String&, juce::Rectangle<float>, const juce::Font&, juce::Colour,
              juce::Justification = juce::Justification::centredLeft);

// Win98 look for the parts JUCE draws itself: popup menus, tooltips and the window's size grip.
// Menu items whose IDs fall in the radio range show a dot when ticked (one-of-several); any other
// ticked item shows a checkmark (on/off).
class Win98LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    static constexpr int radioIdFirst = 2000, radioIdLast = 2999;

    Win98LookAndFeel();
    void setCharacter(int c) noexcept { character = c; }

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackgroundWithOptions(juce::Graphics&, int width, int height, const juce::PopupMenu::Options&) override;
    void drawPopupMenuItemWithOptions(juce::Graphics&, const juce::Rectangle<int>& area, bool isHighlighted,
                                      const juce::PopupMenu::Item&, const juce::PopupMenu::Options&) override;
    void getIdealPopupMenuItemSizeWithOptions(const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                              int& idealWidth, int& idealHeight, const juce::PopupMenu::Options&) override;
    int getPopupMenuBorderSizeWithOptions(const juce::PopupMenu::Options&) override { return 4; }

    juce::Rectangle<int> getTooltipBounds(const juce::String& text, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip(juce::Graphics&, const juce::String& text, int width, int height) override;

    void drawCornerResizer(juce::Graphics&, int width, int height, bool isMouseOver, bool isMouseDragging) override;

    // METRO.EXE's controls: a Win98 track slider, drop-down list and check box.
    void drawLinearSlider(juce::Graphics&, int x, int y, int width, int height, float sliderPos, float minPos, float maxPos,
                          juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius(juce::Slider&) override { return 5; }
    void drawComboBox(juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY, int buttonW, int buttonH,
                      juce::ComboBox&) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    void drawLabel(juce::Graphics&, juce::Label&) override;     // through drawText, so pixel text lands on whole pixels
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

private:
    int character = 0;
};

// Glyphs for the five behaviour modes (CALL, HONK, BARK, WAIL, MURMUR).
juce::Path modeGlyph(int mode, juce::Rectangle<float> area);

float hash(int x, int y) noexcept;
}
