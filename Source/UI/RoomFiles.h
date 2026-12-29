#pragma once

#include "DotCode.h"

#include <atomic>
#include <memory>
#include <thread>

namespace phoqer::ui
{
// What the files in resources/ui/Rooms hold. Each kind has one describe(), used to pack it and to unpack it.
struct RoomFile                                                   // room_<name>.bin: a room without its seal, and what moves in it
{
    struct Program { std::vector<uint8_t> dots, strength, light; int frames = 0; };     // the TV's: red, green and blue of every dot of the screen, picture by picture; its light on the wall
    std::vector<uint16_t> still;                                  // colour numbers
    std::vector<DotChanges> loops;
    std::array<float, 6> toDevice {};                             // from a dot to a place on the TV or the scoreboard
    std::vector<uint32_t> screenDots, glowDots, boardDots;
    std::vector<Program> programs;
    std::vector<uint8_t> glowOff, boardLight;                     // the wall without the TV; the board at six strengths, dot by dot
};

struct SealFile                                                   // seal_<room>_<seal>.bin: one seal in one room
{
    std::vector<uint32_t> places, keep;                           // the room's dots that differ beside this seal; the seal's own dots
    std::vector<uint16_t> colours;
    std::vector<DotChanges> loops;                                // POOL's water where it mirrors this seal
    std::vector<std::vector<uint32_t>> loopKeep;
    uint32_t x = 0, y = 0;                                        // of the drawn window
    std::vector<uint32_t> dots;                                   // in the window, y * 124 + x
    std::vector<uint8_t> always, cover, light;                    // per position and dot; light in steps of 6, channel after channel
    std::vector<uint8_t> comesFrom;                               // which earlier position each one is told from
};

namespace roomFiles
{
// Work on a thread of its own that has really ended before its result is used or forgotten. Not std::async: Windows runs that
// on shared threads, which may still be in this code when a DAW unloads the plugin.
template <class Result>
class Job
{
public:
    Job() = default;
    template <class Work> explicit Job(Work work) : state(std::make_unique<State>())
    {
        state->thread = std::thread([s = state.get(), w = std::move(work)]() mutable { s->result = w(); s->done.store(true, std::memory_order_release); });
    }
    Job(Job&&) noexcept = default;
    Job& operator=(Job&& other) noexcept { state = std::move(other.state); return *this; }
    bool started() const noexcept { return state != nullptr; }
    bool ready() const noexcept { return state != nullptr && state->done.load(std::memory_order_acquire); }
    Result take() { state->thread.join(); auto r = std::move(state->result); state = nullptr; return r; }     // waits for it

private:
    struct State
    {
        ~State() { if (thread.joinable()) thread.join(); }
        Result result {};
        std::atomic<bool> done { false };
        std::thread thread;
    };
    std::unique_ptr<State> state;
};

constexpr int window = 124;                                       // the drawn square around the seal, in dots
constexpr size_t positions = 21;                                  // of the seal: at rest, and four openings of its mouth with the nose in five places

template <class C> void describe(DotCode<C>& c, RoomFile& f)
{
    c.picture(f.still);
    auto loops = static_cast<uint32_t>(f.loops.size());
    c.plain(loops);
    f.loops.resize(loops);
    for (auto& l : f.loops) { c.plain(l.pictures); auto lamps = static_cast<uint8_t>(l.lamps); c.plain(lamps); l.lamps = lamps != 0; c.plain(l.order); }
    for (auto& v : f.toDevice) c.plain(v);
    c.mask(f.screenDots);
    c.mask(f.glowDots);
    c.mask(f.boardDots);
    const DotNeighbours screen(f.screenDots, DotCode<C>::width), glow(f.glowDots, DotCode<C>::width), board(f.boardDots, DotCode<C>::width);
    auto programs = static_cast<uint32_t>(f.programs.size());
    c.plain(programs);
    f.programs.resize(programs);
    f.glowOff.resize(f.glowDots.size() * 3);
    c.field(glow, f.glowOff.data(), static_cast<const uint8_t*>(nullptr), nullptr, 0, 3, 1);
    for (auto& p : f.programs)
    {
        c.plain(p.frames);
        c.plain(p.strength);
        const size_t one = f.screenDots.size() * 3;
        p.dots.resize(static_cast<size_t>(p.frames) * one);
        for (size_t i = 0; i < static_cast<size_t>(p.frames); ++i) c.field(screen, p.dots.data() + i * one, i == 0 ? nullptr : p.dots.data() + (i - 1) * one, nullptr, 1, 3, 1);
        p.light.resize(f.glowOff.size());
        c.field(glow, p.light.data(), f.glowOff.data(), nullptr, 2, 3, 1);
    }
    f.boardLight.resize(f.boardDots.size() * 18);
    for (size_t k = 0; k < 6; ++k) c.field(board, f.boardLight.data() + k * 3, k == 0 ? nullptr : f.boardLight.data() + k * 3 - 3, nullptr, k == 0 ? 0 : 3, 18, 1);
}

template <class C> void describe(DotCode<C>& c, SealFile& f)
{
    c.mask(f.places);
    c.plain(f.colours);
    c.mask(f.keep);
    auto loops = static_cast<uint32_t>(f.loops.size());
    c.plain(loops);
    f.loops.resize(loops);
    f.loopKeep.resize(loops);
    for (size_t i = 0; i < loops; ++i) { c.plain(f.loops[i].pictures); c.mask(f.loopKeep[i]); }
    c.plain(f.x);
    c.plain(f.y);
    c.mask(f.dots, window);
    const DotNeighbours by(f.dots, window);
    const size_t n = f.dots.size();
    f.always.resize(n);
    f.cover.resize(positions * n);
    f.light.resize(positions * n * 3);
    c.plain(f.comesFrom);
    const std::vector<uint8_t> nothing(n, 0);
    c.flags(by, f.always.data(), nothing.data());
    std::vector<uint8_t> room(n * 3, 0), told(n, 0), known(n, 0);     // the floor around him: the same whenever he isn't over it
    for (size_t p = 0; p < positions; ++p)
    {
        auto *cover = f.cover.data() + p * n, *light = f.light.data() + p * n * 3;
        c.flags(by, cover, p == 0 ? nothing.data() : f.cover.data() + f.comesFrom[p] * n);
        for (size_t i = 0; i < n; ++i)
        {
            known[i] = cover[i] == 0 && f.always[i] == 0 && told[i] != 0;
            if (known[i] != 0) for (size_t k = 0; k < 3; ++k) light[k * n + i] = room[k * n + i];
        }
        c.field(by, light, p == 0 ? nullptr : f.light.data() + f.comesFrom[p] * n * 3, known.data(), p == 0 ? 0 : 1);
        for (size_t i = 0; i < n; ++i)
            if (cover[i] == 0 && f.always[i] == 0 && told[i] == 0) { told[i] = 1; for (size_t k = 0; k < 3; ++k) room[k * n + i] = light[k * n + i]; }
    }
}

// One stream of a loop: the rows from top to below bottom. A room's loops lie in four of them, unpacked side by side.
template <class C> void describeBand(DotCode<C>& c, const std::vector<uint16_t>& still, DotChanges& l, uint32_t top, uint32_t bottom)
{
    c.plain(top);
    c.plain(bottom);
    c.loop(still, l, static_cast<int>(top), static_cast<int>(bottom));
}

// A file: how many streams, how long each is, the streams. The first is the description, the others are the loops.
struct Streams
{
    Streams(const uint8_t* data, size_t size)
    {
        const auto word = [data](size_t k) { return static_cast<size_t>(data[k * 4]) | static_cast<size_t>(data[k * 4 + 1]) << 8 | static_cast<size_t>(data[k * 4 + 2]) << 16 | static_cast<size_t>(data[k * 4 + 3]) << 24; };
        const uint8_t* at = data + (word(0) + 1) * 4;
        for (size_t s = 0; s < word(0); ++s) { parts.push_back({ at, word(s + 1) }); at += word(s + 1); }
        whole = at == data + size;
    }
    std::vector<std::pair<const uint8_t*, size_t>> parts;
    bool whole = false;
};

template <class File>
bool unpackDescription(File& f, const Streams& from)
{
    DotUnpacker in(from.parts[0].first, from.parts[0].second);
    const auto code = std::make_unique<DotCode<DotUnpacker>>(in);     // too big for the stack
    describe(*code, f);
    return code->ok() && from.whole;
}

inline bool unpackLoops(std::vector<DotChanges>& loops, const std::vector<uint16_t>& still, const Streams& from)     // still: what the loops start from
{
    if (loops.empty()) return true;
    const size_t bands = (from.parts.size() - 1) / loops.size();
    std::vector<Job<std::pair<DotChanges, bool>>> work;
    for (size_t s = 1; s < from.parts.size(); ++s)
        work.emplace_back([&loops, &still, &from, s, bands]
        {
            const auto& l = loops[(s - 1) / bands];
            std::pair<DotChanges, bool> r;
            r.first.pictures = l.pictures;
            r.first.lamps = l.lamps;
            DotUnpacker in(from.parts[s].first, from.parts[s].second);
            const auto code = std::make_unique<DotCode<DotUnpacker>>(in);
            describeBand(*code, still, r.first, 0, 0);
            r.second = code->ok();
            return r;
        });
    bool whole = true;
    std::vector<DotChanges> parts;
    for (auto& w : work) { auto [part, good] = w.take(); whole = whole && good; parts.push_back(std::move(part)); }
    for (size_t l = 0; l < loops.size(); ++l)     // the bands of each picture one after the other
    {
        auto& all = loops[l];
        size_t total = 0;
        for (size_t b = 0; b < bands; ++b) total += parts[l * bands + b].dot.size();
        all.dot.reserve(total);
        all.colour.reserve(total);
        for (size_t i = 0; i < static_cast<size_t>(all.pictures); ++i)
        {
            all.start.push_back(static_cast<uint32_t>(all.dot.size()));
            for (size_t b = 0; b < bands; ++b)
            {
                const auto& part = parts[l * bands + b];
                const auto first = static_cast<std::ptrdiff_t>(part.start[i]), last = static_cast<std::ptrdiff_t>(part.start[i + 1]);
                all.dot.insert(all.dot.end(), part.dot.begin() + first, part.dot.begin() + last);
                all.colour.insert(all.colour.end(), part.colour.begin() + first, part.colour.begin() + last);
            }
        }
        all.start.push_back(static_cast<uint32_t>(all.dot.size()));
    }
    return whole;
}
}
}
