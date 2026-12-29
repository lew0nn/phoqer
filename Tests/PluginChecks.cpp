#include "PluginProcessor.h"
#include "RoomReverb.h"
#include "SpreadTransform.h"
#include "UI/Editor.h"
#include "UI/Portrait.h"
#include "UI/Presets.h"
#include "UI/Settings.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <tuple>

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#endif

namespace
{
void check(bool condition, const char* message) { if (! condition) throw std::runtime_error(message); }
void set(PhoqerAudioProcessor& p, const char* id, float value)
{
    auto* parameter = p.getParameters().getParameter(id);
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}
float get(PhoqerAudioProcessor& p, const char* id) { return p.getParameters().getRawParameterValue(id)->load(); }
void stateAndControls()
{
    auto owner = std::make_unique<PhoqerAudioProcessor>();
    auto& p = *owner;
    phoqer::ui::PresetLibrary presets(p);
    presets.load(2);
    set(p, "output", -7); set(p, "standaloneTempo", 173);
    set(p, "room", 3); set(p, "roomLength", 0.9f); set(p, "roomTone", -0.4f); set(p, "roomWidth", 1.7f); set(p, "roomDuck", 0.6f);
    set(p, "metronomeEnabled", 1); set(p, "glide", 125); set(p, "attack", 0.1f);
    set(p, "release", 0.7f); set(p, "honkSpeed", 3); set(p, "barkSpeed", 2);
    juce::MemoryBlock saved;
    p.getStateInformation(saved);
    auto restoredOwner = std::make_unique<PhoqerAudioProcessor>();
    auto& restored = *restoredOwner;
    restored.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    for (auto* parameter : p.juce::AudioProcessor::getParameters())
    {
        auto* param = dynamic_cast<juce::RangedAudioParameter*>(parameter);
        check(param != nullptr, "unexpected parameter type");
        auto* other = restored.getParameters().getParameter(param->paramID);
        check(other && std::abs(other->getValue() - param->getValue()) < 0.0001f, "session parameter recall failed");
    }
    // Exercise the editable tempo field and its parameter history in the real view.
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    auto& view = dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
    auto* metro = view.findChildWithID("metroWindow");
    check(metro != nullptr, "missing METRO.EXE window");
    auto* tempo = metro->findChildWithID("tempo");
    check(tempo != nullptr, "missing tempo field");
    auto* label = dynamic_cast<juce::Label*>(tempo->getChildComponent(0));
    check(label != nullptr, "tempo field is not editable");
    label->setText("173", juce::sendNotificationSync);
    check(get(p, "standaloneTempo") == 173, "typed tempo did not reach processor");
    label->setText("999", juce::sendNotificationSync);
    check(get(p, "standaloneTempo") == 400, "tempo upper bound failed");
    label->setText("1", juce::sendNotificationSync);
    check(get(p, "standaloneTempo") == 20, "tempo lower bound failed");
    check(label->isEditableOnSingleClick(), "tempo requires more than one click");
    phoqer::ui::WindowControls preview;
    preview.audioSettings = [] {};
    for (const int letter : { 's', 'o', 'z', 'y' })
        check(! view.keyPressed(juce::KeyPress(letter, juce::ModifierKeys::commandModifier, 0)), "in a DAW, PHOQER keeps the DAW's own shortcuts for itself");
    check(get(p, "standaloneTempo") == 20, "in a DAW, the DAW's undo undoes something in PHOQER");
    view.setWindowControls(preview);     // from here on it is the app
    view.keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0));
    check(get(p, "standaloneTempo") == 400, "tempo undo failed");
    view.keyPressed(juce::KeyPress('y', juce::ModifierKeys::commandModifier, 0));
    check(get(p, "standaloneTempo") == 20, "tempo redo failed");
    check(view.findChildWithID("comparisonA") == nullptr && view.findChildWithID("comparisonB") == nullptr
          && view.findChildWithID("comparisonCopy") == nullptr, "comparison controls remain");
    set(p, "metronomeEnabled", 0);
    check(tempo->isVisible(), "standalone tempo hidden");
    auto* opener = dynamic_cast<juce::Button*>(view.findChildWithID("metroOpen"));
    check(opener != nullptr && opener->isVisible() && ! metro->isVisible(), "METRO.EXE should start closed with the KEYS.EXE BPM shown");
    auto* barSwitch = dynamic_cast<juce::Button*>(view.findChildWithID("barMetronome"));
    check(barSwitch != nullptr && barSwitch->isVisible() && ! barSwitch->getBounds().intersects(opener->getBounds()),
          "missing or overlapping KEYS.EXE metronome switch");
    opener->onClick();
    check(metro->isVisible() && view.getLocalBounds().contains(metro->getBounds()), "METRO.EXE did not open inside the editor");
    auto* click = dynamic_cast<juce::Button*>(metro->findChildWithID("metronome"));
    check(click != nullptr && click->isVisible(), "missing standalone metronome toggle");
    check(click->getClickingTogglesState(), "metronome button does not toggle on click");
    check(! click->getBounds().intersects(tempo->getBounds()), "metronome overlaps tempo");
    click->setToggleState(true, juce::sendNotificationSync);
    view.tick(999.0);
    check(get(p, "metronomeEnabled") == 1, "click toggle did not enable metronome");
    view.keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0));
    check(get(p, "metronomeEnabled") == 0, "metronome toggle undo failed");
    editor.reset();
    editor.reset(p.createEditor());
    check(get(p, "standaloneTempo") == 20, "editor reopening reset tempo");
    editor.reset();

    for (const auto* id : { "standaloneTempo", "metronomeEnabled", "metronomeVolume", "metronomeBeats", "metronomeAccent", "metronomeSound", "countIn" })
        check(! p.getParameters().getParameter(id)->isAutomatable(), "a standalone-only setting is automatable in a DAW");
    // KYRAX in a DAW's list: named KYRAX, and only YAP and NITRO can be automated.
    for (const auto* id : { "yap", "nitro", "nitroNote1", "nitroNote2", "nitroNote3", "nitroLevel1", "nitroLevel2", "nitroLevel3", "nitroWidth", "nitroStrum", "nitroDetune",
                            "arp", "arpRate", "arpPattern", "arpHold", "arpGate", "arpSwing", "arpOctaves" })
    {
        auto* kyrax = p.getParameters().getParameter(id);
        check(kyrax->getName(64).startsWith("KYRAX "), "a KYRAX setting is not named KYRAX");
        check(kyrax->isAutomatable() == (juce::String(id) == "yap" || juce::String(id) == "nitro" || juce::String(id) == "arp"), "the wrong KYRAX settings are automatable");
    }
    // Strip the new parameters to simulate a pre-feature session loaded over edited state.
    auto oldState = p.getParameters().copyState();
    for (const auto* id : { "standaloneTempo", "glide", "metronomeEnabled", "attack", "room", "roomLength", "roomTone", "roomWidth", "roomDuck", "release", "honkSpeed", "barkSpeed" })
        oldState.removeChild(oldState.getChildWithProperty("id", id), nullptr);
    auto xml = oldState.createXml();
    juce::MemoryBlock legacy;
    juce::AudioProcessor::copyXmlToBinary(*xml, legacy);
    p.setStateInformation(legacy.getData(), static_cast<int>(legacy.getSize()));
    check(get(p, "attack") == 0, "an old song does not keep the seal's own ATTACK");
    const auto plainCave = [&p] { return get(p, "room") == 0 && get(p, "roomLength") == 0.5f && std::abs(get(p, "roomTone")) < 1.0e-6f && get(p, "roomWidth") == 1 && get(p, "roomDuck") == 0; };     // Apple Silicon: -0.00000002
    check(plainCave(), "an old song does not keep the reverb it was made with");
    const auto oldMoods = [&p] { return get(p, "release") == 0 && get(p, "honkSpeed") == 1 && get(p, "barkSpeed") == 0; };
    check(oldMoods(), "an old song does not keep its RELEASE, HONK or BARK");
    check(get(p, "glide") == 0 && get(p, "standaloneTempo") == 120 && get(p, "metronomeEnabled") == 0, "legacy session defaults failed");
    juce::TemporaryFile oldPreset(".phqpreset");
    check(oldPreset.getFile().replaceWithText("<PHOQERPRESET name=\"LEGACY\"><PARAM id=\"boom\" value=\"0.3\"/><PARAM id=\"output\" value=\"12\"/></PHOQERPRESET>"),
          "cannot create legacy preset fixture");
    const float level = get(p, "output");
    set(p, "glide", 500);
    set(p, "attack", 0.9f);
    set(p, "release", 0.9f); set(p, "honkSpeed", 0); set(p, "barkSpeed", 3);
    set(p, "room", 2); set(p, "roomLength", 0.1f); set(p, "roomTone", 1); set(p, "roomWidth", 0); set(p, "roomDuck", 1);
    set(p, "metronomeEnabled", 1);
    check(presets.loadFile(oldPreset.getFile()), "legacy preset did not load");
    check(get(p, "attack") == 0, "an old preset kept the last ATTACK");
    check(plainCave(), "an old preset kept the last room");
    check(oldMoods(), "an old preset kept the last RELEASE, HONK SPEED or BARK SPEED");
    check(get(p, "glide") == 0, "an old preset kept the last GLIDE");
    check(p.getParameters().getParameter("glide")->isAutomatable(), "GLIDE must be automatable");
    check(get(p, "output") == level && get(p, "standaloneTempo") == 120, "preset changed output or tempo");
    check(get(p, "metronomeEnabled") == 1, "preset changed metronome toggle");
    set(p, "metronomeEnabled", 0);
    // ATTACK and RELEASE rest at the seal's own time, and from there left is always shorter and right always longer.
    {
        editor.reset(p.createEditor());
        auto* phoqerEditor = dynamic_cast<phoqer::ui::PhoqerEditor*>(editor.get());
        check(phoqerEditor != nullptr, "no PHOQER editor for the ATTACK check");
        phoqer::ui::PixelKnob* dial = nullptr;
        phoqer::ui::PixelKnob* fade = nullptr;
        for (auto* child : phoqerEditor->getView().getChildren())
            if (auto* knob = dynamic_cast<phoqer::ui::PixelKnob*>(child))
            {
                if (knob->getName() == "ATTACK") dial = knob;
                if (knob->getName() == "RELEASE") fade = knob;
            }
        check(dial != nullptr && fade != nullptr, "no ATTACK or no RELEASE knob");
        const auto drag = [&dial](float up)
        {
            const auto now = juce::Time::getCurrentTime();
            const auto at = [&](float y) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), { 50.0f, y }, juce::ModifierKeys::leftButtonModifier,
                                                                  0.5f, 0.0f, 0.0f, 0.0f, 0.0f, dial, dial, now, { 50.0f, 80.0f }, now, 1, up != 0.0f); };
            dial->mouseDown(at(80.0f));
            if (up != 0.0f) dial->mouseDrag(at(80.0f - up));
            dial->mouseUp(at(80.0f - up));
        };
        double clock = 5000.0;
        for (int seal = 0; seal < 3; ++seal)
        {
            const float own = phoqer::characterPreset(static_cast<phoqer::SealCharacter>(seal)).attackSeconds;
            set(p, "bark", 0.35f); set(p, "attack", 0);
            p.getVoices().selectFreeVoice(seal);
            phoqerEditor->tick(clock += 0.1);
            const auto time = [&] { return phoqer::SealVoice::attackSeconds(own, 0.35f, get(p, "attack")); };
            check(std::abs(dial->valueToProportionOfLength(dial->getValue()) - phoqer::SealVoice::attackPosition(own)) < 0.001, "ATTACK does not rest at the seal's own time");
            drag(0);
            check(get(p, "attack") == 0, "a click on ATTACK changed it");
            drag(3);
            check(time() > own && time() < own * 1.2f, "ATTACK turned right a little is not a little slower");
            set(p, "attack", 0);
            drag(-3);
            check(time() < own && time() > own / 1.2f, "ATTACK turned left a little is not a little faster");
            drag(-400);
            check(time() < 0.0021f, "ATTACK all the way left is not 2 ms");
            drag(400);
            check(time() > 1.99f, "ATTACK all the way right is not 2 s");
            std::swap(dial, fade);
            const float ownFade = phoqer::characterPreset(static_cast<phoqer::SealCharacter>(seal)).releaseSeconds;
            const auto ring = [&] { return phoqer::SealVoice::releaseSeconds(ownFade, get(p, "release")); };
            set(p, "release", 0);
            check(std::abs(dial->valueToProportionOfLength(dial->getValue()) - phoqer::SealVoice::releasePosition(ownFade)) < 0.001, "RELEASE does not rest at the seal's own time");
            drag(0);
            check(get(p, "release") == 0, "a click on RELEASE changed it");
            drag(3);
            check(ring() > ownFade && ring() < ownFade * 1.2f, "RELEASE turned right a little is not a little longer");
            set(p, "release", 0);
            drag(-3);
            check(ring() < ownFade && ring() > ownFade / 1.2f, "RELEASE turned left a little is not a little shorter");
            drag(-400);
            check(ring() < 0.0305f, "RELEASE all the way left is not 30 ms");
            drag(400);
            check(ring() > 2.49f, "RELEASE all the way right is not 2.5 s");
            std::swap(dial, fade);
        }
        set(p, "attack", 0); set(p, "release", 0);
        p.getVoices().selectFreeVoice(0);
        editor.reset();
    }
    p.prepareToPlay(48000, 128);
    set(p, "space", 0); set(p, "detune", 0);
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer burst;
    burst.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    p.processBlock(buffer, burst);
    burst.clear();
    check(p.getLastNote() == 60 && p.getLastVelocity() == 127 && p.isSinging(), "portrait status bar would not show the sung note");
    for (int i = 0; i < 400; ++i) burst.addEvent(juce::MidiMessage::noteOn(1, 48 + i % 24, 1.0f), i % 128);
    burst.addEvent(juce::MidiMessage::allNotesOff(1), 127);
    p.processBlock(buffer, burst);
    burst.clear();
    for (int i = 0; i < 1200; ++i) p.processBlock(buffer, burst);
    check(buffer.getMagnitude(0, 128) < 0.00001f, "MIDI overflow left stuck notes");
    burst.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 120);
    p.panic(); p.processBlock(buffer, burst); burst.clear();
    for (int i = 0; i < 1200; ++i) p.processBlock(buffer, burst);
    check(buffer.getMagnitude(0, 128) < 0.00001f, "panic failed with late-block notes");
    p.releaseResources();
    std::cout << "PLUGIN_STATE_CONTROLS_OK\n";
}

