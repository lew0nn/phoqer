#include <juce_audio_utils/juce_audio_utils.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <vector>
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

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

// The DAW's pitch wheel, mod wheel, pedal and all-notes-off must reach the engine (no VST3 before 1.2.0 got them).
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

// CC 123 and CC 120 through the host: each stops its own channel only, and CC 120 does not wait for RELEASE.
void stopMessages(Factory& factory)
{
    using M = juce::MidiMessage;
    using Events = std::vector<std::pair<double, M>>;
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 64, 256 })
        {
            const auto levels = [&](bool mono, float release, const Events& events, const std::vector<double>& moments)     // the loudest of 40 ms from each moment on
            {
                auto p = factory.make(rate, block);
                set(*p, "MONO", mono ? 1.0f : 0.0f); set(*p, "RELEASE", release); set(*p, "REVERB", 0); set(*p, "DETUNE", 0);
                std::vector<float> loudest(moments.size());
                juce::AudioBuffer<float> buffer(2, block);
                for (int i = 0; i * block < (moments.back() + 0.05) * rate; ++i)
                {
                    const double t = i * block / rate;
                    juce::MidiBuffer midi;
                    for (const auto& [at, message] : events) if (at >= t && at < t + block / rate) midi.addEvent(message, juce::jlimit(0, block - 1, static_cast<int>((at - t) * rate)));
                    const float peak = render(*p, buffer, midi);
                    for (size_t k = 0; k < moments.size(); ++k) if (t >= moments[k] && t < moments[k] + 0.04) loudest[k] = std::max(loudest[k], peak);
                }
                p->releaseResources();
                return loudest;
            };
            constexpr float silent = 0.0005f, heard = 0.02f;
            const auto on = [](int channel, int key) { return M::noteOn(channel, key, 0.9f); };
            const auto off = [](int channel, int key) { return M::noteOff(channel, key); };
            auto l = levels(true, 0.001f, { { 0.05, on(1, 48) }, { 0.3, on(1, 60) }, { 0.6, M::allNotesOff(2) }, { 0.7, off(1, 60) }, { 1.2, off(1, 48) } }, { 1.1, 1.4 });
            check(l[0] > heard, "MONO: all notes off on another channel loses a held key");
            check(l[1] < silent, "MONO: the key it went back to hangs");
            l = levels(false, 1.0f, { { 0.05, on(1, 48) }, { 0.05, on(2, 55) }, { 0.6, M::allSoundOff(1) }, { 1.0, M::allSoundOff(2) } }, { 0.62, 0.9, 1.03 });
            check(l[0] > heard && l[1] > heard, "all sound off stops another channel too");
            check(l[2] < silent, "all sound off waits for RELEASE");
            l = levels(false, 1.0f, { { 0.0, M::controllerEvent(1, 64, 127) }, { 0.05, on(1, 48) }, { 0.4, off(1, 48) }, { 0.6, M::allSoundOff(1) }, { 0.8, M::controllerEvent(1, 64, 0) } }, { 0.5, 0.63, 0.85 });
            check(l[0] > heard && l[1] < silent && l[2] < silent, "all sound off leaves a note on the sustain pedal");
            l = levels(false, 1.0f, { { 0.05, on(1, 48) }, { 0.6, M::allNotesOff(1) } }, { 0.8 });
            check(l[0] > heard, "all notes off no longer rings as long as RELEASE says");
        }
    std::cout << "HOST_STOP_MESSAGES_OK\n";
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

