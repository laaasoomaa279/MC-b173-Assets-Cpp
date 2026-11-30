#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace as::detail {
float fx_next_float(uint64_t& rng_state) noexcept;
void  fx_init_portal_frames(as_fx_state& fx);
void  fx_step_water_still(as_fx_state& fx);
void  fx_step_water_flow(as_fx_state& fx);
void  fx_step_lava(as_fx_state& fx);
void  fx_step_fire_and_portal(as_fx_state& fx);
} // namespace as::detail

namespace as {

namespace {

constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

struct FxSlotMeta {
    int32_t tile_index;
    int32_t tile_span;
    bool    is_item_atlas;
};

constexpr std::array<FxSlotMeta, AS_FX_COUNT> kFxSlots = {{
    {205, 1, false}, // AS_FX_WATER_STILL
    {206, 2, false}, // AS_FX_WATER_FLOW
    {237, 1, false}, // AS_FX_LAVA_STILL
    {238, 2, false}, // AS_FX_LAVA_FLOW
    { 31, 1, false}, // AS_FX_FIRE_0
    { 47, 1, false}, // AS_FX_FIRE_1
    { 14, 1, false}, // AS_FX_PORTAL
    { 54, 1, true }, // AS_FX_COMPASS
    { 70, 1, true }  // AS_FX_CLOCK
}};

void copy_item_tile_resampled(
    const as_image*       items_atlas,
    int32_t               tile_index,
    int32_t               target_res,
    std::vector<uint8_t>& out_rgba
) {
    out_rgba.assign(static_cast<size_t>(target_res) * static_cast<size_t>(target_res) * 4u, 0u);
    if (!items_atlas || !items_atlas->pixels || items_atlas->width < 16 || items_atlas->height < 16) {
        return;
    }

    const int32_t src_tile_w = items_atlas->width / 16;
    const int32_t src_tile_h = items_atlas->height / 16;
    const int32_t col        = tile_index % 16;
    const int32_t row        = tile_index / 16;
    const int32_t base_x     = col * src_tile_w;
    const int32_t base_y     = row * src_tile_h;

    for (int32_t y = 0; y < target_res; ++y) {
        const int32_t sy = base_y + (y * src_tile_h) / target_res;
        for (int32_t x = 0; x < target_res; ++x) {
            const int32_t sx = base_x + (x * src_tile_w) / target_res;
            const size_t src_idx = (static_cast<size_t>(sy) * static_cast<size_t>(items_atlas->width) +
                                    static_cast<size_t>(sx)) * 4u;
            const size_t dst_idx = (static_cast<size_t>(y) * static_cast<size_t>(target_res) +
                                    static_cast<size_t>(x)) * 4u;
            std::memcpy(out_rgba.data() + dst_idx, items_atlas->pixels + src_idx, 4u);
        }
    }
}

void step_compass(as_fx_state& fx, float compass_angle_rad, bool is_nether) {
    const int32_t n = fx.tile_res;
    auto& dst = fx.rgba_frames[AS_FX_COMPASS];
    dst = fx.compass_base_rgba;

    const double target = is_nether
        ? static_cast<double>(detail::fx_next_float(fx.rng_state)) * kTwoPi
        : static_cast<double>(compass_angle_rad);

    double diff = target - fx.compass_angle;
    while (diff < -kPi) diff += kTwoPi;
    while (diff >= kPi) diff -= kTwoPi;
    diff = std::clamp(diff, -1.0, 1.0);

    fx.compass_angle_delta += diff * 0.1;
    fx.compass_angle_delta *= 0.8;
    fx.compass_angle += fx.compass_angle_delta;

    const double sin_a = std::sin(fx.compass_angle);
    const double cos_a = std::cos(fx.compass_angle);
    const double scale = static_cast<double>(n) / 16.0;
    const double cx    = 8.5 * scale;
    const double cy    = 7.5 * scale;

    auto plot = [&](int32_t px, int32_t py, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (px < 0 || py < 0 || px >= n || py >= n) return;
        const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(n) + static_cast<size_t>(px)) * 4u;
        dst[idx + 0u] = r;
        dst[idx + 1u] = g;
        dst[idx + 2u] = b;
        dst[idx + 3u] = a;
    };

    const int32_t bar_steps = std::max<int32_t>(4, static_cast<int32_t>(std::lround(4.0 * scale)));
    for (int32_t j = -bar_steps; j <= bar_steps; ++j) {
        const double step = static_cast<double>(j) * 0.3;
        const int32_t px = static_cast<int32_t>(cx + cos_a * step);
        const int32_t py = static_cast<int32_t>(cy - sin_a * step * 0.3);
        plot(px, py, 100u, 100u, 100u, 255u);
    }

