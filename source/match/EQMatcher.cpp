/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EQMatcher.h"
#include <algorithm>
#include <numeric>

using pfs::link::bandToHz;
using pfs::link::kNumBands;

namespace
{
    constexpr float kOctavesPerBand = 9.9658f / (float) (kNumBands - 1);
    constexpr double kSlope = 12.0;     // the default slope of a new band

    using Curve = std::array<double, kNumBands>;

    const std::array<double, kNumBands>& centres()
    {
        static const auto hz = []
        {
            std::array<double, kNumBands> c;
            for (int b = 0; b < kNumBands; ++b)
                c[(size_t) b] = bandToHz ((float) b);
            return c;
        }();
        return hz;
    }

    /** One band while it is being fitted. The steps of x are about equally big. */
    struct Shape
    {
        FilterType type;
        std::array<double, 3> x;        // gain in dB, octaves above 1 kHz, octaves of Q above 1

        int numParameters() const { return type == FilterType::Bell ? 3 : 2; }

        EQMatcher::Band toBand() const
        {
            return { type, (float) (1000.0 * std::exp2 (x[1])), (float) x[0], (float) std::exp2 (x[2]) };
        }

        void limit()
        {
            x[0] = juce::jlimit (-(double) EQMatcher::kMaxGain, (double) EQMatcher::kMaxGain, x[0]);
            x[1] = juce::jlimit (std::log2 (0.025), std::log2 (16.0), x[1]);
            x[2] = type == FilterType::Bell ? juce::jlimit (-2.0, 3.0, x[2]) : 0.0;
        }

        Curve curve (double sampleRate) const
        {
            CascadedFilter filter;
            filter.prepare (sampleRate);
            const auto band = toBand();
            filter.setParameters (band.type, band.hz, band.q, band.gain, kSlope);
            Curve out;
            for (size_t b = 0; b < out.size(); ++b)
                out[b] = filter.getMagnitudeAtFrequency (juce::jmin (centres()[b], 0.49 * sampleRate));
            return out;
        }
    };

    /** Solves a small symmetric system in place by Cholesky. */
    bool solve (std::vector<double>& a, std::vector<double>& b)
    {
        const auto n = b.size();
        for (size_t i = 0; i < n; ++i)
            for (size_t j = 0; j <= i; ++j)
            {
                double s = a[i * n + j];
                for (size_t k = 0; k < j; ++k)
                    s -= a[i * n + k] * a[j * n + k];
                if (i == j)
                {
                    if (s <= 0.0)
                        return false;
                    a[i * n + i] = std::sqrt (s);
                }
                else
                    a[i * n + j] = s / a[j * n + j];
            }
        for (size_t i = 0; i < n; ++i)
        {
            for (size_t k = 0; k < i; ++k)
                b[i] -= a[i * n + k] * b[k];
            b[i] /= a[i * n + i];
        }
        for (size_t i = n; i-- > 0;)
        {
            for (size_t k = i + 1; k < n; ++k)
                b[i] -= a[k * n + i] * b[k];
            b[i] /= a[i * n + i];
        }
        return true;
    }

    class Fitter
    {
    public:
        Fitter (const MatchBands& targetDb, const MatchBands& weights, double rate) : sampleRate (rate)
        {
            for (size_t b = 0; b < target.size(); ++b)
            {
                target[b] = targetDb[b];
                weight[b] = 0.02 + weights[b];
            }
            totalWeight = std::accumulate (weight.begin(), weight.end(), 0.0);
            makeCandidates();
        }

