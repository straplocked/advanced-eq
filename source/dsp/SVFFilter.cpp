/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "SVFFilter.h"
#include <cmath>
#include <algorithm>

static constexpr double kPi = 3.14159265358979323846;

void SVFFilter::prepare (double sampleRate)
{
    currentSampleRate = sampleRate;
    reset();
    updateCoefficients();
}

void SVFFilter::reset()
{
    ic1eq = 0.0;
    ic2eq = 0.0;
}

void SVFFilter::setParameters (FilterType newType, double freq, double Q, double gainDB)
{
    type = newType;
    frequency = std::clamp (freq, 10.0, currentSampleRate * 0.49);
    q = std::max (Q, 0.1);
    gain = gainDB;
    updateCoefficients();
}

void SVFFilter::setFirstOrder (bool firstOrder)
{
    if (isFirstOrder != firstOrder)
    {
        isFirstOrder = firstOrder;
        ic1eq = 0.0;
        ic2eq = 0.0;
        updateCoefficients();
    }
}

void SVFFilter::updateCoefficients()
{
    double A = std::pow (10.0, gain / 40.0); // sqrt of linear gain
    hasProto = false;

    // --- First-order (one-pole TPT) mode ---
    if (isFirstOrder)
    {
        g = std::tan (kPi * frequency / currentSampleRate);
        k = 0.0;
        a1 = 0.0;
        a2 = 0.0;
        a3 = 0.0;

        // First-order mix: output = m0 * v0 + m2 * lp
        // (m1 unused in first-order mode)
        switch (type)
        {
            case FilterType::LowPass:
                m0 = 0.0; m1 = 0.0; m2 = 1.0;
                break;

            case FilterType::HighPass:
                m0 = 1.0; m1 = 0.0; m2 = -1.0;
                break;

            // First-order shelves: H = 1 + (A^2 - 1) * LP(w). The pole/zero pair
            // sits at w and A^2 * w, so the half-gain (geometric mean) point is
            // at A * w. Scale g so that point lands on the user frequency,
            // matching the second-order shelves and Pro-Q's shelf convention.
            case FilterType::LowShelf:
            {
                g = std::tan (kPi * frequency / currentSampleRate) / A;
                m0 = 1.0; m1 = 0.0; m2 = (A * A - 1.0);
                break;
            }

            case FilterType::HighShelf:
            {
                g = std::tan (kPi * frequency / currentSampleRate) * A;
                m0 = A * A; m1 = 0.0; m2 = (1.0 - A * A);
                break;
            }

            // First-order tilt: high shelf normalised by 1/A so the response
            // goes from -gain/2 (lows) to +gain/2 (highs), 0 dB at the pivot.
            case FilterType::TiltShelf:
            case FilterType::FlatTilt:
            {
                g = std::tan (kPi * frequency / currentSampleRate) * A;
                m0 = A; m1 = 0.0; m2 = (1.0 - A * A) / A;
                break;
            }

            default:
                // Types that don't support first-order: pass through
                m0 = 1.0; m1 = 0.0; m2 = 0.0;
                break;
        }
        return;
    }

    // --- Second-order (standard SVF) mode ---
    g = std::tan (kPi * frequency / currentSampleRate);
    k = 1.0 / q;

    // Precompute common terms
    a1 = 1.0 / (1.0 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;

    // Set mix coefficients for each filter type
    // Output = m0*v0 + m1*v1 + m2*v2
    // where v0=input, v1=bandpass, v2=lowpass
    const double wUser = 2.0 * kPi * frequency / currentSampleRate;

    switch (type)
    {
        case FilterType::Bell:
            k = 1.0 / (q * A);
            a1 = 1.0 / (1.0 + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
            m0 = 1.0;
            m1 = k * (A * A - 1.0);
            m2 = 0.0;
            // Analog: (s^2 + k A^2 s + 1) / (s^2 + k s + 1) at the centre
            applyMatchedDesign (1.0, k * A * A, 1.0, k, wUser, wUser, true);
            break;

        case FilterType::LowShelf:
            // Simper: g = tan(w/2) / sqrt(A) puts the half-gain point at fc
            g = std::tan (kPi * frequency / currentSampleRate) / std::sqrt (A);
            k = 1.0 / q;
            a1 = 1.0 / (1.0 + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
            m0 = 1.0;
            m1 = k * (A - 1.0);
            m2 = (A * A - 1.0);
            // Analog: (s^2 + k A s + A^2) / (s^2 + k s + 1), poles at w/sqrt(A)
            applyMatchedDesign (A * A, k * A, 1.0, k, wUser / std::sqrt (A), wUser);
            break;

        case FilterType::HighShelf:
            // Simper: g = tan(w/2) * sqrt(A) puts the half-gain point at fc
            g = std::tan (kPi * frequency / currentSampleRate) * std::sqrt (A);
            k = 1.0 / q;
            a1 = 1.0 / (1.0 + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
            m0 = A * A;
            m1 = k * (1.0 - A) * A;
            m2 = (1.0 - A * A);
            // Analog: (A^2 s^2 + k A s + 1) / (s^2 + k s + 1), poles at w*sqrt(A)
            applyMatchedDesign (1.0, k * A, A * A, k, wUser * std::sqrt (A), wUser);
            break;

        case FilterType::HighPass:
            m0 = 1.0;
            m1 = -k;
            m2 = -1.0;
            break;

        case FilterType::LowPass:
            m0 = 0.0;
            m1 = 0.0;
            m2 = 1.0;
            break;

        case FilterType::Notch:
            m0 = 1.0;
            m1 = -k;
            m2 = 0.0;
            break;

        case FilterType::BandPass:
            // k * v1 is the constant-peak-gain (0 dB at fc) band pass;
            // v1 alone peaks at +Q dB, which made solo/band-pass level depend on Q.
            m0 = 0.0;
            m1 = k;
            m2 = 0.0;
            break;

        case FilterType::TiltShelf:
        case FilterType::FlatTilt:
        {
            // Second-order tilt: a high shelf of the full gain scaled by 1/A,
            // giving -gain/2 below and +gain/2 above the pivot frequency.
            // (Flat Tilt is normally built by CascadedFilter from first-order
            // tilt sections; this case only covers direct SVF use.)
            g = std::tan (kPi * frequency / currentSampleRate) * std::sqrt (A);
            k = 1.0 / q;
            a1 = 1.0 / (1.0 + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
            m0 = A;
            m1 = k * (1.0 - A);
            m2 = (1.0 - A * A) / A;
            // Analog: (A s^2 + k s + 1/A) / (s^2 + k s + 1), poles at w*sqrt(A)
            if (type == FilterType::TiltShelf)
                applyMatchedDesign (1.0 / A, k, A, k, wUser * std::sqrt (A), wUser);
            break;
        }

        case FilterType::AllPass:
        {
            // Second-order allpass: flat magnitude, phase rotation at center frequency.
            // SVF identity: input = HP + k*BP + LP, so AP = HP - k*BP + LP = input - 2*k*BP
            // k = 1/q is already set above; Q controls steepness of phase transition.
            m0 = 1.0;
            m1 = -2.0 * k;
            m2 = 0.0;
            break;
        }
    }
}

void SVFFilter::setSection (const Section& s)
{
    // Bilinear, warped so that the centre stays in place: the start value and
    // the fallback when the matched design does not work out.
    setSection (s, s, std::tan (kPi * std::min (s.centreHz, currentSampleRate * 0.49) / currentSampleRate)
                          * (s.poleHz / s.centreHz));
    if (s.matched)
        applyMatchedDesign (s.n0, s.n1, s.n2, s.k, protoWp, 2.0 * kPi * s.centreHz / currentSampleRate, s.peak);
}

void SVFFilter::setSection (const Section& s, const Section& warped, double warpedG)
{
    if (isFirstOrder)
    {
        isFirstOrder = false;
        reset();
    }

    g = warpedG;
    k = warped.k;
    a1 = 1.0 / (1.0 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    m0 = warped.n2;
    m1 = warped.n1 - warped.n2 * k;
    m2 = warped.n0 - warped.n2;

    protoN0 = s.n0; protoN1 = s.n1; protoN2 = s.n2; protoK = s.k;
    protoWp = 2.0 * kPi * s.poleHz / currentSampleRate;
    hasProto = true;
}

void SVFFilter::setFirstOrderSection (double n0, double n1, double poleHz)
{
    if (! isFirstOrder)
    {
        isFirstOrder = true;
        reset();
    }

    const double wp = 2.0 * kPi * poleHz / currentSampleRate;
    const double pole = std::exp (-wp);
    const double x = kPi / wp;
    const double atNyquist = std::sqrt ((n1 * n1 * x * x + n0 * n0) / (x * x + 1.0));

    g = (1.0 - pole) / (1.0 + pole);
    k = a1 = a2 = a3 = m1 = 0.0;
    m0 = n1 < 0.0 ? -atNyquist : atNyquist;
    m2 = n0 - m0;

    protoN0 = n0; protoN1 = n1; protoWp = wp;
    hasProto = true;
}

void SVFFilter::copyCoefficientsFrom (const SVFFilter& other)
{
    auto copy = other;
    copy.ic1eq = isFirstOrder == other.isFirstOrder ? ic1eq : 0.0;
    copy.ic2eq = isFirstOrder == other.isFirstOrder ? ic2eq : 0.0;
    *this = copy;
}

std::complex<double> SVFFilter::getAnalogResponse (double freq) const
{
    if (! hasProto)
        return getResponse (freq);

    const std::complex<double> s (0.0, 2.0 * kPi * freq / currentSampleRate / protoWp);
    if (isFirstOrder)
        return (protoN1 * s + protoN0) / (s + 1.0);
    return ((protoN2 * s + protoN1) * s + protoN0) / ((s + protoK) * s + 1.0);
}

bool SVFFilter::applyMatchedDesign (double n0, double n1, double n2, double kk, double wp, double wm, bool peak)
{
    protoN0 = n0; protoN1 = n1; protoN2 = n2; protoK = kk; protoWp = wp;
    hasProto = true;

    if (! (wp > 0.0) || ! (kk > 0.0) || wm <= 0.0 || wm >= kPi)
        return false;

    // Cuts and band passes have no zeros to swap with the poles
    const bool hasBothEnds = n0 > 0.0 && n2 > 0.0;

    // The exact pole mapping needs the poles below Nyquist. If the zeros sit
    // lower than the poles (e.g. a high-shelf boost, whose poles are at
    // f*sqrt(A)), design the inverse response, whose poles are the zeros,
    // and invert the digital result.
    // Likewise for a bell cut, whose zeros are sharper than its poles:
    // design the (boost) inverse so the sharp pair is the exactly mapped one.
    const double zeroFreq = hasBothEnds ? wp * std::sqrt (n0 / n2) : wp;
    const bool invert = hasBothEnds && (zeroFreq < wp * (1.0 - 1.0e-12)
                        || (std::abs (zeroFreq - wp) <= wp * 1.0e-12 && n1 / std::sqrt (n0 * n2) < kk));
    double pn0 = n0, pn1 = n1, pn2 = n2, pk = kk, pwp = wp;
    if (invert)
    {
        // 1/H = (s^2 + k s + 1) / (n2 s^2 + n1 s + n0); renormalise to the
        // new pole frequency wz = wp * sqrt(n0/n2): s = s' * sqrt(n0/n2)
        const double r = std::sqrt (n0 / n2);
        const double newK = (n1 / n2) / r;                   // denominator s' term
        pn2 = 1.0 / n0 * r * r;                              // (r^2 s'^2) / n0
        pn1 = kk * r / n0;
        pn0 = 1.0 / n0;
        pk = newK;
        pwp = zeroFreq;
        // denominator after dividing by n0: (n2 r^2/n0) s'^2 + (n1 r/n0) s' + 1
        // = s'^2 + newK s' + 1 since n2 r^2 = n0 and n1 r / n0 = n1/(n2 r).
    }

    if (pwp >= kPi * 0.995)
        return false;

    // Analog magnitude squared of the (possibly inverted) prototype at w
    auto analogMag2 = [&] (double w)
    {
        const double x = w / pwp;
        const double nr = pn0 - pn2 * x * x, ni = pn1 * x;
        const double dr = 1.0 - x * x, di = pk * x;
        return (nr * nr + ni * ni) / std::max (dr * dr + di * di, 1.0e-300);
    };

    // Poles: exact mapping z = exp(s T) of the analog poles
    const double zeta = 0.5 * pk;
    double da1;
    if (zeta <= 1.0)
        da1 = -2.0 * std::exp (-zeta * pwp) * std::cos (std::sqrt (1.0 - zeta * zeta) * pwp);
    else
    {
        const double root = std::sqrt (zeta * zeta - 1.0);
        da1 = -std::exp (-pwp / (zeta + root)) - std::exp (-(zeta + root) * pwp);
    }
    const double da2 = std::exp (-2.0 * zeta * pwp);

    // |D|^2 = A0 phi0 + A1 phi1 + A2 phi2, phi1 = sin^2(w/2), phi0 = 1-phi1, phi2 = 4 phi0 phi1
    const double A0 = (1.0 + da1 + da2) * (1.0 + da1 + da2);
    const double A1 = (1.0 - da1 + da2) * (1.0 - da1 + da2);
    const double A2 = -4.0 * da2;
    const double s = std::sin (0.5 * wm);
    const double p1 = s * s, p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    const double Dm = A0 * p0 + A1 * p1 + A2 * p2;

    const double B0 = analogMag2 (0.0) * A0;
    double B1, B2;
    if (peak)
    {
        // value and zero slope (in phi) at wm, plus DC
        const double Hm = analogMag2 (wm);
        const double dD = -A0 + A1 + 4.0 * A2 * (1.0 - 2.0 * p1);
        B2 = (Hm * Dm - B0 - p1 * Hm * dD) / (4.0 * p1 * p1);
        B1 = Hm * dD + B0 - 4.0 * B2 * (1.0 - 2.0 * p1);
        if (B1 < 0.0)
            return false;
    }
    else
    {
        B1 = analogMag2 (kPi) * A1;
        B2 = (analogMag2 (wm) * Dm - B0 * p0 - B1 * p1) / p2;
    }

    const double sb0 = std::sqrt (B0), sb1 = std::sqrt (B1);
    const double W = 0.5 * (sb0 + sb1);
    const double disc = W * W + B2;
    if (disc < 0.0 && ! (pn0 <= 0.0 && pn1 <= 0.0))
        return false;

    double nb0 = 0.5 * (W + std::sqrt (std::max (0.0, disc)));
    double nb1 = 0.5 * (sb0 - sb1);
    double nb2 = W - nb0;

    if (pn0 <= 0.0 && pn1 <= 0.0)
    {
        // High pass: both zeros at DC, exact at the match frequency
        nb0 = std::sqrt (analogMag2 (wm) * Dm) / (4.0 * p1);
        nb1 = -2.0 * nb0;
        nb2 = nb0;
    }
    double ba1 = da1, ba2 = da2;

    if (invert)
    {
        // H = 1 / G: numerator (1, da1, da2), denominator (nb0, nb1, nb2)
        if (nb0 <= 0.0)
            return false;
        const double c0 = 1.0 / nb0;
        ba1 = nb1 * c0;
        ba2 = nb2 * c0;
        nb0 = c0;
        nb1 = da1 * c0;
        nb2 = da2 * c0;
    }

    // Stability of the final denominator
    if (! (std::abs (ba2) < 1.0 && std::abs (ba1) < 1.0 + ba2))
        return false;

    // Biquad -> TPT SVF: the SVF is the bilinear image of an analog SVF, so
    // any stable biquad maps to some (g, k) with mix gains m0..m2:
    //   g^2 = (1+a1+a2)/(1-a1+a2),  g k = 2(1-a2)/(1-a1+a2)
    const double den = 1.0 - ba1 + ba2;
    const double newG = std::sqrt ((1.0 + ba1 + ba2) / den);
    const double newK = 2.0 * (1.0 - ba2) / den / newG;
    const double a0u = 1.0 + newG * (newG + newK);    // unnormalised a0

    const double newM0 = a0u * (nb0 - nb1 + nb2) / 4.0;
    const double newM2 = a0u * (nb0 + nb1 + nb2) / (4.0 * newG * newG) - newM0;
    const double newM1 = (a0u * (nb0 - nb2) - 2.0 * newG * newK * newM0) / (2.0 * newG);

    if (! (std::isfinite (newG) && std::isfinite (newK) && std::isfinite (newM0)
           && std::isfinite (newM1) && std::isfinite (newM2)))
        return false;

    g = newG;
    k = newK;
    a1 = 1.0 / (1.0 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    m0 = newM0;
    m1 = newM1;
    m2 = newM2;
    return true;
}

double SVFFilter::getAnalogMagnitudeDb (double freq) const
{
    if (! hasProto || isFirstOrder)
        return getMagnitudeAtFrequency (freq);

    const double x = (2.0 * kPi * freq / currentSampleRate) / protoWp;
    const double nr = protoN0 - protoN2 * x * x, ni = protoN1 * x;
    const double dr = 1.0 - x * x, di = protoK * x;
    const double mag2 = (nr * nr + ni * ni) / std::max (dr * dr + di * di, 1.0e-300);
    return 10.0 * std::log10 (std::max (mag2, 1.0e-30));
}

float SVFFilter::processSample (float input)
{
    double v0 = (double) input;

    if (isFirstOrder)
    {
        // One-pole TPT tick
        double v1 = (v0 - ic1eq) * g / (1.0 + g);
        double lp = v1 + ic1eq;
        ic1eq = lp + v1;

        return (float) (m0 * v0 + m2 * lp);
    }

    // Second-order Cytomic SVF tick
    double v3 = v0 - ic2eq;
    double v1 = a1 * ic1eq + a2 * v3;
    double v2 = ic2eq + a2 * ic1eq + a3 * v3;

    ic1eq = 2.0 * v1 - ic1eq;
    ic2eq = 2.0 * v2 - ic2eq;

    return (float) (m0 * v0 + m1 * v1 + m2 * v2);
}

void SVFFilter::process (float* buffer, int numSamples)
{
    for (int i = 0; i < numSamples; ++i)
        buffer[i] = processSample (buffer[i]);
}

std::complex<double> SVFFilter::getResponse (double freq) const
{
    double w = 2.0 * kPi * freq / currentSampleRate;
    std::complex<double> ejw_inv = std::exp (std::complex<double> (0.0, -w));

    if (isFirstOrder)
    {
        // First-order TPT transfer function
        // H_lp(z) = G * (1 + z^-1) / (1 + c * z^-1)
        // where G = g/(1+g), c = (g-1)/(g+1)
        double G = g / (1.0 + g);
        double c = (g - 1.0) / (g + 1.0);

        std::complex<double> den = 1.0 + c * ejw_inv;
        std::complex<double> lp = G * (1.0 + ejw_inv) / den;

        return m0 * 1.0 + m2 * lp;
    }

    // Second-order SVF transfer function
    std::complex<double> ejw_inv2 = ejw_inv * ejw_inv;

    double denom = 1.0 + g * (g + k);
    double a1_bq = 2.0 * (g * g - 1.0) / denom;
    double a2_bq = (1.0 - g * k + g * g) / denom;

    std::complex<double> commonDen = 1.0 + a1_bq * ejw_inv + a2_bq * ejw_inv2;

    // Lowpass: H_lp = g^2/D * (1 + 2z^-1 + z^-2) / commonDen
    double g2d = g * g / denom;
    std::complex<double> lpNum = g2d * (1.0 + 2.0 * ejw_inv + ejw_inv2);

    // Bandpass: H_bp = g/D * (1 - z^-2) / commonDen
    double gd = g / denom;
    std::complex<double> bpNum = gd * (1.0 - ejw_inv2);

    // Highpass: H_hp = 1/D * (1 - 2z^-1 + z^-2) / commonDen
    double invd = 1.0 / denom;
    std::complex<double> hpNum = invd * (1.0 + -2.0 * ejw_inv + ejw_inv2);

    std::complex<double> hp = hpNum / commonDen;
    std::complex<double> bp = bpNum / commonDen;
    std::complex<double> lp = lpNum / commonDen;

    return m0 * (hp + k * bp + lp) + m1 * bp + m2 * lp;
}

double SVFFilter::getMagnitudeAtFrequency (double freq) const
{
    auto response = getResponse (freq);
    return 20.0 * std::log10 (std::max (std::abs (response), 1e-10));
}
