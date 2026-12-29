#include "RoomReverb.h"

#include <cmath>

namespace
{
struct Shape
{
    const char* name;
    std::array<float, 7> seconds;       // to -60 dB, for the octaves around 125 Hz to 8 kHz
    std::array<float, 7> decibels;      // each octave's level
    float rise, flat;                   // seconds: how the tail swells, and how long it stays level before it falls
    float trim;                         // its level against CAVE at the same SPACE (measured: Tests/RoomLab.cpp)
};
constexpr std::array<float, 7> octaves { 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f };
const std::array<Shape, 3> shapes { {
    { "UNDER ICE", { 2.0f, 3.0f, 5.0f, 7.5f, 8.0f, 5.5f, 2.5f }, { -24.0f, -15.0f, -6.0f, 0.0f, 2.0f, 0.0f, -6.0f }, 0.22f, 0.30f, 0.232f },
    { "POOL", { 0.45f, 0.6f, 0.9f, 1.1f, 1.15f, 1.0f, 0.8f }, { -20.0f, -10.0f, -4.0f, 0.0f, 5.0f, 8.0f, 8.0f }, 0.004f, 0.0f, 0.495f },
    { "STADIUM", { 1.6f, 2.8f, 3.2f, 2.8f, 1.5f, 0.7f, 0.4f }, { -22.0f, -3.0f, 3.0f, 1.0f, -10.0f, -22.0f, -32.0f }, 0.13f, 0.60f, 0.099f } } };
constexpr float longestTail = 14.0f, longestFlat = 0.6f;    // seconds

const Shape& shapeOf(int room) noexcept { return shapes[static_cast<size_t>(juce::jlimit(1, 3, room) - 1)]; }
}

const char* RoomReverb::name(int room) noexcept { return room <= 0 ? "CAVE" : shapeOf(room).name; }

float RoomReverb::seconds(int room, float length, float space) noexcept
{
    const auto& t = shapeOf(room).seconds;
    return juce::jmin(longestTail, (room <= 0 ? static_cast<float>(phoqer::FdnSpace::seconds(space)) : *std::max_element(t.begin(), t.end())) * lengthScale(length));
}

RoomReverb::RoomReverb() { builder->addTimeSliceClient(this); }
RoomReverb::~RoomReverb() { leaving = true; builder->removeTimeSliceClient(this); }

void RoomReverb::want(int room, float length) noexcept
{
    wantedRoom.store(room, std::memory_order_relaxed);
    wantedLength.store(std::round(length * 100.0f) / 100.0f, std::memory_order_relaxed);
}

juce::AudioBuffer<float> RoomReverb::makeTail(int room, float length, double sampleRate, const std::atomic<bool>* stop)
{
    const auto& shape = shapeOf(room);
    const auto scale = seconds(room, length) / seconds(room, 0.5f);     // the longest octave rings as long as LENGTH says
    const int settle = static_cast<int>(0.1 * sampleRate), n = static_cast<int>((seconds(room, length) * 1.05f + shape.flat) * sampleRate);
    juce::AudioBuffer<float> tail(2, n);
    tail.clear();
    for (size_t band = 0; band < octaves.size(); ++band)
    {
        const double low = octaves[band] / std::sqrt(2.0), high = juce::jmin(octaves[band] * std::sqrt(2.0), 0.49 * sampleRate);
        const float gain = juce::Decibels::decibelsToGain(shape.decibels[band], -100.0f);
        const double fall = std::pow(10.0, -3.0 / (shape.seconds[band] * scale * sampleRate));
        const int level = static_cast<int>(shape.flat * sampleRate);
        for (int side = 0; side < 2; ++side)
        {
            std::vector<juce::dsp::IIR::Filter<double>> filters;
            for (auto& c : juce::dsp::FilterDesign<double>::designIIRHighpassHighOrderButterworthMethod(low, sampleRate, 3)) filters.emplace_back(c);
            for (auto& c : juce::dsp::FilterDesign<double>::designIIRLowpassHighOrderButterworthMethod(high, sampleRate, 3)) filters.emplace_back(c);
            auto* out = tail.getWritePointer(side);
            // always the same noise: the same song renders the same, and another LENGTH only changes how it falls
            juce::Random random(static_cast<juce::int64>(room * 100 + static_cast<int>(band) * 10 + side) * 1000003);
            double envelope = gain;
            for (int i = -settle; i < n; ++i)
            {
                if (i % 4096 == 0 && stop != nullptr && stop->load(std::memory_order_relaxed)) return tail;
                double v = 2.0 * random.nextDouble() - 1.0;
                for (auto& f : filters) v = f.processSample(v);
                if (i < 0) continue;
                out[i] += static_cast<float>(v * envelope);
                if (i > level) envelope *= fall;
            }
        }
    }
    // the swell at the start, a soft end where it is cut, and every room equally loud (the lows count less, as in the ear)
    const double pole = std::exp(-juce::MathConstants<double>::twoPi * 200.0 / sampleRate);
    double energy = 0.0;
    for (int side = 0; side < 2; ++side)
    {
        auto* out = tail.getWritePointer(side);
        const int fadeOut = n / 20;
        double lows = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const float up = std::sin(juce::MathConstants<float>::halfPi * juce::jmin(1.0f, static_cast<float>(i) / static_cast<float>(shape.rise * sampleRate)));
            out[i] *= up * up * juce::jmin(1.0f, static_cast<float>(n - 1 - i) / static_cast<float>(fadeOut));
            lows = pole * lows + (1.0 - pole) * out[i];
            energy += juce::square(out[i] - lows);
        }
    }
    tail.applyGain(shape.trim / static_cast<float>(std::sqrt(juce::jmax(1.0e-12, 0.5 * energy))));
    return tail;
}

