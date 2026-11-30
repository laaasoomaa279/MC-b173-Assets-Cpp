#include "ogg_internal.hpp"

#include <cmath>
#include <cstring>

namespace as::ogg {

namespace {

constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

uint32_t bit_reverse(uint32_t x, int log2_m) noexcept {
    uint32_t r = 0u;
    for (int i = 0; i < log2_m; ++i) {
        r = (r << 1) | (x & 1u);
        x >>= 1;
    }
    return r;
}

} // namespace

void mdct_init(MdctPlan& plan, uint16_t n) {
    plan = MdctPlan{};
    plan.n = n;
    if (n < 4u || (n & (n - 1u)) != 0u) {
        return;
    }

    const size_t half = static_cast<size_t>(n) / 2u;
    const size_t m    = static_cast<size_t>(n) / 4u;

    // 1. Vorbis slope window (Vorbis I §1.3.2): w[i] = sin(pi/2 * sin^2(pi * (i + 0.5) / n))
    //    Only the first half [0..n/2 - 1] is stored; the window is symmetric.
    plan.window.resize(half);
    for (size_t i = 0; i < half; ++i) {
        const double s = std::sin(kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
        plan.window[i] = static_cast<float>(std::sin(0.5 * kPi * s * s));
    }

    // 2. Pre/post-twiddle factors for M-point complex FFT reduction of length-2M DCT-IV:
    //    trig_a[2*k + 0] = cos(2*pi*(k + 1/8)/n), trig_a[2*k + 1] = sin(2*pi*(k + 1/8)/n)
    plan.trig_a.resize(m * 2u);
    for (size_t k = 0; k < m; ++k) {
        const double angle = kTwoPi * (static_cast<double>(k) + 0.125) / static_cast<double>(n);
        plan.trig_a[k * 2u + 0u] = static_cast<float>(std::cos(angle));
        plan.trig_a[k * 2u + 1u] = static_cast<float>(std::sin(angle));
    }

    // 3. Radix-2 FFT twiddle factors: trig_b[2*k] = cos(2*pi*k/m), trig_b[2*k+1] = sin(2*pi*k/m)
    plan.trig_b.resize(m);
    for (size_t k = 0; k < m / 2u; ++k) {
        const double angle = kTwoPi * static_cast<double>(k) / static_cast<double>(m);
        plan.trig_b[k * 2u + 0u] = static_cast<float>(std::cos(angle));
        plan.trig_b[k * 2u + 1u] = static_cast<float>(std::sin(angle));
    }

    // 4. Bit-reversal permutation for M-point radix-2 FFT
    int log2_m = 0;
    for (size_t tmp = m; tmp > 1u; tmp >>= 1) {
        ++log2_m;
    }
    plan.bitrev.resize(m);
    for (size_t i = 0; i < m; ++i) {
        plan.bitrev[i] = bit_reverse(static_cast<uint32_t>(i), log2_m);
    }
}

void mdct_inverse(const MdctPlan& plan, const float* in_freq, float* out_time) {
    const size_t n = plan.n;
    if (n < 4u || !in_freq || !out_time) return;

    const size_t n2 = n / 2u;
    const size_t m  = n / 4u;

    // Use out_time[0 .. 2*m - 1] as interleaved complex scratch (Re, Im) for M-point FFT
    // Step 1: Pre-twiddle and place directly in bit-reversed order:
    //   w[k] = (X[2k] + i * X[2m - 1 - 2k]) * exp(-i * 2*pi*(k + 1/8)/n)
    for (size_t k = 0; k < m; ++k) {
        const float xr = in_freq[2u * k];
        const float xi = in_freq[n2 - 1u - 2u * k];
        const float c  = plan.trig_a[2u * k + 0u];
        const float s  = plan.trig_a[2u * k + 1u];

        const size_t rev = plan.bitrev[k];
        out_time[2u * rev + 0u] = xr * c + xi * s;
        out_time[2u * rev + 1u] = xi * c - xr * s;
    }

    // Step 2: In-place M-point radix-2 decimation-in-time FFT (exp(-i * 2*pi*k*r/m))
    for (size_t len = 2u; len <= m; len <<= 1) {
        const size_t half_len = len >> 1;
        const size_t stride   = m / len;

        for (size_t base = 0; base < m; base += len) {
            for (size_t j = 0; j < half_len; ++j) {
                const float wr = plan.trig_b[2u * j * stride + 0u];
                const float wi = -plan.trig_b[2u * j * stride + 1u]; // exp(-i * angle)

                const size_t u_idx = 2u * (base + j);
                const size_t v_idx = 2u * (base + j + half_len);

                const float ur = out_time[u_idx + 0u];
                const float ui = out_time[u_idx + 1u];
                const float vr = out_time[v_idx + 0u];
                const float vi = out_time[v_idx + 1u];

                const float tr = vr * wr - vi * wi;
                const float ti = vr * wi + vi * wr;

                out_time[u_idx + 0u] = ur + tr;
                out_time[u_idx + 1u] = ui + ti;
                out_time[v_idx + 0u] = ur - tr;
                out_time[v_idx + 1u] = ui - ti;
            }
        }
    }

    // Step 3: Post-twiddle into DCT-IV u[0 .. 2m - 1] stored in upper half out_time[n2 .. n - 1]
    float* u = out_time + n2;
    for (size_t r = 0; r < m; ++r) {
        const float zr = out_time[2u * r + 0u];
        const float zi = out_time[2u * r + 1u];
        const float c  = plan.trig_a[2u * r + 0u];
        const float s  = plan.trig_a[2u * r + 1u];

        // Z[r] = W[r] * exp(-i * 2*pi*(r + 1/8)/n)
        const float out_re = zr * c + zi * s;
        const float out_im = zi * c - zr * s;

        u[2u * r]            = out_re;
        u[n2 - 1u - 2u * r]  = -out_im;
    }

    // Step 4: Unfold DCT-IV u[0 .. 2m - 1] into the 4 quarters of IMDCT y[0 .. 4m - 1]
    //   y[0..m-1]    =  u[m .. 2m-1]
    //   y[m..2m-1]   = -u[2m-1 .. m]
    //   y[2m..3m-1]  = -u[m-1 .. 0]
    //   y[3m..4m-1]  = -u[0 .. m-1]
    // Write y[0..2m-1] first (does not overwrite u in out_time[2m..4m-1])
    for (size_t i = 0; i < m; ++i) {
        out_time[i]         =  u[m + i];
        out_time[m + i]     = -u[n2 - 1u - i];
    }
    // Now unfold u[0..m-1] into out_time[2m..4m-1] in-place using symmetry
    // Copy u[0..m-1] negated into out_time[3m..4m-1], then mirror into out_time[2m..3m-1]
    for (size_t i = 0; i < m; ++i) {
        out_time[3u * m + i] = -u[i];
    }
    for (size_t i = 0; i < m; ++i) {
        out_time[2u * m + i] = out_time[4u * m - 1u - i];
    }
}

} // namespace as::ogg
