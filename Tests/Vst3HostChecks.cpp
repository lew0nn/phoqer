#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
void check(bool condition, const char* message) { if (! condition) throw std::runtime_error(message); }
juce::AudioProcessorParameter& parameter(juce::AudioPluginInstance& plugin, const juce::String& name)
{
    for (auto* p : plugin.getParameters()) if (p->getName(100) == name) return *p;
    throw std::runtime_error("missing parameter " + name.toStdString());
}
void set(juce::AudioPluginInstance& p, const juce::String& name, float value)
{
    auto& param = parameter(p, name);
    param.beginChangeGesture(); param.setValueNotifyingHost(value); param.endChangeGesture();
}
struct Head final : juce::AudioPlayHead
{
    double bpm = 120;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info; info.setBpm(bpm); info.setIsPlaying(true); return info;
    }
};
struct Factory
{
    std::unique_ptr<juce::AudioPluginFormat> format = std::make_unique<juce::VST3PluginFormat>();
    juce::OwnedArray<juce::PluginDescription> descriptions;
    explicit Factory(const juce::String& path)
    {
       #if JUCE_MAC
        if (path.startsWith("AudioUnit:")) format = std::make_unique<juce::AudioUnitPluginFormat>();
       #endif
        format->findAllTypesForFile(descriptions, path);
        check(descriptions.size() == 1 && descriptions[0]->isInstrument, "plug-in scan failed");
    }
    std::unique_ptr<juce::AudioPluginInstance> make(double rate = 48000, int block = 512)
    {
        juce::String error;
        auto p = format->createInstanceFromDescription(*descriptions[0], rate, block, error);
        if (! p) throw std::runtime_error(error.toStdString());
        p->setRateAndBufferSizeDetails(rate, block);
        p->prepareToPlay(rate, block);
        return p;
    }
};
float render(juce::AudioPluginInstance& p, juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    buffer.clear(); p.processBlock(buffer, midi);
    float peak = 0;
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float v = buffer.getSample(c, i);
            check(std::isfinite(v) && std::abs(v) <= 0.967f, "VST3 output invalid or above ceiling");
            peak = std::max(peak, std::abs(v));
        }
    return peak;
}

void recallAndInstances(Factory& factory)
{
    auto a = factory.make(), b = factory.make();
    Head head; a->setPlayHead(&head); b->setPlayHead(&head);
    set(*a, "BOOM", 0.9f); set(*a, "TIDE", 0.2f); set(*a, "BEHAVIOR", 0.5f);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    render(*a, buffer, midi);
    check(std::abs(parameter(*b, "BOOM").getValue() - 0.5f) < 0.001f, "instances shared parameters");
    juce::MemoryBlock state;
    a->getStateInformation(state);
    b->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    render(*b, buffer, midi);
    for (const char* name : { "BOOM", "TIDE", "BEHAVIOR" })
        check(std::abs(parameter(*a, name).getValue() - parameter(*b, name).getValue()) < 0.001f, "VST3 session recall failed");
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    render(*a, buffer, midi);
    midi.clear();
    check(render(*b, buffer, midi) == 0, "instances shared voice state");

    // Editor recreation exercises the actual binary's editor and VST3 view adapter.
    for (int i = 0; i < 3; ++i)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(a->createEditorIfNeeded());
        check(editor != nullptr && editor->getWidth() > 0 && editor->getHeight() > 0, "VST3 editor failed");
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        check(image.isValid(), "VST3 editor snapshot failed");
    }
    a->setPlayHead(nullptr); b->setPlayHead(nullptr);
    a->releaseResources(); b->releaseResources();
    std::cout << "VST3_RECALL_INSTANCES_EDITOR_OK\n";
}

void tempo(Factory& factory)
{
    auto a = factory.make(), b = factory.make();
    Head slow, fast; slow.bpm = fast.bpm = 90;
    a->setPlayHead(&slow); b->setPlayHead(&fast);
    set(*a, "BEHAVIOR", 0.25f); set(*b, "BEHAVIOR", 0.25f);
    juce::AudioBuffer<float> x(2, 512), y(2, 512);
    double equalDifference = 0, tempoDifference = 0;
    for (int block = 0; block < 90; ++block)
    {
        juce::MidiBuffer ma, mb;
        if (block == 0)
        {
            ma.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            mb.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        }
        if (block == 45) fast.bpm = 180;
        render(*a, x, ma); render(*b, y, mb);
        for (int i = 0; i < 512; ++i)
        {
            auto& destination = block < 45 ? equalDifference : tempoDifference;
            destination += std::abs(x.getSample(0, i) - y.getSample(0, i));
        }
    }
    check(equalDifference < 0.001, "two instances at the same host tempo differ");
    check(tempoDifference > 0.01, "VST3 did not follow host tempo change");
    a->setPlayHead(nullptr); b->setPlayHead(nullptr);
    a->releaseResources(); b->releaseResources();
    std::cout << "VST3_HOST_TEMPO_OK\n";
}

