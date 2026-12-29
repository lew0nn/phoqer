#include "RoomConvolver.h"

#include <algorithm>

namespace
{
constexpr float silence = 1.0e-6f;

void multiplyAdd(const float* __restrict x, const float* __restrict h, float* __restrict sum, int bins) noexcept
{
    const float* __restrict xi = x + bins;
    const float* __restrict hi = h + bins;
    float* __restrict sumI = sum + bins;
    for (int i = 0; i < bins; ++i)
    {
        sum[i] += x[i] * h[i] - xi[i] * hi[i];
        sumI[i] += x[i] * hi[i] + xi[i] * h[i];
    }
}
}

void RoomConvolver::prepare(double sampleRate, int longestTail)
{
    current.reset();
    next.reset();
    delete incoming.exchange(nullptr);
    tidy();
    for (auto& s : stages) s = {};
    orders[2] = sampleRate > 100000.0 ? 14 : sampleRate > 50000.0 ? 13 : 12;
    longest = longestTail;
    ringLeft = 0;
    fade = juce::roundToInt(0.05 * sampleRate);
}

void RoomConvolver::load(const juce::AudioBuffer<float>& tail, int room)
{
    auto t = std::make_unique<Tail>();
    t->room = room;
    t->samples = juce::jmin(longest, tail.getNumSamples());
    for (size_t i = 0; i < stageCount; ++i)
    {
        const int size = 1 << orders[i], bins = size + 1, from = startOf(i), until = i + 1 < stageCount ? startOf(i + 1) : longest;
        const auto partsUntil = [&](int end) { return juce::jmax(0, (end - from + size - 1) / size); };
        if (stages[i].size == 0) stages[i].prepare(i, orders[i], juce::jmax(1, partsUntil(until)));
        t->parts[i] = partsUntil(juce::jmin(until, t->samples));
        t->spectra[i].resize(static_cast<size_t>(t->parts[i]) * static_cast<size_t>(4 * bins));
        SpreadTransform transform;
        transform.prepare(orders[i]);
        std::vector<float> frame(static_cast<size_t>(2 * size));
        for (int p = 0; p < t->parts[i]; ++p)
            for (int side = 0; side < 2; ++side)
            {
                const int start = from + p * size;
                std::fill(frame.begin(), frame.end(), 0.0f);
                std::copy_n(tail.getReadPointer(side, start), juce::jmin(size, t->samples - start), frame.data());
                transform.loadSamples(frame.data());
                while (transform.step() > 0) {}
                auto* spectrum = t->spectra[i].data() + static_cast<size_t>(2 * p + side) * static_cast<size_t>(2 * bins);
                for (int bin = 0; bin < size;) bin = transform.saveSpectrum(spectrum, bin);
            }
    }
    delete incoming.exchange(t.release(), std::memory_order_acq_rel);
}

void RoomConvolver::settle()
{
    if (auto* t = incoming.exchange(nullptr)) next.reset(t);
    if (next != nullptr) current = std::move(next);
    for (auto& s : stages) s.now = current.get();
    tidy();
    reset();
    coming = 0;
}

void RoomConvolver::reset() noexcept
{
    if (current != nullptr || next != nullptr)     // before that, load() may still be giving them their memory
        for (auto& s : stages) s.reset();
    ringLeft = 0;
}

// Another room: the old one fades out, then the new one hears the sound fade in. Cut over at once, it crackled under held notes.
void RoomConvolver::process(float* in, float* outLeft, float* outRight, int n, int room) noexcept
{
    std::fill_n(outLeft, n, 0.0f);
    std::fill_n(outRight, n, 0.0f);
    if (next == nullptr && retired.load(std::memory_order_relaxed) == nullptr) next.reset(incoming.exchange(nullptr, std::memory_order_acquire));
    for (int i = 0; i < n;)
    {
        const bool out = leaving();
        const int m = out ? juce::jmin(n - i, fade - faded) : n - i;
        run(in + i, outLeft + i, outRight + i, m, room);
        if (out)
        {
            for (int k = 0; k < m; ++k) for (auto* x : { outLeft, outRight }) x[i + k] *= swell(fade - faded - k);
            faded += m;
            if (faded == fade) reset();     // silent: run() takes the new room
        }
        else faded = 0;
        i += m;
    }
}

void RoomConvolver::run(float* in, float* outLeft, float* outRight, int n, int room) noexcept
{
    if (ringLeft <= 0)
    {
        if (next != nullptr)     // nothing sounds: the new tail takes over
        {
            if (current == nullptr || current->room != next->room) coming = fade;
            for (auto& s : stages) s.now = next.get();
        }
        else if (current != nullptr && current->room != room) return;     // the room of before: the wanted one is still being made
    }
    const auto* wanted = next != nullptr && ! leaving() ? next.get() : current.get();
    if (wanted == nullptr) return;
    for (int i = 0; i < n && coming > 0; ++i, --coming) in[i] *= swell(fade - coming);

    const auto range = juce::FloatVectorOperations::findMinAndMax(in, n);
    if (range.getStart() < -silence || range.getEnd() > silence)
        ringLeft = juce::jmax(wanted->samples, current != nullptr ? current->samples : 0) + delay + 3 * stages.back().size;
    if (ringLeft > 0)
    {
        for (auto& s : stages) s.process(in, outLeft, outRight, n, wanted);
        ringLeft -= n;
        if (ringLeft <= 0) reset();
    }
    if (next != nullptr && wanted == next.get() && std::all_of(stages.begin(), stages.end(), [wanted](const Stage& s) { return s.now == wanted; }))
    {
        retired.store(current.release(), std::memory_order_release);
        current = std::move(next);
    }
}

