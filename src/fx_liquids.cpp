#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace as::detail {

namespace {

constexpr double kPi = 3.14159265358979323846;

inline uint8_t to_u8(float v) noexcept {
    const int iv = static_cast<int>(v);
    return static_cast<uint8_t>(std::clamp(iv, 0, 255));
}

inline int wrap_coord(int c, int n) noexcept {
    int r = c % n;
    return (r < 0) ? (r + n) : r;
}

} // namespace

float fx_next_float(uint64_t& rng_state) noexcept {
    rng_state = (rng_state * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48) - 1ULL);
    const uint32_t bits = static_cast<uint32_t>(rng_state >> 24);
    return static_cast<float>(bits) / static_cast<float>(1u << 24);
}

void fx_init_portal_frames(as_fx_state& fx) {
    const int n = fx.tile_res;
    const size_t frame_bytes = static_cast<size_t>(n) * static_cast<size_t>(n) * 4u;
    fx.portal_frames.assign(32u, std::vector<uint8_t>(frame_bytes, 0u));

    uint64_t portal_rng = 100ULL;
    for (int t = 0; t < 32; ++t) {
        auto& frame = fx.portal_frames[static_cast<size_t>(t)];
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                float f = 0.0f;
                for (int i = 0; i < 2; ++i) {
                    const float fx_c = static_cast<float>(i) * (static_cast<float>(n) * 0.5f);
                    const float fy_c = static_cast<float>(i) * (static_cast<float>(n) * 0.5f);
                    float dx = (static_cast<float>(x) - fx_c) / static_cast<float>(n) * 2.0f;
                    float dy = (static_cast<float>(y) - fy_c) / static_cast<float>(n) * 2.0f;
                    if (dx < -1.0f) dx += 2.0f;
                    if (dx >= 1.0f) dx -= 2.0f;
                    if (dy < -1.0f) dy += 2.0f;
                    if (dy >= 1.0f) dy -= 2.0f;

                    const float dist2 = dx * dx + dy * dy;
                    const float phase = (static_cast<float>(t) / 32.0f) * static_cast<float>(2.0 * kPi) -
                                        dist2 * 10.0f + static_cast<float>(i * 2);
                    float angle = std::atan2(dy, dx) + phase * static_cast<float>(i * 2 - 1);
                    angle = (std::sin(angle) + 1.0f) * 0.5f;
                    angle /= (dist2 + 1.0f);
                    f += angle * 0.5f;
                }

                f += fx_next_float(portal_rng) * 0.1f;

                const float f2 = f * f;
                const float f4 = f2 * f2;
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(n) + static_cast<size_t>(x)) * 4u;
                frame[idx + 0u] = to_u8(f2 * 200.0f + 55.0f);
                frame[idx + 1u] = to_u8(f4 * 255.0f);
                frame[idx + 2u] = to_u8(f * 100.0f + 155.0f);
                frame[idx + 3u] = to_u8(f * 100.0f + 155.0f);
            }
        }
    }
}

void fx_step_water_still(as_fx_state& fx) {
    const int n = fx.tile_res;
    auto& cur    = fx.water_still_cur;
    auto& next   = fx.water_still_next;
    auto& heat   = fx.water_still_heat;
    auto& heat_d = fx.water_still_heat_d;

    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            float sum = 0.0f;
            for (int dx = -1; dx <= 1; ++dx) {
                const int sx = wrap_coord(x + dx, n);
                sum += cur[static_cast<size_t>(sx + y * n)];
            }
            const size_t idx = static_cast<size_t>(x + y * n);
            next[idx] = sum / 3.3f + heat[idx] * 0.8f;
        }
    }

    for (size_t i = 0; i < cur.size(); ++i) {
        heat[i] += heat_d[i] * 0.05f;
        if (heat[i] < 0.0f) heat[i] = 0.0f;
        heat_d[i] -= 0.1f;
        if (fx_next_float(fx.rng_state) < 0.05f) {
            heat_d[i] = 0.5f;
        }
    }

    std::swap(cur, next);

    auto& dst = fx.rgba_frames[AS_FX_WATER_STILL];
    for (size_t i = 0; i < cur.size(); ++i) {
        const float c = std::clamp(cur[i], 0.0f, 1.0f);
        const float v = c * c;
        dst[i * 4u + 0u] = to_u8(32.0f + v * 32.0f);
        dst[i * 4u + 1u] = to_u8(50.0f + v * 64.0f);
        dst[i * 4u + 2u] = 255u;
        dst[i * 4u + 3u] = to_u8(146.0f + v * 50.0f);
    }
}

