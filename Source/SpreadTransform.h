#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// The transform behind the rooms: 2 x size real samples to size + 1 bins, and back. juce::dsp::FFT does a transform in one go;
// at 96 kHz the longest one took most of the time a buffer of 64 samples has. This one is worked on in small steps of about the
// same length. Radix 4, every pass from one half of the memory into the other (Stockham), reals and imaginaries apart.
class SpreadTransform
{
public:
    void prepare(int order)
    {
        size = 1 << order;
        memory.assign(static_cast<size_t>(4 * size), 0.0f);
        turn.resize(static_cast<size_t>(2 * size));
        half.resize(static_cast<size_t>(2 * (size + 1)));
        const double pi = std::acos(-1.0);
        for (int k = 0; k < size; ++k)
        {
            turn[static_cast<size_t>(k)] = static_cast<float>(std::cos(2.0 * pi * k / size));
            turn[static_cast<size_t>(size + k)] = static_cast<float>(-std::sin(2.0 * pi * k / size));
        }
        for (int k = 0; k <= size; ++k)
        {
            half[static_cast<size_t>(k)] = static_cast<float>(std::cos(pi * k / size));
            half[static_cast<size_t>(size + 1 + k)] = static_cast<float>(-std::sin(pi * k / size));
        }
        weight = 0;
        for (int left = size; left > 1; left /= left >= 4 ? 4 : 2) weight += size;     // a pass: size / 4 butterflies of weight 4, or size / 2 pairs of weight 2
    }

    // What the steps below cost, measured against one bin of RoomConvolver's parts. Those steps: step() until it returns 0, and
    // saveSpectrum() or loadSpectrum(), called with the place they returned until that is `size`.
    int workToTransform() const noexcept { return weight; }
    static constexpr int workPerBin = 2;                // of saveSpectrum() and loadSpectrum()

    void loadSamples(const float* samples) noexcept     // 2 x size
    {
        float* re = begin();
        float* im = re + size;
        for (int i = 0; i < size; ++i) { re[i] = samples[2 * i]; im[i] = samples[2 * i + 1]; }
    }

    int saveSpectrum(float* reals, int from) const noexcept     // size + 1 reals, then as many imaginaries
    {
        const int to = std::min(size, from + bins);
        float* imaginaries = reals + size + 1;
        const float* re = now();
        const float* im = re + size;
        const float* c = half.data();
        const float* s = c + size + 1;
        for (int k = std::max(1, from); k < to; ++k)
        {
            const int b = size - k;
            const float evenRe = 0.5f * (re[k] + re[b]), evenIm = 0.5f * (im[k] - im[b]), oddRe = 0.5f * (im[k] + im[b]), oddIm = 0.5f * (re[b] - re[k]);
            reals[k] = evenRe + c[k] * oddRe - s[k] * oddIm;
            imaginaries[k] = evenIm + c[k] * oddIm + s[k] * oddRe;
        }
        reals[0] = re[0] + im[0];
        reals[size] = re[0] - im[0];
        imaginaries[0] = imaginaries[size] = 0.0f;
        return to;
    }

    int loadSpectrum(const float* reals, int from) noexcept     // the way back is the same transform with reals and imaginaries swapped
    {
        const int to = std::min(size, from + bins);
        const float* imaginaries = reals + size + 1;
        float* im = begin();
        float* re = im + size;
        const float* c = half.data();
        const float* s = c + size + 1;
        const float scale = 0.5f / static_cast<float>(size);
        for (int k = from; k < to; ++k)
        {
            const int b = size - k;
            const float evenRe = reals[k] + reals[b], evenIm = imaginaries[k] - imaginaries[b], x = reals[k] - reals[b], y = imaginaries[k] + imaginaries[b];
            const float oddRe = c[k] * x + s[k] * y, oddIm = c[k] * y - s[k] * x;
            re[k] = scale * (evenRe - oddIm);
            im[k] = scale * (evenIm + oddRe);
        }
        return to;
    }

    float sample(int i) const noexcept { return now()[(i & 1) != 0 ? i / 2 : size + i / 2]; }     // after loadSpectrum: 0 .. 2 x size - 1

    // One piece of the transform; returns its work, 0 once all is done.
    int step() noexcept
    {
        if (length < 2) return 0;
        const bool four = length >= 4;
        const int count = size / (four ? 4 : 2), to = std::min(count, at + piece), before = at;
        const float* x = now();
        float* y = memory.data() + (second ? 0 : 2 * size);
        if (four && stride == 1) first(x, y, at, to);
        else for (int b = at; b < to;)
        {
            const int p = b / stride, q = b - p * stride, run = std::min(stride - q, to - b);
            if (four) butterflies(x + b, y + 4 * p * stride + q, p * stride, run);
            else pairs(x + b, y + b, run);
            b += run;
        }
        at = to;
        const int work = (four ? 4 : 2) * (to - before);
        if (at == count)
        {
            at = 0;
            second = ! second;
            stride *= four ? 4 : 2;
            length /= four ? 4 : 2;
        }
        return work;
    }

private:
    static constexpr int piece = 512, bins = 2048;     // butterflies and bins in one step