// Bypassed with a key down, the key let go meanwhile: silent afterwards (it rang on before 1.2.0), and new notes play.
void bypassedNote(Factory& factory)
{
    auto p = factory.make();
    auto* bypass = p->getBypassParameter();
    if (bypass == nullptr) { std::cout << "HOST_BYPASS_SKIPPED: this host format has no bypass parameter\n"; return; }
    juce::AudioBuffer<float> buffer(2, 512);
    const auto run = [&](int blocks, std::vector<juce::MidiMessage> events)
    {
        float peak = 0;
        for (int block = 0; block < blocks; ++block)
        {
            juce::MidiBuffer midi;
            if (block == 0) for (auto& m : events) midi.addEvent(m, 0);
            peak = std::max(peak, render(*p, buffer, midi));
        }
        return peak;
    };
    check(run(50, { juce::MidiMessage::noteOn(1, 48, 0.8f) }) > 0.01f, "no note before the bypass");
    bypass->setValueNotifyingHost(1.0f);
    run(2, {});
    check(run(50, { juce::MidiMessage::noteOff(1, 48) }) == 0, "the bypassed plugin is not silent");
    bypass->setValueNotifyingHost(0.0f);
    check(run(500, {}) < 0.0001f, "a note rings on after the bypass");
    check(run(50, { juce::MidiMessage::noteOn(1, 50, 0.8f) }) > 0.01f, "no note after the bypass");
    p->releaseResources();
    std::cout << "HOST_BYPASS_OK\n";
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

// REVERB's four rooms at the sample rates a DAW uses: each one rings on after the note, about as long at every rate, is kept
// with the song, and leaves the sound thread enough time.
void rooms(Factory& factory)
{
    const char* const names[] { "CAVE", "UNDER ICE", "POOL", "STADIUM" };
    std::array<double, 4> ringsAt44 {};
    for (const double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (int room = 0; room < 4; ++room)
        {
            const int block = 256;
            auto p = factory.make(rate, block);
            juce::AudioBuffer<float> buffer(2, block);
            juce::MidiBuffer midi;
            set(*p, "REVERB", 0.5f); set(*p, "REVERB ROOM", static_cast<float>(room) / 3.0f); set(*p, "REVERB LENGTH", 0.75f);
            const auto asked = juce::Time::getMillisecondCounterHiRes();
            std::vector<double> energy, spent;
            double made = 0.0, sounding = 0.0;
            const auto level = [&](double from, double to)
            {
                double sum = 0.0;
                const int a = static_cast<int>(from * rate) / block, z = static_cast<int>(to * rate) / block;
                for (int i = a; i < z; ++i) sum += energy[static_cast<size_t>(i)] * energy[static_cast<size_t>(i)];
                return 10.0 * std::log10(sum / (z - a) + 1.0e-20);
            };
            // The tail is made in the background: the same note again until the room answers it, and once more, as it may have come in the middle.
            for (bool there = false, again = true; again;)
            {
                for (int i = 0; i < 20; ++i) { midi.clear(); render(*p, buffer, midi); juce::Thread::sleep(5); }
                if (! there) made = juce::Time::getMillisecondCounterHiRes() - asked;
                check(made < 8000.0, "a room was not ready 8 seconds after it was picked: its thread got no turn, or the PC is overloaded");
                energy.clear(); spent.clear();
                for (int b = 0; b < static_cast<int>(6.0 * rate) / block; ++b)
                {
                    midi.clear();
                    if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 48, 1.0f), 0);
                    if (b == static_cast<int>(0.6 * rate) / block) midi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
                    const auto start = juce::Time::getMillisecondCounterHiRes();
                    render(*p, buffer, midi);
                    spent.push_back(juce::Time::getMillisecondCounterHiRes() - start);
                    energy.push_back(buffer.getRMSLevel(0, 0, block) + buffer.getRMSLevel(1, 0, block));
                }
                sounding = level(0.2, 0.5);
                again = ! there;
                there = there || level(0.75, 0.95) > sounding - 45.0;
            }
            check(level(0.75, 0.95) > sounding - 45.0, "a room is there but its tail is too weak after the note");
            double rings = 0.75;
            while (rings < 5.8 && level(rings, rings + 0.1) > sounding - 45.0) rings += 0.05;
            if (rate == 44100.0) ringsAt44[static_cast<size_t>(room)] = rings;
            check(std::abs(rings - ringsAt44[static_cast<size_t>(room)]) < 0.15 * ringsAt44[static_cast<size_t>(room)] + 0.1, "a room rings differently at another sample rate");
            juce::MemoryBlock state;
            p->getStateInformation(state);
            auto other = factory.make(rate, block);
            other->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            render(*other, buffer, midi);
            check(std::abs(parameter(*other, "REVERB ROOM").getValue() - static_cast<float>(room) / 3.0f) < 0.01f, "the song does not keep its room");
            const double time = 1000.0 * block / rate;
            double sum = 0.0;
            for (const double t : spent) sum += t;
            std::sort(spent.begin(), spent.end());
            std::cout << "  " << rate << " Hz " << names[room] << ": rings " << rings << " s, sound takes " << 100.0 * sum / (time * static_cast<double>(spent.size())) << "% of the time, 5th worst block "
                      << 100.0 * spent[spent.size() - 5] / time << "%, room there after " << made << " ms\n";
            check(sum < 0.5 * time * static_cast<double>(spent.size()), "a room needs too much time");
            p->releaseResources(); other->releaseResources();
        }
    std::cout << "VST3_ROOMS_OK\n";
}

