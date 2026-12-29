#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <vector>

namespace phoqer::ui
{
// Packs and unpacks the rooms' pictures, to about half of what LZMA makes of them: every dot is guessed from the dots around
// it and from the picture before, and only how far the guess is off gets written, with an adaptive range coder. One code for
// both directions (Tests/RoomLab packs, PHOQER unpacks), so they always agree; whole numbers only, so every computer unpacks
// the same. The files are PHOQER's own, a broken one shows in ok().
struct Chance { uint16_t quick = 32768, slow = 32768; uint8_t seen = 0; };     // how likely a 0 is, learned fast and learned slowly; both start in a hurry

class DotUnpacker
{
public:
    static constexpr bool packs = false;
    DotUnpacker(const uint8_t* data, size_t size) : in(data), end(data + size) { for (int k = 0; k < 5; ++k) code = code << 8 | next(); }
    int operator()(uint32_t zero, int) noexcept
    {
        const uint32_t bound = (range >> 16) * zero;
        const int bit = code < bound ? 0 : 1;
        if (bit == 0) range = bound;
        else { range -= bound; code -= bound; }
        while (range < 1u << 24) { range <<= 8; code = code << 8 | next(); }
        return bit;
    }

private:
    uint32_t next() noexcept { return in < end ? *in++ : 0u; }
    const uint8_t *in, *end;
    uint32_t range = 0xffffffffu, code = 0;
};

class DotPacker
{
public:
    static constexpr bool packs = true;
    int operator()(uint32_t zero, int bit)
    {
        const uint32_t bound = (range >> 16) * zero;
        if (bit == 0) range = bound;
        else { low += bound; range -= bound; }
        while (range < 1u << 24) { range <<= 8; shift(); }
        return bit;
    }
    std::vector<uint8_t> finish() { for (int i = 0; i < 5; ++i) shift(); return std::move(out); }

private:
    void shift()
    {
        if (static_cast<uint32_t>(low) < 0xff000000u || low >> 32 != 0)
        {
            uint8_t first = held;
            do { out.push_back(static_cast<uint8_t>(first + static_cast<uint8_t>(low >> 32))); first = 0xff; } while (--waiting != 0);
            held = static_cast<uint8_t>(static_cast<uint32_t>(low) >> 24);
        }
        ++waiting;
        low = (low & 0x00ffffffu) << 8;
    }
    std::vector<uint8_t> out;
    uint64_t low = 0, waiting = 1;
    uint32_t range = 0xffffffffu;
    uint8_t held = 0;
};

// Which dots of a list lie beside each other.
struct DotNeighbours
{
    DotNeighbours(const std::vector<uint32_t>& dots, int width)     // dots: y * width + x, ascending
    {
        const uint32_t w = static_cast<uint32_t>(width);
        std::vector<int> at(dots.empty() ? 0 : dots.back() + 1, -1);
        for (size_t i = 0; i < dots.size(); ++i) at[dots[i]] = static_cast<int>(i);
        const auto find = [&](uint32_t dot, uint32_t back, bool inside) { return inside && dot >= back ? at[dot - back] : -1; };
        for (const auto d : dots)
        {
            left.push_back(find(d, 1, d % w > 0));
            up.push_back(find(d, w, true));
            upLeft.push_back(find(d, w + 1, d % w > 0));
            upRight.push_back(find(d, w - 1, d % w + 1 < w));
        }
    }
    std::vector<int> left, up, upLeft, upRight;
};

// The pictures of a loop: which dots change from one to the next, and to which colour number.
struct DotChanges
{
    int pictures = 0;
    bool lamps = false;                                           // they go back and forth between a few states
    std::vector<uint32_t> start, dot;                             // of each picture's first change; ascending in each picture
    std::vector<uint16_t> colour;
    std::vector<uint8_t> order;                                   // lamps: only their different states are pictures, the most alike beside each other, and this is which one is shown when
};

template <class Coder>
class DotCode
{
public:
    static constexpr int width = 488, height = 448, levels = 18;
    static constexpr bool packs = Coder::packs;
    explicit DotCode(Coder& c) : coder(c) {}