// 1.2.0: closing PHOQER never waits long for the rooms' thread, and never kills it: a DAW hung on closing when its processor was busy.
void closing()
{
    const auto timed = [](auto&& work) { const auto t = juce::Time::getMillisecondCounterHiRes(); work(); return juce::Time::getMillisecondCounterHiRes() - t; };
    double whileMaking = 0.0;
    for (int i = 0; i < 3; ++i)     // UNDER ICE at 192 kHz and full LENGTH takes seconds to make
    {
        auto p = std::make_unique<PhoqerAudioProcessor>();
        p->prepareToPlay(192000, 512);
        set(*p, "room", 1); set(*p, "roomLength", 1.0f);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        p->processBlock(buffer, midi);
        juce::Thread::sleep(80 + 60 * i);
        whileMaking = juce::jmax(whileMaking, timed([&] { p = nullptr; }));
    }
    std::cout << "closed while a room was being made: at most " << whileMaking << " ms\n";
    check(whileMaking < 500.0, "closing waits for a room that is being made");
   #if JUCE_WINDOWS
    DWORD_PTR all = 0, system = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &all, &system);
    SetProcessAffinityMask(GetCurrentProcess(), all & (~all + 1));     // one core, and three others want it too
    std::atomic<bool> done { false };
    std::vector<std::thread> others;
    for (int i = 0; i < 3; ++i) others.emplace_back([&done] { while (! done) {} });
    double busy = 0.0;
    for (int i = 0; i < 6; ++i) busy = juce::jmax(busy, timed([] { PhoqerAudioProcessor p; }));
    done = true;
    for (auto& t : others) t.join();
    SetProcessAffinityMask(GetCurrentProcess(), all);
    std::cout << "opened and closed on a busy core: at most " << busy << " ms\n";
    check(busy < 3000.0, "closing takes seconds on a busy processor");
   #endif
    std::cout << "CLOSING_OK\n";
}

// 1.2.0: another room or LENGTH under a held note makes no crackle. A pure tone hides nothing: whatever is above 3 kHz is a click.
void roomChanges()
{
    static constexpr int rate = 48000, block = 240, order = 10, window = 1 << order;
    juce::dsp::FFT fft(order);
    juce::dsp::WindowingFunction<float> shape(static_cast<size_t>(window), juce::dsp::WindowingFunction<float>::blackmanHarris);
    const auto clicks = [&](int fromRoom, float fromLength, int toRoom, float toLength, bool late)     // dB against the tone, the worst 21 ms
    {
        auto rooms = std::make_unique<RoomReverb>();
        auto cave = std::make_unique<phoqer::FdnSpace>();
        cave->prepare(rate, block);
        phoqer::MacroState m;
        m.space = 0.6f; m.room = fromRoom; m.roomLength = fromLength;
        rooms->want(fromRoom, fromLength);
        rooms->prepare(rate, block);
        std::vector<float> out;
        float data[2][block];
        for (int b = 0; b < 5 * rate / block; ++b)
        {
            const double t = static_cast<double>(b) * block / rate;
            if (t >= 2.5) { m.room = toRoom; m.roomLength = toLength; }
            if (! late || t < 2.5 || t >= 2.9) rooms->keepUp(m.room, m.roomLength);     // its tail comes at once, or a while after the click
            for (int i = 0; i < block; ++i) data[0][i] = data[1][i] = static_cast<float>(0.3 * std::sin(juce::MathConstants<double>::twoPi * 220.0 * (b * block + i) / rate)) * juce::jmin(1.0f, static_cast<float>(b * block + i) / 9600.0f);
            float* channels[] { data[0], data[1] };
            phoqer::AudioBuffer buffer(channels, 2, block);
            rooms->process(buffer, m, *cave);
            out.insert(out.end(), data[0], data[0] + block);
        }
        double worst = 0.0;
        std::vector<float> bins(static_cast<size_t>(2 * window));
        for (int at = static_cast<int>(2.4 * rate); at + window < static_cast<int>(out.size()); at += window / 4)
        {
            std::fill(bins.begin(), bins.end(), 0.0f);
            std::copy_n(out.begin() + at, window, bins.begin());
            shape.multiplyWithWindowingTable(bins.data(), static_cast<size_t>(window));
            fft.performFrequencyOnlyForwardTransform(bins.data());
            double high = 0.0, all = 0.0;
            for (int k = 1; k < window / 2; ++k) { const double e = juce::square(static_cast<double>(bins[static_cast<size_t>(k)])); all += e; if (k * rate / window > 3000) high += e; }
            worst = juce::jmax(worst, high / all);
        }
        return 10.0 * std::log10(worst + 1.0e-20);
    };
    for (int from = 0; from < 4; ++from)
        for (int to = 0; to < 4; ++to)
            for (const bool late : { false, true })
                for (const float length : { 0.5f, 0.9f })
                {
                    if (from == to && (length == 0.5f || late)) continue;
                    const double dB = clicks(from, 0.5f, to, length, late);
                    std::cout << "  " << RoomReverb::name(from) << " to " << RoomReverb::name(to) << (late ? ", later" : "") << ", LENGTH " << length << ": " << juce::roundToInt(dB) << " dB\n";
                    const bool caveJump = from == 0 && length != 0.5f;     // CAVE's own decay jumps with LENGTH, softly, as it always did with SPACE
                    check(dB < (caveJump ? -65.0 : -90.0), "a room change crackles under a held note");
                }
    std::cout << "ROOM_CHANGES_OK\n";
}

// 1.2.0: a song loaded on Apple Silicon has TONE at -0.00000002 where it was saved at 0; CAVE must still be the one older songs were made with.
void toneAlmostZero()
{
    const auto played = [](float tone)
    {
        PhoqerAudioProcessor p;
        p.setRateAndBufferSizeDetails(48000, 256);
        p.prepareToPlay(48000, 256);
        set(p, "space", 0.6f);
        p.getParameters().getRawParameterValue("roomTone")->store(tone);
        std::vector<float> out;
        juce::AudioBuffer<float> buffer(2, 256);
        for (int i = 0; i < 400; ++i)
        {
            juce::MidiBuffer midi;
            if (i == 2 || i == 200) midi.addEvent(juce::MidiMessage::noteOn(1, i == 2 ? 48 : 55, 0.8f), 0);
            if (i == 150 || i == 300) midi.addEvent(juce::MidiMessage::noteOff(1, i == 150 ? 48 : 55), 0);
            buffer.clear();
            p.processBlock(buffer, midi);
            out.insert(out.end(), buffer.getReadPointer(0), buffer.getReadPointer(0) + 256);
        }
        return out;
    };
    const auto zero = played(0.0f);
    check(*std::max_element(zero.begin(), zero.end()) > 0.02f, "no sound to compare TONE with");
    check(played(-2.2351742e-08f) == zero, "TONE a hair beside 0 changes how older songs sound");
    check(played(-0.5f) != zero, "TONE does nothing");
    std::cout << "TONE_ALMOST_ZERO_OK\n";
}

// 1.2.0: "all notes off" (CC 123) and "all sound off" (CC 120) stop their own channel only; CC 120 does not wait for RELEASE.
void stopMessages()
{
    using M = juce::MidiMessage;
    struct Event { double at; M message; };
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 64, 256 })
        {
            // the loudest of 40 ms, from each moment asked for on
            const auto levels = [&](bool mono, float release, std::vector<Event> events, std::vector<double> moments)
            {
                PhoqerAudioProcessor p;
                p.setRateAndBufferSizeDetails(rate, block);
                p.prepareToPlay(rate, block);
                set(p, "space", 0); set(p, "detune", 0); set(p, "mono", mono ? 1.0f : 0.0f); set(p, "release", release);
                std::vector<float> loudest(moments.size());
                juce::AudioBuffer<float> buffer(2, block);
                for (int i = 0; i * block < (moments.back() + 0.05) * rate; ++i)
                {
                    const double t = i * block / rate;
                    juce::MidiBuffer midi;
                    for (const auto& e : events) if (e.at >= t && e.at < t + block / rate) midi.addEvent(e.message, juce::jlimit(0, block - 1, static_cast<int>((e.at - t) * rate)));
                    buffer.clear();
                    p.processBlock(buffer, midi);
                    for (size_t k = 0; k < moments.size(); ++k) if (t >= moments[k] && t < moments[k] + 0.04) loudest[k] = juce::jmax(loudest[k], buffer.getMagnitude(0, block));
                }
                return loudest;
            };
            constexpr float silent = 0.0005f, heard = 0.02f, shortest = 0.001f, longest = 1.0f;
            const auto on = [](double at, int channel, int key) { return Event { at, M::noteOn(channel, key, 0.9f) }; };
            const auto off = [](double at, int channel, int key) { return Event { at, M::noteOff(channel, key) }; };
            const auto cc = [](double at, int channel, int number, int value = 0) { return Event { at, M::controllerEvent(channel, number, value) }; };

            auto l = levels(true, shortest, { on(0, 1, 48), on(0.3, 1, 60), cc(0.6, 2, 123), off(0.7, 1, 60), off(1.2, 1, 48) }, { 1.1, 1.4 });
            check(l[0] > heard, "MONO: all notes off on another channel loses a held key");
            check(l[1] < silent, "MONO: a key kept through all notes off hangs");
            l = levels(true, shortest, { on(0, 2, 48), on(0.3, 1, 60), cc(0.6, 1, 123), off(1.2, 2, 48) }, { 1.1, 1.4 });
            check(l[0] > heard, "MONO: all notes off does not go back to a key held on another channel");
            check(l[1] < silent, "MONO: the note it went back to hangs");

            l = levels(false, longest, { on(0, 1, 48), cc(0.5, 1, 120) }, { 0.4, 0.52 });
            check(l[0] > heard && l[1] < silent, "all sound off waits for RELEASE");
            l = levels(false, longest, { on(0, 1, 48), off(0.3, 1, 48), cc(0.5, 1, 120) }, { 0.4, 0.52 });
            check(l[0] > heard && l[1] < silent, "all sound off leaves a note that is ringing out");
            l = levels(false, longest, { cc(0, 1, 64, 127), on(0.01, 1, 48), off(0.3, 1, 48), cc(0.5, 1, 120), cc(0.7, 1, 64, 0) }, { 0.4, 0.52, 0.8 });
            check(l[0] > heard && l[1] < silent && l[2] < silent, "all sound off leaves a note on the sustain pedal");
            l = levels(false, longest, { on(0, 1, 48), on(0, 2, 55), cc(0.5, 1, 120), off(1, 2, 55), cc(1.2, 2, 120) }, { 0.52, 0.9, 1.22 });
            check(l[0] > heard && l[1] > heard, "all sound off stops another channel too");
            check(l[2] < silent, "all sound off misses the second channel");
            l = levels(false, longest, { on(0, 1, 48), cc(0.5, 1, 123) }, { 0.7 });
            check(l[0] > heard, "all notes off no longer rings as long as RELEASE says");
        }

    // MONO goes back to the right key: the newest one still held, whatever channel it is on
    auto engine = std::make_unique<phoqer::PhoqerEngine>();
    engine->prepare(48000.0, 480, 2);
    phoqer::MacroState m;
    m.mono = true;
    phoqer::AudioBuffer out(2, 480);
    using Type = phoqer::MidiEventType;
    const auto send = [&](std::vector<phoqer::MidiEvent> events) { for (int i = 0; i < 20; ++i) engine->process(out, events.data(), i == 0 ? static_cast<int>(events.size()) : 0, m, 0.0f); return engine->getNewestPitchNote(); };
    send({ { Type::noteOn, 0, 0, 40, 0.9f } }); send({ { Type::noteOn, 0, 1, 45, 0.9f } }); send({ { Type::noteOn, 0, 0, 52, 0.9f } }); send({ { Type::noteOn, 0, 2, 60, 0.9f } });
    check(std::abs(send({ { Type::allNotesOff, 0, 1, 0, 0.0f } }) - 60.0f) < 0.05f, "MONO: another channel's all notes off moves the note");
    check(std::abs(send({ { Type::noteOff, 0, 2, 60, 0.0f } }) - 52.0f) < 0.05f, "MONO: the held keys lost their order");
    check(std::abs(send({ { Type::noteOff, 0, 0, 52, 0.0f } }) - 40.0f) < 0.05f, "MONO: a held key is missing");
    std::cout << "STOP_MESSAGES_OK\n";
}