void fx_step_water_flow(as_fx_state& fx) {
    const int n = fx.tile_res;
    ++fx.water_flow_tick;

    auto& cur    = fx.water_flow_cur;
    auto& next   = fx.water_flow_next;
    auto& heat   = fx.water_flow_heat;
    auto& heat_d = fx.water_flow_heat_d;

    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            float sum = 0.0f;
            for (int dx = -2; dx <= 0; ++dx) {
                const int sx = wrap_coord(x + dx, n);
                sum += cur[static_cast<size_t>(sx + y * n)];
            }
            const size_t idx = static_cast<size_t>(x + y * n);
            next[idx] = sum / 3.2f + heat[idx] * 0.8f;
        }
    }

    for (size_t i = 0; i < cur.size(); ++i) {
        heat[i] += heat_d[i] * 0.05f;
        if (heat[i] < 0.0f) heat[i] = 0.0f;
        heat_d[i] -= 0.3f;
        if (fx_next_float(fx.rng_state) < 0.2f) {
            heat_d[i] = 0.5f;
        }
    }

    std::swap(cur, next);

    auto& dst = fx.rgba_frames[AS_FX_WATER_FLOW];
    for (int y = 0; y < n; ++y) {
        const int sy = wrap_coord(y - fx.water_flow_tick, n);
        for (int x = 0; x < n; ++x) {
            const float c = std::clamp(cur[static_cast<size_t>(x + sy * n)], 0.0f, 1.0f);
            const float v = c * c;
            const size_t idx = static_cast<size_t>(x + y * n) * 4u;
            dst[idx + 0u] = to_u8(32.0f + v * 32.0f);
            dst[idx + 1u] = to_u8(50.0f + v * 64.0f);
            dst[idx + 2u] = 255u;
            dst[idx + 3u] = to_u8(146.0f + v * 50.0f);
        }
    }
}

static void step_lava_simulation(
    int                 n,
    std::vector<float>& cur,
    std::vector<float>& next,
    std::vector<float>& heat,
    std::vector<float>& heat_d,
    uint64_t&           rng_state
) {
    for (int y = 0; y < n; ++y) {
        const int ox = static_cast<int>(std::sin(static_cast<double>(y) * 2.0 * kPi / n) * 1.2);
        for (int x = 0; x < n; ++x) {
            const int oy = static_cast<int>(std::sin(static_cast<double>(x) * 2.0 * kPi / n) * 1.2);

            float sum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int sy = wrap_coord(y + oy + dy, n);
                for (int dx = -1; dx <= 1; ++dx) {
                    const int sx = wrap_coord(x + ox + dx, n);
                    sum += cur[static_cast<size_t>(sx + sy * n)];
                }
            }

            const int x1 = wrap_coord(x + 1, n);
            const int y1 = wrap_coord(y + 1, n);
            const float heat_avg = (
                heat[static_cast<size_t>(x + y * n)] +
                heat[static_cast<size_t>(x1 + y * n)] +
                heat[static_cast<size_t>(x1 + y1 * n)] +
                heat[static_cast<size_t>(x + y1 * n)]
            ) * 0.25f;

            const size_t idx = static_cast<size_t>(x + y * n);
            next[idx] = sum / 10.0f + heat_avg * 0.8f;

            heat[idx] += heat_d[idx] * 0.01f;
            if (heat[idx] < 0.0f) heat[idx] = 0.0f;
            heat_d[idx] -= 0.06f;
            if (fx_next_float(rng_state) < 0.005f) {
                heat_d[idx] = 1.5f;
            }
        }
    }

    std::swap(cur, next);
}