    int bit(Chance& c, int b)
    {
        const uint32_t p = (static_cast<uint32_t>(c.quick) + c.slow) >> 1;
        b = coder(std::clamp(p, 64u, 65472u), b);
        static constexpr int calm[13] { 1, 2, 2, 3, 3, 3, 4, 4, 5, 5, 6, 6, 7 };
        const int slow = calm[c.seen >> 2], quick = std::min(4, slow);
        if (c.seen < 48) ++c.seen;
        if (b != 0) { c.quick = static_cast<uint16_t>(c.quick - (c.quick >> quick)); c.slow = static_cast<uint16_t>(c.slow - (c.slow >> slow)); }
        else { c.quick = static_cast<uint16_t>(c.quick + ((65535 - c.quick) >> quick)); c.slow = static_cast<uint16_t>(c.slow + ((65535 - c.slow) >> slow)); }
        return b;
    }

    template <typename T> void plain(T& v)                        // a single number, as it is
    {
        auto* bytes = reinterpret_cast<uint8_t*>(&v);
        for (size_t i = 0; i < sizeof(T); ++i)
        {
            int all = 0;
            for (int k = 7; k >= 0; --k) all = all << 1 | coder(32768, bytes[i] >> k & 1);
            bytes[i] = static_cast<uint8_t>(all);
        }
    }
    template <typename T> void plain(std::vector<T>& v)
    {
        auto n = static_cast<uint32_t>(v.size());
        plain(n);
        v.resize(n);
        for (auto& x : v) plain(x);
    }

    void mask(std::vector<uint32_t>& dots, int w = width)         // a list of dots, y * w + x, ascending
    {
        uint32_t top = dots.empty() ? 0 : dots.front() / static_cast<uint32_t>(w), rows = dots.empty() ? 0 : dots.back() / static_cast<uint32_t>(w) - top + 1;
        plain(top);
        plain(rows);
        const size_t wide = static_cast<size_t>(w) + 4;
        std::vector<uint8_t> is((rows + 2) * wide, 0);
        const auto at = [&](uint32_t d) { return (d / static_cast<uint32_t>(w) - top + 2) * wide + d % static_cast<uint32_t>(w) + 2; };
        for (const auto d : dots) is[at(d)] = 1;
        if (! Coder::packs) dots.clear();
        for (uint32_t d = top * static_cast<uint32_t>(w); d < (top + rows) * static_cast<uint32_t>(w); ++d)
        {
            const size_t i = at(d);
            const int around = is[i - 1] | is[i - 2] << 1 | is[i - wide] << 2 | is[i - wide - 1] << 3 | is[i - wide + 1] << 4 | is[i - 2 * wide] << 5;
            is[i] = static_cast<uint8_t>(bit(inMask[static_cast<size_t>(around)], is[i]));
            if (! Coder::packs && is[i] != 0) dots.push_back(d);
        }
    }

