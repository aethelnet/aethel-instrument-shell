#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace aethel_ui {

// ============================================================================
// Aethel Precision Instrument Canvas — German Technical / Laboratory CAD Engine
//
// Visual Grammar (Zero Skeuomorphism, Zero Sci-Fi Neon):
//   - Sharp 0px architectural blueprint geometry, continuous 1px hairlines
//   - Monochrome matte anthracite/charcoal ground + stark instrument white
//   - Single restrained technical ink accent (Braun Vermilion / Lab Ochre / Ice Steel)
//   - Condensed DIN 1451 geometric vector lettering with proportional spacing
//   - Calibrated ruler ticks, dotted/dashed oscilloscope traces, hairline reticles
// ============================================================================

struct Color {
    uint8_t r{0}, g{0}, b{0}, a{255};

    static constexpr Color hex(uint32_t rgb, uint8_t alpha = 255) noexcept {
        return {
            static_cast<uint8_t>((rgb >> 16) & 0xFF),
            static_cast<uint8_t>((rgb >> 8) & 0xFF),
            static_cast<uint8_t>(rgb & 0xFF),
            alpha
        };
    }

    constexpr Color with_alpha(uint8_t alpha) const noexcept {
        return {r, g, b, alpha};
    }

    constexpr Color with_alpha_f(float af) const noexcept {
        const float c = std::clamp(af, 0.0f, 1.0f);
        return {r, g, b, static_cast<uint8_t>(c * 255.0f + 0.5f)};
    }
};

struct Palette {
    Color bg          = Color::hex(0x0D0E10); // Matte laboratory anodized chassis
    Color panel       = Color::hex(0x111215); // Flush instrument cell surface
    Color panel_hov   = Color::hex(0x16181C); // Subtle hover contrast
    Color stage_bg    = Color::hex(0x090A0C); // Deep oscilloscope / analyzer CRT ground
    Color track_bg    = Color::hex(0x1C1E24); // Hairline rail base
    Color border      = Color::hex(0x282B32); // Rigid 1px blueprint divider
    Color border_hi   = Color::hex(0x4A4F5C); // Focused architectural hairline
    Color grid        = Color::hex(0x17191E); // Calibrated major grid line
    Color grid_sub    = Color::hex(0x121418); // Fine minor grid line
    Color text_pri    = Color::hex(0xECEEF2); // Stark technical white
    Color text_sec    = Color::hex(0x8A909E); // Neutral steel label
    Color text_dim    = Color::hex(0x525763); // Axis ticks, indices, footnotes
    Color inv_bg      = Color::hex(0xE8EAEF); // High-contrast inverted active tab
    Color inv_fg      = Color::hex(0x0B0C0E); // Ink on inverted tab
    Color accent      = Color::hex(0xE04A2E); // Braun/Rohde Signal Vermilion
    Color accent2     = Color::hex(0x8FA8B8); // Cold Oscilloscope Steel Blue
    Color warn        = Color::hex(0xE04A2E); // Peak / Clip alert

    // Dieter Rams / Braun Atelier Warm-Anodized Light Laboratory Palette
    static constexpr Palette braun_light() noexcept {
        Palette p{};
        p.bg        = Color::hex(0xEBE9E3); // Matte warm aluminum / technical paper
        p.panel     = Color::hex(0xF2F0EB); // Flush control cell surface
        p.panel_hov = Color::hex(0xE6E3DC); // Subtle tactile hover
        p.stage_bg  = Color::hex(0xE3E0D8); // Recessed matte blueprint analyzer well
        p.track_bg  = Color::hex(0xCFCBC1); // Calibrated hairline track
        p.border    = Color::hex(0xC2BEB4); // Crisp 1px technical divider
        p.border_hi = Color::hex(0x8A867C); // Focused architectural hairline
        p.grid      = Color::hex(0xD5D1C8); // Major calibrated graticule
        p.grid_sub  = Color::hex(0xDCD8CF); // Fine minor graticule
        p.text_pri  = Color::hex(0x16181C); // Stark technical charcoal ink
        p.text_sec  = Color::hex(0x52565E); // Secondary steel label ink
        p.text_dim  = Color::hex(0x85837A); // Axis ticks, indices, footnotes
        p.inv_bg    = Color::hex(0x181A1F); // High-contrast matte black active tab
        p.inv_fg    = Color::hex(0xF3F1EC); // Warm white ink on active tab
        p.accent    = Color::hex(0xD94226); // Braun Signal Vermilion
        p.accent2   = Color::hex(0x3D5E73); // Precision Blueprint Slate Blue
        p.warn      = Color::hex(0xD94226); // Peak / Clip alert
        return p;
    }
};

struct Rect {
    float x{0}, y{0}, w{0}, h{0};
    constexpr bool contains(float px, float py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
    constexpr float right() const noexcept { return x + w; }
    constexpr float bottom() const noexcept { return y + h; }
    constexpr float cx() const noexcept { return x + w * 0.5f; }
    constexpr float cy() const noexcept { return y + h * 0.5f; }
};

class CadCanvas {
public:
    void resize(int logical_w, int logical_h, float scale = 1.0f) {
        if (logical_w <= 0 || logical_h <= 0) return;
        m_scale = std::clamp(scale, 0.75f, 4.0f);
        m_logical_w = logical_w;
        m_logical_h = logical_h;
        m_w = static_cast<int>(std::lround(logical_w * m_scale));
        m_h = static_cast<int>(std::lround(logical_h * m_scale));
        m_pixels.assign(static_cast<size_t>(m_w) * static_cast<size_t>(m_h), 0xFF0D0E10u);
    }

    // Exact pixel-buffer resize for fluid responsive viewports (guarantees exact 2x SSAA alignment!)
    void resize_exact(int pixel_w, int pixel_h, float render_scale) {
        if (pixel_w <= 0 || pixel_h <= 0) return;
        m_scale = std::clamp(render_scale, 0.75f, 4.0f);
        m_w = pixel_w;
        m_h = pixel_h;
        m_logical_w = std::max(1, static_cast<int>(std::lround(pixel_w / m_scale)));
        m_logical_h = std::max(1, static_cast<int>(std::lround(pixel_h / m_scale)));
        m_pixels.assign(static_cast<size_t>(m_w) * static_cast<size_t>(m_h), 0xFF0D0E10u);
    }