void RoomReverb::follow()
{
    const int room = wantedRoom.load(std::memory_order_relaxed);
    const float length = wantedLength.load(std::memory_order_relaxed);
    // CAVE keeps the last room loaded, so its tail can ring out
    if (rate <= 0.0 || room <= 0 || (room == loadedRoom && length == loadedLength)) return;
    const auto tail = makeTail(room, length, rate, &leaving);
    if (leaving) return;
    convolver.load(tail, room);
    loadedRoom = room;
    loadedLength = length;
}

int RoomReverb::useTimeSlice()
{
    const juce::ScopedLock sl(loading);
    const auto began = juce::Time::getMillisecondCounter();
    convolver.tidy();
    follow();
    return juce::jmax(30, 2 * static_cast<int>(juce::Time::getMillisecondCounter() - began));     // while LENGTH is automated: a third of a thread at most
}

void RoomReverb::prepare(double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock sl(loading);
    if (sampleRate != rate)     // hosts call this often; the same tail is not made twice
    {
        rate = sampleRate;
        convolver.prepare(sampleRate, static_cast<int>((longestTail * 1.05f + longestFlat) * sampleRate) + 1);
        loadedRoom = 0;
    }
    chunk = juce::jmax(16, maxBlockSize);
    work.setSize(5, chunk);
    follow();
    convolver.settle();
    for (auto* s : { &mix, &send, &low, &high, &width, &duck, &ice, &muffled }) s->reset(sampleRate, 0.05);
    splitCoefficient = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 900.0 / sampleRate));
    attack = static_cast<float>(1.0 - std::exp(-1.0 / (0.005 * sampleRate)));
    release = static_cast<float>(1.0 - std::exp(-1.0 / (0.30 * sampleRate)));
    reset();
}

void RoomReverb::reset() noexcept
{
    convolver.reset();
    split = {};
    muffle = {};
    follower = 0.0f;
    mix.setCurrentAndTargetValue(0.0f);
    send.setCurrentAndTargetValue(wantedRoom.load(std::memory_order_relaxed) > 0 ? 1.0f : 0.0f);
    low.setCurrentAndTargetValue(1.0f);
    high.setCurrentAndTargetValue(1.0f);
    width.setCurrentAndTargetValue(1.0f);
    duck.setCurrentAndTargetValue(0.0f);
    ice.setCurrentAndTargetValue(0.0f);
}

// Back to plain CAVE only when the last room is silent and every value has glided to where CAVE has it: no step in the sound.
bool RoomReverb::ringing() const noexcept
{
    return convolver.ringing() || send.getCurrentValue() != 0.0f || low.getCurrentValue() != 1.0f || high.getCurrentValue() != 1.0f
        || width.getCurrentValue() != 1.0f || duck.getCurrentValue() != 0.0f || ice.getCurrentValue() != 0.0f;
}