    void picture(std::vector<uint16_t>& dots)                     // a whole still picture in dotted colour numbers
    {
        constexpr int wide = width + 4;
        constexpr int offset[16] { -24, 2, -18, 8, 14, -11, 21, -5, -14, 11, -21, 5, 24, -2, 18, -8 };     // the dots' 4 x 4 pattern, in 64ths of a level
        std::array<std::vector<int>, 3> light, off;               // what each dot says about the light under the pattern; how far the last guesses were off
        for (int c = 0; c < 3; ++c) { light[idx(c)].assign(static_cast<size_t>(wide * (height + 2)), 0); off[idx(c)] = light[idx(c)]; }
        dots.resize(static_cast<size_t>(width * height));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                auto& dot = dots[static_cast<size_t>(y * width + x)];
                std::array<int, 3> now = split(dot);
                const size_t i = static_cast<size_t>((y + 2) * wide + x + 2);
                const int pattern = offset[(y & 3) * 4 + (x & 3)];
                int before = 0;
                for (const int c : { 1, 0, 2 })
                {
                    auto& l = light[idx(c)];
                    auto& o = off[idx(c)];
                    const int a = l[i - 1], b = l[i - wide], d = l[i - wide + 1], e = l[i - wide - 1];
                    const int guess = (3 * a + 3 * b + d + e + 4) / 8 + pattern + 32, whole = std::max(0, guess) >> 6;
                    const int noisy = amount((std::abs(a - b) + std::abs(b - d) + std::abs(a - e)) / 32 + o[i - 1] + o[i - wide]);
                    int left = now[idx(c)] - whole;
                    const size_t near = static_cast<size_t>((std::max(0, guess) & 63) >> 3);
                    rest(left, stillRest[idx(c)][static_cast<size_t>(noisy)], near * 4 + static_cast<size_t>(before));
                    now[idx(c)] = whole + left;
                    before = left == 0 ? 1 : left > 0 ? 2 : 3;
                    l[i] = now[idx(c)] * 64 - pattern;
                    o[i] = std::min(4, std::abs(left));
                }
                dot = join(now);
            }
    }

    // One picture after another of a loop, for the rows from top to below bottom. still: where it starts.
    void loop(const std::vector<uint16_t>& still, DotChanges& all, int top, int bottom)
    {
        constexpr int wide = width + 16, across = width / 8;
        const int rows = bottom - top, down = (rows + 7) / 8;
        const auto at = [&](int x, int y) { return static_cast<size_t>((y - top + 2) * wide + x + 8); };
        const size_t size = static_cast<size_t>((rows + 3) * wide);
        std::vector<uint8_t> moves(size, 0), age(size, 15);
        std::vector<uint16_t> past(size, 0), to;                  // past: one bit for each of the last pictures, 1 = it changed
        std::array<std::vector<uint8_t>, 3> level, former;        // former: before its last change
        std::array<std::vector<int8_t>, 3> way;
        for (size_t c = 0; c < 3; ++c) { level[c].assign(size, 0); way[c].assign(size, 0); }
        for (int y = top; y < bottom; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto l = split(still[static_cast<size_t>(y * width + x)]);
                for (size_t c = 0; c < 3; ++c) level[c][at(x, y)] = static_cast<uint8_t>(l[c]);
            }
        former = level;
        const uint32_t first = static_cast<uint32_t>(top * width), behind = static_cast<uint32_t>(bottom * width);
        if (Coder::packs)
        {
            to.assign(size, 0);
            for (const auto d : all.dot) if (d >= first && d < behind) moves[at(static_cast<int>(d % width), static_cast<int>(d / width))] = 1;
        }
        std::vector<uint8_t> used(static_cast<size_t>((across + 2) * (down + 1)), 0), flag = used, flagBefore = used, flagEarlier = used;     // squares of 8 x 8 dots
        const auto square = [&](int x, int y) { return static_cast<size_t>((y + 1) * (across + 2) + x + 1); };
        for (int y = top; y < bottom; ++y)
            for (int x = 0; x < width; ++x)
            {
                const size_t i = at(x, y);
                const int around = moves[i - 1] | moves[i - 2] << 1 | moves[i - wide] << 2 | moves[i - wide - 1] << 3 | moves[i - wide + 1] << 4;
                moves[i] = static_cast<uint8_t>(bit(everMoves[static_cast<size_t>(around)], moves[i]));
                used[square(x / 8, (y - top) / 8)] |= moves[i];
            }
        std::vector<uint8_t> marked(Coder::packs ? size : 0, 0);
        std::vector<uint8_t> marks(used.size(), 0);
        const Band band { wide, { level[0].data(), level[1].data(), level[2].data() }, { former[0].data(), former[1].data(), former[2].data() }, { way[0].data(), way[1].data(), way[2].data() }, past.data(), to.data(), age.data(), marked.data() };
        for (int f = 0; f < all.pictures; ++f)
        {
            int any = 0;
            if (Coder::packs)
            {
                std::fill(marks.begin(), marks.end(), uint8_t { 0 });
                for (size_t k = all.start[static_cast<size_t>(f)]; k < all.start[static_cast<size_t>(f) + 1]; ++k)
                    if (const auto d = all.dot[k]; d >= first && d < behind)
                    {
                        const int x = static_cast<int>(d % width), y = static_cast<int>(d / width);
                        any = 1;
                        marked[at(x, y)] = 1;
                        to[at(x, y)] = all.colour[k];
                        marks[square(x / 8, (y - top) / 8)] = 1;
                    }
            }
            else all.start.push_back(static_cast<uint32_t>(all.dot.size()));
            any = bit(anyChange, any);
            for (auto& p : past) p = static_cast<uint16_t>(p << 1);
            for (auto& a : age) a = static_cast<uint8_t>(a + (a < 15 ? 1 : 0));
            std::swap(flagEarlier, flagBefore);
            std::swap(flagBefore, flag);
            std::fill(flag.begin(), flag.end(), uint8_t { 0 });
            if (any == 0) continue;
            for (int v = 0; v < down; ++v)
            {
                for (int u = 0; u < across; ++u)
                {
                    const size_t s = square(u, v);
                    if (used[s] == 0) continue;
                    const int around = flag[s - 1] | flag[s - across - 2] << 1 | flag[s - across - 1] << 2 | flagBefore[s] << 3 | flagEarlier[s] << 4 | flagBefore[s + 1] << 5 | flagBefore[s - 1] << 6;
                    flag[s] = static_cast<uint8_t>(bit(squareChanges[static_cast<size_t>(around)], marks[s]));
                }
                for (int y = top + v * 8; y < std::min(bottom, top + v * 8 + 8); ++y)
                    for (int u = 0; u < across; ++u)
                    {
                        if (flag[square(u, v)] == 0) continue;
                        for (int x = u * 8; x < u * 8 + 8; ++x)
                            if (const size_t i = at(x, y); moves[i] != 0) change(i, band, all, static_cast<uint32_t>(y * width + x));
                    }
            }
        }
        if (! Coder::packs) all.start.push_back(static_cast<uint32_t>(all.dot.size()));
    }