    const int32_t tail_steps = std::max<int32_t>(8, static_cast<int32_t>(std::lround(8.0 * scale)));
    const int32_t tip_steps  = std::max<int32_t>(16, static_cast<int32_t>(std::lround(16.0 * scale)));
    for (int32_t j = -tail_steps; j <= tip_steps; ++j) {
        const double step = static_cast<double>(j) * 0.3;
        const int32_t px = static_cast<int32_t>(cx + sin_a * step);
        const int32_t py = static_cast<int32_t>(cy + cos_a * step * 0.3);
        if (j >= 0) {
            plot(px, py, 255u, 20u, 20u, 255u);
        } else {
            plot(px, py, 100u, 100u, 100u, 255u);
        }
    }
}

void step_clock(as_fx_state& fx, float celestial_angle, bool is_nether) {
    const int32_t n = fx.tile_res;
    auto& dst = fx.rgba_frames[AS_FX_CLOCK];
    dst = fx.clock_base_rgba;

    const double target = is_nether
        ? static_cast<double>(detail::fx_next_float(fx.rng_state))
        : static_cast<double>(celestial_angle);

    double diff = target - fx.clock_angle;
    while (diff < -0.5) diff += 1.0;
    while (diff >= 0.5) diff -= 1.0;
    diff = std::clamp(diff, -0.1, 0.1);

    fx.clock_angle_delta += diff * 0.1;
    fx.clock_angle_delta *= 0.8;
    fx.clock_angle += fx.clock_angle_delta;

    if (fx.clock_dial_rgba.empty() || fx.clock_dial_w <= 0 || fx.clock_dial_h <= 0) {
        return;
    }

    const double sin_a = std::sin(fx.clock_angle * kTwoPi);
    const double cos_a = std::cos(fx.clock_angle * kTwoPi);
    const double inv_n = 1.0 / static_cast<double>(n);

    for (int32_t y = 0; y < n; ++y) {
        for (int32_t x = 0; x < n; ++x) {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(n) + static_cast<size_t>(x)) * 4u;
            const uint8_t r  = fx.clock_base_rgba[idx + 0u];
            const uint8_t g  = fx.clock_base_rgba[idx + 1u];
            const uint8_t b  = fx.clock_base_rgba[idx + 2u];
            const uint8_t a  = fx.clock_base_rgba[idx + 3u];

            // Beta 1.7.3 magenta mask pixels (R == B, G == 0) are replaced by the rotating dial
            if (r == b && g == 0u && b > 0u) {
                const double u = (static_cast<double>(x) * inv_n - 0.5);
                const double v = (static_cast<double>(y) * inv_n - 0.5);

                const double rot_u = -(u * sin_a + v * cos_a) + 0.5;
                const double rot_v =  (u * cos_a - v * sin_a) + 0.5;

                int32_t dx = static_cast<int32_t>(std::floor(rot_u * fx.clock_dial_w)) % fx.clock_dial_w;
                int32_t dy = static_cast<int32_t>(std::floor(rot_v * fx.clock_dial_h)) % fx.clock_dial_h;
                if (dx < 0) dx += fx.clock_dial_w;
                if (dy < 0) dy += fx.clock_dial_h;

                const size_t dial_idx = (static_cast<size_t>(dy) * static_cast<size_t>(fx.clock_dial_w) +
                                         static_cast<size_t>(dx)) * 4u;
                const uint32_t shade = r;
                dst[idx + 0u] = static_cast<uint8_t>((static_cast<uint32_t>(fx.clock_dial_rgba[dial_idx + 0u]) * shade) / 255u);
                dst[idx + 1u] = static_cast<uint8_t>((static_cast<uint32_t>(fx.clock_dial_rgba[dial_idx + 1u]) * shade) / 255u);
                dst[idx + 2u] = static_cast<uint8_t>((static_cast<uint32_t>(fx.clock_dial_rgba[dial_idx + 2u]) * shade) / 255u);
                dst[idx + 3u] = a;
            }
        }
    }
}

} // namespace

