// Packs what the drawing scripts write (raw lists) into the files of resources/ui/Rooms, and unpacks every one again to see
// that nothing got lost. usage: PHOQERRoomPack <folder with room_*.raw, seal_*.raw> <folder for the .bin files>
#include "../Source/UI/RoomFiles.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace phoqer::ui;

namespace
{
struct Raw
{
    explicit Raw(const std::string& name)
    {
        std::ifstream in(name, std::ios::binary);
        if (! in) throw std::runtime_error("no " + name);
        block.assign(std::istreambuf_iterator<char>(in), {});
    }
    template <typename T> std::vector<T> list(size_t n)
    {
        std::vector<T> v(n);
        if (at + n * sizeof(T) > block.size()) throw std::runtime_error("the file is too short");
        if (n > 0) std::memcpy(v.data(), block.data() + at, n * sizeof(T));
        at += n * sizeof(T);
        return v;
    }
    uint32_t number() { return list<uint32_t>(1)[0]; }
    template <typename T> std::vector<T> counted() { return list<T>(number()); }
    void loop(DotChanges& l, std::vector<uint16_t> now)     // skips and differences -> dots and colours
    {
        l.lamps = number() != 0;
        l.pictures = static_cast<int>(number());
        const auto start = list<uint32_t>(static_cast<size_t>(l.pictures) + 1);
        const size_t total = start.back();
        const auto skipLow = list<uint8_t>(total), skipHigh = list<uint8_t>(total), byLow = list<uint8_t>(total), byHigh = list<uint8_t>(total);
        for (size_t f = 0; f + 1 < start.size(); ++f)
        {
            l.start.push_back(static_cast<uint32_t>(l.dot.size()));
            size_t dot = 0;
            for (size_t k = start[f]; k < start[f + 1]; ++k)
            {
                dot += static_cast<size_t>(skipLow[k] | skipHigh[k] << 8);
                const int by = byLow[k] | byHigh[k] << 8;
                if (by == 0) continue;
                now[dot] = static_cast<uint16_t>(now[dot] + by);
                l.dot.push_back(static_cast<uint32_t>(dot));
                l.colour.push_back(now[dot]);
            }
        }
        l.start.push_back(static_cast<uint32_t>(l.dot.size()));
        l.order = counted<uint8_t>();
    }
    std::vector<char> block;
    size_t at = 0;
};

template <class What> std::vector<uint8_t> stream(What what)
{
    DotPacker out;
    const auto code = std::make_unique<DotCode<DotPacker>>(out);
    what(*code);
    code->ok();
    return out.finish();
}
std::vector<uint8_t> together(const std::vector<std::vector<uint8_t>>& streams)
{
    std::vector<uint8_t> all;
    const auto word = [&](size_t v) { for (int k = 0; k < 4; ++k) all.push_back(static_cast<uint8_t>(v >> (8 * k))); };
    word(streams.size());
    for (const auto& s : streams) word(s.size());
    for (const auto& s : streams) all.insert(all.end(), s.begin(), s.end());
    return all;
}
template <class File>
std::vector<uint8_t> pack(File& f, std::vector<DotChanges>& loops, const std::vector<uint16_t>& still, size_t bands)
{
    std::vector<std::vector<uint8_t>> streams { stream([&](auto& c) { roomFiles::describe(c, f); }) };
    for (auto& l : loops)
    {
        auto dots = l.dot;     // the bands: about as many changes in each, cut between two squares
        std::sort(dots.begin(), dots.end());
        uint32_t top = 0;
        for (size_t b = 1; b <= bands; ++b)
        {
            const uint32_t bottom = b == bands ? 448 : std::max(top, std::min(448u, (dots[dots.size() * b / bands] / 488 + 4) / 8 * 8));
            streams.push_back(stream([&](auto& c) { roomFiles::describeBand(c, still, l, top, bottom); }));
            top = bottom;
        }
    }
    return together(streams);
}

void check(bool same, const char* what) { if (! same) throw std::runtime_error(std::string("does not come back: ") + what); }
bool same(const std::vector<DotChanges>& a, const std::vector<DotChanges>& b)
{
    bool all = a.size() == b.size();
    for (size_t i = 0; all && i < a.size(); ++i) all = a[i].pictures == b[i].pictures && a[i].lamps == b[i].lamps && a[i].order == b[i].order && a[i].start == b[i].start && a[i].dot == b[i].dot && a[i].colour == b[i].colour;
    return all;
}
double save(const std::string& name, const std::vector<uint8_t>& d) { std::ofstream(name, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size())); return static_cast<double>(d.size()) / 1024.0; }
double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    const std::string from = std::string(argv[1]) + "/", to = std::string(argv[2]) + "/";
    double all = 0.0;
    try
    {
        for (const std::string name : { "cave", "ice", "pool", "stad" })
        {
            RoomFile room;
            {
                Raw r(from + "room_" + name + ".raw");
                room.still = r.list<uint16_t>(488 * 448);
                room.loops.resize(r.number());
                for (auto& l : room.loops) r.loop(l, room.still);
                if (name == "pool" || name == "stad") { const auto m = r.list<float>(6); std::copy(m.begin(), m.end(), room.toDevice.begin()); }
                if (name == "pool")
                {
                    room.screenDots = r.counted<uint32_t>();
                    room.programs.resize(r.number());
                    for (auto& p : room.programs) { const size_t frames = r.number(); p.frames = static_cast<int>(frames); p.dots = r.list<uint8_t>(frames * room.screenDots.size() * 3); p.strength = r.list<uint8_t>(frames); }
                    room.glowDots = r.counted<uint32_t>();
                    room.glowOff = r.list<uint8_t>(room.glowDots.size() * 3);
                    for (auto& p : room.programs) p.light = r.list<uint8_t>(room.glowDots.size() * 3);
                }
                if (name == "stad") { room.boardDots = r.counted<uint32_t>(); room.boardLight = r.list<uint8_t>(room.boardDots.size() * 18); }
                if (r.at != r.block.size()) throw std::runtime_error("something is left of " + name);
            }
            const auto packed = pack(room, room.loops, room.still, 6);
            RoomFile back;
            const double t = now();
            const roomFiles::Streams streams(packed.data(), packed.size());
            check(roomFiles::unpackDescription(back, streams) && roomFiles::unpackLoops(back.loops, back.still, streams) && back.still == room.still && same(back.loops, room.loops) && back.toDevice == room.toDevice && back.screenDots == room.screenDots
                  && back.glowDots == room.glowDots && back.boardDots == room.boardDots && back.glowOff == room.glowOff && back.boardLight == room.boardLight, name.c_str());
            const double took = now() - t;
            for (size_t i = 0; i < room.programs.size(); ++i) check(back.programs[i].frames == room.programs[i].frames && back.programs[i].dots == room.programs[i].dots && back.programs[i].strength == room.programs[i].strength && back.programs[i].light == room.programs[i].light, "the TV");
            all += save(to + "room_" + name + ".bin", packed);
            std::printf("room %s %.0f KB, unpacked in %.0f ms\n", name.c_str(), static_cast<double>(packed.size()) / 1024.0, took);
            for (int seal = 0; seal < 4; ++seal)
            {
                const auto id = name + "_" + std::to_string(seal);
                SealFile f;
                Raw r(from + "seal_" + id + ".raw");
                f.places = r.counted<uint32_t>();
                f.colours = r.list<uint16_t>(f.places.size());
                f.keep = r.counted<uint32_t>();
                auto start = room.still;
                for (size_t i = 0; i < f.places.size(); ++i) start[f.places[i]] = f.colours[i];
                f.loops.resize(r.number());
                for (auto& l : f.loops) { r.loop(l, start); f.loopKeep.push_back(r.counted<uint32_t>()); l.lamps = false; }
                f.x = r.number();
                f.y = r.number();
                f.dots = r.counted<uint32_t>();
                const size_t n = f.dots.size(), positions = roomFiles::positions;
                f.always = r.list<uint8_t>(n);
                f.comesFrom = r.list<uint8_t>(positions);
                f.cover = r.list<uint8_t>(positions * n);
                f.light = r.list<uint8_t>(positions * n * 3);
                if (r.at != r.block.size()) throw std::runtime_error("something is left of " + id);
                const auto light = f.light;
                const auto packedSeal = pack(f, f.loops, start, 1);
                SealFile b;
                const roomFiles::Streams parts(packedSeal.data(), packedSeal.size());
                const double s = now();
                check(roomFiles::unpackDescription(b, parts) && roomFiles::unpackLoops(b.loops, start, parts) && f.light == light && b.light == light && b.cover == f.cover && b.always == f.always && b.places == f.places && b.colours == f.colours
                      && b.keep == f.keep && same(b.loops, f.loops) && b.loopKeep == f.loopKeep && b.dots == f.dots && b.x == f.x && b.y == f.y, id.c_str());
                const double sealTook = now() - s;
                all += save(to + "seal_" + id + ".bin", packedSeal);
                std::printf("seal %s %.0f KB, unpacked in %.0f ms\n", id.c_str(), static_cast<double>(packedSeal.size()) / 1024.0, sealTook);
            }
        }
    }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
    std::printf("together %.0f KB\n", all);
    return 0;
}