    // Values of the dots in a list. from: the values they come from (nullptr: guessed from the dots beside); known: 1 = is there already.
    // kind: what learns together. dotStep, channelStep: how far apart two dots and two channels lie; 1 and 0: channel after channel.
    template <typename T>
    void field(const DotNeighbours& by, T* values, const T* from, const uint8_t* known, int kind, size_t dotStep = 1, size_t channelStep = 0)
    {
        const size_t n = by.left.size();
        if (channelStep == 0) channelStep = n;
        std::vector<int> left(n * 3, 0);
        for (size_t i = 0; i < n; ++i)
        {
            if (known != nullptr && known[i] != 0) continue;
            int before = 0, shared = 0;
            for (size_t c = 0; c < 3; ++c)
            {
                T& v = values[c * channelStep + i * dotStep];
                const int* l = left.data() + c * n;
                const auto off = [l](int k) { return k < 0 ? 0 : l[k]; };
                const int a = off(by.left[i]), b = off(by.up[i]), d = off(by.upRight[i]), e = off(by.upLeft[i]);
                int guess = 0;
                if (from != nullptr) guess = from[c * channelStep + i * dotStep];
                else
                {
                    const auto near = [&](int k) { return static_cast<int>(values[c * channelStep + static_cast<size_t>(k) * dotStep]); };
                    const int x = by.left[i], y = by.up[i];
                    guess = x >= 0 && y >= 0 ? (near(x) + near(y) + 1) / 2 : x >= 0 ? near(x) : y >= 0 ? near(y) : by.upRight[i] >= 0 ? near(by.upRight[i]) : by.upLeft[i] >= 0 ? near(by.upLeft[i]) : 0;
                    guess = std::max(guess + shared, 0);
                }
                const int noisy = amount(2 * std::abs(a) + 2 * std::abs(b) + std::abs(d) + std::abs(e)), sum = a + b + d;
                int r = static_cast<int>(v) - guess;
                rest(r, fieldRest[static_cast<size_t>(kind)][c][static_cast<size_t>(noisy)], static_cast<size_t>((sum == 0 ? 0 : sum > 0 ? 1 : 2) * 4 + before));
                v = static_cast<T>(guess + r);
                left[c * n + i] = r;
                before = r == 0 ? 1 : r > 0 ? 2 : 3;
                shared = r * 3 / 4;
            }
        }
    }
    void flags(const DotNeighbours& by, uint8_t* now, const uint8_t* before)     // one bit a dot, against the picture before
    {
        for (size_t i = 0; i < by.left.size(); ++i)
        {
            const auto turned = [&](int k) { return k < 0 ? 0 : now[k] ^ before[k]; };
            const auto is = [&](int k) { return k < 0 ? 0 : static_cast<int>(before[k]); };
            const size_t around = static_cast<size_t>(turned(by.left[i]) | turned(by.up[i]) << 1 | turned(by.upLeft[i]) << 2 | turned(by.upRight[i]) << 3 | before[i] << 4 | is(by.left[i]) << 5 | is(by.up[i]) << 6);
            now[i] = static_cast<uint8_t>(before[i] ^ bit(turns[around], now[i] ^ before[i]));
        }
    }
    bool ok() { int all = 0; for (int k = 7; k >= 0; --k) all = all << 1 | coder(32768, 0xa5 >> k & 1); return all == 0xa5; }     // at the end of every file: is it still what was packed?

private:
    struct Rest { std::array<Chance, 32> none, sign; std::array<Chance, 24> more; };     // is the guess right; if not, to which side; and how far
    static constexpr size_t idx(int c) noexcept { return static_cast<size_t>(c); }
    static std::array<int, 3> split(uint16_t colour) noexcept { return { colour / 324, colour / levels % levels, colour % levels }; }
    static uint16_t join(const std::array<int, 3>& l) noexcept { return static_cast<uint16_t>(l[0] * 324 + l[1] * levels + l[2]); }
    static int amount(int v) noexcept { return v < 3 ? v : v < 5 ? 3 : v < 8 ? 4 : v < 13 ? 5 : v < 24 ? 6 : 7; }