// 1.2.0: RELEASE rings as long as its knob says, and HONK and BARK hit as often as their buttons say.
void releaseAndSpeeds()
{
    static constexpr int rate = 48000, block = 96;     // 2 ms
    struct Event { double at; juce::MidiMessage message; };
    const auto play = [](PhoqerAudioProcessor& p, double seconds, std::vector<Event> events, const std::function<void(double)>& during = {})
    {
        std::vector<float> level;
        juce::AudioBuffer<float> buffer(2, block);
        for (int i = 0; i * block < seconds * rate; ++i)
        {
            const double t = static_cast<double>(i) * block / rate;
            juce::MidiBuffer midi;
            for (const auto& e : events) if (e.at >= t && e.at < t + static_cast<double>(block) / rate) midi.addEvent(e.message, 0);
            if (during) during(t);
            buffer.clear();
            p.processBlock(buffer, midi);
            level.push_back(buffer.getMagnitude(0, block));
        }
        return level;
    };
    const auto make = [](int seal)
    {
        auto p = std::make_unique<PhoqerAudioProcessor>();
        p->setRateAndBufferSizeDetails(rate, block);
        p->prepareToPlay(rate, block);
        p->getVoices().selectFreeVoice(seal);
        set(*p, "space", 0); set(*p, "detune", 0); set(*p, "standaloneTempo", 60);
        return p;
    };
    const auto lastSound = [](const std::vector<float>& level) { const float floor = 0.003f * *std::max_element(level.begin(), level.end()); int last = 0; for (size_t i = 0; i < level.size(); ++i) if (level[i] > floor) last = static_cast<int>(i); return static_cast<double>(last + 1) * block / rate; };
    const auto on = [](double at, int key) { return Event { at, juce::MidiMessage::noteOn(1, key, 0.9f) }; };
    const auto off = [](double at, int key) { return Event { at, juce::MidiMessage::noteOff(1, key) }; };
    const auto knob = [](float seconds) { return phoqer::SealVoice::releasePosition(seconds); };
    for (int seal = 0; seal < 3; ++seal)
    {
        const float own = phoqer::characterPreset(static_cast<phoqer::SealCharacter>(seal)).releaseSeconds;
        for (const float wanted : { 0.0f, 0.03f, 0.8f, 2.5f })
        {
            auto p = make(seal);
            set(*p, "release", wanted == 0.0f ? 0.0f : juce::jmax(0.001f, knob(wanted)));
            const double rings = lastSound(play(*p, 4.5, { on(0, 48), off(1, 48) })) - 1.0, asked = wanted == 0.0f ? own : wanted;
            check(std::abs(rings - asked) < 0.05 * asked + 0.012, "a note does not ring as long as RELEASE says");
        }
        auto p = make(seal);     // the same key again and again: every note fades from its own end, none of them starts over
        set(*p, "release", knob(1.0f));
        std::vector<Event> again;
        for (int i = 0; i < 16; ++i) { again.push_back(on(i * 0.125, 48)); again.push_back(off(i * 0.125 + 0.06, 48)); }
        const double ends = lastSound(play(*p, 4.5, again));
        check(ends > 2.85 && ends < 3.02, "the same key again keeps the notes before it ringing");
        auto q = make(seal);     // PANIC does not wait for a long RELEASE
        set(*q, "release", 1.0f);
        const double panicked = lastSound(play(*q, 3, { on(0, 40), on(0, 47), off(0.5, 47) }, [&q, done = false](double t) mutable { if (t >= 1.0 && ! done) { done = true; q->panic(); } }));
        check(panicked < 1.02, "PANIC waits for RELEASE");
    }
    const auto hits = [&](std::vector<float> level, double from, double to)     // loud again after a quieter moment; the loudest of 16 ms, longer than one wave
    {
        for (size_t i = level.size(); i-- > 8;) level[i] = *std::max_element(level.begin() + static_cast<long>(i) - 7, level.begin() + static_cast<long>(i) + 1);
        const auto a = level.begin() + static_cast<long>(from * rate / block), z = level.begin() + static_cast<long>(to * rate / block);
        const float most = *std::max_element(a, z);
        int n = 0;
        bool quiet = true;
        for (auto i = a; i != z; ++i)
        {
            if (quiet && *i > 0.45f * most) { ++n; quiet = false; }
            if (*i < 0.25f * most) quiet = true;
        }
        return n;
    };
    for (const bool bark : { false, true })
        for (int seal = 0; seal < 3; ++seal)
        {
            const char* id = bark ? "barkSpeed" : "honkSpeed";
            for (int speed = 0; speed < 4; ++speed)
            {
                auto p = make(seal);
                set(*p, "air", 0); set(*p, "behavior", bark ? 2.0f : 1.0f); set(*p, id, static_cast<float>(speed));
                const int counted = hits(play(*p, 4.98, { on(0, 48) }), 0.99, 4.97);
                check(counted == 4 * (speed + 1), bark ? "BARK does not keep its speed" : "HONK does not keep its speed");
            }
            auto p = make(seal);     // changed in the middle of a beat: the old speed to the end of it, then the new one
            set(*p, "air", 0); set(*p, "behavior", bark ? 2.0f : 1.0f); set(*p, id, 0);
            const auto level = play(*p, 3.98, { on(0, 48) }, [&p, id](double t) { if (t >= 1.5) set(*p, id, 3); });
            check(hits(level, 0.99, 1.98) == 1 && hits(level, 1.99, 3.97) == 8, "a new speed does not wait for the next beat");
        }

    // the panel: a second click on the lit mood, or a right-click, opens it beside the button; a pick reaches the setting
    auto p = make(0);
    std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
    auto& view = dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
    for (const auto& [mood, id, usual] : { std::tuple { "HONK", "honkSpeed", 1 }, { "BARK", "barkSpeed", 0 } })
    {
        phoqer::ui::ChoiceButton* button = nullptr;
        for (auto* child : view.getChildren()) if (auto* b = dynamic_cast<phoqer::ui::ChoiceButton*>(child); b != nullptr && b->getButtonText() == mood) button = b;
        auto* panel = dynamic_cast<phoqer::ui::SpeedPanel98*>(view.findChildWithID(id));
        check(button != nullptr && panel != nullptr && ! panel->isVisible(), "a mood's speed panel is missing or open too early");
        button->onClick();
        check(button->isSelected() && ! panel->isVisible(), "the first click on a mood does more than pick it");
        button->onClick();
        check(panel->isVisible() && panel->getX() >= button->getRight() && view.getLocalBounds().contains(panel->getBounds()), "a second click does not open the speeds beside the mood");
        const auto lit = [panel] { int n = -1; for (int i = 0; i < panel->getNumChildComponents(); ++i) if (dynamic_cast<juce::Button*>(panel->getChildComponent(i))->getToggleState()) n = n < 0 ? i : 99; return n; };
        check(panel->getNumChildComponents() == 4 && lit() == usual, "the speed in use is not lit");
        for (int i : { 3, 2, 0, 1 })
        {
            check(panel->getLocalBounds().contains(panel->getChildComponent(i)->getBounds()), "a speed button sticks out of its panel");
            dynamic_cast<phoqer::ui::SegmentButton98*>(panel->getChildComponent(i))->onPick();
            check(get(*p, id) == static_cast<float>(i) && lit() == i && panel->isVisible(), "a picked speed does not arrive");
        }
        button->onClick();
        check(! panel->isVisible(), "a third click does not close the speeds");
    }
    for (const int height : { phoqer::ui::PhoqerView::fullHeight, phoqer::ui::PhoqerView::compactHeight })     // the guide has a line for every one of them and still fits, KEYS.EXE hidden or not
    {
        editor.reset(p->createEditor());
        auto& window = dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
        window.setSize(phoqer::ui::PhoqerView::width, height);
        window.showGuide();
        const phoqer::ui::Dialog98* guide = nullptr;
        for (auto* child : window.getChildren()) if (auto* d = dynamic_cast<phoqer::ui::Dialog98*>(child)) guide = d;
        check(guide != nullptr && window.getLocalBounds().toFloat().contains(guide->boxBounds()), "the CONTROLS GUIDE does not fit the window");
    }
    std::cout << "RELEASE_AND_SPEEDS_OK\n";
}

// 1.2.0: damaged presets, presets from another folder, notes held into a bypass or into ARP.
void presetAndHeldNoteFixes()
{
    auto owner = std::make_unique<PhoqerAudioProcessor>();
    auto& p = *owner;
    p.setRateAndBufferSizeDetails(48000, 128);
    p.prepareToPlay(48000, 128);
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    struct Song final : juce::AudioPlayHead
    {
        bool playing = false;
        int64_t at = 0;
        juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setIsPlaying(playing); i.setTimeInSamples(at); return i; }
    } song;
    const auto run = [&](int blocks)
    {
        float peak = 0;
        for (int i = 0; i < blocks; ++i) { p.processBlock(buffer, midi); midi.clear(); song.at += 128; peak = std::max(peak, buffer.getMagnitude(0, 128)); }
        return peak;
    };
    phoqer::ui::PresetLibrary presets(p);
    juce::TemporaryFile temp(".phqpreset");
    const auto& file = temp.getFile();
    for (const auto* bad : { "nan", "inf", "-inf" })
        for (const auto* id : { "boom", "air", "bark", "space", "vowel", "detune", "tide", "attack", "release", "honkSpeed", "barkSpeed" })
        {
            check(file.replaceWithText("<PHOQERPRESET name=\"BAD\"><PARAM id=\"" + juce::String(id) + "\" value=\"" + bad + "\"/></PHOQERPRESET>"), "cannot write the damaged preset");
            check(presets.loadFile(file) && std::isfinite(get(p, id)), "a damaged preset set a knob to no number");
        }
    check(! presets.isDirty(), "a damaged preset shows as changed right after loading");
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    const float peak = run(40);
    check(std::isfinite(peak) && peak > 0.001f, "no sound after a damaged preset");
    p.panic();

    // A preset opened from another folder has no place in the list; REVERT goes back to it, not to the one before.
    presets.load(3);
    check(file.replaceWithText("<PHOQERPRESET name=\"FRIEND\"><PARAM id=\"boom\" value=\"0.91\"/></PHOQERPRESET>") && presets.loadFile(file), "cannot open a preset file");
    check(presets.currentIndex() == -1 && presets.displayName() == "---  FRIEND", "a preset from another folder ticks the one before it");
    set(p, "boom", 0.2f);
    check(presets.isDirty(), "a changed preset does not show it");
    presets.revert();
    check(std::abs(get(p, "boom") - 0.91f) < 0.001f && ! presets.isDirty() && presets.loadedName() == "FRIEND", "REVERT did not bring the opened preset back");
    presets.load(0);

    // Bypassed with a key down, the key let go meanwhile: silent afterwards, and the next note plays from its first block.
    run(1200);
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    check(run(40) > 0.001f && p.isSinging(), "no note before the bypass");
    for (int i = 0; i < 20; ++i) { midi.clear(); buffer.clear(); p.processBlockBypassed(buffer, midi); check(buffer.getMagnitude(0, 128) == 0, "the bypassed plugin is not silent"); }
    check(! p.isSinging() && run(400) == 0, "a note rang on after the bypass");
    midi.addEvent(juce::MidiMessage::noteOn(1, 62, 1.0f), 0);
    check(run(40) > 0.001f, "no note after the bypass");

    // The DAW stops calling for a moment, as some do when you switch a device off: the held note ends there. It goes on in an
    // export, and where the song simply continues after a pause.
    p.setPlayHead(&song);
    struct Pause { bool playing; int jump; bool offline, goesOn; };
    for (const auto& c : { Pause { false, 0, false, false }, Pause { true, 24000, false, false }, Pause { true, 0, false, true }, Pause { true, 24000, true, true } })
    {
        p.panic();
        run(1200);
        song.playing = c.playing;
        p.setNonRealtime(c.offline);
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        check(run(40) > 0.001f, "no note before the pause");
        juce::Thread::sleep(400);
        song.at += c.jump;
        const float after = run(400);
        check(c.goesOn ? after > 0.001f : after == 0, c.goesOn ? "a pause cut a note of a song that goes on" : "a note rang on after the DAW's pause");
        midi.addEvent(juce::MidiMessage::noteOn(1, 62, 1.0f), 0);
        check(run(40) > 0.001f, "no note after the pause");
    }
    p.setPlayHead(nullptr);
    p.releaseResources();

    // The mod wheel doesn't spring back, so it keeps its place through a bypass: the same note as with the wheel moved after it.
    const auto noteWithWheel = [&](int wheelInBlock)
    {
        auto fresh = std::make_unique<PhoqerAudioProcessor>();
        fresh->prepareToPlay(48000, 128);
        double sum = 0;
        for (int i = 0; i < 100; ++i)
        {
            midi.clear();
            if (i == wheelInBlock) midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
            if (i == 2) midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            fresh->processBlock(buffer, midi);
            sum += buffer.getRMSLevel(0, 0, 128);
            if (i == 0) { midi.clear(); fresh->processBlockBypassed(buffer, midi); }
        }
        midi.clear();
        return sum;
    };
    check(noteWithWheel(0) == noteWithWheel(1) && noteWithWheel(1) != noteWithWheel(-1), "the mod wheel lost its place in the bypass");

    // ARP switched on over held keys (POLY and MONO): they end, though their releases now go to the ARP. New keys play it.
    for (const bool mono : { false, true })
    {
        auto engine = std::make_unique<phoqer::PhoqerEngine>();
        engine->prepare(48000, 128, 2);
        const auto voice = phoqer::characterPreset(phoqer::SealCharacter::groan);
        phoqer::MacroState m;
        m.loadedVoice = &voice; m.mono = mono; m.arp.on = false; m.space = 0;
        phoqer::AudioBuffer out(2, 128);
        const auto play = [&](int blocks, std::vector<phoqer::MidiEvent> events)
        {
            for (int i = 0; i < blocks; ++i) { engine->process(out, events.data(), static_cast<int>(events.size()), m, 0); events.clear(); }
            return engine->getActiveVoiceCount();
        };
        check(play(60, { { phoqer::MidiEventType::noteOn, 0, 0, 48, 0.9f }, { phoqer::MidiEventType::noteOn, 0, 0, 55, 0.9f } }) > 0, "no held notes before ARP");
        m.arp.on = true;
        check(play(3000, {}) == 0, "a held note hangs when ARP is switched on");
        check(play(200, { { phoqer::MidiEventType::noteOff, 0, 0, 48, 0 }, { phoqer::MidiEventType::noteOff, 0, 0, 55, 0 }, { phoqer::MidiEventType::noteOn, 0, 0, 60, 0.9f } }) > 0
              && engine->getLastArpStepAt() >= 0, "ARP does not play new keys");
        m.arp.on = false;
        check(play(3000, {}) == 0, "a note hangs when ARP is switched off");
    }
    std::cout << "PRESET_AND_HELD_NOTE_FIXES_OK\n";
}