// The same song through two builds: PHOQERVst3HostChecks compare <one.vst3> <other.vst3>. Says how far apart they are, against the song's own level.
int compare(const char* one, const char* other)
{
    Factory a(juce::String::fromUTF8(one)), b(juce::String::fromUTF8(other));
    double furthest = -200.0;
    for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int room = 0; room < 4; ++room)
        {
            std::array<juce::AudioBuffer<float>, 2> songs;
            for (size_t k = 0; k < 2; ++k)
            {
                auto p = (k == 0 ? a : b).make(rate, 128);
                set(*p, "CHARACTER", static_cast<float>(room % 3) * 0.5f); set(*p, "REVERB", 0.6f); set(*p, "REVERB ROOM", static_cast<float>(room) / 3.0f);
                set(*p, "REVERB LENGTH", 0.6f); set(*p, "REVERB TONE", 0.7f); set(*p, "REVERB DUCK", 0.3f);
                juce::AudioBuffer<float> buffer(2, 128);
                juce::MidiBuffer midi;
                render(*p, buffer, midi);
                p->releaseResources(); p->prepareToPlay(rate, 128);     // now the room is there from the first block
                const int blocks = static_cast<int>(6.0 * rate) / 128;
                auto& song = songs[k];
                song.setSize(2, blocks * 128);
                for (int i = 0; i < blocks; ++i)
                {
                    midi.clear();
                    const auto at = [&](double seconds) { return i == static_cast<int>(seconds * rate) / 128; };
                    for (const auto& [on, off, key] : { std::tuple { 0.1, 0.6, 36 }, std::tuple { 0.9, 1.3, 48 }, std::tuple { 1.6, 2.8, 43 }, std::tuple { 3.0, 3.1, 60 } })
                    {
                        if (at(on)) midi.addEvent(juce::MidiMessage::noteOn(1, key, 0.8f), 0);
                        if (at(off)) midi.addEvent(juce::MidiMessage::noteOff(1, key), 0);
                    }
                    render(*p, buffer, midi);
                    for (int c = 0; c < 2; ++c) song.copyFrom(c, i * 128, buffer, c, 0, 128);
                }
                p->releaseResources();
            }
            const int n = songs[0].getNumSamples();
            const double level = songs[0].getRMSLevel(0, 0, n);
            songs[1].addFrom(0, 0, songs[0], 0, 0, n, -1.0f); songs[1].addFrom(1, 0, songs[0], 1, 0, n, -1.0f);
            const double apart = juce::Decibels::gainToDecibels(songs[1].getMagnitude(0, n) / juce::jmax(1.0e-9, level), -200.0);
            std::cout << "  " << rate << " Hz room " << room << ": level " << juce::Decibels::gainToDecibels(level) << " dB, largest difference " << apart << " dB below it\n";
            furthest = juce::jmax(furthest, apart);
        }
    std::cout << (furthest < -80.0 ? "SAME_SOUND" : "DIFFERENT_SOUND") << ", at most " << furthest << " dB\n";
    return furthest < -80.0 ? 0 : 1;
}

