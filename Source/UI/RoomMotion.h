#pragma once

#include "RoomFiles.h"

#include <JuceHeader.h>

#include <array>
#include <vector>

namespace phoqer::ui
{

// What the seal is asked to sing.
struct Sung { float loud = 0.0f; int calls = 0; float velocity = 0.8f; };     // calls counts every new call; loud 0 = quiet

struct SealMix     // which drawn positions make the picture right now, and how much of each
{
    std::array<int, 14> position {};
    std::array<float, 14> part {};
    int count = 0;
    bool operator==(const SealMix& o) const noexcept { return count == o.count && position == o.position && part == o.part; }
};

// How the seal sings, read off films of a real one. Every call shuts and opens its mouth, however fast they come, and the nose
// goes up a little with it; a held one keeps it as open as the sound is loud. In the quiet it rests.
class LivelyHead
{
public:
    static constexpr int tips = 5, opens = 4, positions = 1 + tips * opens;     // 0: at rest; then the mouth
    void tick(double seconds, const Sung&, bool allowed, juce::Random&);
    const SealMix& mix() const noexcept { return shown; }
    bool atRest() const noexcept { return shown.count == 1 && shown.position[0] == 0; }
    void showForTest(const SealMix& m) noexcept { shown = m; }
    double mouth() const noexcept { return jaw.at; }              // 0 shut .. 0.9 wide open

private:
    struct Glide                                                  // one soft curve after another; a new one takes over with the speed there is, so there is never a corner
    {
        void go(double to, double length) noexcept;               // forgets what was still to come
        void then(double to, double length) noexcept;
        void step(double dt) noexcept;
        bool moving() const noexcept { return length > 0.0; }
        double at = 0.0, speed = 0.0, bend = 0.0, time = 0.0, length = 0.0;
        std::array<double, 6> curve {};
        std::array<std::pair<double, double>, 4> next {};
        int first = 0, last = 0;
    private:
        void start(double to, double newLength) noexcept;
    };
    void add(int position, double part) noexcept;

    Glide jaw;
    SealMix shown { { 0 }, { 1.0f }, 1 };
    double tip = 0.0, tipSpeed = 0.0;                             // the nose goes up a little with the jaw
    double clock = 0.0, lastCall = -10.0, lastGap = 1.0, hold = 0.30;
    int calls = -1;
    bool sings = false;
};

// One of SPACE's rooms as a picture that moves: water, lamps, the TV, the scoreboard and the singing seal. Everything is
// drawn beforehand (the files hold only the dots that change); the text on the scoreboard, the TV's wave and the moving
// seal are put together here.
class RoomMotion
{
public:
    static constexpr int width = 488, height = 448;
    enum class Amount { full, minimal, off };                     // minimal: the seal sings, the lamps, the TV's channels and the scoreboard change ten times a second, the water stands still
    struct Now
    {
        double seconds = 0.0;                                     // the clock everything runs by, so a slow window skips pictures and never slows down
        float loud = 0.0f;                                        // 0 = quiet
        float ring = 0.0f;                                        // how long the room rings, for the scoreboard
        int minutes = 0;                                          // the time of day
        int calls = 0;                                            // as in Sung
        float velocity = 0.8f;
    };

    void load(int room, int seal, bool wait = true);     // the still picture; does nothing if it is there already. wait = false: what moves comes a moment later
    void clear();                                                 // the room is closed: gives the memory back, all but the picture
    juce::Rectangle<int> advance(const Now&, Amount);             // -> what changed, in dots
    const juce::Image& picture() const noexcept { return image; }
    juce::String boardText(const Now&);                           // STADIUM: the time, or the ring running out after the last note
    const LivelyHead& seal() const noexcept { return lively; }
    juce::Point<int> corner() const noexcept { return origin; }   // of the drawn window around the seal
    juce::Image poseForTest(const SealMix&);                      // the drawn window with exactly these positions
    static bool filesAreWhole();                                  // for the checks: every packed file unpacks to what was packed
    int channel() const noexcept { return clock.program; }              // POOL: what the TV shows

private:
    struct Loop { std::vector<juce::uint32> start; std::vector<juce::uint16> change; bool lamps = false, own = false; int at = 0; };     // own: POOL's water where it mirrors this seal

    static Loop asLoop(const DotChanges&, const std::vector<juce::uint16>& still, bool own);
    void collectLoops(bool wait);
    void set(int dot, int colour);                                // a dot of the room, shown unless the head or a piece covers it
    void show(int dot, int colour);
    void unlock();
    void run(Loop&, int frame);
    void stir();                                                  // the seal's picture for right now
    void television(const Now&, Amount);
    void scoreboard(const Now&, Amount);
    double flicker(double seconds, double depth, bool allowed, bool& jump);

    int loadedRoom = -1, loadedSeal = -1;
    juce::int64 lastPicture = -1;
    juce::Image image;
    std::unique_ptr<juce::Image::BitmapData> data;                // only while a dot is changed
    juce::uint32* pixels = nullptr;
    int stride = 0;
    juce::Rectangle<int> touched;
    struct Clock { double started = -1.0, programFrom = 0.0, programUntil = 0.0, noiseUntil = -1.0, ringEnds = -1.0; int program = 0; } clock;
    RoomFile base;                                                // the room as it is in the file, without the loops: also what the TV and the scoreboard need
    std::vector<juce::uint16> room, seen;                         // colour numbers: without the head, and what the picture has now
    std::vector<juce::uint8> keep;                                // 1: the seal's own dot, no light of the room changes it; 2: covered
    std::vector<Loop> loops;
    roomFiles::Job<std::vector<Loop>> coming;                        // the loops of the room just opened, until they are there
    double lastMoved = -1.0;
    juce::Point<int> origin;                                      // of the drawn window around the seal
    struct Alive { std::vector<juce::uint32> places; std::vector<juce::uint8> always, cover, light, held; } alive;     // per position and dot: does the seal cover it, and its light
    LivelyHead lively;
    SealMix stirred;

    // POOL's TV
    int shownGlow = -1, shownFrame = -1;

    // STADIUM's scoreboard
    juce::String shownBoard;

    // a loose contact: both glitch now and then
    double nextFlicker = -1.0;
    int pattern = 0;
    juce::Random random;
};
}