void RoomConvolver::Stage::prepare(size_t stageIndex, int order, int mostParts)
{
    index = stageIndex;
    size = 1 << order;
    bins = size + 1;
    most = mostParts;
    transform.prepare(order);
    input.assign(static_cast<size_t>(2 * size), 0.0f);
    sum.assign(static_cast<size_t>(4 * bins), 0.0f);
    past.assign(static_cast<size_t>(most) * static_cast<size_t>(2 * bins), 0.0f);
    loud.assign(static_cast<size_t>(most), 0);
    for (auto* both : { &playing, &making })
        for (auto& side : *both) side.assign(static_cast<size_t>(size), 0.0f);
}

void RoomConvolver::Stage::reset() noexcept
{
    std::fill(input.begin(), input.end(), 0.0f);
    for (auto* both : { &playing, &making })
        for (auto& side : *both) std::fill(side.begin(), side.end(), 0.0f);
    at = valid = 0;       // the past is forgotten without clearing it
    to = nullptr;
}

void RoomConvolver::Stage::process(const float* in, float* left, float* right, int n, const Tail* wanted) noexcept
{
    for (int i = 0; i < n;)
    {
        if (at == 0) begin(wanted);
        const int m = juce::jmin(n - i, size - at);
        std::copy_n(in + i, m, input.data() + size + at);
        juce::FloatVectorOperations::add(left + i, playing[0].data() + at, m);
        juce::FloatVectorOperations::add(right + i, playing[1].data() + at, m);
        at += m;
        i += m;
        for (const auto due = static_cast<int>(static_cast<juce::int64>(total) * at / size); done < due;) done += step();
        if (at < size) continue;
        at = 0;
        if (to != nullptr) now = std::exchange(to, nullptr);
    }
}

void RoomConvolver::Stage::begin(const Tail* wanted) noexcept
{
    std::swap(playing, making);
    newest = (newest + most - 1) % most;
    const auto range = juce::FloatVectorOperations::findMinAndMax(input.data(), 2 * size);
    loud[static_cast<size_t>(newest)] = range.getStart() < -silence || range.getEnd() > silence;
    if (loud[static_cast<size_t>(newest)]) transform.loadSamples(input.data());     // the last two parts: the transform's window
    std::copy_n(input.data() + size, size, input.data());
    valid = juce::jmin(most, valid + 1);
    to = wanted != now ? wanted : nullptr;
    // With another LENGTH, what was played before rings on in the new tail.
    parts[0] = now != nullptr ? juce::jmin(valid, now->parts[index]) : 0;
    parts[1] = to == nullptr ? 0 : juce::jmin(valid, to->parts[index]);
    total = transform.workToTransform() + SpreadTransform::workPerBin * size + parts[0] * bins + 2 * workBack() + (to != nullptr ? parts[1] * bins + 2 * workBack() : 0);
    done = round = part = side = bin = 0;
    doing = Doing::spectrum;
    any = false;
}

int RoomConvolver::Stage::step() noexcept
{
    const auto pack = [this](int next)     // a stretch of bins went from the transform to the spectrum or back
    {
        const int work = SpreadTransform::workPerBin * (next - bin);
        bin = next;
        return work;
    };
    if (doing == Doing::spectrum)
    {
        if (! loud[static_cast<size_t>(newest)])
        {
            doing = Doing::parts;
            return transform.workToTransform() + SpreadTransform::workPerBin * size;
        }
        if (const int work = transform.step(); work > 0) return work;
        doing = Doing::saving;
    }
    if (doing == Doing::saving)
    {
        const int work = pack(transform.saveSpectrum(past.data() + static_cast<size_t>(newest) * static_cast<size_t>(2 * bins), bin));
        if (bin == size) { bin = 0; doing = Doing::parts; }
        return work;
    }
    if (doing == Doing::parts && part < parts[static_cast<size_t>(round)])
    {
        const auto slot = static_cast<size_t>((newest + part) % most);
        if (loud[slot])
        {
            if (! std::exchange(any, true)) std::fill(sum.begin(), sum.end(), 0.0f);
            const float* x = past.data() + slot * static_cast<size_t>(2 * bins);
            const float* h = (round == 0 ? now : to)->spectra[index].data() + static_cast<size_t>(part) * static_cast<size_t>(4 * bins);
            multiplyAdd(x, h, sum.data(), bins);
            multiplyAdd(x, h + 2 * bins, sum.data() + 2 * bins, bins);
        }
        ++part;
        return bins;
    }
    if (doing == Doing::parts) doing = any ? Doing::loading : Doing::playing;
    if (doing == Doing::loading)
    {
        const int work = pack(transform.loadSpectrum(sum.data() + static_cast<size_t>(side) * static_cast<size_t>(2 * bins), bin));
        if (bin == size) { bin = 0; doing = Doing::sound; }
        return work;
    }
    if (doing == Doing::sound)
    {
        if (const int work = transform.step(); work > 0) return work;
        doing = Doing::playing;
    }
    auto* out = making[static_cast<size_t>(side)].data();
    for (int i = 0; i < size; ++i)
    {
        const float s = any ? transform.sample(size + i) : 0.0f;
        out[i] = round == 0 ? s : out[i] + static_cast<float>(i + 1) / static_cast<float>(size) * (s - out[i]);
    }
    const int work = any ? SpreadTransform::workPerBin * size : workBack();
    if (++side < 2) { doing = any ? Doing::loading : Doing::playing; return work; }
    side = part = 0;
    ++round;
    any = false;
    doing = Doing::parts;
    return work;
}