// Songs saved with an older PHOQER, opened in a newer one: PHOQERVst3HostChecks songs <older.vst3> <newer.vst3>. Every setting must be
// as it was, the settings the older one didn't have must be at their defaults, and it must sound the same.
int songs(const char* older, const char* newer)
{
    Factory a(juce::String::fromUTF8(older)), b(juce::String::fromUTF8(newer));
    juce::Random random(11);
    double furthest = -200.0;
    int compared = 0, added = 0;
    const auto fresh = b.make();
    for (int song = 0; song < 60; ++song)
    {
        auto p = a.make(48000, 256), q = b.make(48000, 256);
        juce::AudioBuffer<float> x(2, 256), y(2, 256);
        juce::MidiBuffer midi;
        for (auto* one : p->getParameters())
        {
            const auto name = one->getName(100);
            if (name.containsIgnoreCase("bypass") || name.containsIgnoreCase("MIDI CC") || name.startsWith("KYRAX") || name == "OUTPUT") continue;
            one->setValueNotifyingHost(name == "CHARACTER" ? static_cast<float>(random.nextInt(3)) * 0.5f : random.nextInt(4) == 0 ? one->getDefaultValue() : random.nextFloat());
        }
        for (int i = 0; i < 4; ++i) render(*p, x, midi);
        juce::MemoryBlock saved;
        p->getStateInformation(saved);
        for (auto* one : q->getParameters()) if (random.nextBool() && ! one->getName(100).startsWith("KYRAX") && ! one->getName(100).containsIgnoreCase("bypass")) one->setValueNotifyingHost(random.nextFloat());     // whatever was set before
        q->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        for (int i = 0; i < 4; ++i) render(*q, y, midi);
        for (auto* now : q->getParameters())
        {
            const auto name = now->getName(100);
            if (name.containsIgnoreCase("bypass") || name.containsIgnoreCase("MIDI CC") || name.startsWith("KYRAX")) continue;
            const juce::AudioProcessorParameter* was = nullptr;
            for (auto* one : p->getParameters()) if (one->getName(100) == name) was = one;
            if (was != nullptr) { ++compared; if (std::abs(was->getValue() - now->getValue()) > 0.001f && was->getText(was->getValue(), 100) != now->getText(now->getValue(), 100)) { std::cout << name << ": " << was->getValue() << " became " << now->getValue() << "\n"; throw std::runtime_error("an old song opens with another setting"); } }
            else { ++added; if (std::abs(now->getValue() - parameter(*fresh, name).getValue()) > 0.001f) { std::cout << name << "\n"; throw std::runtime_error("a new setting is not at its default in an old song"); } }
        }
        double level = 0.0, apart = 0.0, other = 0.0;
        int first = -1;
        p = a.make(48000, 256); q = b.make(48000, 256);     // both afresh: a voice's small random touches go by what an instance did before
        for (auto* one : { p.get(), q.get() })
        {
            one->setNonRealtime(true);     // as an export: it waits for the room, so nothing depends on how busy the computer is
            one->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        }
        for (int i = 0; i < 40; ++i) { midi.clear(); render(*p, x, midi); render(*q, y, midi); }
        for (int i = 0; i < 400; ++i)
        {
            midi.clear();
            if (i == 2) midi.addEvent(juce::MidiMessage::noteOn(1, 36 + song % 30, 0.8f), 0);
            if (i == 180) midi.addEvent(juce::MidiMessage::noteOff(1, 36 + song % 30), 0);
            auto same = midi;     // a plugin empties the list it gets
            render(*p, x, midi); render(*q, y, same);
            for (int c = 0; c < 2; ++c) for (int k = 0; k < 256; ++k) { level += juce::square(static_cast<double>(x.getSample(c, k))); other += juce::square(static_cast<double>(y.getSample(c, k))); if (first < 0 && std::abs(x.getSample(c, k) - y.getSample(c, k)) > 1.0e-5f) first = i; apart = juce::jmax(apart, std::abs(static_cast<double>(x.getSample(c, k)) - y.getSample(c, k))); }
        }
        const double dB = juce::Decibels::gainToDecibels(apart / juce::jmax(1.0e-9, std::sqrt(level / (2.0 * 400.0 * 256.0))), -200.0);
        if (dB > -80.0) std::cout << "  song " << song << " sounds different: " << dB << " dB, from block " << first << ", levels " << std::sqrt(level / 204800.0) << " and " << std::sqrt(other / 204800.0) << ", voice " << parameter(*p, "CHARACTER").getValue() * 2.0f << ", mode " << parameter(*p, "BEHAVIOR").getValue() * 4.0f << ", AIR " << parameter(*p, "AIR").getValue() << ", REVERB " << parameter(*p, "REVERB").getValue() << "\n";
        furthest = juce::jmax(furthest, dB);
        p->releaseResources(); q->releaseResources();
    }
    std::cout << "SONGS_OK: 60 songs, " << compared << " settings as they were, " << added << " new ones at their defaults, largest difference in sound " << furthest << " dB\n";
    return 0;
}

