// The menu bar's menus and what they do: presets, undo, reset and randomise, keys, zoom, panic, copy and paste.
#include "EditorShared.h"

namespace phoqer::ui
{
// ------------------------------------------------------------------------------------------ MENUS

void PhoqerView::addPresetItems(juce::PopupMenu& menu)
{
    presets.refresh();
    const auto& all = presets.all();
    for (size_t i = 0; i < all.size(); ++i)
    {
        const int index = static_cast<int>(i);
        if (index > 0 && ! presets.isBuiltIn(index) && presets.isBuiltIn(index - 1)) menu.addSeparator();    // your own presets
        addItem(menu, PresetLibrary::numbered(index, all[i].name), presetIdFirst + index, true, index == presets.currentIndex(), {},
                [this, index] { loadPreset(index); });
    }
}

juce::PopupMenu PhoqerView::buildMenu(int index)
{
    juce::PopupMenu m;
    int id = 1;
    const auto keys = [this](const char* letter) { return isStandalone() ? PHOQER_CMD "+" + juce::String(letter) : juce::String(); };
    switch (index)
    {
        case 0:    // EDIT
            addItem(m, "UNDO", id++, history.canUndo(), false, keys("Z"), [this] { history.undo(); });
            addItem(m, "REDO", id++, history.canRedo(), false, keys("Y"), [this] { history.redo(); });
            m.addSeparator();
            addItem(m, "RESET ALL KNOBS", id++, true, false, {}, [this] { resetKnobs(); });
            addItem(m, "RANDOMIZE KNOBS", id++, true, false, {}, [this] { randomizeKnobs(); });
            addItem(m, "REVERT TO PRESET", id++, presets.isDirty(), false, {},
                    [this] { history.performAsOne([this] { presets.revert(); }); });
            m.addSeparator();
            addItem(m, "COPY SETTINGS", id++, true, false, {}, [this] { copySettings(); });
            addItem(m, "PASTE SETTINGS", id++, true, false, {}, [this] { pasteSettings(); });
            break;

        case 1:    // VIEW
        {
            const float zoom = currentZoom ? currentZoom() : 1.0f;
            for (int z = 0; z < static_cast<int>(std::size(zoomSteps)); ++z)
            {
                const float step = zoomSteps[z];
                addItem(m, "ZOOM " + juce::String(juce::roundToInt(step * 100.0f)) + "%", zoomIdFirst + z, true,
                        std::abs(zoom - step) < 0.005f, {}, [this, step] { if (onZoom) onZoom(step); });
            }
            addItem(m, "FIT TO SCREEN", id++, true, false, {}, [this] { if (onFitToScreen) onFitToScreen(); });
            m.addSeparator();
            addItem(m, "START IN FULL SCREEN", id++, windowControls.toggleFullscreen != nullptr, UiSettings::get().startFullscreen(), {},
                    [] { UiSettings::get().setStartFullscreen(! UiSettings::get().startFullscreen()); });
            m.addSeparator();
            addItem(m, "KEYS.EXE", id++, true, showKeys, {}, [this] { toggleKeys(); });
            juce::PopupMenu movement;
            const char* const amounts[] { "AUTO", "FULL", "MINIMAL", "OFF" };
            for (int k = 0; k < 4; ++k)
                addItem(movement, amounts[k], Win98LookAndFeel::radioIdFirst + 70 + k, true, k == UiSettings::get().roomMovement(), {}, [k] { UiSettings::get().setRoomMovement(k); });
            m.addSubMenu("ROOM MOVEMENT", movement);
            break;
        }

        case 2:    // PRESET
            addItem(m, "SAVE PRESET...", id++, true, false, keys("S"), [this] { showSavePreset(); });
            addItem(m, "OPEN PRESET...", id++, true, false, keys("O"), [this] { showOpenPreset(); });
            addItem(m, "INIT", id++, true, false, {}, [this] { loadPreset(0); });
            m.addSeparator();
            addPresetItems(m);
            break;

        case 3:    // TOOLS: how the keys play, PANIC, and the audio setup last
            addItem(m, monoOn() ? "PLAY: MONO" : "PLAY: POLY", id++, true, false, isStandalone() ? "M" : "", [this] { toggleMono(); });
            m.addSubMenu("BEND RANGE", choiceMenu("bendRange", { "\xc2\xb1" "2 SEMITONES", "\xc2\xb1" "7 SEMITONES", "\xc2\xb1" "12 SEMITONES", "\xc2\xb1" "24 SEMITONES" },
                                                  Win98LookAndFeel::radioIdFirst + 50));
            m.addSubMenu("MOD WHEEL", choiceMenu("modTarget", { "TIDE", "VOWEL", "BARK", "AIR" }, Win98LookAndFeel::radioIdFirst + 60));
            m.addSeparator();
            addItem(m, "PANIC (ALL NOTES OFF)", id++, true, false, {}, [this] { panic(); });
            m.addSeparator();
            addItem(m, "AUDIO/MIDI SETUP...", id++, windowControls.audioSettings != nullptr, false, {},
                    [this] { if (windowControls.audioSettings) windowControls.audioSettings(); });
            break;

        case 4:    // HELP
            addItem(m, "KEYBOARD SHORTCUTS...", id++, true, false, {}, [this] { showShortcuts(); });
            addItem(m, "CONTROLS GUIDE...", id++, true, false, {}, [this] { showGuide(); });
            m.addSeparator();
            addItem(m, "VISIT GITHUB...", id++, true, false, {},
                    [] { juce::URL("https://github.com/lew0nn/phoqer").launchInDefaultBrowser(); });
            addItem(m, "LICENCES...", id++, true, false, {}, [this] { showLicences(); });
            m.addSeparator();
            addItem(m, "CHECK FOR UPDATES...", id++, ! checkingUpdates, false, {}, [this] { checkForUpdates(true); });
            addItem(m, "CHECK EVERY DAY", id++, true, UiSettings::get().checkUpdatesDaily(), {},
                    [] { UiSettings::get().setCheckUpdatesDaily(! UiSettings::get().checkUpdatesDaily()); });
            m.addSeparator();
            addItem(m, "ABOUT PHOQER...", id++, true, false, {}, [this] { showAbout(); });
            break;

        default: break;
    }
    return m;
}

void PhoqerView::showMenu(int index)
{
    if (dialog != nullptr || ! juce::isPositiveAndBelow(index, MenuBar98::itemCount)) return;
    auto menu = buildMenu(index);
    const auto title = menuBar.itemBounds(index);
    showPopup(menu, title.translated(static_cast<float>(menuBar.getX()), static_cast<float>(menuBar.getY())), index);
}

// Drops a menu down from an area of this view. The target component makes the menu scale with the zoom.
void PhoqerView::showPopup(juce::PopupMenu& menu, juce::Rectangle<float> target, int menuIndex)
{
    releaseQwertyNotes();
    menu.setLookAndFeel(&lookAndFeel);
    menuBar.setOpenIndex(menuIndex);
    const auto screenArea = localAreaToGlobal(target.toNearestInt());
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withTargetScreenArea(screenArea)
                                                 .withMinimumWidth(140),
                       [safe = juce::Component::SafePointer<PhoqerView>(this)](int)
                       {
                           if (safe != nullptr) safe->menuBar.setOpenIndex(-1);
                       });
}