    void rest(int& r, Rest& chances, size_t near)
    {
        if (bit(chances.none[near], r != 0) == 0) { r = 0; return; }
        const int up = bit(chances.sign[near], r > 0);
        int far = 1;
        while (far < 24 && bit(chances.more[static_cast<size_t>(far - 1)], std::abs(r) > far) != 0) ++far;
        if (far == 24) { auto v = static_cast<uint8_t>(std::abs(r) - 24); plain(v); far += v; }
        r = up != 0 ? far : -far;
    }

    struct Band { int wide; uint8_t* level[3]; uint8_t* former[3]; int8_t* way[3]; uint16_t *past, *to; uint8_t *age, *marked; };     // what loop() keeps of every dot

    void change(size_t i, const Band band, DotChanges& all, uint32_t dot)
    {
        const int wide = band.wide;
        uint16_t* const p = band.past + i;
        const uint16_t *q = p - wide, *u = p + wide;
        const int age = band.age[i];
        const int now = (p[-1] & 1) + (p[-2] & 1) + (p[-3] & 1) + (q[0] & 1) + (q[1] & 1) + (q[-1] & 1);
        const int then = (p[1] >> 1 & 1) + (p[-1] >> 1 & 1) + (u[0] >> 1 & 1) + (q[0] >> 1 & 1) + (u[1] >> 1 & 1) + (u[-1] >> 1 & 1);
        const int a = age < 4 ? age - 1 : age < 6 ? 3 : age < 9 ? 4 : age < 15 ? 5 : 6;
        const size_t around = static_cast<size_t>(((now * 7 + then) * 7 + a) * 4 + (p[-4] & 1) * 2 + (q[-wide] & 1));
        if (bit(changes[around], Coder::packs ? band.marked[i] : 0) == 0) return;
        std::array<int, 3> next {};
        if (Coder::packs) { next = split(band.to[i]); band.marked[i] = 0; }
        *p |= 1;
        band.age[i] = 0;
        int back = 0;
        if (all.lamps)     // often it just goes back to what it was
        {
            back = next[0] == band.former[0][i] && next[1] == band.former[1][i] && next[2] == band.former[2][i];
            back = bit(goesBack[static_cast<size_t>(lastBack)], back);
            lastBack = (lastBack << 1 | back) & 15;
        }
        int before = 0, moved = 0;
        for (const size_t c : { size_t { 1 }, size_t { 0 }, size_t { 2 } })
        {
            const int is = band.level[c][i];
            int by = 0;
            if (back != 0) by = band.former[c][i] - is;
            else
            {
                const int8_t* w = band.way[c];
                const int sides = (p[-1] & 1) * w[i - 1] + (p[-2] & 1) * w[i - 2] + (q[0] & 1) * w[i - static_cast<size_t>(wide)] + (q[1] & 1) * w[i - static_cast<size_t>(wide) + 1];
                const size_t near = static_cast<size_t>(sides < -1 ? 0 : sides < 0 ? 1 : sides == 0 ? 2 : sides == 1 ? 3 : 4), lastWay = static_cast<size_t>(w[i] + 1), order = c == 1 ? 0 : c == 0 ? 1 : 2;
                by = next[c] - is;
                const size_t context = ((order * 3 + static_cast<size_t>(moved)) * 3 + lastWay) * 5 + near;
                if ((c == 2 && moved == 0) || bit(levelChanges[context * levels + static_cast<size_t>(is)], by != 0) != 0)
                {
                    const int up = bit(levelRises[(((order * 3 + static_cast<size_t>(before + 1)) * 3 + lastWay) * 5 + near) * 3 + (is == 0 ? 0u : is == levels - 1 ? 2u : 1u)], by > 0);
                    int far = 1;
                    while (far < levels - 1 && bit(levelFar[order * levels + static_cast<size_t>(far)], std::abs(by) > far) != 0) ++far;
                    by = up != 0 ? far : -far;
                    before = up != 0 ? 1 : -1;
                }
                else by = 0;
            }
            next[c] = is + by;
            if (by == 0) continue;
            moved = std::min(2, moved + 1);
            band.former[c][i] = static_cast<uint8_t>(is);
            band.level[c][i] = static_cast<uint8_t>(next[c]);
            band.way[c][i] = static_cast<int8_t>(by > 0 ? 1 : -1);
        }
        if (! Coder::packs) { all.dot.push_back(dot); all.colour.push_back(join(next)); }
    }

    Coder& coder;
    std::array<Chance, 64> inMask;
    std::array<Chance, 32> everMoves;
    std::array<Chance, 128> squareChanges, turns;
    std::array<Chance, 7 * 7 * 7 * 4> changes;
    std::array<Chance, 135 * levels> levelChanges;
    std::array<Chance, 135 * 3> levelRises;
    std::array<Chance, 3 * levels> levelFar;
    std::array<Chance, 16> goesBack;
    std::array<std::array<Rest, 8>, 3> stillRest;
    std::array<std::array<std::array<Rest, 8>, 3>, 4> fieldRest;
    Chance anyChange;
    int lastBack = 0;
};
}
