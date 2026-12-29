#pragma once

#include <JuceHeader.h>

#include "Core/DspPrimitives.h"
#include "DSP/RoomStage.h"
#include "RoomConvolver.h"

#include <atomic>

// SPACE's rooms besides CAVE. Each one is a still, dense tail made here from fading noise: no repeats and no wobble.
// What makes a room is how long each octave rings, how loud it is and how the tail starts (RoomReverb.cpp). LENGTH
// makes a new tail in the background; TONE, WIDTH and DUCK work on whatever room is on, CAVE included.
class RoomReverb final : public phoqer::RoomStage, private juce::TimeSliceClient
{
public:
    static constexpr int count = 4;
    static const char* name(int room) noexcept;                       // CAVE, UNDER ICE, POOL, STADIUM
    static float seconds(int room, float length, float space = 1.0f) noexcept;     // how long it rings; CAVE rings longer with more SPACE
    static float lengthScale(float length) noexcept { return std::exp2((length - 0.5f) * 2.0f); }

    RoomReverb();
    ~RoomReverb() override;

    void want(int room, float length) noexcept;                       // its tail is made in the background; before prepare(), right there
    void keepUp(int room, float length) { want(room, length); useTimeSlice(); }     // an export waits for the tail
    void prepare(double sampleRate, int maxBlockSize) override;
    void reset() noexcept override;
    bool ringing() const noexcept override;
    void process(phoqer::AudioBuffer&, const phoqer::MacroState&, phoqer::FdnSpace& cave) noexcept override;
    double tailSeconds() const noexcept { return juce::jmax(5.0f, seconds(wantedRoom.load(), wantedLength.load()) + 1.0f); }

    static juce::AudioBuffer<float> makeTail(int room, float length, double sampleRate, const std::atomic<bool>* stop = nullptr);     // stop: nobody needs it anymore

private:
    int useTimeSlice() override;
    void follow();                                    // makes the tail that is wanted, if it isn't there yet

    struct Builder final : juce::TimeSliceThread     // one thread for every PHOQER in the process
    {
        // Not at low priority and never ended by force: with the processor busy it got no turn for seconds, and a thread that
        // is killed while Windows starts or ends it leaves the loader locked, so the DAW could never close.
        Builder() : TimeSliceThread("PHOQER rooms") { startThread(); }
        ~Builder() override { stopThread(-1); }
    };
    juce::SharedResourcePointer<Builder> builder;
    juce::CriticalSection loading;                    // never taken by the audio thread
    RoomConvolver convolver;
    std::atomic<int> wantedRoom { 0 };
    std::atomic<float> wantedLength { 0.5f };
    std::atomic<bool> leaving { false };              // a tail being made is dropped, so closing never waits for it
    int loadedRoom = 0;
    float loadedLength = 0.0f;
    double rate = 0.0;
    int chunk = 512;

    // Audio thread.
    juce::AudioBuffer<float> work;                    // CAVE's left and right, what is sent to the room, the room's left and right
    phoqer::LinearSmoother mix, send, low, high, width, duck, ice, muffled;
    std::array<float, 2> split {};                    // TONE: the lows of each side
    std::array<std::array<float, 2>, 2> muffle {};    // UNDER ICE: the seal itself sounds through water
    float splitCoefficient = 0.0f, follower = 0.0f, attack = 0.0f, release = 0.0f;
};
