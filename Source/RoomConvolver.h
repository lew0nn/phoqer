#pragma once

#include <JuceHeader.h>

#include "SpreadTransform.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>

// Plays the rooms' tails: a convolution with its work spread evenly over time. juce::dsp::Convolution does a long tail in one
// go every few thousand samples; that took 2 ms where a buffer of 64 samples lasts 1.3 ms, which is a click. Here even the
// transforms are done in small steps (SpreadTransform), so no block has much more to do than another.
// Three stages share the tail, in parts of 64, 512 and 4096 samples. Each one collects a part of the input, works on it bit by
// bit while the next part comes in, and plays the result after that; so the whole tail starts 128 samples late.
class RoomConvolver
{
public:
    static constexpr int delay = 128;

    ~RoomConvolver() { tidy(); delete incoming.load(); }

    // One caller at a time, never the audio thread.
    void prepare(double sampleRate, int longestTail);                 // while nothing plays; forgets the tail
    void load(const juce::AudioBuffer<float>& tail, int room);        // faded in as soon as the audio thread gets to it
    void settle();                                                    // while nothing plays: the tail loaded last is heard from the first sample
    void tidy() { delete retired.exchange(nullptr, std::memory_order_acquire); }     // frees the tail that was replaced

    // Audio thread.
    void reset() noexcept;
    // room: the one that is wanted. Left and right are overwritten; in is faded in place while a room comes in.
    void process(float* in, float* left, float* right, int numSamples, int room) noexcept;
    bool ringing() const noexcept { return ringLeft > 0; }

private:
    static constexpr size_t stageCount = 3;

    struct Tail
    {
        int room = 0, samples = 0;
        std::array<int, stageCount> parts {};
        std::array<std::vector<float>, stageCount> spectra;     // of each part: left, right; each all reals, then all imaginaries
    };

    struct Stage
    {
        void prepare(size_t index, int order, int mostParts);
        void reset() noexcept;
        void process(const float* in, float* left, float* right, int n, const Tail* wanted) noexcept;     // adds to left and right
        void begin(const Tail* wanted) noexcept;
        int step() noexcept;                                    // one piece of the work; returns its weight
        int workBack() const noexcept { return transform.workToTransform() + 2 * SpreadTransform::workPerBin * size; }     // one side back to sound

        size_t index = 0;
        int size = 0, bins = 0, most = 0;                       // of a part; of a part's spectrum; parts of the longest tail
        SpreadTransform transform;
        std::vector<float> input, sum;
        std::vector<float> past;                                // the spectra of the last `most` parts of the input
        std::vector<char> loud;                                 // whether there was any sound in them
        std::array<std::vector<float>, 2> playing, making;      // left and right
        const Tail* now = nullptr;
        const Tail* to = nullptr;                               // while one tail fades into another
        int at = 0, newest = 0, valid = 0;
        // The work on the current part: its spectrum, then for each tail the parts it is multiplied with and both sides back to sound.
        enum class Doing { spectrum, saving, parts, loading, sound, playing };
        Doing doing = Doing::spectrum;
        int done = 0, total = 0, round = 0, part = 0, side = 0, bin = 0;
        std::array<int, 2> parts {};
        bool any = false;
    };

    bool leaving() const noexcept { return next != nullptr && current != nullptr && ringLeft > 0 && next->room != current->room; }
    float swell(int at) const noexcept { return 0.5f - 0.5f * std::cos(juce::MathConstants<float>::pi * static_cast<float>(at) / static_cast<float>(fade)); }     // 0 to 1
    void run(float* in, float* left, float* right, int n, int room) noexcept;

    int startOf(size_t stage) const noexcept { return (2 << orders[stage]) - delay; }     // where in the tail a stage begins

    std::array<int, stageCount> orders { 6, 9, 12 };
    std::array<Stage, stageCount> stages;                       // memory only once a room is loaded: most songs stay in CAVE
    int longest = 0;
    std::atomic<Tail*> incoming { nullptr }, retired { nullptr };
    std::unique_ptr<Tail> current, next;                        // the audio thread's
    juce::int64 ringLeft = 0;                                   // samples until the last sound sent has died away
    int fade = 2400, faded = 0, coming = 0;                     // samples of a fade; how much of it the old room did, how much the new one still has to do
};