        /** Tries two ways to begin, as the best first band is not always part of
            the best set: with nothing, and with a shelf at each end. */
        std::vector<EQMatcher::Band> run (int numBands)
        {
            const double plain = search ({}, numBands);
            if (numBands >= 2)
            {
                const auto plainShapes = shapes;
                const double shelved = search ({ { FilterType::LowShelf, { 0.0, -2.7, 0.0 } }, { FilterType::HighShelf, { 0.0, 2.3, 0.0 } } }, numBands);
                // More bands have to be worth it
                if (shelved * (1.0 + 0.1 * (double) shapes.size()) > plain * (1.0 + 0.1 * (double) plainShapes.size()))
                    shapes = plainShapes;
            }

            std::vector<EQMatcher::Band> bands;
            for (const auto& shape : shapes)
                if (std::abs (shape.x[0]) >= 0.1)
                    bands.push_back (shape.toBand());
            std::sort (bands.begin(), bands.end(), [] (auto& a, auto& b) { return a.hz < b.hz; });
            return bands;
        }

    private:
        struct Candidate { Shape shape; Curve perDb; };

        /** Below this the fit is as good as anybody can hear. */
        double goodEnough() const { return totalWeight * 0.15 * 0.15; }

        /** Adds bands to the first ones for as long as that helps. Returns the
            error plus the cost of the gain. */
        double search (std::vector<Shape> first, int numBands)
        {
            shapes = std::move (first);
            recalculate();
            double error = refine (8);
            while ((int) shapes.size() < numBands && error > goodEnough())
            {
                const auto before = shapes;
                const double errorBefore = error;
                shapes.push_back (bestCandidate());
                curves.push_back (shapes.back().curve (sampleRate));
                error = refine (4);
                if (error > 0.97 * errorBefore)     // the rest is noise
                {
                    shapes = before;
                    recalculate();
                    break;
                }
            }
            error = refine (12);

            // A band that later ones made superfluous goes again
            for (size_t s = 0; s < shapes.size() && shapes.size() > 1;)
            {
                const auto before = shapes;
                shapes.erase (shapes.begin() + (std::ptrdiff_t) s);
                recalculate();
                const double without = refine (6);
                if (without < juce::jmax (goodEnough(), 1.03 * error))
                {
                    error = without;
                    s = 0;
                    continue;
                }
                shapes = before;
                recalculate();
                ++s;
            }
            return juce::jmax (goodEnough(), refresh()) + cost();
        }

        void makeCandidates()
        {
            const auto add = [this] (FilterType type, double octave, double q)
            {
                Shape shape { type, { 6.0, octave, q } };
                auto curve = shape.curve (sampleRate);
                for (auto& c : curve)
                    c /= 6.0;
                candidates.push_back ({ shape, curve });
            };
            for (double octave = -5.0; octave < 4.1; octave += 0.33)
                for (double q : { -1.5, -0.5, 0.5, 1.5, 2.5 })
                    add (FilterType::Bell, octave, q);
            for (double octave = -4.0; octave < 3.9; octave += 0.5)
            {
                add (FilterType::LowShelf, octave, 0.0);
                add (FilterType::HighShelf, octave, 0.0);
            }
        }

        /** The one that would take away most of the remaining error. The two
            differ in loudness, so a constant offset does not count as error. */
        Shape bestCandidate() const
        {
            double best = -1.0;
            Shape result = candidates.front().shape;
            for (const auto& c : candidates)
            {
                double mean = 0.0;
                for (size_t b = 0; b < rest.size(); ++b)
                    mean += weight[b] * c.perDb[b];
                mean /= totalWeight;
                double along = 0.0, size = 1.0e-9;
                for (size_t b = 0; b < rest.size(); ++b)
                {
                    const double centred = c.perDb[b] - mean;
                    along += weight[b] * rest[b] * centred;
                    size += weight[b] * centred * centred;
                }
                if (const double gain = along * along / size; gain > best)
                {
                    best = gain;
                    result = c.shape;
                    result.x[0] = along / size;
                }
            }
            result.limit();
            return result;
        }

        void recalculate()
        {
            curves.clear();
            for (const auto& shape : shapes)
                curves.push_back (shape.curve (sampleRate));
        }

