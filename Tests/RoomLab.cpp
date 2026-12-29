// SPACE's rooms on the bench: how loud each one is against CAVE (the trims in RoomReverb.cpp), what it costs, and a phrase
// from each to listen to. usage: PHOQERRoomLab [folder for the WAV files]
// The room as it moves while its seal sings, picture by picture (488 x 448, BGRA), and the sound beside it: PHOQERRoomLab film <room> <seal> <pictures> <minimal> <file>
// What the window costs: PHOQERRoomLab meter <seconds each> <0 auto, 1 full, 2 minimal, 3 off> <zoom>
#include "PluginProcessor.h"
#include "UI/Editor.h"
#include "UI/RoomView98.h"
#include "UI/Settings.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <numeric>
#include <thread>
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <intrin.h>
 #include <psapi.h>
#endif

namespace
{
constexpr double rate = 48000.0;
constexpr int block = 480;
void set(PhoqerAudioProcessor& p, const char* id, float v) { auto* q = p.getParameters().getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); }
struct Note { double at, length; int key; float velocity; };
juce::AudioBuffer<float> render(PhoqerAudioProcessor& p, const std::vector<Note>& notes, double seconds, double* cpu = nullptr)
{
    juce::AudioBuffer<float> out(2, static_cast<int>(seconds * rate) / block * block);
    double spent = 0.0;
    for (int at = 0; at < out.getNumSamples(); at += block)
    {
        juce::MidiBuffer midi;
        for (const auto& n : notes)
        {
            const int on = static_cast<int>(n.at * rate), off = static_cast<int>((n.at + n.length) * rate);
            if (on >= at && on < at + block) midi.addEvent(juce::MidiMessage::noteOn(1, n.key, n.velocity), on - at);
            if (off >= at && off < at + block) midi.addEvent(juce::MidiMessage::noteOff(1, n.key), off - at);
        }
        juce::AudioBuffer<float> part(out.getArrayOfWritePointers(), 2, at, block);
        const double t = juce::Time::getMillisecondCounterHiRes();
        p.processBlock(part, midi);
        spent += juce::Time::getMillisecondCounterHiRes() - t;
    }
    if (cpu != nullptr) *cpu = spent / (10.0 * seconds);
    return out;
}
double energy(const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& dry, float dryGain, double from)     // of the room alone, the lows left out
{
    double sum = 0.0;
    const double pole = std::exp(-juce::MathConstants<double>::twoPi * 200.0 / rate);
    for (int c = 0; c < 2; ++c)
    {
        double low = 0.0;
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            const double w = a.getSample(c, i) - dryGain * dry.getSample(c, i);
            low = pole * low + (1.0 - pole) * w;
            if (i > from * rate) sum += (w - low) * (w - low);
        }
    }
    return sum;
}