// SPACE's rooms: the spread convolution against the plain sum, for any buffer size; then the rooms as they are played.
void rooms()
{
    juce::Random random(1);
    for (int order = 1; order <= 14; ++order)     // the rooms' own transform against JUCE's, there and back, in steps of about the same length
    {
        const int size = 1 << order;
        SpreadTransform transform;
        transform.prepare(order);
        std::vector<float> samples(static_cast<size_t>(2 * size)), spectrum(static_cast<size_t>(2 * (size + 1))), known(static_cast<size_t>(4 * size));
        for (auto& v : samples) v = 2.0f * random.nextFloat() - 1.0f;
        std::copy(samples.begin(), samples.end(), known.begin());
        juce::dsp::FFT(order + 1).performRealOnlyForwardTransform(known.data(), true);
        const auto finish = [&] { int all = 0, most = 0; while (const int work = transform.step()) { all += work; most = juce::jmax(most, work); } check(all == transform.workToTransform() && most <= 2048, "a step of the rooms' transform is too long"); };
        transform.loadSamples(samples.data());
        finish();
        for (int bin = 0; bin < size;) bin = transform.saveSpectrum(spectrum.data(), bin);
        float off = 0.0f;
        for (int k = 0; k <= size; ++k) off = juce::jmax(off, std::abs(spectrum[static_cast<size_t>(k)] - known[static_cast<size_t>(2 * k)]), std::abs(spectrum[static_cast<size_t>(size + 1 + k)] - known[static_cast<size_t>(2 * k + 1)]));
        check(off < 3.0e-6f * static_cast<float>(size) + 1.0e-5f, "the rooms' transform is wrong");
        for (int bin = 0; bin < size;) bin = transform.loadSpectrum(spectrum.data(), bin);
        finish();
        for (int i = 0; i < 2 * size; ++i) check(std::abs(transform.sample(i) - samples[static_cast<size_t>(i)]) < 1.0e-5f, "the way back from a spectrum is wrong");
    }
    const auto noise = [&random](int channels, int n) { juce::AudioBuffer<float> b(channels, n); for (int c = 0; c < channels; ++c) for (int i = 0; i < n; ++i) b.setSample(c, i, random.nextFloat() - 0.5f); return b; };
    constexpr int length = 13000, heard = 24000;
    const auto tail = noise(2, length), other = noise(2, 9000), input = noise(1, heard);
    const auto exact = [&](const juce::AudioBuffer<float>& h, int side, int at)     // the sum itself, for one sample
    {
        double sum = 0;
        for (int k = std::max(0, at - RoomConvolver::delay - heard + 1); k < h.getNumSamples() && k <= at - RoomConvolver::delay; ++k) sum += h.getSample(side, k) * input.getSample(0, at - RoomConvolver::delay - k);
        return sum;
    };
    for (const int block : { 1, 37, 64, 480, 4096, 0 })     // 0: a different one every time
    {
        RoomConvolver c;
        c.prepare(48000, 20000);
        c.load(tail, 1);
        c.settle();
        juce::AudioBuffer<float> out(2, heard);
        int changed = 0;
        for (int at = 0; at < heard;)
        {
            const int n = std::min(heard - at, block > 0 ? block : 1 + random.nextInt(700));
            if (changed == 0 && at + n >= 12000) { c.load(other, 1); changed = at; }     // another LENGTH: soon everything already played rings in the new tail
            auto part = std::vector<float>(input.getReadPointer(0, at), input.getReadPointer(0, at) + n);
            c.process(part.data(), out.getWritePointer(0, at), out.getWritePointer(1, at), n, 1);
            at += n;
        }
        c.tidy();
        for (int side = 0; side < 2; ++side)
        {
            for (int at = 0; at < changed; at += 97) check(std::abs(out.getSample(side, at) - exact(tail, side, at)) < 0.002, "a room's tail is not what it should be");
            for (int at = changed + 3 * 4096; at < heard; at += 7) check(std::abs(out.getSample(side, at) - exact(other, side, at)) < 0.002, "a room's new tail is not what it should be");
        }
        check(c.ringing(), "a room went silent too early");
    }

    const auto phraseOnce = [](int room, float space, auto&& before, double& stall)     // two notes, then the room rings
    {
        auto owner = std::make_unique<PhoqerAudioProcessor>();
        auto& p = *owner;
        p.setRateAndBufferSizeDetails(48000, 256);
        set(p, "room", static_cast<float>(room)); set(p, "space", space);
        p.prepareToPlay(48000, 256);
        juce::AudioBuffer<float> out(2, 256 * 900);
        stall = 0;
        double last = juce::Time::getMillisecondCounterHiRes();
        for (int b = 0; b < 900; ++b)
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            stall = std::max(stall, now - last);
            last = now;
            juce::MidiBuffer midi;
            if (b == 0 || b == 150) midi.addEvent(juce::MidiMessage::noteOn(1, b == 0 ? 40 : 47, 0.9f), 0);
            if (b == 100 || b == 280) midi.addEvent(juce::MidiMessage::noteOff(1, b == 100 ? 40 : 47), 0);
            before(p, b);
            juce::AudioBuffer<float> part(out.getArrayOfWritePointers(), 2, b * 256, 256);
            p.processBlock(part, midi);
        }
        for (int c = 0; c < 2; ++c) for (int i = 0; i < out.getNumSamples(); ++i) check(std::isfinite(out.getSample(c, i)), "a room makes sound that is no number");
        return out;
    };
    const auto phrase = [&phraseOnce](int room, float space, auto&& before)     // a PC so busy that it stops for 0.3 s ends the held notes, as meant: then once more
    {
        for (int tries = 0; ; ++tries)
        {
            double stall = 0;
            auto out = phraseOnce(room, space, before, stall);
            if (stall < 290.0 || tries == 9) return out;
            std::cout << "the PC stopped for " << juce::roundToInt(stall) << " ms, once more\n";
        }
    };
    const auto nothing = [](PhoqerAudioProcessor&, int) {};
    const auto step = [](const juce::AudioBuffer<float>& b, int from, int to) { float most = 0; for (int i = from + 1; i < to; ++i) most = std::max(most, std::abs(b.getSample(0, i) - b.getSample(0, i - 1))); return most; };
    std::array<juce::AudioBuffer<float>, 4> sounds;
    for (int room = 0; room < 4; ++room) sounds[static_cast<size_t>(room)] = phrase(room, 0.6f, nothing);
    for (int a = 0; a < 4; ++a)
    {
        const auto& one = sounds[static_cast<size_t>(a)];
        check(one.getMagnitude(0, 256 * 280) > 0.01f && one.getMagnitude(0, one.getNumSamples()) <= 1.0f, "a room is silent or too loud");
        for (int b = a + 1; b < 4; ++b)
        {
            auto difference = one;
            for (int c = 0; c < 2; ++c) difference.addFrom(c, 0, sounds[static_cast<size_t>(b)], c, 0, one.getNumSamples(), -1.0f);
            check(difference.getMagnitude(0, one.getNumSamples()) > 0.01f, "two rooms sound the same");
        }
    }
    {   // the same song renders the same twice, whatever else the PC is doing
        auto again = phrase(1, 0.6f, nothing);
        for (int c = 0; c < 2; ++c) again.addFrom(c, 0, sounds[1], c, 0, again.getNumSamples(), -1.0f);
        check(again.getMagnitude(0, again.getNumSamples()) == 0, "the same song sounds different the second time");
    }
    // Through all the rooms, LENGTH and SPACE while two notes are held: no jump bigger than the seal's own.
    const auto wild = phrase(0, 0.6f, [](PhoqerAudioProcessor& p, int b)
    {
        if (b > 300 || b % 9 != 0) return;
        set(p, "room", static_cast<float>(b / 9 % 4)); set(p, "roomLength", static_cast<float>(b / 9 % 5) * 0.25f); set(p, "roomTone", b / 9 % 2 == 0 ? 0.0f : -0.5f);
        juce::Thread::sleep(40);     // the tails are made in the background
    });
    float usual = 0;
    for (const auto& s : sounds) usual = std::max(usual, step(s, 0, 256 * 280));
    check(step(wild, 0, 256 * 300) < 1.5f * usual, "changing the room clicks");
    // A steady tone shows every jump as a corner in the wave: values set and set back in CAVE, then a room entered and left, then SPACE jumping UNDER ICE.
    std::array<float, 4> corners {};     // left alone, values, rooms, SPACE
    for (int kind = 0; kind < 4; ++kind)
    {
        RoomReverb stage;
        phoqer::FdnSpace cave;
        stage.prepare(48000, 256);
        cave.prepare(48000, 256);
        juce::AudioBuffer<float> sound(2, 256);
        float last = 0, slope = 0;
        for (int b = 0; b < 1200; ++b)
        {
            phoqer::MacroState m;
            m.space = 0.8f;
            if (kind == 1 && b / 60 % 2 == 1) { m.roomTone = -1.0f; m.roomWidth = 0.0f; m.roomDuck = 0.5f; }
            if (kind == 2) m.room = b / 60 % 2 == 1 ? 1 + b / 120 % 3 : 0;
            if (kind == 3) { m.room = 1; m.space = b / 60 % 2 == 1 ? 1.0f : 0.05f; }
            for (int i = 0; i < 256; ++i) for (int c = 0; c < 2; ++c) sound.setSample(c, i, 0.3f * static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * 100.0 / 48000.0 * (b * 256 + i))));
            float* sides[] { sound.getWritePointer(0), sound.getWritePointer(1) };
            phoqer::AudioBuffer part(sides, 2, 256);
            stage.keepUp(m.room, m.roomLength);
            if (phoqer::RoomStage::plainCave(m) && ! stage.ringing()) cave.process(part, m.space);
            else stage.process(part, m, cave);
            for (int i = 0; i < 256; ++i)
            {
                const float now = sound.getSample(0, i) - last;
                if (b > 100) corners[static_cast<size_t>(kind)] = std::max(corners[static_cast<size_t>(kind)], std::abs(now - slope));
                slope = now;
                last = sound.getSample(0, i);
            }
        }
    }
    check(corners[1] < 3 * corners[0], "setting a value back in CAVE makes a tick");
    check(corners[2] < 3 * corners[0], "entering or leaving a room makes a tick");
    check(corners[3] < 3 * corners[0], "SPACE makes a tick UNDER ICE");
    std::cout << "ROOMS_OK\n";
}