as_fx_state* fx_create(const as_image* items_atlas, const as_image* dial_image, int32_t tile_resolution) {
    clear_error();
    const int32_t res = (tile_resolution > 0) ? tile_resolution : 16;
    if (res > 256) {
        set_error("FX tile resolution exceeds maximum supported size (256)");
        return nullptr;
    }

    auto fx = std::make_unique<as_fx_state>();
    fx->tile_res = res;

    const size_t cell_count = static_cast<size_t>(res) * static_cast<size_t>(res);
    const size_t fire_count = static_cast<size_t>(res) * static_cast<size_t>(res + 4);

    fx->water_still_cur.assign(cell_count, 0.0f);
    fx->water_still_next.assign(cell_count, 0.0f);
    fx->water_still_heat.assign(cell_count, 0.0f);
    fx->water_still_heat_d.assign(cell_count, 0.0f);

    fx->water_flow_cur.assign(cell_count, 0.0f);
    fx->water_flow_next.assign(cell_count, 0.0f);
    fx->water_flow_heat.assign(cell_count, 0.0f);
    fx->water_flow_heat_d.assign(cell_count, 0.0f);

    fx->lava_still_cur.assign(cell_count, 0.0f);
    fx->lava_still_next.assign(cell_count, 0.0f);
    fx->lava_still_heat.assign(cell_count, 0.0f);
    fx->lava_still_heat_d.assign(cell_count, 0.0f);

    fx->lava_flow_cur.assign(cell_count, 0.0f);
    fx->lava_flow_next.assign(cell_count, 0.0f);
    fx->lava_flow_heat.assign(cell_count, 0.0f);
    fx->lava_flow_heat_d.assign(cell_count, 0.0f);

    fx->fire0_cur.assign(fire_count, 0.0f);
    fx->fire0_next.assign(fire_count, 0.0f);
    fx->fire1_cur.assign(fire_count, 0.0f);
    fx->fire1_next.assign(fire_count, 0.0f);

    for (auto& buf : fx->rgba_frames) {
        buf.assign(cell_count * 4u, 0u);
    }

    detail::fx_init_portal_frames(*fx);

    copy_item_tile_resampled(items_atlas, kFxSlots[AS_FX_COMPASS].tile_index, res, fx->compass_base_rgba);
    copy_item_tile_resampled(items_atlas, kFxSlots[AS_FX_CLOCK].tile_index,   res, fx->clock_base_rgba);

    if (dial_image && dial_image->pixels && dial_image->width > 0 && dial_image->height > 0) {
        const size_t dial_bytes = static_cast<size_t>(dial_image->width) *
                                  static_cast<size_t>(dial_image->height) * 4u;
        fx->clock_dial_rgba.assign(dial_image->pixels, dial_image->pixels + dial_bytes);
        fx->clock_dial_w = dial_image->width;
        fx->clock_dial_h = dial_image->height;
    }

    // Run one initial tick so every effect starts with valid RGBA pixels
    fx_step(fx.get(), 0.0f, 0.0f, false);
    return fx.release();
}

void fx_destroy(as_fx_state* fx) {
    delete fx;
}

void fx_step(as_fx_state* fx, float compass_angle_rad, float celestial_angle, bool is_nether) {
    if (!fx) return;
    detail::fx_step_water_still(*fx);
    detail::fx_step_water_flow(*fx);
    detail::fx_step_lava(*fx);
    detail::fx_step_fire_and_portal(*fx);
    step_compass(*fx, compass_angle_rad, is_nether);
    step_clock(*fx, celestial_angle, is_nether);
}

bool fx_get_frame(const as_fx_state* fx, as_fx_kind kind, as_fx_frame& out_frame) {
    clear_error();
    out_frame = as_fx_frame{};

    if (!fx) {
        set_error("FX state handle is null");
        return false;
    }
    if (kind < 0 || kind >= AS_FX_COUNT) {
        set_error("Invalid FX kind");
        return false;
    }

    const auto& slot = kFxSlots[static_cast<size_t>(kind)];
    out_frame.pixels        = fx->rgba_frames[static_cast<size_t>(kind)].data();
    out_frame.width         = fx->tile_res;
    out_frame.height        = fx->tile_res;
    out_frame.tile_index    = slot.tile_index;
    out_frame.tile_span     = slot.tile_span;
    out_frame.is_item_atlas = slot.is_item_atlas;
    return true;
}

bool fx_blit_to_image(const as_fx_state* fx, as_fx_kind kind, as_image& dst_atlas) {
    clear_error();
    as_fx_frame frame{};
    if (!fx_get_frame(fx, kind, frame)) {
        return false;
    }
    if (!dst_atlas.pixels || dst_atlas.width < 16 || dst_atlas.height < 16) {
        set_error("Destination atlas image is invalid");
        return false;
    }

    const int32_t tile_w = dst_atlas.width / 16;
    const int32_t tile_h = dst_atlas.height / 16;
    const int32_t col    = frame.tile_index % 16;
    const int32_t row    = frame.tile_index / 16;

    if (col + frame.tile_span > 16 || row + frame.tile_span > 16) {
        set_error("FX tile span exceeds destination atlas bounds");
        return false;
    }

    for (int32_t sy_tile = 0; sy_tile < frame.tile_span; ++sy_tile) {
        for (int32_t sx_tile = 0; sx_tile < frame.tile_span; ++sx_tile) {
            const int32_t base_x = (col + sx_tile) * tile_w;
            const int32_t base_y = (row + sy_tile) * tile_h;

            for (int32_t y = 0; y < tile_h; ++y) {
                const int32_t fy = (y * frame.height) / tile_h;
                for (int32_t x = 0; x < tile_w; ++x) {
                    const int32_t fx_x = (x * frame.width) / tile_w;
                    const size_t src_idx = (static_cast<size_t>(fy) * static_cast<size_t>(frame.width) +
                                            static_cast<size_t>(fx_x)) * 4u;
                    const size_t dst_idx = (static_cast<size_t>(base_y + y) * static_cast<size_t>(dst_atlas.width) +
                                            static_cast<size_t>(base_x + x)) * 4u;
                    std::memcpy(dst_atlas.pixels + dst_idx, frame.pixels + src_idx, 4u);
                }
            }
        }
    }

    return true;
}

} // namespace as