// PHOQER's window as a DAW shows it, playing silently: PHOQERVst3HostChecks window <PHOQER.vst3>, or window3 for three of them
// in one song. Closing one ends the program.
// What the sound alone costs: the window's notes for 20 seconds, as fast as they go, with SPACE off and on, in every room there is.
double threadCycles()
{
   #if JUCE_WINDOWS
    ULONG64 c = 0; QueryThreadCycleTime(GetCurrentThread(), &c); return static_cast<double>(c);
   #else
    return static_cast<double>(juce::Time::getHighResolutionTicks());
   #endif
}
int cost(const char* path)
{
    Factory factory(juce::String::fromUTF8(path));
    for (int state = 0; state < 5; ++state)     // SPACE at 0, then 30 % in every room
    {
        auto p = factory.make(48000, 480);
        juce::AudioProcessorParameter* room = nullptr;
        for (auto* one : p->getParameters()) if (one->getName(100) == "REVERB ROOM") room = one;
        if (state > 1 && room == nullptr) break;
        set(*p, "REVERB", state == 0 ? 0.0f : 0.3f);
        if (room != nullptr) room->setValueNotifyingHost(static_cast<float>(juce::jmax(0, state - 1)) / 3.0f);
        juce::AudioBuffer<float> buffer(2, 480);
        const auto play = [&](int from, int to)
        {
            for (int n = from; n < to; ++n)
            {
                juce::MidiBuffer midi;
                if (n % 160 == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 36 + n / 160 % 4 * 3, 0.8f), 0);
                if (n % 160 == 100) midi.addEvent(juce::MidiMessage::allNotesOff(1), 0);
                render(*p, buffer, midi);
            }
        };
        play(0, 160);
        juce::Thread::sleep(700);     // the room's tail is made in the background
        const double c = threadCycles();
        play(160, 2160);
        std::cout << (state == 0 ? juce::String("SPACE 0 %") : "SPACE 30 %, room " + juce::String(state)) << ": " << (threadCycles() - c) / 20.0 / 1.0e6 << " million cycles a second of sound\n";
        p->releaseResources();
    }
    return 0;
}