#if JUCE_WINDOWS
// PHOQER's own window with a silent sound thread behind it: what every room costs, quiet and with its seal singing.
struct Meter final : private juce::Timer
{
    Meter(double secondsEach, int movement, float zoom) : each(secondsEach)
    {
        phoqer::ui::UiSettings::get().setRoomMovement(movement);
        phoqer::ui::UiSettings::get().setZoom(zoom);
        p.setRateAndBufferSizeDetails(rate, block);
        p.prepareToPlay(rate, block);
        editor.reset(p.createEditor());
        view = &dynamic_cast<phoqer::ui::PhoqerEditor&>(*editor).getView();
        room = dynamic_cast<phoqer::ui::RoomView98*>(view->findChildWithID("roomView"));
        editor->addToDesktop(juce::ComponentPeer::windowHasTitleBar);
        editor->setVisible(true);
        audio = std::thread([this]
        {
            juce::AudioBuffer<float> out(2, block);
            const double from = juce::Time::getMillisecondCounterHiRes();
            for (int n = 0; ! stop.load(); ++n)
            {
                juce::MidiBuffer midi;
                const double beat = std::fmod(n * block / rate, 1.6), step = block / rate;
                if (sings.load() && beat < step) midi.addEvent(juce::MidiMessage::noteOn(1, 36 + n / 160 % 4 * 3, 0.8f), 0);
                if (beat >= 1.0 && beat < 1.0 + step) midi.addEvent(juce::MidiMessage::allNotesOff(1), 0);
                p.processBlock(out, midi);
                ULONG64 c = 0;
                QueryThreadCycleTime(GetCurrentThread(), &c);
                soundCycles = c;
                while (juce::Time::getMillisecondCounterHiRes() - from < (n + 1) * 1000.0 * step) juce::Thread::sleep(1);
            }
        });
        startTimer(1500);
    }
    ~Meter() override { stop = true; audio.join(); editor = nullptr; }
    static double cycles(bool window) { ULONG64 c = 0; if (window) QueryThreadCycleTime(GetCurrentThread(), &c); else QueryProcessCycleTime(GetCurrentProcess(), &c); return static_cast<double>(c); }
    void timerCallback() override
    {
        static const char* const amounts[] { "full", "minimal", "off" };
        if (measuring)     // else it has settled and is measured from here
        {
            const double all = static_cast<double>(__rdtsc()) - clock;
            std::printf("%-9s %-6s %5.2f %% of one core for the window and the system's drawing (%4.2f %% of this PC), its own thread %5.2f %%, sound %5.2f %%, movement %s, AUTO counts %.2f %% of this PC, %.0f to %.0f ms\n",
                        phase < 2 ? "THE SEAL" : RoomReverb::name(phase / 2 - 1), phase % 2 != 0 ? "sings" : "quiet",
                        100.0 * (cycles(false) - process - (static_cast<double>(soundCycles.load()) - sound)) / all, 100.0 * (cycles(false) - process - (static_cast<double>(soundCycles.load()) - sound)) / all / juce::SystemStats::getNumCpus(),
                        100.0 * (cycles(true) - window) / all, 100.0 * (static_cast<double>(soundCycles.load()) - sound) / all, amounts[static_cast<int>(room->movement())], 100.0 * room->cost(), began, juce::Time::getMillisecondCounterHiRes());
            std::fflush(stdout);
        }
        measuring = ! measuring;
        if (measuring)
        {
            process = cycles(false); window = cycles(true); sound = static_cast<double>(soundCycles.load()); clock = static_cast<double>(__rdtsc()); began = juce::Time::getMillisecondCounterHiRes();
            startTimer(juce::roundToInt(each * 1000.0));
            return;
        }
        if (++phase == 10) { stopTimer(); juce::MessageManager::getInstance()->stopDispatchLoop(); return; }
        sings = phase % 2 != 0;
        if (phase >= 2 && phase % 2 == 0) { set(p, "room", static_cast<float>(phase / 2 - 1)); set(p, "character", static_cast<float>(juce::jmin(2, phase / 2 - 1))); const double t = juce::Time::getMillisecondCounterHiRes(); room->setOpen(true); std::printf("%s opened in %.0f ms\n", RoomReverb::name(phase / 2 - 1), juce::Time::getMillisecondCounterHiRes() - t); }
        startTimer(1500);
    }
    PhoqerAudioProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    phoqer::ui::PhoqerView* view = nullptr;
    phoqer::ui::RoomView98* room = nullptr;
    std::thread audio;
    std::atomic<bool> stop { false }, sings { false };
    std::atomic<ULONG64> soundCycles { 0 };
    double each, process = 0.0, window = 0.0, sound = 0.0, clock = 0.0, began = 0.0;
    int phase = 0;
    bool measuring = false;
};
#endif
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
   #if JUCE_WINDOWS
    if (argc == 3 && juce::String(argv[1]) == "loads")     // does opening room after room keep memory? loads <how many>
    {
        using namespace phoqer::ui;
        RoomMotion room;
        juce::Random random(3);
        const int times = juce::String(argv[2]).getIntValue();
        for (int i = 0; i <= times; ++i)
        {
            room.load(i % 4, i / 4 % 4, i % 2 == 0);
            for (int k = 0; k < 5; ++k) room.advance({ i + k / 60.0, 0.5f, 5.0f, 600, i, 0.8f }, RoomMotion::Amount::full);
            if (i % 37 == 0) room.clear();
            if (i % (times / 10) != 0) continue;
            PROCESS_MEMORY_COUNTERS_EX m {};
            K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m));
            std::printf("%5d rooms opened: %.1f MB\n", i, static_cast<double>(m.PrivateUsage) / 1048576.0);
            std::fflush(stdout);
        }
        return 0;
    }
    if (argc == 3 && juce::String(argv[1]) == "paints")     // what one drawing of the window costs, part by part: paints <room>
    {
        using namespace phoqer::ui;
        UiSettings::get().setRoomMovement(3);
        PhoqerAudioProcessor p;
        p.setRateAndBufferSizeDetails(rate, block);
        p.prepareToPlay(rate, block);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
        auto& view = dynamic_cast<PhoqerEditor&>(*editor).getView();
        auto* room = dynamic_cast<RoomView98*>(view.findChildWithID("roomView"));
        editor->addToDesktop(juce::ComponentPeer::windowHasTitleBar);
        editor->setVisible(true);
        set(p, "room", static_cast<float>(juce::String(argv[2]).getIntValue()));
        room->setOpen(true);
        const auto run = [](int ms)     // JUCE's own loop runs only once
        {
            for (const auto end = juce::Time::getMillisecondCounterHiRes() + ms; juce::Time::getMillisecondCounterHiRes() < end;)
            {
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            }
        };
        run(2500);
        auto* const screen = room;
        const auto image = room->motion().picture();
        const auto cycles = [] { ULONG64 a = 0, b = 0; QueryThreadCycleTime(GetCurrentThread(), &a); QueryProcessCycleTime(GetCurrentProcess(), &b); return std::pair { static_cast<double>(a), static_cast<double>(b) }; };
        const auto measure = [&](const char* name, const std::function<void()>& what)
        {
            struct Again final : juce::Timer { std::function<void()> f; int n = 0; void timerCallback() override { ++n; f(); } } again;
            again.f = what;
            again.startTimerHz(30);
            run(300);
            again.n = 0;
            const auto from = cycles();
            run(2500);
            const auto to = cycles();
            const double all = juce::jmax(1, again.n);
            std::printf("%-46s %6.0f us on the window's thread, %6.0f us in all\n", name, (to.first - from.first) / all / 2496.0, (to.second - from.second) / all / 2496.0);
        };
        const auto change = [&](int w, int h) { juce::Image same(image); juce::Image::BitmapData d(same, 0, 0, w, h, juce::Image::BitmapData::readWrite); d.data[0] = static_cast<juce::uint8>(d.data[0] ^ 1); };
        measure("nothing", [] {});
        measure("one corner of the picture again", [&] { screen->repaint(4, 4, 8, 8); });
        measure("the picture again, not changed", [&] { screen->repaint(); });
        measure("the upper half again, not changed", [&] { screen->repaint(screen->getLocalBounds().removeFromTop(100)); });
        measure("a changed picture, one corner", [&] { change(488, 448); screen->repaint(4, 4, 8, 8); });
        measure("a changed picture, all of it", [&] { change(488, 448); screen->repaint(); });
        measure("a corner of the window beside it", [&] { view.repaint(700, 700, 8, 8); });
        measure("the whole window", [&] { view.repaint(); });
        return 0;
    }
    if (argc == 2 && juce::String(argv[1]) == "timing")     // the mouth in numbers: how fast a note shows, how many a second, and what a picture costs
    {
        using namespace phoqer::ui;
        constexpr double fine = 1.0 / 1000.0;
        struct Range { double least = 1.0e9, most = 0.0, sum = 0.0; int n = 0; void add(double v) { least = juce::jmin(least, v); most = juce::jmax(most, v); sum += v; ++n; } void print(const char* name, const char* unit) const { std::printf("%-34s %4d times, %7.1f to %7.1f, on average %7.1f %s\n", name, n, least, most, sum / juce::jmax(1, n), unit); } };
        juce::Random random(7);
        for (const float velocity : { 0.2f, 0.6f, 1.0f })
        {
            Range half, top, wide, shut;
            for (int again = 0; again < 200; ++again)
            {
                LivelyHead h;
                h.tick(fine, {}, true, random);
                double t = 0.0, best = 0.0, bestAt = 0.0, halfAt = 0.0;
                for (; t < 0.4; t += fine) { h.tick(fine, { 0.5f, 1, velocity }, true, random); if (h.mouth() > best + 1.0e-6) { best = h.mouth(); bestAt = t; } if (halfAt == 0.0 && h.mouth() > 0.3) halfAt = t; }
                half.add(halfAt * 1000.0); top.add(bestAt * 1000.0); wide.add(best / 0.9 * 100.0);
                for (t = 0.0; h.mouth() > 0.02 && t < 1.0; t += fine) h.tick(fine, { 0.0f, 1 }, true, random);
                shut.add(t * 1000.0);
            }
            std::printf("a note at velocity %.0f\n", velocity * 127.0f);
            half.print("  a third open after", "ms"); top.print("  widest after", "ms"); wide.print("  widest", "% of the widest there is"); shut.print("  shut after the sound ends", "ms");
        }
        for (const int each : { 2, 4, 8, 12, 16, 20, 24 })     // the same key again and again, in the window's 60 pictures a second
        {
            LivelyHead h;
            constexpr double frame = 1.0 / 60.0;
            h.tick(frame, {}, true, random);
            int opened = 0;
            bool open = false;
            Range high, low;
            double best = 0.0, least = 1.0;
            int calls = 0;
            for (int i = 0; i < 600; ++i)
            {
                calls = 1 + static_cast<int>(i * frame * each);
                h.tick(frame, { 0.5f, calls, 0.8f }, true, random);
                const double m = h.mouth();
                if (! open && m > 0.40) { open = true; ++opened; if (opened > 1) low.add(least / 0.9 * 100.0); best = m; }
                else if (open && m < best - 0.10) { open = false; high.add(best / 0.9 * 100.0); least = m; }
                best = juce::jmax(best, m); least = juce::jmin(least, m);
            }
            std::printf("%2d notes a second: %d notes, the mouth opens %d times, widest %.0f %%, between two %.0f %% open\n", each, calls, opened, high.sum / juce::jmax(1, high.n), low.sum / juce::jmax(1, low.n));
        }
        const auto thread = [] { ULONG64 c = 0; QueryThreadCycleTime(GetCurrentThread(), &c); return static_cast<double>(c); };
        const double t0 = juce::Time::getMillisecondCounterHiRes(), c0 = static_cast<double>(__rdtsc());
        juce::Thread::sleep(300);
        const double perMs = (static_cast<double>(__rdtsc()) - c0) / (juce::Time::getMillisecondCounterHiRes() - t0);
        for (int room = 0; room < 4; ++room)     // the picture alone: without the window and the graphics card
        {
            RoomMotion m;
            const double c1 = thread(), t1 = juce::Time::getMillisecondCounterHiRes();
            m.load(room, room);
            std::printf("%s opens in %.0f ms (%.0f ms of work on this thread)\n", RoomReverb::name(room), juce::Time::getMillisecondCounterHiRes() - t1, (thread() - c1) / perMs);
            Range cost[2];
            for (int i = 0, calls = 0; i < 60 * 180; ++i)
            {
                const bool sings = i > 60 * 150;
                if (sings && i % 15 == 0) ++calls;
                const double c = thread();
                m.advance({ i / 60.0, sings ? 0.5f : 0.0f, 5.0f, 600, calls, 0.8f }, RoomMotion::Amount::full);
                const double us = (thread() - c) / perMs * 1000.0;
                if (i > 60) cost[sings].add(us);
            }
            const char* const names[] { "  the room, the seal rests", "  sings, 4 notes a second" };
            for (int k = 0; k < 2; ++k) cost[k].print(names[k], "us a picture");
        }
        return 0;
    }
    if (argc == 5 && juce::String(argv[1]) == "meter")
    {
        const auto meter = std::make_unique<Meter>(juce::String(argv[2]).getDoubleValue(), juce::String(argv[3]).getIntValue(), juce::String(argv[4]).getFloatValue());
        juce::MessageManager::getInstance()->runDispatchLoop();
        return 0;
    }
   #endif
    if (argc == 5 && juce::String(argv[1]) == "sheet")     // the seal in every position, only the window around it: sheet <room> <seal> <file>
    {
        using namespace phoqer::ui;
        juce::FileOutputStream file { juce::File(juce::String(argv[4])) };
        file.setPosition(0);
        file.truncate();
        RoomMotion room;
        room.load(juce::String(argv[2]).getIntValue(), juce::String(argv[3]).getIntValue());
        for (int position = 0; position < LivelyHead::positions; ++position)
        {
            SealMix mix;
            mix.position[0] = position; mix.part[0] = 1.0f; mix.count = 1;
            const auto picture = room.poseForTest(mix);
            const juce::Image::BitmapData dots(picture, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < dots.height; ++y) file.write(dots.getLinePointer(y), static_cast<size_t>(dots.width * 4));
        }
        return 0;
    }
    if ((argc == 7 || argc == 8) && juce::String(argv[1]) == "film")     // with a list of notes at the end (start, length, key, velocity in every line) those instead of the phrase, 60 pictures a second
    {
        using namespace phoqer::ui;
        const auto number = [&](int i) { return juce::String(argv[i]).getIntValue(); };
        { RoomMotion first; first.load(0, 0); }     // the system's own first picture takes long
        RoomMotion room;
        const double began = juce::Time::getMillisecondCounterHiRes();
        room.load(number(2), number(3));
        std::printf("loaded in %.0f ms\n", juce::Time::getMillisecondCounterHiRes() - began);
        juce::FileOutputStream file { juce::File(juce::String(argv[6])) };
        file.setPosition(0);
        file.truncate();
        std::vector<Note> notes;
        if (argc == 8)
            for (const auto& line : juce::StringArray::fromLines(juce::File(juce::String(argv[7])).loadFileAsString()))
                if (const auto w = juce::StringArray::fromTokens(line, true); w.size() == 4) notes.push_back({ w[0].getDoubleValue(), w[1].getDoubleValue(), w[2].getIntValue(), w[3].getFloatValue() });
        const bool lively = number(5) == 2 || ! notes.empty();     // a phrase and then the quiet, 60 pictures a second
        if (notes.empty())
            notes = { Note { 1.0, .36, 36, .85f }, Note { 1.7, .36, 40, .85f }, Note { 2.4, .36, 43, .9f }, Note { 3.1, .36, 40, .85f }, Note { 4.0, 1.5, 45, .95f }, Note { 6.3, .13, 36, .85f }, Note { 6.5, .13, 40, .85f },
                                       Note { 6.7, .13, 43, .85f }, Note { 6.9, .13, 45, .85f }, Note { 7.1, .13, 48, .85f }, Note { 7.3, .13, 43, .85f }, Note { 7.5, .13, 46, .85f }, Note { 7.7, .13, 48, .85f } };
        const int fps = lively ? 60 : 30, part = static_cast<int>(rate) / fps;
        const auto owner = std::make_unique<PhoqerAudioProcessor>();     // too big for the stack
        auto& p = *owner;     // KYRAX's voice isn't here: GROAN sings for it
        p.setRateAndBufferSizeDetails(rate, part);
        set(p, "character", static_cast<float>(juce::jmin(2, number(3)))); set(p, "room", static_cast<float>(number(2))); set(p, "space", 0.4f);
        p.prepareToPlay(rate, part);
        juce::AudioBuffer<float> all(2, part * number(4));
        double work = 0.0;
        for (int i = 0; i < number(4); ++i)
        {
            const double t = static_cast<double>(i) / fps;
            juce::MidiBuffer midi;     // short, middle, long, then quiet, every 14 seconds
            const auto at = [&](double seconds) { return i % 420 == juce::roundToInt(seconds * 30.0); };
            if (lively)
                for (const auto& n : notes)
                {
                    if (i == juce::roundToInt(n.at * fps)) midi.addEvent(juce::MidiMessage::noteOn(1, n.key, n.velocity), 0);
                    if (i == juce::roundToInt((n.at + n.length) * fps)) midi.addEvent(juce::MidiMessage::noteOff(1, n.key), 0);
                }
            else for (const auto& n : { Note { 1.0, 0.45, 36, 0.5f }, Note { 2.0, 0.6, 43, 0.7f }, Note { 3.2, 2.4, 40, 1.0f } })
            {
                if (at(n.at)) midi.addEvent(juce::MidiMessage::noteOn(1, n.key, n.velocity), 0);
                if (at(n.at + n.length)) midi.addEvent(juce::MidiMessage::noteOff(1, n.key), 0);
            }
            juce::AudioBuffer<float> sound(all.getArrayOfWritePointers(), 2, i * part, part);
            p.processBlock(sound, midi);
            const float loud = p.isSinging() ? p.getTelemetry().readFace().intensity : 0.0f;
            const double from = juce::Time::getMillisecondCounterHiRes();
            room.advance({ t, loud, 5.0f, 21 * 60 + 47, static_cast<int>(p.getTelemetry().getCallSerial()), static_cast<float>(p.getLastVelocity()) / 127.0f }, number(5) == 1 ? RoomMotion::Amount::minimal : RoomMotion::Amount::full);
            work += juce::Time::getMillisecondCounterHiRes() - from;
            if (i % 3 == 0 && t < 8.0) std::printf("%.2f:%d ", static_cast<double>(loud), juce::roundToInt(room.seal().mouth() * 100.0));
            const juce::Image::BitmapData dots(room.picture(), juce::Image::BitmapData::readOnly);
            for (int y = 0; y < dots.height; ++y) file.write(dots.getLinePointer(y), static_cast<size_t>(dots.width * 4));
        }
        std::printf("\n");
        juce::WavAudioFormat wav;
        const juce::File sound { juce::String(argv[6]) + ".wav" };
        sound.deleteFile();
        std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(sound.createOutputStream().release(), rate, 2, 24, {}, 0));
        if (w != nullptr) w->writeFromAudioSampleBuffer(all, 0, all.getNumSamples());
        std::printf("%.3f ms a picture\n", work / number(4));
        return 0;
    }
    const std::vector<Note> phrase { { 0.1, 0.5, 36, 0.8f }, { 0.8, 0.4, 43, 0.9f }, { 1.4, 0.9, 48, 0.8f }, { 2.6, 0.3, 55, 1.0f }, { 3.0, 1.2, 41, 0.7f } };
    const auto make = [](int seal, int room, float amount)
    {
        auto p = std::make_unique<PhoqerAudioProcessor>();
        p->setRateAndBufferSizeDetails(rate, block);
        set(*p, "character", static_cast<float>(seal)); set(*p, "room", static_cast<float>(room)); set(*p, "space", amount); set(*p, "output", -12.0f);
        p->prepareToPlay(rate, block);
        return p;
    };
    // the room alone: the dry phrase through its tail, against what CAVE adds to the same phrase
    std::printf("the room against CAVE, dB (positive: louder)\n            SPACE  20%%    50%%   100%%\n");
    for (int room = 1; room < 4; ++room)
    {
        std::printf("%-10s", RoomReverb::name(room));
        for (const float amount : { 0.2f, 0.5f, 1.0f })
        {
            double ratio = 0.0;
            for (int seal = 0; seal < 3; ++seal)
            {
                auto still = make(seal, 0, 0.0f), cave = make(seal, 0, amount);
                const auto dry = render(*still, phrase, 8.0);
                juce::AudioBuffer<float> wet(2, dry.getNumSamples()), none(2, dry.getNumSamples());
                none.clear();
                for (int c = 0; c < 2; ++c) { wet.clear(c, 0, wet.getNumSamples()); for (int k = 0; k < 2; ++k) wet.addFrom(c, 0, dry, k, 0, dry.getNumSamples(), 0.5f); }
                juce::dsp::Convolution convolver;
                convolver.loadImpulseResponse(RoomReverb::makeTail(room, 0.5f, rate), rate, juce::dsp::Convolution::Stereo::yes, juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
                convolver.prepare({ rate, 4096, 2 });
                for (int at = 0; at < wet.getNumSamples(); at += 4096)
                {
                    auto part = juce::dsp::AudioBlock<float>(wet).getSubBlock(static_cast<size_t>(at), static_cast<size_t>(juce::jmin(4096, wet.getNumSamples() - at)));
                    convolver.process(juce::dsp::ProcessContextReplacing<float>(part));
                }
                wet.applyGain(0.55f * amount);
                ratio += 10.0 * std::log10(energy(wet, none, 0.0f, 0.0) / energy(render(*cave, phrase, 8.0), dry, 1.0f - 0.30f * 0.55f * amount, 0.0)) / 3.0;
            }
            std::printf(" %6.1f", ratio);
        }
        std::printf("\n");
    }
    // one block that takes longer than it lasts is a click: the worst block, in % of the time a block has. The same five times
    // over, and of every block its shortest time: what is left is PHOQER's own work, not something else the PC did just then.
    // Measured in the last second of 17, when even the longest tail is full, with a new note at its start.
    for (const auto& [hz, size] : { std::pair { 44100.0, 32 }, std::pair { 48000.0, 64 }, std::pair { 96000.0, 32 }, std::pair { 96000.0, 64 }, std::pair { 192000.0, 64 }, std::pair { 192000.0, 128 } })
        for (const int room : { 0, 1, 3 })
        {
            std::vector<double> spent;
            for (int run = 0; run < 5; ++run)
            {
                const auto owner = std::make_unique<PhoqerAudioProcessor>();
                auto& p = *owner;
                p.setRateAndBufferSizeDetails(hz, size);
                set(p, "room", static_cast<float>(room)); set(p, "roomLength", 1.0f); set(p, "space", 0.5f);
                p.prepareToPlay(hz, size);
                juce::AudioBuffer<float> out(2, size);
                juce::MidiBuffer midi;
                midi.addEvent(juce::MidiMessage::noteOn(1, 40, 0.8f), 0);
                const auto blocks = static_cast<size_t>(hz) / static_cast<size_t>(size);
                spent.resize(blocks, 1.0e9);
                for (size_t i = 0; i < 16 * blocks; ++i) { p.processBlock(out, midi); midi.clear(); }
                midi.addEvent(juce::MidiMessage::noteOn(1, 47, 0.8f), 0);
                for (size_t i = 0; i < blocks; ++i)
                {
                    const double t = juce::Time::getMillisecondCounterHiRes();
                    p.processBlock(out, midi);
                    spent[i] = juce::jmin(spent[i], juce::Time::getMillisecondCounterHiRes() - t);
                    midi.clear();
                }
            }
            const double sum = std::accumulate(spent.begin(), spent.end(), 0.0), whole = 1000.0 * size / hz;
            const auto worst = std::max_element(spent.begin(), spent.end()), later = std::max_element(spent.begin() + static_cast<std::ptrdiff_t>(spent.size() / 4), spent.end());
            std::printf("%-10s LENGTH 100%%, %5.1f kHz, buffer %3d: average %5.2f %%, worst %5.1f %% (%.3f ms), after the note's start %5.1f %%\n", RoomReverb::name(room), hz / 1000.0, size,
                        100.0 * sum / (whole * static_cast<double>(spent.size())), 100.0 * *worst / whole, *worst, 100.0 * *later / whole);
        }
    std::printf("cost, %% of one core (eight notes held; without SPACE first)\n");
    std::vector<Note> chord;
    for (int k = 0; k < 8; ++k) chord.push_back({ 0.0, 20.0, 40 + 4 * k, 0.8f });
    for (int room = -1; room < 4; ++room)
        for (const float length : { 0.5f, 1.0f })
        {
            if (room < 1 && length > 0.5f) continue;
            auto p = make(0, juce::jmax(0, room), room < 0 ? 0.0f : 0.5f);
            if (length > 0.5f) { set(*p, "roomLength", length); p->prepareToPlay(rate, block); }
            double cpu = 0.0;
            render(*p, chord, 6.0, &cpu);
            std::printf("%-10s LENGTH %3.0f%%  %5.2f %%\n", room < 0 ? "no SPACE" : RoomReverb::name(room), length * 100.0f, cpu);
        }
    for (int room = 1; room < 4; ++room)
    {
        const double t = juce::Time::getMillisecondCounterHiRes();
        const auto tail = RoomReverb::makeTail(room, 1.0f, rate);
        std::printf("%-10s longest tail %.1f s, made in %.0f ms\n", RoomReverb::name(room), tail.getNumSamples() / rate, juce::Time::getMillisecondCounterHiRes() - t);
    }
    if (argc > 1)
    {
        const juce::File folder { juce::String(argv[1]) };
        folder.createDirectory();
        for (int room = 0; room < 4; ++room)
        {
            auto p = make(0, room, 0.5f);
            set(*p, "output", 0.0f);
            const auto sound = render(*p, phrase, 12.0);
            const auto file = folder.getChildFile(juce::String(room) + " " + RoomReverb::name(room) + ".wav");
            file.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(file.createOutputStream().release(), rate, 2, 24, {}, 0));
            if (w != nullptr) w->writeFromAudioSampleBuffer(sound, 0, sound.getNumSamples());
        }
    }
    return 0;
}