// What the room's five values say is what is heard: measured on one click (LENGTH, TONE, WIDTH, SPACE) and on a second of noise (DUCK).
void roomValues()
{
    static constexpr int rate = 48000, block = 256, lead = 40 * block;     // the values glide to their places first
    using Buffer = juce::AudioBuffer<float>;
    const auto play = [](const phoqer::MacroState& m, float seconds, int sung)     // the room alone: what comes out, less the seal's own part
    {
        RoomReverb stage;
        phoqer::FdnSpace cave;
        stage.want(m.room, m.roomLength);
        stage.prepare(rate, block);
        cave.prepare(rate, block);
        juce::Random random(3);
        Buffer out(2, static_cast<int>(seconds * rate) / block * block);
        const float dryGain = 1.0f - 0.30f * 0.55f * m.space;
        for (int at = -lead; at < out.getNumSamples(); at += block)
        {
            Buffer sound(2, block);
            sound.clear();
            for (int i = 0; i < block; ++i) if (at + i >= 0 && at + i < sung) for (int c = 0; c < 2; ++c) sound.setSample(c, i, sung == 1 ? 1.0f : c == 0 ? 0.6f * (random.nextFloat() - 0.5f) : sound.getSample(0, i));
            const Buffer dry(sound);
            float* sides[] { sound.getWritePointer(0), sound.getWritePointer(1) };
            phoqer::AudioBuffer part(sides, 2, block);
            stage.process(part, m, cave);
            if (at >= 0) for (int c = 0; c < 2; ++c) for (int i = 0; i < block; ++i) out.setSample(c, at + i, sound.getSample(c, i) - (m.room == 1 ? 0.0f : dryGain * dry.getSample(c, i)));
        }
        if (m.room == 1 && sung == 1) out.clear(0, 480);     // under the ice the seal's own part is muffled, so the click itself is cut off
        return out;
    };
    const auto band = [](Buffer b, double hz)     // one octave
    {
        for (int c = 0; c < 2; ++c) for (int twice = 0; twice < 2; ++twice)
        {
            juce::dsp::IIR::Filter<float> up(juce::dsp::IIR::Coefficients<float>::makeHighPass(rate, static_cast<float>(hz / std::sqrt(2.0)))), down(juce::dsp::IIR::Coefficients<float>::makeLowPass(rate, static_cast<float>(hz * std::sqrt(2.0))));
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample(c, i, down.processSample(up.processSample(b.getSample(c, i))));
        }
        return b;
    };
    const auto energy = [](const Buffer& b, double from, double to) { double e = 0; for (int c = 0; c < 2; ++c) for (int i = static_cast<int>(from * rate); i < std::min(b.getNumSamples(), static_cast<int>(to * rate)); ++i) e += juce::square(static_cast<double>(b.getSample(c, i))); return e; };
    const auto ring = [&energy](const Buffer& b)     // seconds to -60 dB, from the fall between -8 and -28 dB of what is still to come
    {
        const double step = 0.01, whole = energy(b, 0, 1000);
        double left = whole, first = 0, last = 0;
        for (double at = 0; at < b.getNumSamples() / static_cast<double>(rate) && last == 0; at += step)
        {
            left -= energy(b, at, at + step);
            const double level = 10 * std::log10(std::max(1e-12, left / whole));
            if (first == 0 && level < -8) first = at;
            if (level < -28) last = at;
        }
        return 3.0 * (last - first);
    };
    const auto db = [](double a, double b) { return 10 * std::log10(a / b); };
    std::cout << std::fixed << std::setprecision(1);
    for (int room = 0; room < 4; ++room)
    {
        phoqer::MacroState m;
        m.room = room;
        for (const auto& [length, space] : { std::pair { 0.0f, 1.0f }, std::pair { 0.5f, 0.2f }, std::pair { 0.5f, 1.0f }, std::pair { 0.8f, 1.0f }, std::pair { 1.0f, 1.0f } })
        {
            m.roomLength = length; m.space = space;
            const float shown = RoomReverb::seconds(room, length, space);
            const double heard = ring(band(play(m, shown * 1.1f + 0.7f, 1), room == 0 ? 250 : room == 3 ? 500 : 2000));
            std::cout << RoomReverb::name(room) << " SPACE " << 100 * space << "% LENGTH shown " << shown << " s, heard " << heard << " s\n";
            check(std::abs(heard / shown - 1) < 0.12, "LENGTH does not say how long the room rings");
        }
        m.roomLength = 0.5f; m.space = 1.0f;
        const auto plain = play(m, 2, 1);
        const auto with = [&](float phoqer::MacroState::* value, float to) { auto other = m; other.*value = to; return play(other, 2, 1); };
        const auto change = [&](const Buffer& b, double hz) { return db(energy(band(b, hz), 0.05, 2), energy(band(plain, hz), 0.05, 2)); };
        const auto dark = with(&phoqer::MacroState::roomTone, -1.0f), bright = with(&phoqer::MacroState::roomTone, 1.0f);
        std::cout << "  TONE -100: lows " << change(dark, 125) << ", highs " << change(dark, 8000) << " dB; +100: lows " << change(bright, 125) << ", highs " << change(bright, 8000) << " dB\n";
        check(change(dark, 8000) < -12 && std::abs(change(dark, 125)) < 3 && change(bright, 8000) > 4 && change(bright, 125) < -3, "TONE does not go from dark to bright");
        const auto apart = [&energy](Buffer b) { Buffer both(b); both.addFrom(0, 0, b, 1, 0, b.getNumSamples()); both.clear(1, 0, both.getNumSamples()); b.addFrom(0, 0, b, 1, 0, b.getNumSamples(), -1.0f); b.clear(1, 0, b.getNumSamples()); return energy(b, 0.05, 2) / energy(both, 0.05, 2); };
        const double one = apart(plain), none = apart(with(&phoqer::MacroState::roomWidth, 0.0f)), two = apart(with(&phoqer::MacroState::roomWidth, 2.0f));
        std::cout << "  WIDTH 0%: the sides differ by " << std::sqrt(none / one) << ", 200%: " << std::sqrt(two / one) << " times as much as at 100%\n";
        check(none < 1e-6 && std::abs(std::sqrt(two / one) - 2) < 0.1, "WIDTH does not go from one side to twice as wide");
        const double half = db(energy(with(&phoqer::MacroState::space, 0.5f), 0.05, 2), energy(plain, 0.05, 2));
        std::cout << "  SPACE 50% against 100%: " << half << " dB\n";
        check(half < -4.5 && half > -14, "SPACE does not set how much of the room is heard");
        if (room == 1) continue;     // under the ice the seal's own sound changes too, so the room can't be taken apart here; DUCK is the same code
        auto ducked = m;
        ducked.roomDuck = 1.0f;
        const auto free = play(m, 2.2f, rate), back = play(ducked, 2.2f, rate);     // the shortest room is silent 1.2 s after the noise
        const double during = db(energy(back, 0.5, 1), energy(free, 0.5, 1)), after = db(energy(back, 1.9, 2.1), energy(free, 1.9, 2.1));
        std::cout << "  DUCK 100%: " << during << " dB while the seal sings, " << after << " dB after it stopped\n";
        check(during < -15 && after > -2, "DUCK does not step back while the seal sings");
    }
    std::cout << "ROOM_VALUES_OK\n";
}

// The dark line on the seal's picture and the room behind it, as the mouse uses them.
void roomView()
{
    auto owner = std::make_unique<PhoqerAudioProcessor>();
    auto& p = *owner;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    auto& view = dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
    phoqer::ui::WindowControls app;
    app.audioSettings = [] {};
    view.setWindowControls(app);     // Ctrl+Z is the app's
    auto* room = dynamic_cast<phoqer::ui::RoomView98*>(view.findChildWithID("roomView"));
    check(room != nullptr && room->isVisible(), "the line on the seal's picture is missing");
   #if JUCE_MAC
    constexpr int soft = 1;     // macOS smooths small letters over the pixel beside them
   #else
    constexpr int soft = 0;
   #endif
    const auto ink = [&](juce::Rectangle<int> where, int scale)     // the white parts from left to right, split where more than four columns are not white: x from and to, y from and to
    {
        const auto image = room->createComponentSnapshot(where, true, static_cast<float>(scale));
        std::vector<std::array<int, 4>> parts;
        for (int x = 0; x < image.getWidth(); ++x)
            for (int y = 0; y < image.getHeight(); ++y)
                if (image.getPixelAt(x, y).getPerceivedBrightness() > 0.8f)
                {
                    if (parts.empty() || x - parts.back()[1] > 4 * scale) parts.push_back({ x, x, y, y });
                    auto& now = parts.back();
                    now[1] = x; now[2] = std::min(now[2], y); now[3] = std::max(now[3], y);
                }
        check(! parts.empty(), "words or an arrow of the room are missing");
        return parts;
    };
    using Part = phoqer::ui::RoomView98::Part;
    double clock = 7000.0;
    const auto mouse = [&](Part part, float up = 0.0f, bool twice = false)
    {
        const auto now = juce::Time::getCurrentTime();
        const auto from = room->area(part).getCentre();
        const auto at = [&](float y) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), { from.x, from.y - y }, juce::ModifierKeys::leftButtonModifier,
                                                              0.5f, 0.0f, 0.0f, 0.0f, 0.0f, room, room, now, from, now, twice ? 2 : 1, y != 0.0f); };
        room->mouseDown(at(0.0f));
        if (up != 0.0f) room->mouseDrag(at(up));
        room->mouseUp(at(up));
        if (twice) room->mouseDoubleClick(at(0.0f));
        view.tick(clock += 1.0);
    };
    const auto wheel = [&](Part part, float up)
    {
        const auto now = juce::Time::getCurrentTime();
        const auto at = room->area(part).getCentre();
        juce::MouseWheelDetails turn;
        turn.deltaX = 0.0f; turn.deltaY = up; turn.isReversed = turn.isSmooth = turn.isInertial = false;
        room->mouseWheelMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, room, room, now, at, now, 0, false), turn);
        view.tick(clock += 1.0);
    };
    const auto undo = [&] { view.keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)); view.tick(clock += 1.0); };
    {
        const auto parts = ink(room->area(Part::toggle).getSmallestIntegerContainer(), 1);
        int top = 99, bottom = 0;
        for (size_t k = 0; k + 1 < parts.size(); ++k) { top = std::min(top, parts[k][2]); bottom = std::max(bottom, parts[k][3]); }
        std::cout << "  the closed line: letters from " << top << " to " << bottom << ", arrow from " << parts.back()[2] << " to " << parts.back()[3] << "\n";
        check(bottom - top == 4 || (soft && bottom - top <= 5), "the closed line's letters are not on whole pixels");
        check(std::abs(top + bottom - parts.back()[2] - parts.back()[3]) <= 2 * soft, "the closed line's arrow is not level with its letters");
    }
    check(! room->isOpen() && ! room->hitTest(100, 60) && ! room->hitTest(8, 8), "the closed room is in the way of the seal");
    set(p, "space", 0.2f);
    view.tick(clock);
    mouse(Part::space, 55.0f);
    check(std::abs(get(p, "space") - 0.45f) < 0.01f && ! room->isOpen(), "SPACE does not follow the mouse on the closed line");
    mouse(Part::space); mouse(Part::space, 0.0f, true);     // a double-click there only opens the room
    check(room->isOpen() && std::abs(get(p, "space") - 0.45f) < 0.01f, "opening the room with a double-click changes SPACE");
    mouse(Part::toggle);
    check(! room->isOpen(), "a click on the line does not close the room");
    mouse(Part::toggle);
    check(room->isOpen() && room->hitTest(100, 60) && room->hitTest(8, 8) && room->room() == 0, "a click on the line does not open the room");
    // The room's name stands in the middle between its arrows, and the arrows are level with the letters.
    for (int r = 0; r < 4; ++r)
        for (const int scale : { 1, 2, 3 })
        {
            set(p, "room", static_cast<float>(r));
            view.tick(clock += 1.0);
            const auto bar = room->area(Part::previous).getUnion(room->area(Part::next)).withTrimmedRight(-8.0f).getSmallestIntegerContainer();
            const auto parts = ink(bar, scale);
            const auto left = parts.front(), right = parts.back(), first = parts[1], last = parts[parts.size() - 2];
            const int off = std::abs((first[0] - left[1]) - (right[0] - last[1])), high = std::abs(left[2] + left[3] - first[2] - first[3]);
            if (off + high > 0) std::cout << "  " << RoomReverb::name(r) << " x" << scale << ": " << off << " off sideways, " << 0.5 * high << " up or down\n";
            check(off <= soft * scale, "the room's name is not in the middle between its arrows");
            check(high <= 2 * soft * scale && right[2] == left[2] && right[3] == left[3], "the arrows are not level with the room's name");
        }
    {   // the arrow that closes it stands in the middle of the table
        const auto corner = room->area(Part::toggle).getSmallestIntegerContainer();
        const auto arrow = ink(corner, 1).back();
        check(std::abs(arrow[2] + arrow[3] + 1 - corner.getHeight()) <= 1, "the arrow of the table is not in its middle");
    }
    set(p, "room", 0.0f);
    view.tick(clock += 1.0);
    mouse(Part::next);
    check(get(p, "room") == 1 && room->room() == 1, "the right arrow does not go to the next room");
    mouse(Part::previous); mouse(Part::previous);
    check(get(p, "room") == 3 && room->room() == 3, "the left arrow does not go round to the last room");
    undo();
    check(get(p, "room") == 0, "undo does not bring the last room back");
    mouse(Part::space, 0.0f, true);
    for (const auto& [part, id, expected] : { std::tuple { Part::space, "space", get(p, "space") + 0.25f }, std::tuple { Part::length, "roomLength", 0.75f }, std::tuple { Part::tone, "roomTone", 0.5f }, std::tuple { Part::width, "roomWidth", 1.5f }, std::tuple { Part::duck, "roomDuck", 0.25f } })
    {
        const float before = get(p, id);
        mouse(part, 55.0f);
        check(std::abs(get(p, id) - expected) < 0.011f, "a value in the room does not follow the mouse");
        undo();
        check(get(p, id) == before, "undo does not bring a value in the room back");
        mouse(part, 900.0f);
        check(p.getParameters().getParameter(id)->getValue() == 1.0f, "a value in the room does not reach its end");
        mouse(part, 0.0f, true);
        check(get(p, id) == before, "a double-click does not set a value back");
        wheel(part, 0.5f);
        check(get(p, id) > before, "the mouse wheel does not turn a value up");
        wheel(part, -5.0f);
        check(p.getParameters().getParameter(id)->getValue() == 0.0f, "the mouse wheel does not turn a value all the way down");
        mouse(part, 0.0f, true);
    }
    for (int seal = 0; seal < 3; ++seal)
    {
        set(p, "character", static_cast<float>(seal));
        view.tick(clock += 1.0);
        const auto picture = room->createComponentSnapshot(room->getLocalBounds());
        juce::int64 light = 0;
        for (int y = 0; y < 100; y += 5) for (int x = 0; x < picture.getWidth(); x += 5) light += picture.getPixelAt(x, y).getPerceivedBrightness() > 0.05f;
        check(light > 200, "a room has no picture");
    }
    const auto wait = [&] { for (int i = 0; i < 60; ++i) view.tick(clock += 1.0 / 30.0); };
    view.revealFishForTest();     // the fish needs the seal's picture to be fed
    wait();
    check(room->isOpen() && ! view.fishShowsForTest(), "the fish comes out although a room is open");
    mouse(Part::toggle);
    check(! room->isOpen(), "a click on the line does not bring the seal back");
    wait();
    check(! view.fishShowsForTest(), "the fish comes back by itself when the room is closed");
    view.revealFishForTest();
    wait();
    check(view.fishShowsForTest(), "the fish does not stay out beside the seal's picture");
    mouse(Part::toggle);
    wait();
    check(room->isOpen() && ! view.fishShowsForTest(), "the fish stays out when a room opens");
    mouse(Part::toggle);
    std::cout << "ROOM_VIEW_OK\n";
}