        /** Updates what is left to do, without its weighted mean. Returns the error. */
        double refresh()
        {
            rest = target;
            for (const auto& curve : curves)
                for (size_t b = 0; b < rest.size(); ++b)
                    rest[b] -= curve[b];
            double mean = 0.0;
            for (size_t b = 0; b < rest.size(); ++b)
                mean += weight[b] * rest[b];
            mean /= totalWeight;
            double error = 0.0;
            for (size_t b = 0; b < rest.size(); ++b)
            {
                rest[b] -= mean;
                error += weight[b] * rest[b] * rest[b];
            }
            return error;
        }

        /** A little cost on gain, so that two bands never fight each other. */
        double cost() const
        {
            double c = 0.0;
            for (const auto& shape : shapes)
                c += kGainCost * shape.x[0] * shape.x[0];
            return c;
        }

        /** Levenberg-Marquardt on all parameters of all bands. */
        double refine (int steps)
        {
            double error = refresh();
            double damping = 0.01;
            for (int step = 0; step < steps && ! shapes.empty(); ++step)
            {
                std::vector<Curve> slopes;
                std::vector<double> pull;
                for (size_t s = 0; s < shapes.size(); ++s)
                    for (int p = 0; p < shapes[s].numParameters(); ++p)
                    {
                        auto moved = shapes[s];
                        const double delta = p == 0 ? 0.1 : 0.02;
                        moved.x[(size_t) p] += delta;
                        auto slope = moved.curve (sampleRate);
                        double mean = 0.0;
                        for (size_t b = 0; b < slope.size(); ++b)
                        {
                            slope[b] = (slope[b] - curves[s][b]) / delta;
                            mean += weight[b] * slope[b];
                        }
                        mean /= totalWeight;
                        for (auto& v : slope)
                            v -= mean;
                        slopes.push_back (slope);
                        pull.push_back (p == 0 ? shapes[s].x[0] : 0.0);
                    }

                const auto n = slopes.size();
                std::vector<double> matrix (n * n), vector (n);
                for (size_t i = 0; i < n; ++i)
                {
                    for (size_t j = 0; j <= i; ++j)
                    {
                        double s = 0.0;
                        for (size_t b = 0; b < rest.size(); ++b)
                            s += weight[b] * slopes[i][b] * slopes[j][b];
                        matrix[i * n + j] = matrix[j * n + i] = s;
                    }
                    for (size_t b = 0; b < rest.size(); ++b)
                        vector[i] += weight[b] * slopes[i][b] * rest[b];
                    vector[i] -= kGainCost * pull[i];
                }

                const auto oldShapes = shapes;
                const auto oldCurves = curves;
                const double oldCost = error + cost();
                bool better = false;
                for (int attempt = 0; attempt < 4 && ! better; ++attempt)
                {
                    auto a = matrix;
                    auto x = vector;
                    for (size_t i = 0; i < n; ++i)
                        a[i * n + i] = a[i * n + i] * (1.0 + damping) + 0.05;
                    if (solve (a, x))
                    {
                        size_t i = 0;
                        for (auto& shape : shapes)
                        {
                            for (int p = 0; p < shape.numParameters(); ++p)
                                shape.x[(size_t) p] += juce::jlimit (-3.0, 3.0, x[i++]) * (p == 0 ? 1.0 : 1.0 / 3.0);
                            shape.limit();
                        }
                        recalculate();
                        error = refresh();
                        better = error + cost() < oldCost;
                    }
                    damping *= better ? 0.3 : 8.0;
                    if (! better)
                    {
                        shapes = oldShapes;
                        curves = oldCurves;
                    }
                }
                if (! better)
                    return refresh();
                if (error + cost() > 0.9995 * oldCost)
                    break;
            }
            return error;
        }

        static constexpr double kGainCost = 0.12;

        const double sampleRate;
        Curve target {}, weight {}, rest {};
        double totalWeight = 0.0;
        std::vector<Candidate> candidates;
        std::vector<Shape> shapes;
        std::vector<Curve> curves;
    };
}