void matrix(Factory& factory, const juce::File& report)
{
    juce::Array<juce::var> rows;
    for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (int block : { 32, 64, 128, 512, 1024 })
        {
            auto p = factory.make(rate, block);
            Head head; p->setPlayHead(&head);
            check(p->getLatencySamples() == std::max(8, static_cast<int>(0.002 * rate)), "VST3 latency reporting failed");
            double elapsed = 0, audioSeconds = 0;
            float peak = 0;
            for (int character = 0; character < 3; ++character)
                for (int mode = 0; mode < 5; ++mode)
                {
                    p->releaseResources(); p->prepareToPlay(rate, block);
                    set(*p, "CHARACTER", character * 0.5f);
                    set(*p, "BEHAVIOR", mode * 0.25f);
                    juce::AudioBuffer<float> buffer(2, block);
                    const int blocks = static_cast<int>(std::ceil(rate * 0.35 / block));
                    float casePeak = 0;
                    for (int b = 0; b < blocks; ++b)
                    {
                        juce::MidiBuffer midi;
                        if (b == 0)
                            for (int note : { 36, 43, 48, 52, 55, 60, 64, 67 })
                                midi.addEvent(juce::MidiMessage::noteOn(1, note, 1.0f), 0);
                        if (b == blocks - 1) midi.addEvent(juce::MidiMessage::allNotesOff(1), 0);
                        // Host-style automation at block boundaries, including extreme values.
                        const float automation = static_cast<float>(b % 17) / 16;
                        set(*p, "BOOM", automation); set(*p, "VOWEL", 1 - automation);
                        set(*p, "AIR", automation); set(*p, "TIDE", automation);
                        set(*p, "REVERB", automation); set(*p, "DETUNE", automation);
                        const auto start = juce::Time::getMillisecondCounterHiRes();
                        const float value = render(*p, buffer, midi);
                        elapsed += (juce::Time::getMillisecondCounterHiRes() - start) * 0.001;
                        audioSeconds += block / rate;
                        casePeak = std::max(casePeak, value);
                    }
                    check(casePeak > 0.00001f, "silent VST3 character/mode combination");
                    peak = std::max(peak, casePeak);
                }
            auto* row = new juce::DynamicObject;
            row->setProperty("sampleRate", rate); row->setProperty("blockSize", block);
            row->setProperty("cases", 15); row->setProperty("peak", peak);
            row->setProperty("offlineProcessPercentOfAudioTime", 100 * elapsed / audioSeconds);
            rows.add(juce::var(row));
            std::cout << "rate=" << rate << " block=" << block << " cases=15 CPU=" << 100 * elapsed / audioSeconds << "%\n";
            p->setPlayHead(nullptr); p->releaseResources();
        }
    check(report.replaceWithText(juce::JSON::toString(juce::var(rows))), "cannot save host report");
    std::cout << "VST3_MATRIX_OK: 300 character/mode/rate/block cases\n";
}

// 3 s of C3 from a fresh instance: controllers sent before the note and at 1.5 s, the key let go at 0.6 s or never.
std::vector<float> play(Factory& factory, std::vector<juce::MidiMessage> before, bool keyUp = false, std::vector<juce::MidiMessage> later = {},
                        float seal = 0.0f, float attack = 0.0f)
{
    auto p = factory.make();
    set(*p, "CHARACTER", seal); set(*p, "ATTACK", attack);
    juce::AudioBuffer<float> buffer(2, 480);
    std::vector<float> out;
    for (int block = 0; block < 300; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 0) for (auto& m : before) midi.addEvent(m, 0);
        if (block == 2) midi.addEvent(juce::MidiMessage::noteOn(1, 48, 0.8f), 0);
        if (block == 60 && keyUp) midi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
        if (block == 150) for (auto& m : later) midi.addEvent(m, 0);
        render(*p, buffer, midi);
        out.insert(out.end(), buffer.getReadPointer(0), buffer.getReadPointer(0) + 480);
    }
    p->releaseResources();
    return out;
}
float peakBetween(const std::vector<float>& x, int fromBlock, int toBlock)
{
    float peak = 0;
    for (int i = fromBlock * 480; i < toBlock * 480; ++i) peak = std::max(peak, std::abs(x[static_cast<size_t>(i)]));
    return peak;
}

// The DAW's pitch wheel, mod wheel, pedal and all-notes-off must reach the engine (no VST3 before 1.1.4 got them).
void midiControllers(Factory& factory)
{
    using M = juce::MidiMessage;
    const auto plain = play(factory, {});
    check(play(factory, {}) == plain, "the same note twice differs, so the controller checks mean nothing");
    check(play(factory, { M::pitchWheel(1, 16383) }) != plain, "the pitch wheel does nothing");
    check(play(factory, { M::controllerEvent(1, 1, 127) }) != plain, "the mod wheel does nothing");
    check(play(factory, { M::controllerEvent(1, 74, 20) }) == plain, "an unused controller changes the sound");
    const auto pedal = play(factory, { M::controllerEvent(1, 64, 127) }, true, { M::controllerEvent(1, 64, 0) });
    check(peakBetween(pedal, 110, 150) > 0.02f, "the pedal does not hold a note");
    check(peakBetween(pedal, 270, 300) < 0.001f, "the pedal does not let go");
    check(peakBetween(play(factory, {}, false, { M::allNotesOff(1) }), 270, 300) < 0.001f, "all notes off does not stop a note");
    std::cout << "HOST_MIDI_CONTROLLERS_OK\n";
}