// What UNDO puts back, a sound as a line of text, preset files that were copied, and the settings the app and a DAW share.
void undoAndSharing()
{
    using namespace phoqer::ui;
    auto owner = std::make_unique<PhoqerAudioProcessor>();
    auto& p = *owner;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    auto& view = dynamic_cast<PhoqerEditor&>(*editor).getView();
    WindowControls app;
    app.audioSettings = [] {};
    view.setWindowControls(app);
    const auto press = [&](char letter) { view.keyPressed(juce::KeyPress(letter, juce::ModifierKeys::commandModifier, 0)); };
    const auto raw = [&](const char* id, float to) { p.getParameters().getParameter(id)->setValueNotifyingHost(p.getParameters().getParameter(id)->convertTo0to1(to)); };
    const auto byHand = [&](const char* id, float to) { auto* x = p.getParameters().getParameter(id); x->beginChangeGesture(); raw(id, to); x->endChangeGesture(); };

    // a whole drag on the BPM is one step
    set(p, "standaloneTempo", 120);
    byHand("boom", 0.8f);
    auto* tempo = view.findChildWithID("metroOpen");
    check(tempo != nullptr, "the BPM is missing");
    const auto now = juce::Time::getCurrentTime();
    const auto at = [&](float up) { return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), { 10.0f, 10.0f - up }, juce::ModifierKeys::leftButtonModifier, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                             tempo, tempo, now, { 10.0f, 10.0f }, now, 1, up != 0.0f); };
    tempo->mouseDown(at(0.0f));
    for (int i = 1; i <= 60; ++i) tempo->mouseDrag(at(static_cast<float>(i) * 3.0f));
    tempo->mouseUp(at(180.0f));
    check(get(p, "standaloneTempo") == 180, "the BPM does not follow the mouse");
    press('z');
    check(get(p, "standaloneTempo") == 120 && std::abs(get(p, "boom") - 0.8f) < 0.001f, "one UNDO does not take back the whole drag, or more than it");
    press('z');
    check(std::abs(get(p, "boom") - 0.5f) < 0.001f, "UNDO after the drag does not reach the change before it");

    // UNDO and REDO leave alone what the DAW has moved, before, during and after
    set(p, "air", 0.1f);
    auto* boom = p.getParameters().getParameter("boom");
    boom->beginChangeGesture(); raw("boom", 0.7f); raw("air", 0.4f); boom->endChangeGesture();
    raw("air", 0.8f);
    press('z');
    check(std::abs(get(p, "boom") - 0.5f) < 0.001f && std::abs(get(p, "air") - 0.8f) < 0.001f, "UNDO also moves what the DAW has moved");
    raw("air", 0.6f);
    press('y');
    check(std::abs(get(p, "boom") - 0.7f) < 0.001f && std::abs(get(p, "air") - 0.6f) < 0.001f, "REDO also moves what the DAW has moved");

    // a sound as text: everything comes back, drawn ARP steps too; an old line has none of the newer knobs
    set(p, "attack", 0.3f); set(p, "release", 0.6f); set(p, "honkSpeed", 2); set(p, "room", 2); set(p, "behavior", 3); set(p, "output", -9);
    p.setArpLane(3, { 0.5f, 0.4f, true });
    const auto lanes = p.saveArpLanes(), line = view.settingsText();
    check(line.startsWith("PHOQER character=") && line.contains(" arpLanes=") && ! line.contains(" voice=") && ! line.contains("output") && ! line.containsAnyOf("\r\n"), "COPY SETTINGS' line is not as it should be");
    check(view.useSettings("PHOQER character=1 behavior=2 boom=0.250"), "an old line is refused");
    check(get(p, "character") == 1 && std::abs(get(p, "boom") - 0.25f) < 0.001f && get(p, "attack") == 0 && get(p, "release") == 0 && get(p, "honkSpeed") == 1 && get(p, "room") == 0 && p.saveArpLanes() != lanes && std::abs(get(p, "output") + 9.0f) < 0.001f,
          "an old line keeps newer knobs of the sound before it, or changes OUTPUT");
    press('z');
    check(p.saveArpLanes() == lanes && get(p, "room") == 2 && get(p, "character") == 0, "UNDO does not bring drawn ARP steps back");
    press('y');
    check(p.saveArpLanes() != lanes && get(p, "room") == 0, "REDO does not take them away again");
    check(view.useSettings("  " + line + "\n") && view.settingsText() == line && p.saveArpLanes() == lanes, "a pasted line is not the sound that was copied");
    for (const char* wrong : { "", "PHOQER", "hello boom=0.5", "PHOQER nothing=1 boom", "PHOQER boom=nan" }) check(! view.useSettings(wrong), "text that is no sound was taken for one");
    check(view.settingsText() == line, "text that is no sound changed something");

    // a copied preset file is a preset of its own
    {
        PresetLibrary presets(p);
        const auto file = [](const char* name) { return PresetLibrary::folder().getChildFile(juce::String(name) + ".phqpreset"); };
        check(! file("PHQ TEST A").exists() && ! file("PHQ TEST B").exists(), "leftovers of an earlier run");
        check(presets.save("PHQ TEST A") && file("PHQ TEST A").copyFileTo(file("PHQ TEST B")), "saving a preset failed");
        presets.refresh();
        const auto count = [&](const char* name) { return std::count_if(presets.all().begin(), presets.all().end(), [&](const Preset& x) { return x.name == name; }); };
        const auto a = count("PHQ TEST A"), b = count("PHQ TEST B");
        const int second = presets.find("PHQ TEST B");
        presets.load(second);
        const bool right = presets.loadedName() == "PHQ TEST B" && presets.currentIndex() == second;
        file("PHQ TEST A").deleteFile(); file("PHQ TEST B").deleteFile();
        check(a == 1 && b == 1 && right, "a copied preset file shows up under the old name");
    }

    // the app and a DAW each hold these settings in memory: neither takes back what the other one changed
    {
        auto& mine = UiSettings::get();
        const auto file = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("PHOQER").getChildFile("PHOQER-ui.settings");
        const int movement = mine.roomMovement();
        const bool full = mine.startFullscreen();
        mine.setPendingUpdate({});     // saves what is waiting
        if (file.existsAsFile())
        {
            juce::PropertiesFile theirs(file, {});
            theirs.setValue("roomMovement", 2);
            check(theirs.save(), "the other program can't save");
            mine.setStartFullscreen(! full);
            mine.setPendingUpdate({});
            check(mine.roomMovement() == 2 && mine.startFullscreen() != full, "a setting of the other program was lost");
            juce::PropertiesFile later(file, {});
            check(later.getIntValue("roomMovement") == 2 && later.getBoolValue("startFullscreen") != full, "the shared file is missing one of the two");
        }
        mine.setRoomMovement(movement); mine.setStartFullscreen(full); mine.setPendingUpdate({});
    }

    // the fish song starts whatever the block size is (it counts down to its start in samples)
    for (const int block : { 1, 7, 63, 64, 100, 441, 512, 2399 })
    {
        phoqer::FishSong song;
        song.prepare(48000.0);
        song.start(0.05, 1);
        std::vector<float> left(static_cast<size_t>(block)), right(static_cast<size_t>(block));
        float loudest = 0.0f;
        for (int done = 0; done < 24000 && song.isPlaying(); done += block)
        {
            std::fill(left.begin(), left.end(), 0.0f); std::fill(right.begin(), right.end(), 0.0f);
            float* channels[] { left.data(), right.data() };
            phoqer::AudioBuffer buffer(channels, 2, block);
            song.process(buffer);
            for (const float v : left) loudest = juce::jmax(loudest, std::abs(v));
        }
        check(loudest > 0.01f, "the fish does not sing at this block size");
    }
    std::cout << "UNDO_AND_SHARING_OK\n";
}

// The moving rooms: every loop ends where it began, less movement means less movement, and the
// scoreboard counts the ring down.
void movingRooms()
{
    using namespace phoqer::ui;
    const auto copy = [](const RoomMotion& m) { return m.picture().createCopy(); };
    const auto differ = [](const juce::Image& a, const juce::Image& b, juce::Rectangle<int> where)
    {
        const juce::Image::BitmapData x(a, juce::Image::BitmapData::readOnly), y(b, juce::Image::BitmapData::readOnly);
        int n = 0;
        for (int j = where.getY(); j < where.getBottom(); ++j) for (int i = where.getX(); i < where.getRight(); ++i) n += x.getPixelColour(i, j) != y.getPixelColour(i, j);
        return n;
    };
    const juce::Rectangle<int> whole(488, 448), water(0, 340, 180, 108);
    using Amount = RoomMotion::Amount;
    for (int room = 0; room < 4; ++room)
    {
        RoomMotion m;
        m.load(room, room);
        m.advance({ 0.0, 0.0f, 5.0f, 600 }, Amount::off);     // the board and the TV get their first picture
        const auto still = copy(m);
        int moved = 0;
        for (int i = 1; i < 60; ++i) moved += ! m.advance({ i / 30.0, 1.0f, 5.0f, 600 }, Amount::off).isEmpty();
        check(moved == 0 && differ(still, m.picture(), whole) == 0, "a room moves although ROOM MOVEMENT is off");
    }
    for (const int room : { 0, 1 })
    {
        RoomMotion m;
        m.load(room, room);
        const auto still = copy(m);
        int changes = 0;
        double most98 = 0.0;
        for (int i = 0; i < 256; ++i)
        {
            changes += ! m.advance({ i / 30.0 + 0.001, i > 20 && i < 90 ? 0.9f : 0.0f, 5.0f, 600, i > 20 ? 1 : 0 }, Amount::full).isEmpty();
            most98 = juce::jmax(most98, m.seal().mouth());
        }
        check(most98 > 0.6 && m.seal().atRest() && changes > 20, "a seal does not sing in its room");
        check(differ(still, m.picture(), whole) == 0, "a room does not come back to its still picture");
    }
    {
        RoomMotion m;
        m.load(2, 2);
        m.advance({ 0.0, 0.0f, 5.0f, 600 }, Amount::off);
        const auto still = copy(m);
        for (int i = 0; i < 100; ++i) m.advance({ i * 0.1, 0.0f, 5.0f, 600 }, Amount::minimal);
        check(differ(still, m.picture(), water) == 0, "the water moves although only a little movement is wanted");
        for (int i = 0; i < 20; ++i) m.advance({ 10.0 + i / 30.0, 0.0f, 5.0f, 600 }, Amount::full);
        check(differ(still, m.picture(), water) > 1000, "the water stands still");
        std::array<int, 8> channels {};
        for (int i = 0; i < 6000; ++i) { m.advance({ 1000.0 + i * 40.0, 0.0f, 5.0f, 600 }, Amount::minimal); ++channels[static_cast<size_t>(m.channel())]; }
        check(channels[4] > 20 && channels[4] < 120, "the rare one on the TV comes too often or never");     // about 60 in 6000
        for (const int usual : { 0, 1, 2, 3, 5 }) check(channels[static_cast<size_t>(usual)] > 900, "the TV leaves a channel out");
    }
    {
        RoomMotion m;
        const auto text = [&](double seconds, float loud) { return m.boardText({ seconds, loud, 5.0f, 21 * 60 + 47 }); };
        check(text(1.0, 0.0f) == "21:47" && text(3.0, 0.5f) == "5.0" && text(7.0, 0.5f) == "5.0" && text(9.5, 0.0f) == "2.5" && text(12.05, 0.0f) == "0.0" && text(12.7, 0.0f) == "21:47",
              "the scoreboard does not count the ring down");
        m.load(3, 0);
        text(16.0, 0.5f);
        m.load(3, 1);
        check(text(18.0, 0.0f) == "3.0", "another seal wipes the scoreboard");
        check(text(20.0, 0.5f) == "5.0" && text(24.0, 0.0f) == "1.0" && text(24.1, 0.5f) == "5.0", "a new note does not set the scoreboard back");
    }

    Pace pace;     // what makes AUTO choose the smaller movement
    const auto after = [&](std::initializer_list<std::pair<double, double>> seconds, bool tells = true)
    {
        pace.open(false);
        pace.second(1.0, 0.0, true, false);     // opening costs what it costs
        for (const auto& [share, shown] : seconds) pace.second(share, shown, tells, false);
        return pace.level;
    };
    check(after({ { 0.003, 1.0 }, { 0.004, 1.0 }, { 0.003, 1.0 } }) == Pace::full, "a fast PC gets the smaller movement");
    check(after({ { 0.02, 1.0 }, { 0.02, 1.0 } }) == Pace::minimal && after({ { 0.003, 0.5 }, { 0.003, 0.5 } }) == Pace::minimal, "a slow PC keeps the full movement");
    check(after({ { 0.003, 0.4 }, { 0.003, 1.0 }, { 0.003, 1.0 }, { 0.02, 1.0 }, { 0.003, 1.0 } }) == Pace::full, "one hiccup is enough for the smaller movement");
    check(after({ { 0.02, 1.0 }, { 0.02, 1.0 }, { 0.02, 1.0 } }, false) == Pace::full, "dragging a knob counts against the room");
    pace.open(false);
    check(pace.second(0.001, 1.0, true, true) == Pace::minimal && pace.second(0.001, 1.0, true, false) == Pace::minimal, "the sound does not come first");
    const auto until = [&](Pace::Level wanted, double shown) { int n = 0; while (pace.level != wanted && n < 5000) { pace.second(0.003, shown, true, false); ++n; } return n; };
    pace.open(true);
    check(until(Pace::full, 1.0) == 10, "a PC that was busy once keeps the small movement");
    until(Pace::minimal, 0.4);
    const int first = until(Pace::full, 1.0);
    until(Pace::minimal, 0.4);
    const int second = until(Pace::full, 1.0);
    check(first == 10 && second == 30, "a slow PC gets the full movement again too often or never");
    for (const auto [amount, sings] : { std::pair { RoomMotion::Amount::full, true }, { RoomMotion::Amount::minimal, true }, { RoomMotion::Amount::off, false } })     // the seal sings unless ROOM MOVEMENT is OFF
    {
        RoomMotion m;
        m.load(2, 2);
        m.advance({ 0.0, 0.0f, 5.0f, 600 }, amount);
        double open = 0.0;
        for (int i = 1; i < 60; ++i) { m.advance({ i / 30.0, i > 10 && i < 40 ? 0.6f : 0.0f, 5.0f, 600, i > 10 ? 1 : 0, 0.8f }, amount); open = juce::jmax(open, m.seal().mouth()); }
        check((open > 0.5) == sings, "the seal does not sing in the small movement, or it sings when nothing should move");
    }
    std::cout << "MOVING_ROOMS_OK\n";
}