/** Averages the energy over neighbouring bands, as far as they count. */
static MatchBands smooth (const MatchBands& levels, float octaves, const MatchBands* counts = nullptr)
{
    std::array<float, kNumBands> energy;
    for (size_t b = 0; b < energy.size(); ++b)
        energy[b] = std::pow (10.0f, 0.1f * levels[b]);
    MatchBands out;
    for (int b = 0; b < kNumBands; ++b)
    {
        float sum = 0.0f, total = 0.0f;
        for (int k = 0; k < kNumBands; ++k)
        {
            const float distance = (float) (k - b) * kOctavesPerBand / octaves;
            const float w = std::exp (-0.5f * distance * distance) * (counts != nullptr ? (*counts)[(size_t) k] + 1.0e-6f : 1.0f);
            sum += w * energy[(size_t) k];
            total += w;
        }
        out[(size_t) b] = 10.0f * std::log10 (sum / total + 1.0e-13f);
    }
    return out;
}

EQMatcher::Difference EQMatcher::compare (const MatchBands& referenceLevels, const MatchBands& currentLevels, int numBands)
{
    // Trust fades out from 45 to 65 dB below the loudest band. The little
    // smoothing covers the gaps between the harmonics of a note.
    Difference d;
    const auto detailed = smooth (currentLevels, 0.1f);
    const float loudest = *std::max_element (detailed.begin(), detailed.end());
    for (size_t b = 0; b < d.weight.size(); ++b)
        d.weight[b] = juce::jlimit (0.0f, 1.0f, (detailed[b] - loudest + 65.0f) / 20.0f);

    // Empty ranges stay out of both, or their neighbours would seem too quiet
    const float octaves = juce::jlimit (0.1f, 0.5f, 0.6f / std::sqrt ((float) juce::jmax (1, numBands)));
    const auto reference = smooth (referenceLevels, octaves, &d.weight), current = smooth (currentLevels, octaves, &d.weight);
    for (size_t b = 0; b < d.db.size(); ++b)
        d.db[b] = reference[b] - current[b];

    // The difference in level: the weighted median, so that a loud bass in one
    // of the two does not lift everything else
    std::array<size_t, kNumBands> order;
    std::iota (order.begin(), order.end(), (size_t) 0);
    std::sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return d.db[a] < d.db[b]; });
    const float half = 0.5f * std::accumulate (d.weight.begin(), d.weight.end(), 0.0f);
    float level = 0.0f, passed = 0.0f;
    for (size_t b : order)
    {
        passed += d.weight[b];
        level = d.db[b];
        if (passed >= half)
            break;
    }

    for (size_t b = 0; b < d.db.size(); ++b)
        d.db[b] = d.weight[b] * juce::jlimit (-kMaxGain, kMaxGain, d.db[b] - level);
    return d;
}

std::vector<EQMatcher::Band> EQMatcher::fit (const Difference& difference, int numBands, double sampleRate)
{
    return Fitter (difference.db, difference.weight, sampleRate).run (numBands);
}

MatchBands EQMatcher::response (const std::vector<Band>& bands, double sampleRate)
{
    MatchBands out {};
    for (const auto& band : bands)
    {
        const Shape shape { band.type, { band.gain, std::log2 (band.hz / 1000.0), std::log2 (band.q) } };
        const auto curve = shape.curve (sampleRate);
        for (size_t b = 0; b < out.size(); ++b)
            out[b] += (float) curve[b];
    }
    return out;
}

float EQMatcher::levelAbove (const Difference& difference, const std::vector<Band>& bands, double sampleRate)
{
    const auto curve = response (bands, sampleRate);
    float sum = 0.0f, total = 1.0e-6f;
    for (size_t b = 0; b < curve.size(); ++b)
    {
        sum += difference.weight[b] * (curve[b] - difference.db[b]);
        total += difference.weight[b];
    }
    return sum / total;
}

float EQMatcher::at (const MatchBands& bands, float hz)
{
    const float position = juce::jlimit (0.0f, (float) (kNumBands - 1), pfs::link::hzToBand (hz));
    const int low = juce::jmin ((int) position, kNumBands - 2);
    return juce::jmap (position - (float) low, bands[(size_t) low], bands[(size_t) low + 1]);
}