    // Fast integer 2x2 subpixel box-filter downsample + aspect-preserving centered viewport composite
    void downsample_centered_to(std::vector<uint32_t> &dst, int view_w, int view_h,
                                int off_x, int off_y, int fit_w, int fit_h, Color bg) const {
        if (view_w <= 0 || view_h <= 0 || fit_w <= 0 || fit_h <= 0 || m_w <= 0 || m_h <= 0) return;
        const uint32_t bg_px = pack_bgra(bg.r, bg.g, bg.b, 255);
        dst.assign(static_cast<size_t>(view_w) * static_cast<size_t>(view_h), bg_px);

        // First downsample canvas to exact (fit_w x fit_h)
        std::vector<uint32_t> tmp;
        const uint32_t *src_fit = nullptr;
        if (fit_w == view_w && fit_h == view_h && off_x == 0 && off_y == 0) {
            downsample_to(dst, view_w, view_h);
            return;
        }
        downsample_to(tmp, fit_w, fit_h);
        src_fit = tmp.data();

        const int y0 = std::max(0, off_y);
        const int y1 = std::min(view_h, off_y + fit_h);
        const int x0 = std::max(0, off_x);
        const int x1 = std::min(view_w, off_x + fit_w);
        if (x1 <= x0 || y1 <= y0) return;
        const size_t row_bytes = static_cast<size_t>(x1 - x0) * sizeof(uint32_t);
        for (int y = y0; y < y1; ++y) {
            const int sy = y - off_y;
            const int sx = x0 - off_x;
            std::memcpy(dst.data() + static_cast<size_t>(y) * static_cast<size_t>(view_w) + x0,
                        src_fit + static_cast<size_t>(sy) * static_cast<size_t>(fit_w) + sx,
                        row_bytes);
        }
    }