// WAIL BEND, HONK SPEED, BARK SPEED: click the mood again while it is on, or right-click it: its panel opens beside the button (or closes).
void PhoqerView::showMoodPanel(MoodPanel98& panel, int mood)
{
    if (panel.isVisible()) { panel.close(); return; }
    releaseQwertyNotes();
    auto* button = modeButtons[static_cast<size_t>(mood)].get();
    panel.open(button->getBounds(), button);
}

// ---------------------------------------------------------------------------------------- ACTIONS
void PhoqerView::resetKnobs()
{
    history.performAsOne([this]
    {
        for (const auto* id : { "boom", "air", "bark", "space", "attack", "release", "vowel", "detune", "tide", "glide", "output",
                                "room", "roomLength", "roomTone", "roomWidth", "roomDuck" })
        {
            auto& p = parameterFor(processor.getParameters(), id);
            p.beginChangeGesture();
            p.setValueNotifyingHost(p.getDefaultValue());
            p.endChangeGesture();
        }
    });
}

void PhoqerView::randomizeKnobs()
{
    history.performAsOne([this]
    {
        auto& random = juce::Random::getSystemRandom();
        for (const auto* id : soundKnobs)
        {
            auto& p = parameterFor(processor.getParameters(), id);
            p.beginChangeGesture();
            p.setValueNotifyingHost(random.nextFloat());
            p.endChangeGesture();
        }
    });
}

void PhoqerView::loadPreset(int index)
{
    history.performAsOne([this, index] { presets.load(index); });
}