// How the seal sings: the mouth shuts and opens on every single call, a held one keeps it as open as it is loud, in the quiet it
// rests, and it always comes back to the very same picture.
void livelySeal()
{
    using namespace phoqer::ui;
    check(RoomMotion::filesAreWhole(), "a file of the rooms does not unpack to what was packed");
    juce::Random random(11);
    constexpr double frame = 1.0 / 60.0;
    const auto adds = [&](const LivelyHead& h)
    {
        float all = 0.0f;
        for (int k = 0; k < h.mix().count; ++k)
        {
            check(juce::isPositiveAndBelow(h.mix().position[static_cast<size_t>(k)], LivelyHead::positions), "the seal wants a picture that isn't there");
            check(h.mix().part[static_cast<size_t>(k)] > 0.0f, "the seal wants less than nothing of a picture");
            all += h.mix().part[static_cast<size_t>(k)];
        }
        check(std::abs(all - 1.0f) < 0.004f, "the seal's pictures do not add up to one");
    };
    for (const int every : { 4, 5, 6, 8, 12, 20, 42 })     // frames from call to call: 15 a second, as nobody can play, down to slow ones
    {
        LivelyHead h;
        h.tick(frame, {}, true, random);
        for (int n = 1; n <= 24; ++n)
        {
            double least = 1.0, most = 0.0;
            for (int i = 0; i < every; ++i)
            {
                h.tick(frame, { 0.6f, n, 0.8f }, true, random);
                adds(h);
                if (i < 3) least = juce::jmin(least, h.mouth());
                most = juce::jmax(most, h.mouth());
            }
            check(most > 0.50, "the mouth stays shut on a call");
            check(n == 1 || least < 0.40, "the mouth does not shut between two calls");
            check(most - (n == 1 ? 0.0 : least) > 0.30, "a call hardly moves the mouth");
        }
        for (int i = 0; i < 60; ++i) h.tick(frame, { 0.0f, 24 }, true, random);
        check(h.atRest(), "the seal does not come to rest after the last call");
    }
    const auto held = [&](float loud) { LivelyHead h; h.tick(frame, {}, true, random); for (int i = 0; i < 90; ++i) h.tick(frame, { loud, 1, 0.8f }, true, random); return h.mouth(); };
    check(held(0.55f) > held(0.15f) + 0.12 && held(0.15f) > 0.25, "a held call does not keep the mouth as open as it is loud");

    LivelyHead h;
    for (int i = 0; i < 60 * 60 * 20; ++i) { h.tick(frame, { 0.0f, 0 }, true, random); check(h.atRest(), "the seal moves in the quiet"); }     // twenty minutes of silence
    LivelyHead still;
    for (int i = 0; i < 60 * 60; ++i) { still.tick(frame, { 0.6f, i / 20 }, false, random); check(still.atRest(), "the seal moves although it should not"); }

    for (int room = 0; room < 4; ++room)     // every seal in every room, back to the very same picture
        for (int seal = 0; seal < 4; ++seal)
        {
            RoomMotion m;
            m.load(room, seal);
            m.advance({ 0.0, 0.0f, 5.0f, 600 }, RoomMotion::Amount::off);
            const auto rest = m.picture().createCopy();
            double t = 0.0;
            int n = 0, sang = 0;
            for (int i = 0; i < 60 * 8; ++i, t += frame)
            {
                if (i > 30 && i < 300 && i % 9 == 0) ++n;
                m.advance({ t, i > 30 && i < 305 ? 0.6f : 0.0f, 5.0f, 600, n, 0.9f }, RoomMotion::Amount::full);
                sang += m.seal().mouth() > 0.3;
            }
            while (! m.seal().atRest()) m.advance({ t += frame, 0.0f, 5.0f, 600, n }, RoomMotion::Amount::full);
            const juce::Image::BitmapData a(rest, juce::Image::BitmapData::readOnly), b(m.picture(), juce::Image::BitmapData::readOnly);
            const auto at = m.corner();
            int differ = 0;
            for (int y = 54; y < 84; ++y) for (int x = 64; x < 92; ++x) differ += a.getPixelColour(at.x + x, at.y + y) != b.getPixelColour(at.x + x, at.y + y);     // his face: beside it the lamps go on, and between the links of a chain the water
            if (sang <= 80 || differ > 3) std::cout << "room " << room << " seal " << seal << ": sang " << sang << ", " << differ << " dots differ" << std::endl; check(sang > 80 && differ <= 3, "a seal does not come back to its still picture");
        }
    std::cout << "LIVELY_SEAL_OK\n";
}

// The mouth against the real sound: PHOQER plays, the seal listens as in the window, and both are measured picture by picture.
void mouthOnTheSound()
{
    using namespace phoqer::ui;
    constexpr double rate = 48000.0;
    constexpr int part = 800;     // 60 pictures a second
    struct Key { double at, length; int note; };
    const auto times = [](int count, double every, double length) { std::vector<Key> k; for (int i = 0; i < count; ++i) k.push_back({ 0.5 + i * every, length, 36 + i % 5 * 3 }); return k; };
    struct Tune { const char* name; std::vector<Key> keys; int opens; };     // opens: how often the mouth has to open
    const std::vector<Tune> tunes { { "slow", times(6, 1.2, 0.5), 6 }, { "middle", times(10, 0.5, 0.25), 10 }, { "fast", times(16, 0.2, 0.1), 16 }, { "spam", times(24, 0.1, 0.05), 24 },
                                    { "chords", { { 0.5, 0.6, 36 }, { 0.512, 0.6, 43 }, { 0.527, 0.6, 48 }, { 2.0, 0.6, 38 }, { 2.009, 0.6, 45 }, { 2.021, 0.6, 50 } }, 2 },
                                    { "short, then long", { { 0.5, 0.12, 40 }, { 0.68, 1.6, 45 } }, 2 }, { "a run, then long", { { 0.5, 0.1, 36 }, { 0.65, 0.1, 38 }, { 0.8, 0.1, 40 }, { 0.95, 1.6, 45 } }, 4 } };
    bool shutAlong = false;
    for (int seal = 0; seal < 3; ++seal)
        for (const auto& tune : tunes)
        {
            const auto owner = std::make_unique<PhoqerAudioProcessor>();
            auto& p = *owner;
            p.setRateAndBufferSizeDetails(rate, part);
            set(p, "character", static_cast<float>(seal)); set(p, "space", 0.0f);
            p.prepareToPlay(rate, part);
            LivelyHead h;
            juce::Random random(5);
            std::vector<float> sound, mouth;
            juce::AudioBuffer<float> out(2, part);
            const double end = tune.keys.back().at + tune.keys.back().length + 1.5;
            for (int i = 0; i < juce::roundToInt(end * 60.0); ++i)
            {
                juce::MidiBuffer midi;
                for (const auto& k : tune.keys)
                {
                    const int on = juce::roundToInt(k.at * rate) - i * part, off = juce::roundToInt((k.at + k.length) * rate) - i * part;
                    if (juce::isPositiveAndBelow(on, part)) midi.addEvent(juce::MidiMessage::noteOn(1, k.note, 0.85f), on);
                    if (juce::isPositiveAndBelow(off, part)) midi.addEvent(juce::MidiMessage::noteOff(1, k.note), off);
                }
                p.processBlock(out, midi);
                const auto& t = p.getTelemetry();
                h.tick(1.0 / 60.0, { p.isSinging() ? t.readFace().intensity : 0.0f, static_cast<int>(t.getCallSerial()), 0.85f }, true, random);
                sound.push_back(out.getRMSLevel(0, 0, part));
                mouth.push_back(static_cast<float>(h.mouth()));
            }
            const float loudest = *std::max_element(sound.begin(), sound.end());
            int opens = 0, lastSound = 0, shut = 0, sings = 0, open98 = 0, early = 0;
            bool open = false;
            for (int i = 0; i < static_cast<int>(sound.size()); ++i)
            {
                const auto k = static_cast<size_t>(i);
                if (! open && mouth[k] > 0.45f) { open = true; ++opens; }
                if (open && mouth[k] < 0.25f) open = false;
                if (sound[k] > 0.05f * loudest) lastSound = i;
                if (mouth[k] > 0.15f) shut = i + 1;
                if (sound[k] > 0.2f * loudest) { ++sings; open98 += mouth[k] > 0.2f; }
                if (sound[k] < 0.001f * loudest && i < juce::roundToInt(tune.keys.front().at * 60.0)) early += mouth[k] > 0.05f;
            }
            int late = 0;     // from the key to the open mouth, against the key to the sound
            for (const auto& k : tune.keys)
            {
                const auto from = static_cast<size_t>(k.at * 60.0);
                size_t heard = from, seen = from;
                while (heard + 1 < sound.size() && sound[heard] < 0.1f * loudest) ++heard;
                while (seen + 1 < mouth.size() && mouth[seen] < 0.3f) ++seen;
                late = juce::jmax(late, static_cast<int>(seen) - static_cast<int>(heard));
            }
            std::cout << "MOUTH " << seal << ' ' << tune.name << ": opens " << opens << " of " << tune.opens << ", at most " << late * 1000 / 60 << " ms after the sound, shut " << (shut - lastSound) * 1000 / 60 << " ms after it ends, open in " << 100 * open98 / juce::jmax(1, sings) << " % of it\n";
            if (juce::SystemStats::getEnvironmentVariable("MOUTHS", {}).isNotEmpty()) { for (size_t i = 0; i < sound.size(); i += 2) std::cout << juce::roundToInt(100.0f * sound[i] / loudest) << ':' << juce::roundToInt(100.0f * mouth[i]) << ' '; std::cout << '\n'; }
            check(opens == tune.opens && early == 0, "the mouth does not open once for every note");
            check(late <= 4 && shut - lastSound <= 15, "the mouth is late");
            shutAlong = shutAlong || open98 * 100 < sings * (tune.keys.size() > 12 ? 45 : 75);     // in a run it shuts before each new note
        }
    check(! shutAlong, "the mouth is shut while the seal is heard");
    std::cout << "MOUTH_ON_THE_SOUND_OK\n";
}