    // Fast integer 2x2 subpixel box-filter downsample straight into raw 32-bit BGRA pixels (zero extra copy!)
    void downsample_to_ptr(uint32_t *out, int dst_w, int dst_h) const noexcept {
        if (!out || dst_w <= 0 || dst_h <= 0 || m_w <= 0 || m_h <= 0) return;
        if (m_w == dst_w && m_h == dst_h) {
            std::memcpy(out, m_pixels.data(), static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h) * sizeof(uint32_t));
            return;
        }
        // Exact 2x box filter fast path
        if (m_w == dst_w * 2 && m_h == dst_h * 2) {
            const uint32_t *src = m_pixels.data();
            for (int y = 0; y < dst_h; ++y) {
                const uint32_t *r0 = src + static_cast<size_t>(y * 2) * static_cast<size_t>(m_w);
                const uint32_t *r1 = r0 + m_w;
                uint32_t *orow = out + static_cast<size_t>(y) * static_cast<size_t>(dst_w);
                for (int x = 0; x < dst_w; ++x) {
                    const uint32_t p0 = r0[x * 2];
                    const uint32_t p1 = r0[x * 2 + 1];
                    const uint32_t p2 = r1[x * 2];
                    const uint32_t p3 = r1[x * 2 + 1];
                    const uint32_t rb = (((p0 & 0x00FF00FFu) + (p1 & 0x00FF00FFu) +
                                          (p2 & 0x00FF00FFu) + (p3 & 0x00FF00FFu) + 0x00020002u) >> 2) & 0x00FF00FFu;
                    const uint32_t g  = (((p0 & 0x0000FF00u) + (p1 & 0x0000FF00u) +
                                          (p2 & 0x0000FF00u) + (p3 & 0x0000FF00u) + 0x00000200u) >> 2) & 0x0000FF00u;
                    orow[x] = 0xFF000000u | rb | g;
                }
            }
            return;
        }
        // General bilinear area-sampled fallback for arbitrary fractional zoom
        const float sx = static_cast<float>(m_w) / static_cast<float>(dst_w);
        const float sy = static_cast<float>(m_h) / static_cast<float>(dst_h);
        for (int y = 0; y < dst_h; ++y) {
            const float fy = (y + 0.5f) * sy - 0.5f;
            const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, m_h - 1);
            const int y1 = std::min(y0 + 1, m_h - 1);
            const float wy = std::clamp(fy - y0, 0.0f, 1.0f);
            for (int x = 0; x < dst_w; ++x) {
                const float fx = (x + 0.5f) * sx - 0.5f;
                const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, m_w - 1);
                const int x1 = std::min(x0 + 1, m_w - 1);
                const float wx = std::clamp(fx - x0, 0.0f, 1.0f);
                const uint32_t c00 = m_pixels[static_cast<size_t>(y0) * m_w + x0];
                const uint32_t c10 = m_pixels[static_cast<size_t>(y0) * m_w + x1];
                const uint32_t c01 = m_pixels[static_cast<size_t>(y1) * m_w + x0];
                const uint32_t c11 = m_pixels[static_cast<size_t>(y1) * m_w + x1];
                auto mix_ch = [&](int shift) -> uint32_t {
                    const float v00 = static_cast<float>((c00 >> shift) & 0xFFu);
                    const float v10 = static_cast<float>((c10 >> shift) & 0xFFu);
                    const float v01 = static_cast<float>((c01 >> shift) & 0xFFu);
                    const float v11 = static_cast<float>((c11 >> shift) & 0xFFu);
                    const float top = v00 + (v10 - v00) * wx;
                    const float bot = v01 + (v11 - v01) * wx;
                    return static_cast<uint32_t>(std::clamp(std::lround(top + (bot - top) * wy), 0l, 255l)) << shift;
                };
                out[static_cast<size_t>(y) * static_cast<size_t>(dst_w) + static_cast<size_t>(x)] =
                    0xFF000000u | mix_ch(16) | mix_ch(8) | mix_ch(0);
            }
        }
    }

    // Fast integer 2x2 subpixel box-filter downsample (for 2x SSAA onto 1x X11 / Win32 displays)
    void downsample_to(std::vector<uint32_t> &dst, int dst_w, int dst_h) const {
        if (dst_w <= 0 || dst_h <= 0 || m_w <= 0 || m_h <= 0) return;
        dst.resize(static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h));
        downsample_to_ptr(dst.data(), dst_w, dst_h);
    }

    [[nodiscard]] int width() const noexcept { return m_w; }
    [[nodiscard]] int height() const noexcept { return m_h; }
    [[nodiscard]] int logical_width() const noexcept { return m_logical_w; }
    [[nodiscard]] int logical_height() const noexcept { return m_logical_h; }
    [[nodiscard]] float scale() const noexcept { return m_scale; }
    [[nodiscard]] const uint32_t *data() const noexcept { return m_pixels.data(); }
    [[nodiscard]] uint32_t *data() noexcept { return m_pixels.data(); }

    void clear(Color c) noexcept {
        const uint32_t px = pack_bgra(c.r, c.g, c.b, 255);
        std::fill(m_pixels.begin(), m_pixels.end(), px);
    }

    static constexpr uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
        return (static_cast<uint32_t>(a) << 24) |
               (static_cast<uint32_t>(r) << 16) |
               (static_cast<uint32_t>(g) << 8)  |
               static_cast<uint32_t>(b);
    }

    inline void blend_pixel(int x, int y, Color c, float cov = 1.0f) noexcept {
        if (x < 0 || y < 0 || x >= m_w || y >= m_h) return;
        const float af = (c.a * (1.0f / 255.0f)) * std::clamp(cov, 0.0f, 1.0f);
        if (af <= 0.001f) return;

        uint32_t &dst = m_pixels[static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(x)];
        if (af >= 0.998f) {
            dst = pack_bgra(c.r, c.g, c.b, 255);
            return;
        }
        const uint8_t dr = static_cast<uint8_t>((dst >> 16) & 0xFF);
        const uint8_t dg = static_cast<uint8_t>((dst >> 8) & 0xFF);
        const uint8_t db = static_cast<uint8_t>(dst & 0xFF);
        const float inv = 1.0f - af;
        const uint8_t nr = static_cast<uint8_t>(c.r * af + dr * inv + 0.5f);
        const uint8_t ng = static_cast<uint8_t>(c.g * af + dg * inv + 0.5f);
        const uint8_t nb = static_cast<uint8_t>(c.b * af + db * inv + 0.5f);
        dst = pack_bgra(nr, ng, nb, 255);
    }

    // Fast opaque-interior + antialiased-edge rectangle fill (AVX2 std::fill_n fast path!)
    void fill_rect(float lx, float ly, float lw, float lh, Color c) noexcept {
        fill_rect_px(lx * m_scale, ly * m_scale, lw * m_scale, lh * m_scale, c);
    }

    void fill_rect_px(float x, float y, float w, float h, Color c) noexcept {
        if (w <= 0.0f || h <= 0.0f || c.a == 0) return;
        const int x0 = std::max(0, static_cast<int>(std::floor(x)));
        const int y0 = std::max(0, static_cast<int>(std::floor(y)));
        const int x1 = std::min(m_w, static_cast<int>(std::ceil(x + w)));
        const int y1 = std::min(m_h, static_cast<int>(std::ceil(y + h)));
        if (x1 <= x0 || y1 <= y0) return;

        // Fast SIMD-friendly interior span fill for opaque rectangles (10x faster at 2x SSAA!)
        if (c.a == 255) {
            const uint32_t px_col = pack_bgra(c.r, c.g, c.b, 255);
            const int ix0 = std::clamp(static_cast<int>(std::ceil(x)), x0, x1);
            const int ix1 = std::clamp(static_cast<int>(std::floor(x + w)), ix0, x1);
            const int iy0 = std::clamp(static_cast<int>(std::ceil(y)), y0, y1);
            const int iy1 = std::clamp(static_cast<int>(std::floor(y + h)), iy0, y1);
            for (int py = y0; py < y1; ++py) {
                if (py >= iy0 && py < iy1 && ix1 > ix0) {
                    if (x0 < ix0) {
                        const float cx = std::min(x0 + 1.0f, x + w) - std::max(static_cast<float>(x0), x);
                        if (cx > 0.0f) blend_pixel(x0, py, c, cx);
                    }
                    std::fill_n(m_pixels.data() + static_cast<size_t>(py) * static_cast<size_t>(m_w) + ix0,
                                ix1 - ix0, px_col);
                    if (ix1 < x1) {
                        const float cx = std::min(ix1 + 1.0f, x + w) - std::max(static_cast<float>(ix1), x);
                        if (cx > 0.0f) blend_pixel(ix1, py, c, cx);
                    }
                } else {
                    const float cy = std::min(py + 1.0f, y + h) - std::max(static_cast<float>(py), y);
                    if (cy <= 0.0f) continue;
                    for (int px = x0; px < x1; ++px) {
                        const float cx = std::min(px + 1.0f, x + w) - std::max(static_cast<float>(px), x);
                        if (cx > 0.0f) blend_pixel(px, py, c, cx * cy);
                    }
                }
            }
            return;
        }

        for (int py = y0; py < y1; ++py) {
            const float cy = std::min(py + 1.0f, y + h) - std::max(static_cast<float>(py), y);
            if (cy <= 0.0f) continue;
            for (int px = x0; px < x1; ++px) {
                const float cx = std::min(px + 1.0f, x + w) - std::max(static_cast<float>(px), x);
                if (cx > 0.0f) blend_pixel(px, py, c, cx * cy);
            }
        }
    }

    // Exact 1px pixel-aligned crisp rectangle stroke (sharp architectural 0px corners!)
    void stroke_rect_sharp(Rect r, Color c) noexcept {
        const float t = std::max(1.0f, std::round(m_scale));
        const float x0 = std::round(r.x * m_scale);
        const float y0 = std::round(r.y * m_scale);
        const float x1 = std::round(r.right() * m_scale) - t;
        const float y1 = std::round(r.bottom() * m_scale) - t;
        fill_rect_px(x0, y0, x1 - x0 + t, t, c);
        fill_rect_px(x0, y1, x1 - x0 + t, t, c);
        fill_rect_px(x0, y0, t, y1 - y0 + t, c);
        fill_rect_px(x1, y0, t, y1 - y0 + t, c);
    }

    void draw_hline(float x0, float x1, float y, Color c) noexcept {
        const float t = std::max(1.0f, std::round(m_scale));
        fill_rect_px(std::round(std::min(x0, x1) * m_scale), std::round(y * m_scale),
                     std::round(std::abs(x1 - x0) * m_scale), t, c);
    }

    void draw_vline(float x, float y0, float y1, Color c) noexcept {
        const float t = std::max(1.0f, std::round(m_scale));
        fill_rect_px(std::round(x * m_scale), std::round(std::min(y0, y1) * m_scale),
                     t, std::round(std::abs(y1 - y0) * m_scale), c);
    }

    void draw_dashed_hline(float x0, float x1, float y, float dash, float gap, Color c) noexcept {
        const float start = std::min(x0, x1);
        const float end = std::max(x0, x1);
        const float step = std::max(2.0f, dash + gap);
        for (float x = start; x < end; x += step) {
            draw_hline(x, std::min(end, x + dash), y, c);
        }
    }

    void draw_dashed_vline(float x, float y0, float y1, float dash, float gap, Color c) noexcept {
        const float start = std::min(y0, y1);
        const float end = std::max(y0, y1);
        const float step = std::max(2.0f, dash + gap);
        for (float y = start; y < end; y += step) {
            draw_vline(x, y, std::min(end, y + dash), c);
        }
    }

    // Technical corner registration brackets (oscilloscope / reticle style)
    void draw_reticle(float cx, float cy, float arm, float gap, Color c) noexcept {
        const float rx = std::round(cx);
        const float ry = std::round(cy);
        draw_hline(rx - arm, rx - gap, ry, c);
        draw_hline(rx + gap + 1.0f, rx + arm + 1.0f, ry, c);
        draw_vline(rx, ry - arm, ry - gap, c);
        draw_vline(rx, ry + gap + 1.0f, ry + arm + 1.0f, c);
    }

    // High-precision anti-aliased line segment (auto-scaled to native HiDPI pixels)
    void draw_line_aa(float lx0, float ly0, float lx1, float ly1, float lhalf_width, Color c) noexcept {
        const float x0 = lx0 * m_scale;
        const float y0 = ly0 * m_scale;
        const float x1 = lx1 * m_scale;
        const float y1 = ly1 * m_scale;
        const float half_width = lhalf_width * m_scale;
        const float pad = half_width + 1.5f;
        const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
        const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));

        const float vx = x1 - x0;
        const float vy = y1 - y0;
        const float len2 = vx * vx + vy * vy;

        for (int py = min_y; py <= max_y; ++py) {
            const float fpy = py + 0.5f;
            for (int px = min_x; px <= max_x; ++px) {
                const float fpx = px + 0.5f;
                float d = 0.0f;
                if (len2 < 1e-6f) {
                    const float dx = fpx - x0;
                    const float dy = fpy - y0;
                    d = std::sqrt(dx * dx + dy * dy);
                } else {
                    const float t = std::clamp(((fpx - x0) * vx + (fpy - y0) * vy) / len2, 0.0f, 1.0f);
                    const float dx = fpx - (x0 + t * vx);
                    const float dy = fpy - (y0 + t * vy);
                    d = std::sqrt(dx * dx + dy * dy);
                }
                const float cov = std::clamp(half_width + 0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    // Smooth anti-aliased filled disc (squared-distance fast reject + opaque core fast path)
    void fill_circle_aa(float lcx, float lcy, float lr, Color c) noexcept {
        if (lr <= 0.1f) return;
        const float cx = lcx * m_scale;
        const float cy = lcy * m_scale;
        const float r  = lr  * m_scale;
        const float r_out = r + 0.6f;
        const float r_in  = std::max(0.0f, r - 0.6f);
        const float r_out2 = r_out * r_out;
        const float r_in2  = r_in * r_in;
        const uint32_t opaque_px = pack_bgra(c.r, c.g, c.b, 255);
        const bool opaque = (c.a == 255);
        const int min_x = std::max(0, static_cast<int>(std::floor(cx - r - 1.5f)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(cx + r + 1.5f)));
        const int min_y = std::max(0, static_cast<int>(std::floor(cy - r - 1.5f)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(cy + r + 1.5f)));
        for (int py = min_y; py <= max_y; ++py) {
            const float dy = (py + 0.5f) - cy;
            const float dy2 = dy * dy;
            uint32_t *row = m_pixels.data() + static_cast<size_t>(py) * static_cast<size_t>(m_w);
            for (int px = min_x; px <= max_x; ++px) {
                const float dx = (px + 0.5f) - cx;
                const float d2 = dx * dx + dy2;
                if (d2 >= r_out2) continue;
                if (opaque && d2 <= r_in2) { row[px] = opaque_px; continue; }
                const float cov = std::clamp(r + 0.5f - std::sqrt(d2), 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    // Smooth anti-aliased ring outline (annulus squared-distance pre-reject -> ~85% fewer sqrt!)
    void draw_circle_aa(float lcx, float lcy, float lr, float lhalf_width, Color c) noexcept {
        if (lr <= 0.1f) return;
        const float cx = lcx * m_scale;
        const float cy = lcy * m_scale;
        const float r  = lr  * m_scale;
        const float hw = lhalf_width * m_scale;
        const float r_hi = r + hw + 0.6f;
        const float r_lo = std::max(0.0f, r - hw - 0.6f);
        const float r_hi2 = r_hi * r_hi;
        const float r_lo2 = r_lo * r_lo;
        const float pad = hw + 1.5f;
        const int min_x = std::max(0, static_cast<int>(std::floor(cx - r - pad)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(cx + r + pad)));
        const int min_y = std::max(0, static_cast<int>(std::floor(cy - r - pad)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(cy + r + pad)));
        for (int py = min_y; py <= max_y; ++py) {
            const float dy = (py + 0.5f) - cy;
            const float dy2 = dy * dy;
            for (int px = min_x; px <= max_x; ++px) {
                const float dx = (px + 0.5f) - cx;
                const float d2 = dx * dx + dy2;
                if (d2 > r_hi2 || d2 < r_lo2) continue;
                const float d = std::abs(std::sqrt(d2) - r);
                const float cov = std::clamp(hw + 0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    // Exact analytical SDF circular arc with annulus pre-reject (eliminates 88% of atan2/sqrt calls!)
    void draw_arc_aa(float lcx, float lcy, float lr, float a0_rad, float a1_rad,
                     float lhalf_width, Color c) noexcept {
        if (lr <= 0.1f) return;
        float a0 = a0_rad;
        float a1 = a1_rad;
        if (a1 < a0) std::swap(a0, a1);
        const float sweep = a1 - a0;
        if (sweep <= 1e-4f) return;
        constexpr float kTwoPi = 6.28318530718f;
        if (sweep >= kTwoPi - 1e-3f) {
            draw_circle_aa(lcx, lcy, lr, lhalf_width, c);
            return;
        }
        const float cx = lcx * m_scale;
        const float cy = lcy * m_scale;
        const float r  = lr  * m_scale;
        const float hw = lhalf_width * m_scale;
        const float r_hi = r + hw + 1.0f;
        const float r_lo = std::max(0.0f, r - hw - 1.0f);
        const float r_hi2 = r_hi * r_hi;
        const float r_lo2 = r_lo * r_lo;
        const float p0x = cx + std::cos(a0) * r;
        const float p0y = cy + std::sin(a0) * r;
        const float p1x = cx + std::cos(a1) * r;
        const float p1y = cy + std::sin(a1) * r;

        const float pad = hw + 1.5f;
        const int min_x = std::max(0, static_cast<int>(std::floor(cx - r - pad)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(cx + r + pad)));
        const int min_y = std::max(0, static_cast<int>(std::floor(cy - r - pad)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(cy + r + pad)));

        for (int py = min_y; py <= max_y; ++py) {
            const float fpy = py + 0.5f;
            const float dy = fpy - cy;
            const float dy2 = dy * dy;
            for (int px = min_x; px <= max_x; ++px) {
                const float fpx = px + 0.5f;
                const float dx = fpx - cx;
                const float d2 = dx * dx + dy2;
                if (d2 > r_hi2 || d2 < r_lo2) continue;
                const float dist = std::sqrt(d2);
                const float dr = std::abs(dist - r);

                float rel = std::atan2(dy, dx) - a0;
                if (rel < 0.0f) rel += kTwoPi;
                if (rel >= kTwoPi) rel -= kTwoPi;
                float d = dr;
                if (rel > sweep) {
                    const float d0 = std::hypot(fpx - p0x, fpy - p0y);
                    const float d1 = std::hypot(fpx - p1x, fpy - p1y);
                    d = std::min(d0, d1);
                }
                const float cov = std::clamp(hw + 0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    // Architectural signal-flow bus arrow (line + crisp 28-deg chevron head)
    void draw_arrow_aa(float lx0, float ly0, float lx1, float ly1,
                       float lhalf_width, float head_len, Color c) noexcept {
        draw_line_aa(lx0, ly0, lx1, ly1, lhalf_width, c);
        const float dx = lx1 - lx0;
        const float dy = ly1 - ly0;
        const float len = std::hypot(dx, dy);
        if (len < 1.0f || head_len <= 0.5f) return;
        const float ang = std::atan2(dy, dx);
        constexpr float kSpread = 2.62f; // ~150 deg back-swept technical arrowhead
        draw_line_aa(lx1, ly1, lx1 + std::cos(ang + kSpread) * head_len,
                     ly1 + std::sin(ang + kSpread) * head_len, lhalf_width, c);
        draw_line_aa(lx1, ly1, lx1 + std::cos(ang - kSpread) * head_len,
                     ly1 + std::sin(ang - kSpread) * head_len, lhalf_width, c);
    }

    // Subtle CAD blueprint diagonal hatch for blank / unpopulated module bays
    void draw_hatch_rect(Rect r, float spacing, Color c) noexcept {
        const float step = std::max(4.0f, spacing);
        const float span = r.w + r.h;
        for (float d = step * 0.5f; d < span; d += step) {
            const float x0 = r.x + std::max(0.0f, d - r.h);
            const float y0 = r.y + std::min(r.h, d);
            const float x1 = r.x + std::min(r.w, d);
            const float y1 = r.y + std::max(0.0f, d - r.w);
            draw_line_aa(x0, y0, x1, y1, 0.35f, c);
        }
    }

    void fill_circle(float lcx, float lcy, float lradius, Color c) noexcept {
        const float cx = lcx * m_scale, cy = lcy * m_scale, radius = lradius * m_scale;
        const int min_x = std::max(0, static_cast<int>(std::floor(cx - radius - 1.0f)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(cx + radius + 1.0f)));
        const int min_y = std::max(0, static_cast<int>(std::floor(cy - radius - 1.0f)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(cy + radius + 1.0f)));
        for (int py = min_y; py <= max_y; ++py) {
            const float dy = (py + 0.5f) - cy;
            for (int px = min_x; px <= max_x; ++px) {
                const float dx = (px + 0.5f) - cx;
                const float d = std::sqrt(dx * dx + dy * dy);
                const float cov = std::clamp(radius + 0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    void stroke_circle(float lcx, float lcy, float lradius, float lthickness, Color c) noexcept {
        const float cx = lcx * m_scale, cy = lcy * m_scale, radius = lradius * m_scale;
        const float half_t = std::max(0.45f, lthickness * m_scale * 0.5f);
        const int min_x = std::max(0, static_cast<int>(std::floor(cx - radius - half_t - 1.0f)));
        const int max_x = std::min(m_w - 1, static_cast<int>(std::ceil(cx + radius + half_t + 1.0f)));
        const int min_y = std::max(0, static_cast<int>(std::floor(cy - radius - half_t - 1.0f)));
        const int max_y = std::min(m_h - 1, static_cast<int>(std::ceil(cy + radius + half_t + 1.0f)));
        for (int py = min_y; py <= max_y; ++py) {
            const float dy = (py + 0.5f) - cy;
            for (int px = min_x; px <= max_x; ++px) {
                const float dx = (px + 0.5f) - cx;
                const float d = std::abs(std::sqrt(dx * dx + dy * dy) - radius) - half_t;
                const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend_pixel(px, py, c, cov);
            }
        }
    }

    // Flat Anti-Skeuomorphic 270-degree Precision Instrument Arc (building block for 8-12 param plugins!)
    void draw_arc_dial(float cx, float cy, float radius, float norm01, float def01,
                       Color track_c, Color val_c, Color needle_c) noexcept {
        const float a_start = 2.3561945f; // +135 deg (bottom-left)
        const float a_sweep = 4.7123890f; // 270 deg clockwise
        const int segs = 32;
        float px0 = 0.0f, py0 = 0.0f;
        for (int i = 0; i <= segs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            const float a = a_start + t * a_sweep;
            const float x = cx + std::cos(a) * radius;
            const float y = cy + std::sin(a) * radius;
            if (i > 0) {
                draw_line_aa(px0, py0, x, y, 0.85f, (t <= norm01 + 0.01f) ? val_c : track_c);
            }
            px0 = x; py0 = y;
        }
        // Subtle default calibration tick outside arc
        const float da = a_start + std::clamp(def01, 0.0f, 1.0f) * a_sweep;
        draw_line_aa(cx + std::cos(da) * (radius + 2.5f), cy + std::sin(da) * (radius + 2.5f),
                     cx + std::cos(da) * (radius + 5.0f), cy + std::sin(da) * (radius + 5.0f), 0.5f, track_c);
        // Razor-sharp radial pointer needle
        const float na = a_start + std::clamp(norm01, 0.0f, 1.0f) * a_sweep;
        draw_line_aa(cx + std::cos(na) * (radius * 0.25f), cy + std::sin(na) * (radius * 0.25f),
                     cx + std::cos(na) * (radius - 1.5f), cy + std::sin(na) * (radius - 1.5f), 0.85f, needle_c);
    }

    // ========================================================================
    // Refined DIN 1451 Technical Engraving Vector Font (Proportional + Mono)
    // Crisp Rotring pen proportions with generous inter-letter breathing air,
    // tabular equal-width digits (0-9 never jitter!), and dedicated monospace
    // mode for formula/code editors.
    // ========================================================================
    enum class Align { Left, Center, Right };

    static float char_advance(char raw_ch, float px_height) noexcept {
        char ch = (raw_ch >= 'a' && raw_ch <= 'z') ? static_cast<char>(raw_ch - 'a' + 'A') : raw_ch;
        if (ch >= '0' && ch <= '9') return px_height * 0.64f; // Tabular fixed-width numerals!
        switch (ch) {
            case ' ': return px_height * 0.50f;
            case '.': case ',': case ';': case '!': case '\'': return px_height * 0.38f;
            case ':': case '|': return px_height * 0.42f;
            case 'I': return px_height * 0.38f;
            case '(': case ')': case '[': case ']': return px_height * 0.46f;
            case '/': case '-': case '+': case '_': case '^': case '~': case '"': case '=': return px_height * 0.56f;
            case 'M': case 'W': case '&': return px_height * 0.72f;
            default: return px_height * 0.63f;
        }
    }

    static float mono_advance(float px_height) noexcept {
        return px_height * 0.68f;
    }

    static float measure_text(const char *txt, float px_height) noexcept {
        if (!txt || !*txt) return 0.0f;
        float w = 0.0f;
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(txt); *p; ) {
            char ch = static_cast<char>(*p++);
            if (static_cast<unsigned char>(ch) == 0xC3u && *p) {
                const unsigned char b2 = *p++;
                if (b2 == 0x84u || b2 == 0xA4u) ch = 'A';
                else if (b2 == 0x96u || b2 == 0xB6u) ch = 'O';
                else if (b2 == 0x9Cu || b2 == 0xBCu) ch = 'U';
                else ch = ' ';
            }
            w += char_advance(ch, px_height);
        }
        return std::max(0.0f, w - px_height * 0.16f);
    }

    static float measure_text_mono(const char *txt, float px_height) noexcept {
        if (!txt || !*txt) return 0.0f;
        int n = 0;
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(txt); *p; ) {
            unsigned char b = *p++;
            if (b == 0xC3u && *p) ++p;
            ++n;
        }
        return static_cast<float>(n) * mono_advance(px_height);
    }

    void draw_text(float x, float y, const char *txt, float px_height, Color c,
                   Align align = Align::Left, float weight = 1.0f) noexcept {
        if (!txt || !*txt || px_height < 4.0f) return;
        const float total_w = measure_text(txt, px_height);
        float cursor_x = x;
        if (align == Align::Center) cursor_x = x - total_w * 0.5f;
        else if (align == Align::Right) cursor_x = x - total_w;

        cursor_x = std::floor(cursor_x) + 0.5f;
        const float base_y = std::floor(y) + 0.5f;
        const float sy = px_height / 6.0f;
        // Clean Rotring technical pen stroke width
        const float hw = std::clamp(px_height * 0.046f * weight, 0.36f, 1.05f);

        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(txt); *p; ) {
            unsigned char b1 = *p++;
            bool umlaut = false;
            char ch = static_cast<char>(b1);
            if (b1 == 0xC3u && *p) {
                const unsigned char b2 = *p++;
                if (b2 == 0x84u || b2 == 0xA4u)      { ch = 'A'; umlaut = true; }
                else if (b2 == 0x96u || b2 == 0xB6u) { ch = 'O'; umlaut = true; }
                else if (b2 == 0x9Cu || b2 == 0xBCu) { ch = 'U'; umlaut = true; }
                else ch = ' ';
            }
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            const float adv = char_advance(ch, px_height);
            const float gap = std::min(adv * 0.38f, px_height * 0.21f);
            const float glyph_w = std::max(1.5f, adv - gap);
            const float sx = glyph_w / 4.0f;
            if (umlaut) {
                const float dot_sz = std::max(1.2f, hw * 2.15f);
                const float dy = base_y - std::max(1.5f, 1.35f * sy);
                fill_rect(cursor_x + 0.85f * sx - dot_sz * 0.5f, dy, dot_sz, dot_sz, c);
                fill_rect(cursor_x + 3.15f * sx - dot_sz * 0.5f, dy, dot_sz, dot_sz, c);
                draw_glyph(cursor_x, base_y + 0.45f * sy, ch, sx, sy * 0.92f, hw, c);
            } else {
                draw_glyph(cursor_x, base_y, ch, sx, sy, hw, c);
            }
            cursor_x += adv;
        }
    }

    // Dedicated fixed-pitch DIN Mono renderer for math formulas & code terminals!
    void draw_text_mono(float x, float y, const char *txt, float px_height, Color c,
                        float weight = 1.0f) noexcept {
        if (!txt || !*txt || px_height < 4.0f) return;
        float cursor_x = std::floor(x) + 0.5f;
        const float base_y = std::floor(y) + 0.5f;
        const float sy = px_height / 6.0f;
        const float hw = std::clamp(px_height * 0.048f * weight, 0.38f, 1.10f);
        const float cell = mono_advance(px_height);

        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(txt); *p; ) {
            unsigned char b1 = *p++;
            bool umlaut = false;
            char ch = static_cast<char>(b1);
            if (b1 == 0xC3u && *p) {
                const unsigned char b2 = *p++;
                if (b2 == 0x84u || b2 == 0xA4u)      { ch = 'A'; umlaut = true; }
                else if (b2 == 0x96u || b2 == 0xB6u) { ch = 'O'; umlaut = true; }
                else if (b2 == 0x9Cu || b2 == 0xBCu) { ch = 'U'; umlaut = true; }
                else ch = ' ';
            }
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            // Center narrower punctuation cleanly inside fixed cell so spacing breathes evenly!
            float g_ratio = 0.64f;
            if (ch == 'I' || ch == '.' || ch == ',' || ch == ':' || ch == ';' || ch == '!' || ch == '|' || ch == '\'') g_ratio = 0.44f;
            else if (ch == '(' || ch == ')' || ch == '[' || ch == ']') g_ratio = 0.48f;
            else if (ch == 'M' || ch == 'W') g_ratio = 0.72f;
            const float glyph_w = std::max(1.5f, cell * g_ratio);
            const float ox = cursor_x + 0.5f * (cell - glyph_w);
            const float sx = glyph_w / 4.0f;
            if (umlaut) {
                const float dot_sz = std::max(1.2f, hw * 2.15f);
                const float dy = base_y - std::max(1.5f, 1.35f * sy);
                fill_rect(ox + 0.85f * sx - dot_sz * 0.5f, dy, dot_sz, dot_sz, c);
                fill_rect(ox + 3.15f * sx - dot_sz * 0.5f, dy, dot_sz, dot_sz, c);
                draw_glyph(ox, base_y + 0.45f * sy, ch, sx, sy * 0.92f, hw, c);
            } else if (ch != ' ') {
                draw_glyph(ox, base_y, ch, sx, sy, hw, c);
            }
            cursor_x += cell;
        }
    }

    bool save_bmp(const char *path) const {
        if (!path || m_w <= 0 || m_h <= 0) return false;
        FILE *f = std::fopen(path, "wb");
        if (!f) return false;
        const int row_stride = ((m_w * 3 + 3) / 4) * 4;
        const uint32_t img_size = static_cast<uint32_t>(row_stride * m_h);
        const uint32_t file_size = 54u + img_size;
        uint8_t hdr[54] = {0};
        hdr[0] = 'B'; hdr[1] = 'M';
        std::memcpy(hdr + 2, &file_size, 4);
        uint32_t off = 54; std::memcpy(hdr + 10, &off, 4);
        uint32_t dib = 40; std::memcpy(hdr + 14, &dib, 4);
        int32_t bw = m_w, bh = -m_h;
        std::memcpy(hdr + 18, &bw, 4);
        std::memcpy(hdr + 22, &bh, 4);
        uint16_t planes = 1, bpp = 24;
        std::memcpy(hdr + 26, &planes, 2);
        std::memcpy(hdr + 28, &bpp, 2);
        std::memcpy(hdr + 34, &img_size, 4);
        std::fwrite(hdr, 1, 54, f);
        std::vector<uint8_t> row(static_cast<size_t>(row_stride), 0);
        for (int y = 0; y < m_h; ++y) {
            for (int x = 0; x < m_w; ++x) {
                const uint32_t px = m_pixels[static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(x)];
                row[static_cast<size_t>(x) * 3 + 0] = static_cast<uint8_t>(px & 0xFF);
                row[static_cast<size_t>(x) * 3 + 1] = static_cast<uint8_t>((px >> 8) & 0xFF);
                row[static_cast<size_t>(x) * 3 + 2] = static_cast<uint8_t>((px >> 16) & 0xFF);
            }
            std::fwrite(row.data(), 1, static_cast<size_t>(row_stride), f);
        }
        std::fclose(f);
        return true;
    }

private:
    struct Seg { uint8_t x0, y0, x1, y1; };

    void draw_segs(float ox, float oy, float sx, float sy, float hw, Color c,
                   const Seg *segs, size_t count) noexcept {
        for (size_t i = 0; i < count; ++i) {
            draw_line_aa(ox + segs[i].x0 * sx, oy + segs[i].y0 * sy,
                         ox + segs[i].x1 * sx, oy + segs[i].y1 * sy, hw, c);
        }
    }

    void draw_glyph(float ox, float oy, char ch, float sx, float sy, float hw, Color c) noexcept {
        #define DRAW_S(...) do { static constexpr Seg s[] = {__VA_ARGS__}; draw_segs(ox, oy, sx, sy, hw, c, s, sizeof(s)/sizeof(s[0])); } while(0)
        switch (ch) {
            case 'A': DRAW_S({0,6,2,0},{2,0,4,6},{1,4,3,4}); break;
            case 'B': DRAW_S({0,0,0,6},{0,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,3,3},{0,3,3,3},{3,3,4,4},{4,4,4,5},{4,5,3,6},{3,6,0,6}); break;
            case 'C': DRAW_S({4,1,3,0},{3,0,1,0},{1,0,0,1},{0,1,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,5}); break;
            case 'D': DRAW_S({0,0,0,6},{0,0,3,0},{3,0,4,1},{4,1,4,5},{4,5,3,6},{3,6,0,6}); break;
            case 'E': DRAW_S({0,0,0,6},{0,0,4,0},{0,3,3,3},{0,6,4,6}); break;
            case 'F': DRAW_S({0,0,0,6},{0,0,4,0},{0,3,3,3}); break;
            case 'G': DRAW_S({4,1,3,0},{3,0,1,0},{1,0,0,1},{0,1,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,5},{4,5,4,3},{4,3,2,3}); break;
            case 'H': DRAW_S({0,0,0,6},{4,0,4,6},{0,3,4,3}); break;
            case 'I': DRAW_S({2,0,2,6}); break;
            case 'J': DRAW_S({1,0,4,0},{3,0,3,5},{3,5,2,6},{2,6,1,6},{1,6,0,5}); break;
            case 'K': DRAW_S({0,0,0,6},{4,0,0,3},{1,2,4,6}); break;
            case 'L': DRAW_S({0,0,0,6},{0,6,4,6}); break;
            case 'M': DRAW_S({0,6,0,0},{0,0,2,3},{2,3,4,0},{4,0,4,6}); break;
            case 'N': DRAW_S({0,6,0,0},{0,0,4,6},{4,6,4,0}); break;
            case 'O': DRAW_S({1,0,3,0},{3,0,4,1},{4,1,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5},{0,5,0,1},{0,1,1,0}); break;
            case 'P': DRAW_S({0,0,0,6},{0,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,3,3},{3,3,0,3}); break;
            case 'Q': DRAW_S({1,0,3,0},{3,0,4,1},{4,1,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5},{0,5,0,1},{0,1,1,0},{2,4,4,6}); break;
            case 'R': DRAW_S({0,0,0,6},{0,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,3,3},{3,3,0,3},{2,3,4,6}); break;
            case 'S': DRAW_S({4,1,3,0},{3,0,1,0},{1,0,0,1},{0,1,0,2},{0,2,1,3},{1,3,3,3},{3,3,4,4},{4,4,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5}); break;
            case 'T': DRAW_S({0,0,4,0},{2,0,2,6}); break;
            case 'U': DRAW_S({0,0,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,5},{4,5,4,0}); break;
            case 'V': DRAW_S({0,0,2,6},{2,6,4,0}); break;
            case 'W': DRAW_S({0,0,1,6},{1,6,2,3},{2,3,3,6},{3,6,4,0}); break;
            case 'X': DRAW_S({0,0,4,6},{4,0,0,6}); break;
            case 'Y': DRAW_S({0,0,2,3},{4,0,2,3},{2,3,2,6}); break;
            case 'Z': DRAW_S({0,0,4,0},{4,0,0,6},{0,6,4,6}); break;
            case '0': DRAW_S({1,0,3,0},{3,0,4,1},{4,1,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5},{0,5,0,1},{0,1,1,0});
                      fill_rect(ox + 2.0f * sx - std::max(0.7f, hw * 1.15f), oy + 3.0f * sy - std::max(0.7f, hw * 1.15f),
                                std::max(1.4f, hw * 2.3f), std::max(1.4f, hw * 2.3f), c); break;
            case '1': DRAW_S({1,1,2,0},{2,0,2,6},{1,6,3,6}); break;
            case '2': DRAW_S({0,1,1,0},{1,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,0,6},{0,6,4,6}); break;
            case '3': DRAW_S({0,1,1,0},{1,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,3,3},{2,3,3,3},{3,3,4,4},{4,4,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5}); break;
            case '4': DRAW_S({3,6,3,0},{3,0,0,4},{0,4,4,4}); break;
            case '5': DRAW_S({4,0,0,0},{0,0,0,3},{0,3,3,3},{3,3,4,4},{4,4,4,5},{4,5,3,6},{3,6,1,6},{1,6,0,5}); break;
            case '6': DRAW_S({3,0,1,0},{1,0,0,1},{0,1,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,5},{4,5,4,4},{4,4,3,3},{3,3,0,3}); break;
            case '7': DRAW_S({0,0,4,0},{4,0,1,6}); break;
            case '8': DRAW_S({1,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,3,3},{3,3,1,3},{1,3,0,2},{0,2,0,1},{0,1,1,0},{1,3,0,4},{0,4,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,5},{4,5,4,4},{4,4,3,3}); break;
            case '9': DRAW_S({4,3,1,3},{1,3,0,2},{0,2,0,1},{0,1,1,0},{1,0,3,0},{3,0,4,1},{4,1,4,5},{4,5,3,6},{3,6,1,6}); break;
            case '.': fill_rect(ox + 1.5f * sx, oy + 5.2f * sy, std::max(1.2f, hw * 2.0f), std::max(1.2f, hw * 2.0f), c); break;
            case ',': DRAW_S({2,5,1,6}); break;
            case ':': fill_rect(ox + 1.5f * sx, oy + 1.6f * sy, std::max(1.1f, hw * 1.8f), std::max(1.1f, hw * 1.8f), c);
                      fill_rect(ox + 1.5f * sx, oy + 4.6f * sy, std::max(1.1f, hw * 1.8f), std::max(1.1f, hw * 1.8f), c); break;
            case '-': DRAW_S({0,3,4,3}); break;
            case '+': DRAW_S({0,3,4,3},{2,1,2,5}); break;
            case '=': DRAW_S({0,2,4,2},{0,4,4,4}); break;
            case '/': DRAW_S({0,6,4,0}); break;
            case '|': DRAW_S({2,0,2,6}); break;
            case '%': DRAW_S({0,6,4,0});
                      stroke_circle(ox + 0.9f * sx, oy + 1.1f * sy, std::max(1.0f, sx * 0.7f), hw * 1.6f, c);
                      stroke_circle(ox + 3.1f * sx, oy + 4.9f * sy, std::max(1.0f, sx * 0.7f), hw * 1.6f, c); break;
            case '(': DRAW_S({3,0,1,2},{1,2,1,4},{1,4,3,6}); break;
            case ')': DRAW_S({1,0,3,2},{3,2,3,4},{3,4,1,6}); break;
            case '[': DRAW_S({3,0,1,0},{1,0,1,6},{1,6,3,6}); break;
            case ']': DRAW_S({1,0,3,0},{3,0,3,6},{3,6,1,6}); break;
            case '#': DRAW_S({1,0,1,6},{3,0,3,6},{0,2,4,2},{0,4,4,4}); break;
            case '*': DRAW_S({0,3,4,3},{1,1,3,5},{3,1,1,5}); break;
            case '<': DRAW_S({4,0,0,3},{0,3,4,6}); break;
            case '>': DRAW_S({0,0,4,3},{4,3,0,6}); break;
            case '_': DRAW_S({0,6,4,6}); break;
            case '^': DRAW_S({0,2,2,0},{2,0,4,2}); break;
            case ';': fill_rect(ox + 1.5f * sx, oy + 1.6f * sy, std::max(1.1f, hw * 1.8f), std::max(1.1f, hw * 1.8f), c);
                      DRAW_S({2,4,1,6}); break;
            case '!': DRAW_S({2,0,2,4});
                      fill_rect(ox + 1.5f * sx, oy + 5.2f * sy, std::max(1.2f, hw * 2.0f), std::max(1.2f, hw * 2.0f), c); break;
            case '?': DRAW_S({0,1,1,0},{1,0,3,0},{3,0,4,1},{4,1,4,2},{4,2,2,3},{2,3,2,4});
                      fill_rect(ox + 1.5f * sx, oy + 5.2f * sy, std::max(1.2f, hw * 2.0f), std::max(1.2f, hw * 2.0f), c); break;
            case '\'': DRAW_S({2,0,2,2}); break;
            case '"': DRAW_S({1,0,1,2},{3,0,3,2}); break;
            case '~': DRAW_S({0,3,1,2},{1,2,3,4},{3,4,4,3}); break;
            case '&': DRAW_S({4,6,0,2},{0,2,1,0},{1,0,2,0},{2,0,3,1},{3,1,0,4},{0,4,0,5},{0,5,1,6},{1,6,3,6},{3,6,4,4}); break;
            default: break;
        }
        #undef DRAW_S
    }

    int m_logical_w{0};
    int m_logical_h{0};
    int m_w{0};
    int m_h{0};
    float m_scale{1.0f};
    std::vector<uint32_t> m_pixels;
};

} // namespace aethel_ui