static void write_lava_rgba(
    int                       n,
    const std::vector<float>& cur,
    int                       scroll_y,
    std::vector<uint8_t>&     dst
) {
    for (int y = 0; y < n; ++y) {
        const int sy = wrap_coord(y - scroll_y, n);
        for (int x = 0; x < n; ++x) {
            const float v  = std::clamp(cur[static_cast<size_t>(x + sy * n)] * 2.0f, 0.0f, 1.0f);
            const float v2 = v * v;
            const float v4 = v2 * v2;
            const size_t idx = static_cast<size_t>(x + y * n) * 4u;
            dst[idx + 0u] = to_u8(v * 100.0f + 155.0f);
            dst[idx + 1u] = to_u8(v2 * 255.0f);
            dst[idx + 2u] = to_u8(v4 * 128.0f);
            dst[idx + 3u] = 255u;
        }
    }
}

void fx_step_lava(as_fx_state& fx) {
    const int n = fx.tile_res;
    step_lava_simulation(
        n, fx.lava_still_cur, fx.lava_still_next,
        fx.lava_still_heat, fx.lava_still_heat_d, fx.rng_state
    );
    write_lava_rgba(n, fx.lava_still_cur, 0, fx.rgba_frames[AS_FX_LAVA_STILL]);

    ++fx.lava_flow_tick;
    step_lava_simulation(
        n, fx.lava_flow_cur, fx.lava_flow_next,
        fx.lava_flow_heat, fx.lava_flow_heat_d, fx.rng_state
    );
    write_lava_rgba(n, fx.lava_flow_cur, fx.lava_flow_tick / 3, fx.rgba_frames[AS_FX_LAVA_FLOW]);
}

static void step_fire_instance(
    int                   n,
    std::vector<float>&   cur,
    std::vector<float>&   next,
    uint64_t&             rng_state,
    std::vector<uint8_t>& dst
) {
    const int h = n + 4;
    for (int x = 0; x < n; ++x) {
        for (int y = 0; y < h; ++y) {
            float count = 18.0f;
            float val   = cur[static_cast<size_t>(x + ((y + 1) % h) * n)] * 18.0f;

            for (int dx = x - 1; dx <= x + 1; ++dx) {
                for (int dy = y; dy <= y + 1; ++dy) {
                    if (dx >= 0 && dy >= 0 && dx < n && dy < h) {
                        val += cur[static_cast<size_t>(dx + dy * n)];
                    }
                    count += 1.2f;
                }
            }

            const size_t idx = static_cast<size_t>(x + y * n);
            next[idx] = val / (count * 1.06f);
            if (y >= h - 1) {
                const float r1 = fx_next_float(rng_state);
                const float r2 = fx_next_float(rng_state);
                const float r3 = fx_next_float(rng_state);
                const float r4 = fx_next_float(rng_state);
                next[idx] = r1 * r2 * r3 * 4.0f + r4 * 0.1f + 0.2f;
            }
        }
    }

    std::swap(cur, next);

    const size_t pixels = static_cast<size_t>(n) * static_cast<size_t>(n);
    for (size_t i = 0; i < pixels; ++i) {
        const float v   = std::clamp(cur[i] * 1.8f, 0.0f, 1.0f);
        const float v2  = v * v;
        const float v4  = v2 * v2;
        const float v10 = v4 * v4 * v2;
        dst[i * 4u + 0u] = to_u8(v * 155.0f + 100.0f);
        dst[i * 4u + 1u] = to_u8(v2 * 255.0f);
        dst[i * 4u + 2u] = to_u8(v10 * 255.0f);
        dst[i * 4u + 3u] = (v < 0.5f) ? 0u : 255u;
    }
}

void fx_step_fire_and_portal(as_fx_state& fx) {
    step_fire_instance(fx.tile_res, fx.fire0_cur, fx.fire0_next, fx.rng_state, fx.rgba_frames[AS_FX_FIRE_0]);
    step_fire_instance(fx.tile_res, fx.fire1_cur, fx.fire1_next, fx.rng_state, fx.rgba_frames[AS_FX_FIRE_1]);

    if (!fx.portal_frames.empty()) {
        fx.portal_tick = (fx.portal_tick + 1) & 31;
        fx.rgba_frames[AS_FX_PORTAL] = fx.portal_frames[static_cast<size_t>(fx.portal_tick)];
    }
}

} // namespace as::detail