int window(const char* path, int count)
{
    Factory factory(juce::String::fromUTF8(path));
    std::vector<std::unique_ptr<juce::AudioPluginInstance>> all;
    for (int i = 0; i < count; ++i)
    {
        all.push_back(factory.make(48000, 480));
        set(*all.back(), "REVERB", 0.3f); set(*all.back(), "CHARACTER", static_cast<float>(i) * 0.5f);
    }
    std::atomic<bool> stop { false };
    std::atomic<int> bad { 0 };
    double spent = 0.0;
    int blocks = 0;
    std::thread audio([&]
    {
        juce::AudioBuffer<float> buffer(2, 480);
        const double from = juce::Time::getMillisecondCounterHiRes();
        for (int n = 0; ! stop; ++n)
        {
            for (size_t i = 0; i < all.size(); ++i)
            {
                juce::MidiBuffer midi;
                const int at = n + static_cast<int>(i) * 40;
                if (at % 160 == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 36 + at / 160 % 4 * 3, 0.8f), 0);
                if (at % 160 == 100) midi.addEvent(juce::MidiMessage::allNotesOff(1), 0);
                const double c = threadCycles();
                try { render(*all[i], buffer, midi); } catch (const std::exception&) { ++bad; }
                spent += threadCycles() - c;
                ++blocks;
            }
            while (juce::Time::getMillisecondCounterHiRes() - from < (n + 1) * 10.0) juce::Thread::sleep(1);
        }
    });
    struct Host final : juce::DocumentWindow
    {
        explicit Host(int i) : DocumentWindow("PHOQER in a host " + juce::String(i + 1), juce::Colours::grey, closeButton) { setUsingNativeTitleBar(true); }
        void closeButtonPressed() override { juce::MessageManager::getInstance()->stopDispatchLoop(); }
    };
    {
        std::vector<std::unique_ptr<Host>> hosts;
        for (int i = 0; i < count; ++i)
        {
            hosts.push_back(std::make_unique<Host>(i));
            hosts.back()->setContentOwned(all[static_cast<size_t>(i)]->createEditorIfNeeded(), true);
            hosts.back()->setTopLeftPosition(60 + 800 * i, 60);
            hosts.back()->setVisible(true);
        }
        juce::MessageManager::getInstance()->runDispatchLoop();
    }
    stop = true;
    audio.join();
    for (auto& p : all) p->releaseResources();
    std::cout << "closed, " << bad << " bad blocks, the sound took " << spent / juce::jmax(1, blocks) / 1.0e4 << " million cycles a second\n";
    return bad == 0 ? 0 : 1;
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
        if (argc == 3 && juce::String(argv[1]).startsWith("window")) return window(argv[2], juce::String(argv[1]) == "window3" ? 3 : 1);
        if (argc == 3 && juce::String(argv[1]) == "cost") return cost(argv[2]);
        if (argc == 4 && juce::String(argv[1]) == "compare") return compare(argv[2], argv[3]);
        if (argc == 4 && juce::String(argv[1]) == "songs") return songs(argv[2], argv[3]);
        if (argc == 3 && juce::String(argv[1]) == "stop") { Factory only(juce::String::fromUTF8(argv[2])); stopMessages(only); return 0; }
        if (argc == 3 && juce::String(argv[1]) == "rooms") { Factory only(juce::String::fromUTF8(argv[2])); rooms(only); return 0; }
        if (argc != 3) { std::cerr << "usage: PHOQERVst3HostChecks <PHOQER.vst3, or AudioUnit:... on a Mac> <report.json>\n"; return 2; }
        Factory factory(juce::String::fromUTF8(argv[1]));
        midiControllers(factory);
        stopMessages(factory);
        attackKnob(factory);
        bypassedNote(factory);
        busyHost(factory);
        if (juce::String(argv[1]).startsWith("AudioUnit:")) { std::cout << "AU_HOST_CHECKS_OK\n"; return 0; }
        kyraxAutomation(factory);
        recallAndInstances(factory);
        tempo(factory);
        rooms(factory);
        matrix(factory, juce::File(juce::String::fromUTF8(argv[2])));
        std::cout << "VST3_HOST_CHECKS_OK\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