    float* begin() noexcept { second = false; at = 0; stride = 1; length = size; return memory.data(); }
    const float* now() const noexcept { return memory.data() + (second ? 2 * size : 0); }

    void butterflies(const float* __restrict x, float* __restrict y, int k, int run) const noexcept
    {
        const int quarter = size / 4;
        const float* __restrict ar = x; const float* __restrict br = x + quarter; const float* __restrict cr = x + 2 * quarter; const float* __restrict dr = x + 3 * quarter;
        const float* __restrict ai = ar + size; const float* __restrict bi = br + size; const float* __restrict ci = cr + size; const float* __restrict di = dr + size;
        float* __restrict y0 = y; float* __restrict y1 = y + stride; float* __restrict y2 = y + 2 * stride; float* __restrict y3 = y + 3 * stride;
        float* __restrict z0 = y0 + size; float* __restrict z1 = y1 + size; float* __restrict z2 = y2 + size; float* __restrict z3 = y3 + size;
        const float* w = turn.data();
        const float c1 = w[k], s1 = w[size + k], c2 = w[2 * k], s2 = w[size + 2 * k], c3 = w[3 * k], s3 = w[size + 3 * k];
        for (int i = 0; i < run; ++i)
        {
            const float pr = ar[i] + cr[i], pi = ai[i] + ci[i], mr = ar[i] - cr[i], mi = ai[i] - ci[i];
            const float qr = br[i] + dr[i], qi = bi[i] + di[i], nr = br[i] - dr[i], ni = bi[i] - di[i];
            const float ur = mr + ni, ui = mi - nr, vr = pr - qr, vi = pi - qi, tr = mr - ni, ti = mi + nr;
            y0[i] = pr + qr;                z0[i] = pi + qi;
            y1[i] = c1 * ur - s1 * ui;      z1[i] = c1 * ui + s1 * ur;
            y2[i] = c2 * vr - s2 * vi;      z2[i] = c2 * vi + s2 * vr;
            y3[i] = c3 * tr - s3 * ti;      z3[i] = c3 * ti + s3 * tr;
        }
    }

    void first(const float* __restrict x, float* __restrict y, int from, int to) const noexcept     // the same where every butterfly has its own angle
    {
        const int quarter = size / 4;
        const float* __restrict xi = x + size;
        float* __restrict yi = y + size;
        const float* __restrict c = turn.data();
        const float* __restrict s = c + size;
        for (int p = from; p < to; ++p)
        {
            const float ar = x[p], br = x[p + quarter], cr = x[p + 2 * quarter], dr = x[p + 3 * quarter];
            const float ai = xi[p], bi = xi[p + quarter], ci = xi[p + 2 * quarter], di = xi[p + 3 * quarter];
            const float pr = ar + cr, pi = ai + ci, mr = ar - cr, mi = ai - ci, qr = br + dr, qi = bi + di, nr = br - dr, ni = bi - di;
            const float ur = mr + ni, ui = mi - nr, vr = pr - qr, vi = pi - qi, tr = mr - ni, ti = mi + nr;
            float* __restrict o = y + 4 * p;
            float* __restrict oi = yi + 4 * p;
            o[0] = pr + qr;                              oi[0] = pi + qi;
            o[1] = c[p] * ur - s[p] * ui;                oi[1] = c[p] * ui + s[p] * ur;
            o[2] = c[2 * p] * vr - s[2 * p] * vi;        oi[2] = c[2 * p] * vi + s[2 * p] * vr;
            o[3] = c[3 * p] * tr - s[3 * p] * ti;        oi[3] = c[3 * p] * ti + s[3 * p] * tr;
        }
    }

    void pairs(const float* __restrict x, float* __restrict y, int run) const noexcept     // the last pass of an odd order
    {
        const int middle = size / 2;
        for (int i = 0; i < run; ++i)
        {
            const float ar = x[i], br = x[middle + i], ai = x[size + i], bi = x[size + middle + i];
            y[i] = ar + br;          y[size + i] = ai + bi;
            y[middle + i] = ar - br; y[size + middle + i] = ai - bi;
        }
    }

    int size = 0, weight = 0;
    int at = 0, stride = 1, length = 1;      // the next butterfly of this pass; passes done so far, as a product; what is left
    bool second = false;                     // which half of the memory holds the last pass
    std::vector<float> memory, turn, half;
};