// What the seals wear: the rule over many starts, that a run keeps its draw, and that every piece is on its sheet.
void metronomeAudio()
{
    const phoqer::MetronomeSettings flat { 0.7f, 4, false, 0 };     // timing is measured on unaccented clicks
    // Verify sample-accurate beat intervals across supported rates, block sizes and tempo bounds.
    for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (int size : { 32, 64, 128, 512, 1024 })
            for (float bpm : { 20.0f, 120.0f, 400.0f })
            {
                phoqer::Metronome click;
                click.prepare(rate);
                phoqer::AudioBuffer buffer(2, size);
                const double interval = rate * 60.0 / bpm;
                const int total = static_cast<int>(std::ceil(interval * 2.2));
                std::vector<int> starts;
                int lastSound = -static_cast<int>(rate);
                for (int offset = 0; offset < total; offset += size)
                {
                    buffer.clear();
                    click.process(buffer, true, bpm, flat);
                    for (int i = 0; i < size; ++i)
                        if (std::abs(buffer.getSample(0, i)) > 0.001f)
                        {
                            const int sample = offset + i;
                            if (sample - lastSound > static_cast<int>(0.05 * rate)) starts.push_back(sample);
                            lastSound = sample;
                            check(buffer.getSample(0, i) == buffer.getSample(1, i), "metronome stereo mismatch");
                        }
                }
                check(starts.size() == 3, "incorrect number of metronome beats");
                for (size_t i = 1; i < starts.size(); ++i)
                    check(std::abs((starts[i] - starts[i - 1]) - interval) <= 2.0, "metronome beat timing drift");
                for (int i = 0; i < 1500 / size + 2; ++i) { buffer.clear(); click.process(buffer, false, bpm, flat); }
                check(buffer.getMagnitude(0, size) == 0, "disabled metronome kept clicking");
            }

    phoqer::Metronome click;
    click.prepare(48000);
    phoqer::AudioBuffer sample(2, 1);
    std::vector<int> starts;
    int lastSound = -48000;
    for (int i = 0; i < 36000; ++i)
    {
        sample.clear(); click.process(sample, true, i < 12000 ? 120.0f : 240.0f, flat);
        if (std::abs(sample.getSample(0, 0)) > 0.001f)
        {
            if (i - lastSound > 2400) starts.push_back(i);
            lastSound = i;
        }
    }
    check(starts.size() == 3 && std::abs((starts[1] - starts[0]) - 18000) <= 2
          && std::abs((starts[2] - starts[1]) - 12000) <= 2, "tempo change lost metronome beat phase");
    click.reset();
    for (int i = 0; i < 1000; ++i)
    {
        sample.setSample(0, 0, 0.9661f); sample.setSample(1, 0, -0.9661f);
        click.process(sample, true, 400, flat);
        check(sample.getMagnitude(0, 1) <= 0.96611f, "metronome mix exceeded output ceiling");
    }

    // Check the real processor routing: audible monitor click, silent no-note WAV take.
    auto p = std::make_unique<PhoqerAudioProcessor>();
    p->prepareToPlay(48000, 128);
    set(*p, "metronomeEnabled", 1);
    check(p->getRecorder().start(48000, 2), "cannot start metronome recorder check");
    juce::AudioBuffer<float> monitor(2, 128);
    juce::MidiBuffer midi;
    float peak = 0;
    for (int i = 0; i < 40; ++i) { p->processBlock(monitor, midi); peak = std::max(peak, monitor.getMagnitude(0, 128)); }
    check(peak > 0.05f, "metronome did not reach standalone output");
    const auto take = p->getRecorder().stop();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader(wav.createReaderFor(take.createInputStream().release(), true));
    check(reader != nullptr && reader->lengthInSamples > 0, "metronome recorder check produced no take");
    juce::AudioBuffer<float> recorded(2, static_cast<int>(reader->lengthInSamples));
    check(reader->read(&recorded, 0, recorded.getNumSamples(), 0, true, true), "cannot read metronome recorder check");
    check(recorded.getMagnitude(0, recorded.getNumSamples()) == 0, "metronome leaked into WAV take");
    set(*p, "metronomeEnabled", 0);
    for (int i = 0; i < 10; ++i) p->processBlock(monitor, midi);
    check(monitor.getMagnitude(0, 128) == 0, "processor kept clicking after disable");
    p->releaseResources();
    // METRO.EXE settings: volume 0 is silent, every sound clicks, beat 1 is accented, the count-in is not recorded.
    {
        const auto peaks = [](phoqer::MetronomeSettings settings)
        {
            phoqer::Metronome m;
            m.prepare(48000);
            phoqer::AudioBuffer block(2, 12000);      // one beat at 240 BPM
            std::array<float, 2> result {};
            for (auto& r : result) { block.clear(); m.process(block, true, 240, settings); r = block.getMagnitude(0, 12000); }
            return result;
        };
        phoqer::MetronomeSettings quiet;
        quiet.volume = 0;
        check(peaks(quiet)[0] == 0, "metronome volume 0 still clicks");
        for (int sound = 0; sound < 3; ++sound)
        {
            phoqer::MetronomeSettings settings;
            settings.sound = sound;
            const auto beat = peaks(settings);
            check(beat[1] > 0.02f && beat[0] > beat[1] * 1.1f, "metronome sound silent or beat 1 not accented");
            settings.accent = false;
            const auto even = peaks(settings);
            check(std::abs(even[0] - even[1]) < even[1] * 0.05f, "accent off still accents");
        }
    }
    {
        auto q = std::make_unique<PhoqerAudioProcessor>();
        q->prepareToPlay(48000, 128);
        set(*q, "metronomeEnabled", 0);
        set(*q, "countIn", 1);                       // 1 bar of 4/4 at 120 BPM = 96000 samples
        check(q->getCountInBars() == 1 && q->getMetronomeBeatsPerBar() == 4, "count-in settings not read");
        check(q->getRecorder().start(48000, 2, 96000), "cannot start count-in recorder check");
        juce::AudioBuffer<float> block(2, 128);
        juce::MidiBuffer none;
        float countPeak = 0;
        for (int i = 0; i < 800; ++i) { q->processBlock(block, none); if (i < 20) countPeak = std::max(countPeak, block.getMagnitude(0, 128)); }
        check(countPeak > 0.05f, "count-in did not click with the metronome off");
        check(block.getMagnitude(0, 128) == 0, "click continued after the count-in with the metronome off");
        check(std::llround(q->getRecorder().seconds() * 48000) == 800 * 128 - 96000, "count-in was recorded or cut short");
        q->getRecorder().stop().moveToTrash();
        q->releaseResources();
    }
    std::cout << "METRONOME_AUDIO_OK: timing matrix, tempo change, stop, ceiling, monitor and recording routing, "
                 "volume, sounds, accent, count-in\n";
}

struct Metrics
{
    double peak = 0, square = 0, sum = 0, high = 0, spectral = 0;
    int samples = 0;
    juce::dsp::FFT fft { 11 };
    std::array<float, 4096> work {};
    int fill = 0;
    void add(const juce::AudioBuffer<float>& buffer)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            for (int c = 0; c < buffer.getNumChannels(); ++c)
            {
                const auto v = buffer.getSample(c, i);
                check(std::isfinite(v) && std::abs(v) <= 0.967f, "preset exceeded limiter ceiling or became nonfinite");
                peak = std::max(peak, static_cast<double>(std::abs(v)));
                square += v * v; sum += v; ++samples;
            }
            work[static_cast<size_t>(fill++)] = (buffer.getSample(0, i) + buffer.getSample(1, i)) * 0.5f;
            if (fill == 2048)
            {
                for (int n = 0; n < 2048; ++n)
                    work[static_cast<size_t>(n)] *= 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * n / 2047.0f);
                fft.performFrequencyOnlyForwardTransform(work.data());
                for (int bin = 1; bin < 1024; ++bin)
                {
                    const auto energy = static_cast<double>(work[static_cast<size_t>(bin)]) * work[static_cast<size_t>(bin)];
                    spectral += energy;
                    if (bin * 48000.0 / 2048 >= 6000) high += energy;
                }
                work.fill(0); fill = 0;
            }
        }
    }
};

void audit(const juce::File& folder)
{
    folder.createDirectory();
    juce::Array<juce::var> results;
    auto bankOwner = std::make_unique<PhoqerAudioProcessor>();
    auto& bank = *bankOwner;
    phoqer::ui::PresetLibrary library(bank);
    constexpr int block = 256;
    for (int preset = 0; preset < 16; ++preset)
    {
        juce::AudioBuffer<float> demo(2, 48000 * 9);
        demo.clear();
        for (int scenario = 0; scenario < 10; ++scenario)
        {
            auto owner = std::make_unique<PhoqerAudioProcessor>();
            auto& p = *owner;
            phoqer::ui::PresetLibrary presets(p);
            presets.load(preset);
            p.prepareToPlay(48000, block);
            const bool chord = scenario == 9;
            const int note = chord ? 48 : 36 + (scenario / 3) * 24;
            const float velocity = chord ? 1.0f : (scenario % 3 == 0 ? 0.25f : scenario % 3 == 1 ? 0.6f : 1.0f);
            Metrics metrics;
            juce::AudioBuffer<float> buffer(2, block);
            for (int b = 0; b < 375; ++b)
            {
                juce::MidiBuffer midi;
                if (b == 0)
                    for (int offset : { 0, 4, 7, 12 })
                    {
                        midi.addEvent(juce::MidiMessage::noteOn(1, note + offset, velocity), 0);
                        if (! chord) break;
                    }
                if (b == 281)
                    for (int offset : { 0, 4, 7, 12 })
                    {
                        midi.addEvent(juce::MidiMessage::noteOff(1, note + offset), 0);
                        if (! chord) break;
                    }
                p.processBlock(buffer, midi);
                metrics.add(buffer);
                // Fixed level examples: low, middle, high at full velocity, then a chord.
                if (scenario == 2 || scenario == 5 || scenario == 8 || scenario == 9)
                {
                    const int start = (scenario == 9 ? 3 : scenario / 3) * 108000 + b * block;
                    for (int c = 0; c < 2; ++c) demo.copyFrom(c, start, buffer, c, 0, block);
                }
            }
            check(metrics.peak > 0.0001, "silent factory preset");
            auto* row = new juce::DynamicObject;
            row->setProperty("preset", library.all()[static_cast<size_t>(preset)].name);
            row->setProperty("note", chord ? juce::var("48,52,55,60") : juce::var(note));
            row->setProperty("velocity", velocity);
            row->setProperty("peakDbFS", 20 * std::log10(metrics.peak));
            row->setProperty("rmsDbFS", 10 * std::log10(std::max(1.0e-15, metrics.square / metrics.samples)));
            row->setProperty("dc", metrics.sum / metrics.samples);
            row->setProperty("energyAbove6kHzPercent", metrics.spectral > 0 ? 100 * metrics.high / metrics.spectral : 0);
            results.add(juce::var(row));
        }
        auto name = library.all()[static_cast<size_t>(preset)].name.replaceCharacter(' ', '-');
        juce::WavAudioFormat wav;
        auto stream = folder.getChildFile(name + ".wav").createOutputStream();
        check(stream != nullptr, "cannot create demo WAV");
        stream->setPosition(0); stream->truncate();
        std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.release(), 48000, 2, 24, {}, 0));
        check(writer != nullptr && writer->writeFromAudioSampleBuffer(demo, 0, demo.getNumSamples()), "cannot write demo WAV");
        std::cout << "audited " << name << '\n';
    }
    check(folder.getChildFile("preset-audit.json").replaceWithText(juce::JSON::toString(juce::var(results))), "cannot write preset audit");
    std::cout << "FACTORY_PRESET_AUDIT_OK: 160 cases, 16 listening examples\n";
}
}

// REC while the disk can't keep up: the sound comes in far faster than it can be written, and nothing may go missing without a word.
void slowDisk(const juce::File& picture)
{
    auto owner = std::make_unique<PhoqerAudioProcessor>();
    auto& p = *owner;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    auto& view = dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
    phoqer::ui::WindowControls app;
    app.audioSettings = [] {};
    view.setWindowControls(app);
    constexpr int block = 512, blocks = 2000;
    p.prepareToPlay(48000.0, block);
    phoqer::ui::RecordControl98* rec = nullptr;
    for (auto* child : view.getChildren()) if (auto* found = dynamic_cast<phoqer::ui::RecordControl98*>(child)) rec = found;
    check(rec != nullptr && rec->onToggle != nullptr, "the REC button is missing");
    rec->onToggle();
    auto& recorder = p.getRecorder();
    check(recorder.isRecording(), "REC does not start");
    juce::AudioBuffer<float> sound(2, block);
    sound.clear();
    for (int i = 0; i < blocks; ++i) recorder.process(sound);
    rec->onToggle();
    const double all = static_cast<double>(blocks) * block / 48000.0, missing = recorder.missingSeconds();
    check(missing > 0.0 && std::abs(recorder.seconds() + missing - all) < 0.001, "sound the disk could not take is not counted");
    if (picture != juce::File())
    {
        juce::FileOutputStream out(picture);
        juce::PNGImageFormat().writeImageToStream(view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f), out);
    }
    recorder.stop().deleteFile();     // otherwise the closing window would save it
    std::cout << "SLOW_DISK_OK: " << all << " s came in, " << missing << " s could not be written and were counted\n";
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    try
    {
        if (argc == 3 && juce::String(argv[1]) == "disk") { slowDisk(juce::File(juce::String::fromUTF8(argv[2]))); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "seal") { livelySeal(); mouthOnTheSound(); return 0; }     // those two alone
        if (argc == 2 && juce::String(argv[1]) == "release") { releaseAndSpeeds(); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "closing") { closing(); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "stop") { stopMessages(); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "changes") { roomChanges(); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "tone") { toneAlmostZero(); return 0; }
        if (argc == 2 && juce::String(argv[1]) == "view") { roomView(); return 0; }
        stateAndControls();
        closing();
        stopMessages();
        roomChanges();
        toneAlmostZero();
        releaseAndSpeeds();
        presetAndHeldNoteFixes();
        rooms();
        roomValues();
        roomView();
        undoAndSharing();
        movingRooms();
        livelySeal();
        mouthOnTheSound();
        metronomeAudio();
        slowDisk({});
        if (argc == 2) audit(juce::File(juce::String::fromUTF8(argv[1])));
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