void RoomReverb::process(phoqer::AudioBuffer& buffer, const phoqer::MacroState& m, phoqer::FdnSpace& cave) noexcept
{
    want(m.room, m.roomLength);
    const bool inRoom = m.room > 0;
    if (send.getCurrentValue() == 0.0f) mix.setCurrentAndTargetValue(cave.getMix());     // from CAVE without a step in the seal's own level
    mix.setTargetValue(m.space * 0.55f);                                   // as CAVE's own
    send.setTargetValue(inRoom ? 1.0f : 0.0f);
    low.setTargetValue(juce::Decibels::decibelsToGain(juce::jmin(0.0f, -12.0f * m.roomTone)));
    high.setTargetValue(juce::Decibels::decibelsToGain(m.roomTone < 0.0f ? 18.0f * m.roomTone : 6.0f * m.roomTone));
    width.setTargetValue(m.roomWidth);
    duck.setTargetValue(m.roomDuck);
    ice.setTargetValue(m.room == 1 ? juce::jmin(1.0f, m.space * 8.0f) : 0.0f);
    const float under = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi
                                                          * 9000.0 * std::pow(2200.0 / 9000.0, std::sqrt(static_cast<double>(m.space))) / rate));
    if (ice.getCurrentValue() == 0.0f) muffled.setCurrentAndTargetValue(under);     // not heard yet
    else muffled.setTargetValue(under);
    auto* left = buffer.getWritePointer(0);
    auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : left;
    for (int start = 0; start < buffer.getNumSamples(); start += chunk)
    {
        const int n = juce::jmin(chunk, buffer.getNumSamples() - start);
        float* c[] { work.getWritePointer(0), work.getWritePointer(1) };
        float* r[] { work.getWritePointer(3), work.getWritePointer(4) };
        float* sent = work.getWritePointer(2);
        const bool caveOn = ! inRoom || send.getCurrentValue() < 1.0f || cave.getTailPeak() > 1.0e-5f;
        for (int i = 0; i < n; ++i)
        {
            const float s = send.getNextValue(), l = left[start + i], q = right[start + i];
            c[0][i] = l * (1.0f - s);
            c[1][i] = q * (1.0f - s);
            sent[i] = 0.5f * (l + q) * s;
        }
        if (caveOn)
        {
            phoqer::AudioBuffer wet(c, 2, n);
            cave.process(wet, m.space, lengthScale(m.roomLength), true);
        }
        else for (auto* x : c) std::fill_n(x, n, 0.0f);
        convolver.process(sent, r[0], r[1], n, m.room);     // a room that was left rings out here

        for (int i = 0; i < n; ++i)
        {
            const float amount = mix.getNextValue(), g0 = low.getNextValue(), g1 = high.getNextValue(), w = width.getNextValue(), d = duck.getNextValue();
            float dry[] { left[start + i], right[start + i] }, wet[] { c[0][i] + amount * r[0][i], c[1][i] + amount * r[1][i] };
            const float level = juce::jmax(std::abs(dry[0]), std::abs(dry[1]));
            follower += (level > follower ? attack : release) * (level - follower);
            const float back = 1.0f - 0.92f * d * juce::jmin(1.0f, 8.0f * follower);
            const float water = ice.getNextValue(), brightness = muffled.getNextValue();
            for (size_t k = 0; k < 2; ++k)
            {
                split[k] += splitCoefficient * (wet[k] - split[k]);
                wet[k] = split[k] * g0 + (wet[k] - split[k]) * g1;
                muffle[k][0] += brightness * (dry[k] - muffle[k][0]);
                muffle[k][1] += brightness * (muffle[k][0] - muffle[k][1]);
                dry[k] += water * (muffle[k][1] - dry[k]);
            }
            const float mid = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * w, dryGain = 1.0f - 0.30f * amount;
            left[start + i] = dry[0] * dryGain + (mid + side) * back;
            if (right != left) right[start + i] = dry[1] * dryGain + (mid - side) * back;
        }
    }
}
