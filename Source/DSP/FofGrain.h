#pragma once

#include "../Core/DspPrimitives.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace phoqer
{
// A complex rotation with a decaying radius. Advancing it is four multiplies and
// two adds, and Im(z) traces exp(-alpha*t) * sin(omega*t), which is exactly the
// impulse response of a formant resonance.
//
// Q never appears as a coefficient. The only pole parameter is the radius
// r = exp(-pi*BW/fs), which is below 1 for any positive bandwidth, so the
// resonator is unconditionally stable at any Q. That is what lets GROAN use
// Q 33 and BURP use Q 53, where the old feedback filter bank had to clamp Q to 8.
struct ComplexResonator
{
    float real = 0.0f, imaginary = 0.0f;
    float poleReal = 0.0f, poleImaginary = 0.0f;

    void setPole(double radius, double omega) noexcept
    {
        poleReal = static_cast<float>(radius * std::cos(omega));
        poleImaginary = static_cast<float>(radius * std::sin(omega));
    }

    void advance() noexcept
    {
        const auto nextReal = real * poleReal - imaginary * poleImaginary;
        const auto nextImaginary = real * poleImaginary + imaginary * poleReal;
        real = nextReal;
        imaginary = nextImaginary;
        // Explicit flush to zero. The offline harness has no ScopedNoDenormals,
        // and a long sustained release would otherwise crawl through denormals.
        if (std::abs(real) + std::abs(imaginary) < 1.0e-20f)
            real = imaginary = 0.0f;
    }

    void addScaled(float gain, const ComplexResonator& source) noexcept
    {
        real += gain * source.real;
        imaginary += gain * source.imaginary;
    }

    void reset() noexcept { real = imaginary = 0.0f; }
    bool isQuiescent() const noexcept { return real == 0.0f && imaginary == 0.0f; }
};

// The attack skirts of the last few cycles: a raised cosine from 0 to 1 over each grain's rise. Every band starts a
// cycle's grain on the same tick with the same skirt, so the skirts are kept here once and the bands share them.
// Once a skirt completes, its grains are pure exponentials sharing their band's pole, so each band folds its grain
// into its single tail accumulator and the slot is free again.
class CycleSkirts
{
public:
    static constexpr int slots = 8;

    // A cycle's slot. When all are busy it is the oldest cycle's: folded is how far that one's skirt had come (else 0).
    struct Cycle { int slot = 0; float folded = 0.0f; };

    void reset() noexcept
    {
        for (auto& skirt : skirts) skirt = {};
        count = 0;
    }

    // offset: how far, in samples (0 to 1), the grains already are past their start: the rotations begin that far
    // along, so a cycle that began between two samples is heard where it began.
    Cycle begin(double seconds, double sampleRate, double offset) noexcept
    {
        Cycle cycle { -1, 0.0f };
        for (int index = 0; index < slots && cycle.slot < 0; ++index)
            if (! skirts[static_cast<size_t>(index)].busy) cycle.slot = index;
        if (cycle.slot < 0)
        {
            // Every slot busy: the oldest cycle's grains are folded into the tails in their current, skirted state.
            // The output is continuous across that sample; the grains simply stop widening and carry on decaying.
            cycle.slot = 0;
            for (int index = 1; index < slots; ++index)
                if (skirts[static_cast<size_t>(index)].age > skirts[static_cast<size_t>(cycle.slot)].age) cycle.slot = index;
            cycle.folded = skirts[static_cast<size_t>(cycle.slot)].value();
        }
        auto& skirt = skirts[static_cast<size_t>(cycle.slot)];
        skirt.riseSamples = std::max(1, static_cast<int>(seconds * sampleRate));
        const auto radians = pi<double> / skirt.riseSamples;
        skirt.rotator.setPole(1.0, radians);     // undamped, radius exactly 1
        skirt.rotator.real = static_cast<float>(std::cos(radians * offset));
        skirt.rotator.imaginary = static_cast<float>(std::sin(radians * offset));
        skirt.age = 0;
        skirt.busy = true;
        return cycle;
    }

    // Once a sample, before the bands. The skirts under way are then listed in slot order: slot, level, and whether
    // it completed on this sample (it does so for every band, and its slot is free from the next one).
    void advance() noexcept
    {
        count = 0;
        for (int index = 0; index < slots; ++index)
        {
            auto& skirt = skirts[static_cast<size_t>(index)];
            if (! skirt.busy) continue;
            skirt.rotator.advance();
            const bool complete = ++skirt.age >= skirt.riseSamples;
            if (complete) skirt.busy = false;
            underWay[static_cast<size_t>(count++)] = { index, complete ? 1.0f : skirt.value(), complete };
        }
    }

    struct UnderWay { int slot = 0; float level = 0.0f; bool complete = false; };
    const UnderWay* begin() const noexcept { return underWay.data(); }
    const UnderWay* end() const noexcept { return underWay.data() + count; }

private:
    struct Skirt
    {
        ComplexResonator rotator;
        int age = 0;
        int riseSamples = 1;
        bool busy = false;
        float value() const noexcept { return 0.5f * (1.0f - rotator.real); }     // 0.5 * (1 - cos(pi * age / rise))
    };
    std::array<Skirt, slots> skirts {};
    std::array<UnderWay, slots> underWay {};
    int count = 0;
};
}