void PhoqerView::stepPreset(int delta)
{
    presets.refresh();
    const int count = static_cast<int>(presets.all().size());
    if (count == 0) return;
    const int from = presets.currentIndex() < 0 ? (delta > 0 ? -1 : 0) : presets.currentIndex();
    loadPreset(((from + delta) % count + count) % count);
}

void PhoqerView::toggleKeys()
{
    showKeys = ! showKeys;
    UiSettings::get().setShowKeys(showKeys);
    if (! showKeys) releaseQwertyNotes();
    piano.setVisible(showKeys);
    setSize(width, baseHeight());
    chrome = {};
    repaint();
    if (onLayoutChanged) onLayoutChanged();
}

bool PhoqerView::monoOn() const
{
    return processor.getParameters().getRawParameterValue("mono")->load() >= 0.5f;
}

// A submenu of a choice setting's options, the current one with a dot.
juce::PopupMenu PhoqerView::choiceMenu(const char* paramId, std::initializer_list<const char*> names, int firstId)
{
    juce::PopupMenu sub;
    const int current = juce::roundToInt(processor.getParameters().getRawParameterValue(paramId)->load());
    int k = 0;
    for (const auto* name : names)
    {
        addItem(sub, juce::String::fromUTF8(name), firstId + k, true, k == current, {}, [this, paramId, k]
        {
            auto& p = parameterFor(processor.getParameters(), paramId);
            p.beginChangeGesture();
            p.setValueNotifyingHost(p.convertTo0to1(static_cast<float>(k)));
            p.endChangeGesture();
        });
        ++k;
    }
    return sub;
}

void PhoqerView::toggleMono()
{
    auto& p = parameterFor(processor.getParameters(), "mono");
    p.beginChangeGesture();
    p.setValueNotifyingHost(monoOn() ? 0.0f : 1.0f);
    p.endChangeGesture();
}

void PhoqerView::panic()
{
    releaseQwertyNotes();
    processor.getKeyboardState().allNotesOff(0);
    processor.panic();
}

// A sound as one line of text, to paste into a message and back: "PHOQER character=0 behavior=2 boom=0.750 ...".
// Drawn ARP steps and KYRAX (only which one it is, never the voice itself) come after the knobs.
juce::String PhoqerView::settingsText() const
{
    const auto sound = presets.capture({});
    juce::String text = "PHOQER";
    for (const auto& id : PresetLibrary::parameterIds())
        if (const auto v = sound.values.find(id); v != sound.values.end())
            text << " " << id << "=" << juce::String(v->second, 3);
    if (sound.arpLanes != PhoqerAudioProcessor::canonicalArpLanes({})) text << " arpLanes=" << sound.arpLanes;
    if (static_cast<bool>(juce::JSON::parse(sound.voiceSelection)["selected"])) text << " voice=" << juce::Base64::toBase64(sound.voiceSelection);
    return text;
}

void PhoqerView::copySettings()
{
    juce::SystemClipboard::copyTextToClipboard(settingsText());
    showMessage("COPY SETTINGS", { "THE SOUND IS ON THE CLIPBOARD.", "~PASTE IT IN A MESSAGE, OR BACK HERE" });
}

void PhoqerView::pasteSettings()
{
    if (! useSettings(juce::SystemClipboard::getTextFromClipboard()))
        showMessage("PASTE SETTINGS", { "NO PHOQER SOUND ON THE CLIPBOARD.", "~COPY ONE WITH EDIT > COPY SETTINGS" });
}

// A line from an older PHOQER lacks the newer knobs: they go to their defaults, as with an older preset.
bool PhoqerView::useSettings(const juce::String& text)
{
    const auto tokens = juce::StringArray::fromTokens(text.trim(), " \t\r\n", {});
    const auto ids = PresetLibrary::parameterIds();
    Preset sound;
    if (tokens.size() > 1 && tokens[0] == "PHOQER")
        for (int i = 1; i < tokens.size(); ++i)
        {
            const auto key = tokens[i].upToFirstOccurrenceOf("=", false, false);
            const auto word = tokens[i].fromFirstOccurrenceOf("=", false, false);
            if (key == "arpLanes") sound.arpLanes = word;
            else if (juce::MemoryOutputStream voice; key == "voice" && juce::Base64::convertFromBase64(voice, word)) sound.voiceSelection = voice.toUTF8();
            else if (const float value = word.getFloatValue(); ids.contains(key) && tokens[i].containsChar('=') && std::isfinite(value))
                sound.values[key] = value;
        }
    if (sound.values.empty()) return false;
    history.performAsOne([this, &sound] { presets.apply(sound); });
    return true;
}
}