// ATTACK through the host, on each free seal: fast is loud at once, slow is still quiet after 100 ms.
void attackKnob(Factory& factory)
{
    for (float seal : { 0.0f, 0.5f, 1.0f })
    {
        const auto fast = play(factory, {}, false, {}, seal, 0.02f), slow = play(factory, {}, false, {}, seal, 1.0f);
        check(peakBetween(fast, 2, 14) > 4.0f * peakBetween(slow, 2, 14), "ATTACK does nothing");
        check(peakBetween(slow, 200, 300) > 0.01f, "a slow ATTACK never arrives");
    }
    std::cout << "HOST_ATTACK_OK\n";
}

// A sound thread plays for 10 s while the message thread turns knobs, saves, loads and opens the window.
void busyHost(Factory& factory)
{
    auto p = factory.make(48000, 256);
    std::atomic<bool> stop { false }, bad { false };
    std::atomic<int> blocks { 0 };
    std::thread audio([&]
    {
        juce::Random random(3);
        juce::AudioBuffer<float> buffer(2, 256);
        while (! stop)
        {
            juce::MidiBuffer midi;
            if (random.nextInt(12) == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 36 + random.nextInt(40), 0.8f), random.nextInt(256));
            if (random.nextInt(14) == 0) midi.addEvent(juce::MidiMessage::allNotesOff(1), 255);
            try { render(*p, buffer, midi); } catch (const std::exception&) { bad = true; }
            ++blocks;
            juce::Thread::sleep(2);
        }
    });
    juce::Random random(5);
    juce::MemoryBlock state;
    for (int window = 0; window < 20; ++window)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditorIfNeeded());
        juce::Component host;
        host.setBounds(-6000, -6000, editor->getWidth(), editor->getHeight());
        host.addAndMakeVisible(*editor);
        host.setVisible(true);
        host.addToDesktop(juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses);
        for (int i = 0; i < 12; ++i)
        {
            for (const char* name : { "ATTACK", "DETUNE", "VOWEL", "BARK", "REVERB", "CHARACTER", "BEHAVIOR", "GLIDE", "MONO" })
                set(*p, name, random.nextFloat());
            if (i % 4 == 0) { state.reset(); p->getStateInformation(state); }
            if (i % 6 == 5) p->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
        }
    }
    stop = true;
    audio.join();
    check(! bad && blocks > 500, "playing while the window and the knobs move went wrong");
    p->releaseResources();
    std::cout << "HOST_BUSY_OK: " << blocks << " blocks\n";
}
}

// What a DAW's automation list gets: the 18 KYRAX settings are named KYRAX, and only YAP, ARP and NITRO can be automated.
void kyraxAutomation(Factory& factory)
{
    auto p = factory.make();
    int found = 0;
    for (auto* param : p->getParameters())
    {
        const auto name = param->getName(100);
        if (! name.startsWith("KYRAX")) { check(! name.containsIgnoreCase("NITRO") && ! name.containsIgnoreCase("ARP") && name != "YAP", "a KYRAX setting lost its KYRAX name"); continue; }
        ++found;
        const bool shouldAutomate = name == "KYRAX YAP" || name == "KYRAX NITRO" || name == "KYRAX ARP";
        std::cout << "  " << name << (param->isAutomatable() ? "  automatable\n" : "  window only\n");
        check(param->isAutomatable() == shouldAutomate, "the wrong KYRAX settings are automatable");
    }
    check(found == 18, "expected 18 KYRAX settings");
    std::cout << "VST3_KYRAX_AUTOMATION_OK: 18 settings named KYRAX, only YAP, ARP and NITRO automatable\n";
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    try
    {
        if (argc != 3) { std::cerr << "usage: PHOQERVst3HostChecks <PHOQER.vst3, or AudioUnit:... on a Mac> <report.json>\n"; return 2; }
        Factory factory(juce::String::fromUTF8(argv[1]));
        midiControllers(factory);
        attackKnob(factory);
        busyHost(factory);
        if (juce::String(argv[1]).startsWith("AudioUnit:")) { std::cout << "AU_HOST_CHECKS_OK\n"; return 0; }
        kyraxAutomation(factory);
        recallAndInstances(factory);
        tempo(factory);
        matrix(factory, juce::File(juce::String::fromUTF8(argv[2])));
        std::cout << "VST3_HOST_CHECKS_OK\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
