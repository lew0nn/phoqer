#include "RoomMotion.h"

#include "PhoqerUIAssets.h"

#include <algorithm>
#include <cmath>

namespace phoqer::ui
{
namespace
{
constexpr juce::uint16 farJump = 65535;     // no change, only a step on to a dot far away
constexpr int levels = 18;     // a colour number is three levels 0..17, below 5832
constexpr double picturesPerSecond = 30.0, dotPicture = 0.03;      // the rooms' loops, and the TV's base.programs and flicker
const char* const roomNames[] { "cave", "ice", "pool", "stad" };
enum Program98 { fish, noSignal, testPicture, game, rare, waveDark, waveSoft, waveLit };     // the order in room_pool.bin; what the TV shows goes by the first five and waveDark

const std::array<juce::uint32, levels * levels * levels>& palette()
{
    static const auto table = []
    {
        std::array<juce::uint32, levels * levels * levels> t {};
        const auto light = [](int l) { return static_cast<juce::uint32>(std::round(std::pow(static_cast<float>(l) / 17.0f, 1.0f / 0.75f) * 255.0f)); };
        for (int i = 0; i < static_cast<int>(t.size()); ++i)
            t[static_cast<size_t>(i)] = 0xff000000u | light(i / 324) << 16 | light(i / 18 % 18) << 8 | light(i % 18);
        return t;
    }();
    return table;
}

float wanted(float light, int x, int y) noexcept     // light 0..255 and the dot's place in the 4 x 4 pattern -> its level before rounding
{
    constexpr float pattern[16] { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    return light / 255.0f * 17.0f + (pattern[(y & 3) * 4 + (x & 3)] / 16.0f - 0.47f) * 0.8f;
}

int level(float light, int x, int y) noexcept { return juce::jlimit(0, 17, juce::roundToInt(wanted(light, x, y))); }

double strength(float loud) noexcept { return juce::jlimit(0.0, 1.0, (loud - 0.05) / 0.5); }     // a held note reports 0.25 to 0.6, only its first moment more

roomFiles::Streams streams(const juce::String& name)     // a file inside PHOQER
{
    int size = 0;
    const char* data = PhoqerUIAssets::getNamedResource((name + "_bin").toRawUTF8(), size);
    return { reinterpret_cast<const uint8_t*>(data), static_cast<size_t>(size) };
}

std::vector<juce::uint16> withSeal(std::vector<juce::uint16> still, const SealFile& s) { for (size_t i = 0; i < s.places.size(); ++i) still[s.places[i]] = s.colours[i]; return still; }

// The scoreboard's digits, 3 x 5.
bool digitDot(juce::juce_wchar c, int column, int row)
{
    constexpr const char* digits[] { "111101101101111", "010110010010111", "111001111100111", "111001011001111", "101101111001001",
                                     "111100111001111", "111100111101111", "111001010010010", "111101111101111", "111101111001111" };
    if (c >= '0' && c <= '9') return digits[c - '0'][row * 3 + column] == '1';
    return (c == ':' && (row == 1 || row == 3)) || (c == '.' && row == 4);
}
}

// ---------------------------------------------------------------------------------------- THE SEAL

void LivelyHead::Glide::start(double to, double newLength) noexcept
{
    const double t = newLength, far = to - at;
    curve = { at, speed, bend * 0.5, (20.0 * far - 12.0 * speed * t - 3.0 * bend * t * t) / (2.0 * t * t * t),
              (-30.0 * far + 16.0 * speed * t + 3.0 * bend * t * t) / (2.0 * t * t * t * t), (12.0 * far - 6.0 * speed * t - bend * t * t) / (2.0 * t * t * t * t * t) };
    time = 0.0; length = newLength;
}

void LivelyHead::Glide::go(double to, double newLength) noexcept { first = last = 0; start(to, newLength); }

void LivelyHead::Glide::then(double to, double newLength) noexcept
{
    if (last < static_cast<int>(next.size())) next[static_cast<size_t>(last++)] = { to, newLength };
}

void LivelyHead::Glide::step(double dt) noexcept
{
    if (! moving()) return;
    const double over = time + dt - length;
    const double t = time = juce::jmin(length, time + dt);
    const auto& c = curve;
    at = c[0] + t * (c[1] + t * (c[2] + t * (c[3] + t * (c[4] + t * c[5]))));
    speed = c[1] + t * (2.0 * c[2] + t * (3.0 * c[3] + t * (4.0 * c[4] + t * 5.0 * c[5])));
    bend = 2.0 * c[2] + t * (6.0 * c[3] + t * (12.0 * c[4] + t * 20.0 * c[5]));
    if (over < 0.0) return;
    length = speed = bend = 0.0;
    if (first < last) { const auto [to, l] = next[static_cast<size_t>(first++)]; start(to, l); step(over); }
}

void LivelyHead::add(int position, double part) noexcept
{
    if (part < 1.0e-4 || shown.count == static_cast<int>(shown.position.size())) return;
    shown.position[static_cast<size_t>(shown.count)] = position;
    shown.part[static_cast<size_t>(shown.count++)] = static_cast<float>(part);
}

void LivelyHead::tick(double seconds, const Sung& sung, bool allowed, juce::Random& random)
{
    clock += seconds;
    constexpr double chord = 0.035;     // no two fingers land at the same moment: keys this close are one call
    const bool called = allowed && calls >= 0 && sung.calls != calls && clock - lastCall > chord, sounds = allowed && sung.loud > 0.04f;
    calls = sung.calls;
    jaw.step(seconds);
    if (called)
    {
        const double gap = juce::jmin(1.0, clock - std::exchange(lastCall, clock));
        const bool run = gap < 0.30 && std::exchange(lastGap, gap) < 0.45;     // the third call in a row: another one is likely to come
        hold = run ? 1.2 * gap : 0.30;
        const double wide = juce::jmin(0.9, 0.60 + 0.30 * sung.velocity + 0.10 * (random.nextDouble() - 0.5)), opens98 = juce::jmin(0.055, 0.50 * gap);
        if (jaw.at > 0.22) { jaw.go(0.05, juce::jmin(0.030, 0.34 * gap)); jaw.then(wide, opens98); }     // shut for a moment, so every call shows
        else jaw.go(wide, opens98);
        if (run) jaw.then(0.30, juce::jmax(0.05, 0.8 * gap - opens98));     // half shut already; not more, it may have been the last one and held
        else jaw.then(0.45, 0.16);
        sings = true;
    }
    else if (sings && ! sounds && clock - lastCall > 0.06) { jaw.go(0.0, 0.13); sings = false; }
    else if (sings && ! jaw.moving() && clock - lastCall > hold) jaw.go(0.30 + 0.24 * strength(sung.loud), 0.10);     // held: as open as it is loud
    constexpr double pull = juce::MathConstants<double>::twoPi * 5.5;
    for (int i = 0; i < 8; ++i)
    {
        const double dt = juce::jmin(seconds, 0.05) / 8.0;
        tipSpeed += (pull * pull * (jaw.at / 0.9 - tip) - 2.0 * 0.75 * pull * tipSpeed) * dt;
        tip += tipSpeed * dt;
    }
    const bool quiet = ! sings && ! jaw.moving() && ! sounds;
    if (quiet && jaw.at < 1.0e-6 && std::abs(tip) < 0.012 && std::abs(tipSpeed) < 0.2) tip = tipSpeed = 0.0;

    shown = {};
    if (jaw.at < 1.0e-6 && tip == 0.0) { add(0, 1.0); return; }
    constexpr double tipAt[] { -0.3, 0.0, 0.35, 0.7, 1.05 }, openAt[] { 0.0, 0.5, 1.05, 1.6 };     // how the mouth was drawn
    const auto between = [](const double* grid, int count, double v) { int i = 0; while (i < count - 2 && v >= grid[i + 1]) ++i; return std::pair { i, juce::jlimit(0.0, 1.0, (v - grid[i]) / (grid[i + 1] - grid[i])) }; };
    const auto [t, u] = between(tipAt, tips, tip);
    const auto [o, w] = between(openAt, opens, jaw.at * 1.6 / 0.9);
    for (int i = 0; i < 4; ++i) add(1 + (o + i / 2) * tips + t + i % 2, (i % 2 == 0 ? 1.0 - u : u) * (i / 2 == 0 ? 1.0 - w : w));
}

// ---------------------------------------------------------------------------------------- LOADING

bool RoomMotion::filesAreWhole()
{
    bool all = true;
    for (int r = 0; r < 4; ++r)
    {
        const juce::String name(roomNames[r]);
        RoomFile f;
        const auto room = streams("room_" + name);
        all = roomFiles::unpackDescription(f, room) && roomFiles::unpackLoops(f.loops, f.still, room) && all;
        for (int i = 0; i < 4; ++i)
        {
            SealFile s;
            const auto seal = streams("seal_" + name + "_" + juce::String(i));
            all = roomFiles::unpackDescription(s, seal) && roomFiles::unpackLoops(s.loops, withSeal(f.still, s), seal) && all;
        }
    }
    return all;
}

RoomMotion::Loop RoomMotion::asLoop(const DotChanges& from, const std::vector<juce::uint16>& still, bool own)
{
    Loop l;
    l.lamps = from.lamps;
    l.own = own;
    const auto put = [&l](juce::uint32& at, juce::uint32 dot, juce::uint16 colour)
    {
        for (; dot - at > 65535u; at += 65535u) { l.change.push_back(65535); l.change.push_back(farJump); }
        l.change.push_back(static_cast<juce::uint16>(dot - at));
        l.change.push_back(colour);
        at = dot;
    };
    const auto pictures = static_cast<size_t>(from.pictures);
    if (from.order.empty())
    {
        l.change.reserve(from.dot.size() * 2 + 64);
        for (size_t f = 0; f < pictures; ++f)
        {
            l.start.push_back(static_cast<juce::uint32>(l.change.size() / 2));
            juce::uint32 at = 0;
            for (size_t k = from.start[f]; k < from.start[f + 1]; ++k) put(at, from.dot[k], from.colour[k]);
        }
    }
    else     // every state as a whole, then what changes from one shown to the next; the last one shown is the still picture
    {
        std::vector<juce::uint32> dots(from.dot);
        std::sort(dots.begin(), dots.end());
        dots.erase(std::unique(dots.begin(), dots.end()), dots.end());
        std::vector<juce::uint16> state;
        for (const auto dot : dots) state.push_back(still[dot]);
        std::vector<std::vector<juce::uint16>> states;
        for (size_t f = 0; f < pictures; ++f)
        {
            auto place = dots.begin();
            for (size_t k = from.start[f]; k < from.start[f + 1]; ++k)
            {
                place = std::lower_bound(place, dots.end(), from.dot[k]);
                state[static_cast<size_t>(place - dots.begin())] = from.colour[k];
            }
            states.push_back(state);
        }
        for (size_t shown = from.order.back(), k = 0; k < from.order.size(); shown = from.order[k++])
        {
            l.start.push_back(static_cast<juce::uint32>(l.change.size() / 2));
            const auto &before = states[shown], &now = states[from.order[k]];
            juce::uint32 at = 0;
            if (shown != from.order[k]) for (size_t i = 0; i < dots.size(); ++i) if (before[i] != now[i]) put(at, dots[i], now[i]);
        }
    }
    l.start.push_back(static_cast<juce::uint32>(l.change.size() / 2));
    return l;
}

void RoomMotion::collectLoops(bool wait)
{
    if (coming.ready() || (wait && coming.started())) loops = coming.take();
}

void RoomMotion::clear()
{
    const auto r = random;
    auto same = std::move(image);     // always the same one: every new picture on the graphics card leaves about 60 KB behind in Windows
    *this = RoomMotion();
    random = r;
    image = std::move(same);
}

void RoomMotion::load(int newRoom, int seal, bool wait)
{
    if (newRoom == loadedRoom && seal == loadedSeal) return;
    const bool sameRoom = newRoom == loadedRoom;     // another seal: the water, the TV and the scoreboard go on where they were
    const auto kept = clock;
    collectLoops(true);
    auto file = sameRoom ? std::move(base) : RoomFile();
    auto runs = sameRoom ? std::move(loops) : std::vector<Loop>();
    clear();
    if (sameRoom) clock = kept;
    loadedRoom = newRoom;
    loadedSeal = seal;
    base = std::move(file);
    const juce::String name(roomNames[newRoom]);
    SealFile s;
    const auto sealFile = streams("seal_" + name + "_" + juce::String(seal));
    roomFiles::Job<bool> sealComes([&] { return roomFiles::unpackDescription(s, sealFile); });     // side by side with the room
    const auto roomFile = streams("room_" + name);
    if (! sameRoom) roomFiles::unpackDescription(base, roomFile);
    sealComes.take();
    room = withSeal(base.still, s);
    // What moves takes longest: it comes a moment later, the still picture is there at once.
    coming = roomFiles::Job<std::vector<Loop>>([runs = std::move(runs), roomFile, sealFile, ofRoom = sameRoom ? std::vector<DotChanges>() : base.loops, ofSeal = s.loops, still = base.still, dressed = room]() mutable
    {
        std::vector<Loop> all;
        for (auto& l : runs) if (! l.own) all.push_back(std::move(l));
        roomFiles::unpackLoops(ofRoom, still, roomFile);
        for (const auto& l : ofRoom) all.push_back(asLoop(l, still, false));
        roomFiles::unpackLoops(ofSeal, dressed, sealFile);
        for (const auto& l : ofSeal) all.push_back(asLoop(l, dressed, true));
        for (auto& l : all) l.at = static_cast<int>(l.start.size()) - 2;     // the still picture is each loop's last one
        return all;
    });
    if (wait) collectLoops(true);
    keep.assign(room.size(), 0);
    for (const auto dot : s.keep) keep[dot] = 1;
    for (const auto& dots : s.loopKeep) for (const auto dot : dots) keep[dot] = 1;
    origin = { static_cast<int>(s.x), static_cast<int>(s.y) };
    alive.places.clear();
    for (const auto dot : s.dots) alive.places.push_back(static_cast<juce::uint32>((origin.y + static_cast<int>(dot) / roomFiles::window) * width + origin.x + static_cast<int>(dot) % roomFiles::window));
    alive.always = std::move(s.always);
    alive.cover = std::move(s.cover);
    alive.light = std::move(s.light);
    for (auto& l : alive.light) l = static_cast<juce::uint8>(juce::jmin(255, l * 6));
    alive.held.assign(alive.places.size() * 3, 0);

    if (! image.isValid()) image = juce::Image(juce::Image::ARGB, width, height, false);
    seen = room;
    unlock();
    for (int i = 0; i < width * height; ++i) pixels[i / width * stride + i % width] = palette()[room[static_cast<size_t>(i)]];
    stir();
    data.reset();
}

// ---------------------------------------------------------------------------------------- DOTS

void RoomMotion::show(int dot, int colour)
{
    auto& now = seen[static_cast<size_t>(dot)];
    if (now == colour) return;
    now = static_cast<juce::uint16>(colour);
    const int x = dot % width, y = dot / width;
    unlock();
    pixels[y * stride + x] = palette()[static_cast<size_t>(colour)];
    touched = touched.isEmpty() ? juce::Rectangle<int>(x, y, 1, 1) : touched.getUnion({ x, y, 1, 1 });
}

void RoomMotion::unlock()     // only when a dot really changes: afterwards the whole picture goes to the graphics card again
{
    if (data != nullptr) return;
    data = std::make_unique<juce::Image::BitmapData>(image, juce::Image::BitmapData::readWrite);
    pixels = reinterpret_cast<juce::uint32*>(data->data);
    stride = data->lineStride / 4;
}

void RoomMotion::set(int dot, int colour)
{
    room[static_cast<size_t>(dot)] = static_cast<juce::uint16>(colour);
    if ((keep[static_cast<size_t>(dot)] & 2) == 0) show(dot, colour);
}

void RoomMotion::run(Loop& loop, int target)
{
    const int count = static_cast<int>(loop.start.size()) - 1;
    int left = 999, top = 999, right = -1, bottom = -1;
    while (loop.at != target)
    {
        loop.at = (loop.at + 1) % count;
        juce::uint32 dot = 0;
        for (size_t k = loop.start[static_cast<size_t>(loop.at)] * size_t { 2 }; k < loop.start[static_cast<size_t>(loop.at) + 1] * size_t { 2 }; k += 2)
        {
            dot += loop.change[k];
            const auto colour = loop.change[k + 1];
            if (colour == farJump) continue;
            const auto state = keep[dot];
            if ((state & 1) != 0 && ! loop.own) continue;
            room[dot] = colour;
            if ((state & 2) != 0) continue;
            seen[dot] = colour;
            const int x = static_cast<int>(dot) % width, y = static_cast<int>(dot) / width;
            unlock();
            pixels[y * stride + x] = palette()[colour];
            left = juce::jmin(left, x); right = juce::jmax(right, x);
            top = juce::jmin(top, y); bottom = juce::jmax(bottom, y);
        }
    }
    if (right >= 0) touched = touched.isEmpty() ? juce::Rectangle<int>(left, top, right - left + 1, bottom - top + 1)
                                                : touched.getUnion({ left, top, right - left + 1, bottom - top + 1 });
}

void RoomMotion::stir()
{
    const auto& mix = lively.mix();
    if (mix == stirred) return;
    stirred = mix;
    const bool resting = lively.atRest();
    const size_t count = alive.places.size();
    for (size_t i = 0; i < count; ++i)
    {
        std::array<float, 3> light {};
        bool over = alive.always[i] != 0;
        for (size_t k = 0; k < static_cast<size_t>(mix.count); ++k)
        {
            const size_t from = static_cast<size_t>(mix.position[k]) * count;
            over = over || alive.cover[from + i] != 0;
            for (size_t c = 0; c < 3; ++c) light[c] += mix.part[k] * static_cast<float>(alive.light[from * 3 + c * count + i]);
        }
        const int dot = static_cast<int>(alive.places[i]), x = dot % width, y = dot / width;
        int colour = 0;
        for (size_t c = 0; c < 3; ++c)
        {
            auto& held = alive.held[i * 3 + c];
            const float want = wanted(light[c], x, y);
            if (resting || std::abs(want - static_cast<float>(held)) >= 0.56f) held = static_cast<juce::uint8>(juce::jlimit(0, 17, juce::roundToInt(want)));     // a dot waits until its light really changed: no sparkle
            colour = colour * 18 + held;
        }
        auto& state = keep[static_cast<size_t>(dot)];
        state = static_cast<juce::uint8>((state & 1) | (over ? 2 : 0));
        show(dot, over ? colour : room[static_cast<size_t>(dot)]);
    }
}

juce::Image RoomMotion::poseForTest(const SealMix& mix)
{
    lively = {};
    lively.showForTest(mix);
    stir();
    data.reset();
    return image.getClippedImage({ origin.x, origin.y, roomFiles::window, roomFiles::window }).createCopy();
}

// ---------------------------------------------------------------------------------------- MOVING

double RoomMotion::flicker(double seconds, double depth, bool allowed, bool& jump)     // a loose contact: brightness 0..1.1 right now
{
    struct Beat { int pictures; double light; };
    static constexpr Beat patterns[3][8] { { { 2, .12 }, { 3, 1 }, { 1, .08 }, { 2, .85 }, { 3, .05 }, { 4, 1.12 }, {}, {} },
                                           { { 3, .12 }, { 1, .7 }, {}, {}, {}, {}, {}, {} },
                                           { { 2, .12 }, { 2, .8 }, { 13, .05 }, { 2, .7 }, { 3, .12 }, { 2, .85 }, { 1, .3 }, { 4, 1.15 } } };
    jump = false;
    const auto plan = [&] { nextFlicker = seconds + 3.0 + 6.0 * random.nextDouble(); pattern = random.nextInt(3); };
    if (nextFlicker < 0.0 || ! allowed) { plan(); return 1.0; }
    int picture = static_cast<int>((seconds - nextFlicker) / dotPicture);
    if (seconds < nextFlicker) return 1.0;
    jump = picture < 3;
    for (const auto& beat : patterns[pattern])
    {
        if (beat.pictures == 0) break;
        if (picture < beat.pictures) return beat.light < 1.0 ? 1.0 + (beat.light - 1.0) * depth : beat.light;
        picture -= beat.pictures;
    }
    jump = false;
    plan();
    return 1.0;
}

void RoomMotion::television(const Now& now, Amount amount)
{
    const bool moves = amount == Amount::full;
    if (now.seconds >= clock.programUntil)
    {
        constexpr int usual[] { fish, waveDark, noSignal, testPicture, game };
        const bool first = clock.programUntil == 0.0;
        const int last = clock.program;
        if (first) clock.program = fish;
        else if (random.nextInt(100) == 0) clock.program = rare;
        else do clock.program = usual[random.nextInt(5)]; while (clock.program == last);
        clock.programFrom = now.seconds + (moves && ! first ? 0.24 : 0.0);
        clock.noiseUntil = moves && ! first ? clock.programFrom : -1.0;
        const double length = clock.program == rare ? base.programs[rare].frames * dotPicture
                            : clock.program == noSignal ? 2.5 + 1.5 * random.nextDouble() : clock.program == testPicture ? 3.0 + 2.0 * random.nextDouble() : 6.0 + 3.0 * random.nextDouble();
        clock.programUntil = clock.programFrom + (moves || clock.program == rare ? length : length * 3.0);
        shownFrame = -1;
    }
    const bool between = now.seconds < clock.noiseUntil;
    const int shown = between ? static_cast<int>(noSignal) : clock.program;
    const auto& p = base.programs[static_cast<size_t>(shown)];
    const double since = juce::jmax(0.0, now.seconds - clock.programFrom);
    const int still = shown == fish ? 20 : shown == game ? 44 : 0;
    const int frame = ! moves && shown != rare ? still : between || shown == noSignal ? static_cast<int>(now.seconds / 0.06) % p.frames
                    : static_cast<int>(since / dotPicture) % p.frames;
    bool jump = false;
    const double light = flicker(now.seconds, 0.32, moves && ! between, jump);
    const double loud = shown == waveDark && moves ? strength(now.loud) : 0.0;
    const int frameKey = shown * 1000 + frame + (jump ? 500000 : 0) + juce::roundToInt(light * 40.0) * 1000000;
    if (frameKey != shownFrame || loud > 0.0 || (shown == waveDark && shownGlow != 0))
    {
        shownFrame = frameKey;
        const float dim = static_cast<float>(std::pow(light, 0.375));     // the pictures hold light after the tone curve
        for (size_t i = 0; i < base.screenDots.size(); ++i)
        {
            const int dot = static_cast<int>(base.screenDots[i]), x = dot % width, y = dot / width;
            size_t from = i;
            if (jump)     // rows slip sideways, two to the right, one to the left
            {
                const auto wantedDot = static_cast<juce::uint32>(dot + (y % 2 == 0 ? -2 : 1));
                for (size_t j = i > 2 ? i - 2 : 0; j < juce::jmin(base.screenDots.size(), i + 2); ++j) if (base.screenDots[j] == wantedDot) from = j;
            }
            std::array<float, 3> v {};
            const auto* a = &p.dots[(static_cast<size_t>(frame) * base.screenDots.size() + from) * 3];
            for (size_t c = 0; c < 3; ++c) v[c] = a[c];
            if (shown == waveDark)     // the sound itself, as a green line
            {
                int hits = 0;
                for (int s = 0; s < 36; ++s)
                {
                    const float dx = static_cast<float>(x) + (static_cast<float>(s % 6) + 0.5f) / 6.0f - base.toDevice[4], dy = static_cast<float>(y) + (static_cast<float>(s / 6) + 0.5f) / 6.0f - base.toDevice[5];
                    const double u = base.toDevice[0] * dx + base.toDevice[1] * dy, w = base.toDevice[2] * dx + base.toDevice[3] * dy;
                    if (u < 0.0 || u > 1.0) continue;
                    const double line = 0.5 - 0.40 * loud * std::sin(u * 13.0 - now.seconds * juce::MathConstants<double>::twoPi * 2.083) * std::sin(juce::MathConstants<double>::pi * u);
                    hits += std::abs(w - line) < 0.075;
                }
                const float covered = static_cast<float>(hits) / 36.0f;
                const auto *soft = &base.programs[waveSoft].dots[from * 3], *lit = &base.programs[waveLit].dots[from * 3];
                for (size_t c = 0; c < 3; ++c) v[c] = covered < 0.25f ? juce::jmap(covered * 4.0f, v[c], static_cast<float>(soft[c])) : juce::jmap((covered - 0.25f) / 0.75f, static_cast<float>(soft[c]), static_cast<float>(lit[c]));
            }
            set(dot, level(v[0] * dim, x, y) * 324 + level(v[1] * dim, x, y) * 18 + level(v[2] * dim, x, y));
        }
    }
    // its light on the wall: the program's own, stronger or weaker with the picture
    const double strength = light * (shown == waveDark ? loud : p.strength[static_cast<size_t>(frame)] / 128.0);
    const int step = shown == waveDark ? juce::roundToInt(loud * 8.0) : 100 * (shown + 1) + juce::roundToInt(strength * 12.0);
    if (step == shownGlow) return;
    shownGlow = step;
    const auto& from = shown == waveDark ? p.light : base.glowOff;
    const auto& to = shown == waveDark ? base.programs[waveLit].light : p.light;
    const float amountOf = shown == waveDark ? static_cast<float>(juce::roundToInt(loud * 8.0)) / 8.0f : static_cast<float>(juce::roundToInt(strength * 12.0)) / 12.0f;
    for (size_t i = 0; i < base.glowDots.size(); ++i)
    {
        const int dot = static_cast<int>(base.glowDots[i]), x = dot % width, y = dot / width;
        int colour = 0;
        for (size_t c = 0; c < 3; ++c) colour = colour * 18 + level(juce::jlimit(0.0f, 255.0f, static_cast<float>(from[i * 3 + c]) + amountOf * static_cast<float>(to[i * 3 + c] - from[i * 3 + c])), x, y);
        set(dot, colour);
    }
}

juce::String RoomMotion::boardText(const Now& now)
{
    if (now.loud > 0.0f) { clock.ringEnds = now.seconds + now.ring; return juce::String(now.ring, 1); }
    if (now.seconds < clock.ringEnds + 0.6) return juce::String(juce::jmax(0.0, std::ceil((clock.ringEnds - now.seconds) * 10.0 - 1.0e-6) / 10.0), 1);
    return juce::String(now.minutes / 60).paddedLeft('0', 2) + ":" + juce::String(now.minutes % 60).paddedLeft('0', 2);
}

void RoomMotion::scoreboard(const Now& now, Amount amount)
{
    auto quiet = now;
    if (amount == Amount::off) quiet.loud = 0.0f;
    auto text = boardText(quiet);
    const bool time = text.containsChar(':');
    bool jump = false;
    const double light = flicker(now.seconds, 0.86, time && amount == Amount::full, jump);
    if (time && amount == Amount::full && static_cast<int>(now.seconds * 2.0) % 2 != 0) text = text.replaceCharacter(':', ' ');     // the colon blinks
    const auto state = text + juce::String(juce::roundToInt(light * 100.0)) + (jump ? "j" : "");
    if (state == shownBoard) return;
    shownBoard = state;
    std::array<std::array<bool, 5>, 32> dots {};     // columns of the text
    int columns = 0;
    for (const auto c : text)
    {
        const int wide = juce::CharacterFunctions::isDigit(c) ? 3 : 1;
        for (int k = 0; k < wide && columns < 31; ++k, ++columns) for (int row = 0; row < 5; ++row) dots[static_cast<size_t>(columns)][static_cast<size_t>(row)] = digitDot(c, k, row);
        ++columns;     // the gap
    }
    --columns;
    const float q = juce::jmin(0.089f, 1.70f / static_cast<float>(columns));
    const auto covered = [&](int px, int py)
    {
        int hits = 0;
        for (int s = 0; s < 25; ++s)
        {
            const float dx = static_cast<float>(px) + (static_cast<float>(s % 5) + 0.5f) / 5.0f - base.toDevice[4], dy = static_cast<float>(py) + (static_cast<float>(s / 5) + 0.5f) / 5.0f - base.toDevice[5];
            const float x = (base.toDevice[0] * dx + base.toDevice[1] * dy) / q + static_cast<float>(columns) * 0.5f, y = (0.645f - base.toDevice[2] * dx - base.toDevice[3] * dy) / q + 2.5f;
            const int column = static_cast<int>(std::floor(x)), row = static_cast<int>(std::floor(y));
            if (! juce::isPositiveAndBelow(column, columns) || ! juce::isPositiveAndBelow(row, 5)) continue;
            hits += std::abs(x - static_cast<float>(column) - 0.5f) < 0.42f && std::abs(y - static_cast<float>(row) - 0.5f) < 0.42f && dots[static_cast<size_t>(column)][static_cast<size_t>(row)];
        }
        return static_cast<float>(hits) / 25.0f;
    };
    constexpr float known[] { 0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 1.0f };     // how brightly the board was drawn
    for (size_t i = 0; i < base.boardDots.size(); ++i)
    {
        const int dot = static_cast<int>(base.boardDots[i]), x = dot % width, y = dot / width;
        const float lit = juce::jmin(1.0f, covered(x - (jump ? (y % 2 == 0 ? 2 : -1) : 0), y) * static_cast<float>(light));
        size_t k = 0;
        while (k < 4 && lit > known[k + 1]) ++k;
        const float part = (lit - known[k]) / (known[k + 1] - known[k]);
        const auto *a = &base.boardLight[(i * 6 + k) * 3], *b = a + 3;
        int colour = 0;
        for (int c = 0; c < 3; ++c) colour = colour * 18 + level(static_cast<float>(a[c]) + part * static_cast<float>(b[c] - a[c]), x, y);
        set(dot, colour);
    }
}

juce::Rectangle<int> RoomMotion::advance(const Now& now, Amount amount)
{
    if (loadedRoom < 0) return {};
    collectLoops(false);
    touched = {};
    if (clock.started < 0.0) clock.started = now.seconds;
    auto picture = static_cast<juce::int64>((now.seconds - clock.started) * picturesPerSecond + 1.0e-3);
    if (amount == Amount::minimal) picture -= picture % 3;
    if (picture != lastPicture)     // the room itself has 30 pictures a second, the seal 60
    {
        lastPicture = picture;
        for (auto& loop : loops)
            if (amount == Amount::full || (loop.lamps && amount == Amount::minimal)) run(loop, static_cast<int>(picture % static_cast<juce::int64>(loop.start.size() - 1)));
        if (loadedRoom == 2 && (amount != Amount::off || shownGlow < 0)) television(now, amount);
        if (loadedRoom == 3) scoreboard(now, amount);
    }
    const double since = lastMoved < 0.0 ? 1.0 / 60.0 : juce::jlimit(0.0, 0.5, now.seconds - lastMoved);
    lastMoved = now.seconds;
    lively.tick(since, { now.loud, now.calls, now.velocity }, amount != Amount::off, random);
    stir();
    data.reset();
    return touched;
}
}
