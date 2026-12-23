#pragma once

#include "FofGrain.h"
#include "../Core/CharacterPreset.h"

#include <array>
#include <cmath>

namespace phoqer
{
// One formant band, built as a collapsed-tail FOF bank.
//
// Grains are triggered once per fundamental period and overlap heavily: GROAN's
// 34 Hz bandwidth decays over about 66 ms, so at 640 Hz roughly 43 grains are
// sounding at once. Holding 43 independent oscillators per band would be
// unaffordable, and recycling a fixed pool would overwrite still-loud grains and
// click.
//
// Neither is necessary. Once a grain leaves its attack skirt it is a pure
// exponential sharing this band's pole, and the recursion is linear, so every
// tail-phase grain sums into a single accumulator. Only grains still inside the
// skirt need their own state, and that is a handful even at the top of the
// keyboard. The tail is a recursion rather than a buffer, so it is never
// truncated at all.
class FofFormant
{
public:
    void prepare(double newSampleRate) noexcept
    {
        sampleRate = newSampleRate;
        reset();
    }

    void reset() noexcept
    {
        tail.reset();
        for (auto& carrier : carriers) carrier.reset();
    }

    // Makes room for a new cycle's grain, whether or not this band then plays one.
    void open(const CycleSkirts::Cycle& cycle) noexcept
    {
        auto& carrier = carriers[static_cast<size_t>(cycle.slot)];
        if (cycle.folded != 0.0f) tail.addScaled(cycle.folded, carrier);
        carrier.reset();
    }

    // Starts the grain of a cycle that has been opened.
    void trigger(const FormantSpec& spec, double periodSamples, const CycleSkirts::Cycle& cycle,
                 float amplitude, double offsetSamples = 0.0) noexcept
    {
        const auto nyquist = sampleRate * 0.5;
        // Clamp bandwidth, never Q. A narrow bandwidth is simply a long decay.
        const auto centre = clamp(20.0, nyquist * 0.94, static_cast<double>(spec.frequency));
        const auto bandwidth = clamp(4.0, nyquist * 0.70, static_cast<double>(spec.bandwidth));

        const auto radius = std::exp(-pi<double> * bandwidth / sampleRate);
        const auto omega = twoPi<double> * centre / sampleRate;

        // Overlapping grains sum to a / (1 - r^period) in steady state, so
        // scaling by (1 - r^period) holds loudness constant as pitch and
        // bandwidth change.
        const auto normalisation = 1.0 - std::pow(radius, periodSamples);
        const auto gain = amplitude * spec.gain * static_cast<float>(normalisation);
        tail.setPole(radius, omega);

        // The carrier: decaying, its amplitude and phase baked in, begun offsetSamples along like its skirt.
        auto& carrier = carriers[static_cast<size_t>(cycle.slot)];
        carrier.poleReal = tail.poleReal;
        carrier.poleImaginary = tail.poleImaginary;
        const auto decayed = static_cast<double>(gain) * std::pow(radius, offsetSamples);
        carrier.real = static_cast<float>(decayed * std::cos(omega * offsetSamples));
        carrier.imaginary = static_cast<float>(decayed * std::sin(omega * offsetSamples));
    }

    float process(const CycleSkirts& skirts) noexcept
    {
        // Advance the tail first, so a grain retiring this sample is not
        // advanced twice on its retirement sample.
        tail.advance();
        auto sum = tail.imaginary;
        for (const auto& skirt : skirts)
        {
            auto& carrier = carriers[static_cast<size_t>(skirt.slot)];
            carrier.advance();
            sum += skirt.level * carrier.imaginary;
            if (skirt.complete)
            {
                tail.addScaled(1.0f, carrier);
                carrier.reset();
            }
        }
        return sum;     // a non-finite value is caught once per voice, after all the bands (SealVoice)
    }

    bool isQuiescent() const noexcept
    {
        if (! tail.isQuiescent())
            return false;
        for (const auto& carrier : carriers)
            if (! carrier.isQuiescent())
                return false;
        return true;
    }

private:
    ComplexResonator tail;
    std::array<ComplexResonator, CycleSkirts::slots> carriers {};     // the grains still inside their skirts
    double sampleRate = 44100.0;
};
}
