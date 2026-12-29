#pragma once

#include "aethel_cad_canvas.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

namespace aethel_ui::widgets {

// ============================================================================
// 1. FftSpectrumWidget — Lock-Free Radix-2 Log-Frequency Spectrum Analyzer
//
// Audio thread calls push_stereo(l, r) (zero locks, zero allocs).
// UI thread calls update_and_draw(canvas, rect, palette, sample_rate).
// ============================================================================
template <int kFftSize = 1024>
class FftSpectrumWidget {
public:
    static_assert((kFftSize & (kFftSize - 1)) == 0 && kFftSize >= 256, "kFftSize must be power of two >= 256");
    static constexpr int kMask = kFftSize - 1;
    static constexpr int kBins = kFftSize / 2;

    FftSpectrumWidget() {
        for (int i = 0; i < kFftSize; ++i) {
            m_ring[i].store(0.0f, std::memory_order_relaxed);
            m_hann[i] = 0.5f * (1.0f - std::cos(6.28318530718f * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));
        }
        m_smooth_db.fill(-84.0f);
        m_peak_db.fill(-84.0f);
    }

    // Audio thread — lock-free single-sample push
    inline void push_stereo(float l, float r) noexcept {
        const uint32_t w = m_wr.load(std::memory_order_relaxed);
        m_ring[w & kMask].store(0.5f * (l + r), std::memory_order_relaxed);
        m_wr.store(w + 1u, std::memory_order_release);
    }

    // Audio thread — lock-free block push
    inline void push_block(const float *l, const float *r, uint32_t n) noexcept {
        uint32_t w = m_wr.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; ++i) {
            m_ring[w & kMask].store(0.5f * (l[i] + r[i]), std::memory_order_relaxed);
            ++w;
        }
        m_wr.store(w, std::memory_order_release);
    }

    void reset() noexcept {
        for (int i = 0; i < kFftSize; ++i) m_ring[i].store(0.0f, std::memory_order_relaxed);
        m_smooth_db.fill(-84.0f);
        m_peak_db.fill(-84.0f);
    }

    void update_and_draw(CadCanvas &c, Rect r, const Palette &p,
                         float sample_rate = 48000.0f,
                         bool show_peak_hold = true,
                         bool draw_grid = true,
                         float tilt_db_per_oct = 0.0f,
                         float smooth_norm = 0.5f) noexcept {
        const float sr = (sample_rate > 8000.0f) ? sample_rate : 48000.0f;
        compute_fft(smooth_norm);

        if (draw_grid) {
            c.stroke_rect_sharp(r, p.border);
        }

        auto db_to_y = [&](float db) -> float {
            const float n = std::clamp((db + 72.0f) / 72.0f, 0.0f, 1.0f);
            return r.y + (1.0f - n) * r.h;
        };
        auto hz_to_x = [&](float hz) -> float {
            const float u = std::clamp(std::log10(std::max(20.0f, hz) / 20.0f) / 3.0f, 0.0f, 1.0f);
            return r.x + u * r.w;
        };

        if (draw_grid) {
            static constexpr float kDbLines[5] = {-12.0f, -24.0f, -36.0f, -48.0f, -60.0f};
            static constexpr const char *kDbTxt[5] = {"-12", "-24", "-36", "-48", "-60"};
            for (int i = 0; i < 5; ++i) {
                const float gy = db_to_y(kDbLines[i]);
                c.draw_hline(r.x + 1.0f, r.right() - 1.0f, gy, (i == 0) ? p.border : p.grid);
                c.draw_text(r.x - 4.0f, gy - 3.0f, kDbTxt[i], 5.4f, p.text_dim, CadCanvas::Align::Right, 0.9f);
            }
            static constexpr float kFreqs[8] = {20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 5000.0f, 20000.0f};
            static constexpr const char *kFLbl[8] = {"20", "50", "100", "200", "500", "1K", "5K", "20K"};
            for (int i = 0; i < 8; ++i) {
                const float gx = hz_to_x(kFreqs[i]);
                if (i > 0 && i < 7) c.draw_vline(gx, r.y + 1.0f, r.bottom() - 1.0f, p.grid);
                c.draw_text(gx, r.bottom() + 4.0f, kFLbl[i], 5.4f, p.text_dim,
                            (i == 0) ? CadCanvas::Align::Left : (i == 7 ? CadCanvas::Align::Right : CadCanvas::Align::Center), 0.9f);
            }
        }

        // Sample log-spaced columns across viewport width (140 pts -> crisp & ultra-fast)
        constexpr int kPts = 140;
        const float bin_hz = sr / static_cast<float>(kFftSize);
        float px0 = 0.0f, py0 = 0.0f, pp0 = 0.0f;
        for (int i = 0; i <= kPts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kPts);
            const float hz = 20.0f * std::pow(1000.0f, u);
            const float bf = std::clamp(hz / bin_hz, 1.0f, static_cast<float>(kBins - 2));
            const int b0 = static_cast<int>(bf);
            const float frac = bf - static_cast<float>(b0);
            const float tilt = (tilt_db_per_oct != 0.0f) ? (tilt_db_per_oct * std::log2(std::max(20.0f, hz) / 1000.0f)) : 0.0f;
            const float db = std::clamp(m_smooth_db[b0] + (m_smooth_db[b0 + 1] - m_smooth_db[b0]) * frac + tilt, -84.0f, 0.0f);
            const float pk = std::clamp(m_peak_db[b0] + (m_peak_db[b0 + 1] - m_peak_db[b0]) * frac + tilt, -84.0f, 0.0f);
            const float px = r.x + 1.0f + u * (r.w - 2.0f);
            const float py = db_to_y(db);
            const float pp = db_to_y(pk);

            if ((i % 2) == 0 && py < r.bottom() - 2.0f) {
                c.draw_vline(px, py + 1.0f, r.bottom() - 1.0f, p.accent2.with_alpha(30));
            }
            if (i > 0) {
                if (show_peak_hold && (i % 2) == 0) {
                    c.draw_line_aa(px0, pp0, px, pp, 0.45f, p.text_dim.with_alpha(150));
                }
                c.draw_line_aa(px0, py0, px, py, 0.78f, p.accent2.with_alpha(230));
            }
            px0 = px; py0 = py; pp0 = pp;
        }
    }

private:
    void compute_fft(float smooth_norm = 0.5f) noexcept {
        const uint32_t wr = m_wr.load(std::memory_order_acquire);
        std::array<float, kFftSize> re{};
        std::array<float, kFftSize> im{};
        for (int i = 0; i < kFftSize; ++i) {
            const float s = m_ring[(wr - static_cast<uint32_t>(kFftSize) + static_cast<uint32_t>(i)) & kMask].load(std::memory_order_relaxed);
            re[i] = s * m_hann[i];
            im[i] = 0.0f;
        }

        // Bit-reversal permutation
        for (int i = 1, j = 0; i < kFftSize; ++i) {
            int bit = kFftSize >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(re[i], re[j]);
        }

        // Iterative Radix-2 Cooley-Tukey FFT
        for (int len = 2; len <= kFftSize; len <<= 1) {
            const float ang = -6.28318530718f / static_cast<float>(len);
            const float wlen_re = std::cos(ang);
            const float wlen_im = std::sin(ang);
            const int half = len >> 1;
            for (int i = 0; i < kFftSize; i += len) {
                float w_re = 1.0f, w_im = 0.0f;
                for (int j = 0; j < half; ++j) {
                    const float u_re = re[i + j];
                    const float u_im = im[i + j];
                    const float v_re = re[i + j + half] * w_re - im[i + j + half] * w_im;
                    const float v_im = re[i + j + half] * w_im + im[i + j + half] * w_re;
                    re[i + j] = u_re + v_re;
                    im[i + j] = u_im + v_im;
                    re[i + j + half] = u_re - v_re;
                    im[i + j + half] = u_im - v_im;
                    const float n_re = w_re * wlen_re - w_im * wlen_im;
                    w_im = w_re * wlen_im + w_im * wlen_re;
                    w_re = n_re;
                }
            }
        }

        const float norm = 4.0f / static_cast<float>(kFftSize); // Hann coherent gain compensation
        const float s = std::clamp(smooth_norm, 0.0f, 1.0f);
        const float atk_c = 0.80f - s * 0.55f; // 0.80 (snappy) -> 0.25 (smooth)
        const float rel_c = 0.34f - s * 0.28f; // 0.34 (fast)   -> 0.06 (mastering avg)
        for (int b = 0; b < kBins; ++b) {
            const float mag = std::sqrt(re[b] * re[b] + im[b] * im[b]) * norm;
            const float db = std::clamp(20.0f * std::log10(std::max(1e-5f, mag)), -84.0f, 0.0f);
            const float coeff = (db > m_smooth_db[b]) ? atk_c : rel_c;
            m_smooth_db[b] += coeff * (db - m_smooth_db[b]);
            m_peak_db[b] = std::max(db, m_peak_db[b] - (0.55f - s * 0.42f));
        }
    }

    std::array<std::atomic<float>, kFftSize> m_ring{};
    std::atomic<uint32_t> m_wr{0};
    std::array<float, kFftSize> m_hann{};
    std::array<float, kBins> m_smooth_db{};
    std::array<float, kBins> m_peak_db{};
};

// ============================================================================
// 2. GainReductionWidget — Pro-C / TDR Kotelnikov Scrolling GR & Level Trace
//
// Audio thread calls push_point(in_db, out_db, gr_db) periodically (~30 Hz).
// UI thread calls draw(canvas, rect, palette, max_gr_db).
// ============================================================================
template <int kHistoryPts = 128>
class GainReductionWidget {
public:
    GainReductionWidget() { reset(); }

    void reset() noexcept {
        for (int i = 0; i < kHistoryPts; ++i) {
            m_in_db[i].store(-60.0f, std::memory_order_relaxed);
            m_out_db[i].store(-60.0f, std::memory_order_relaxed);
            m_gr_db[i].store(0.0f, std::memory_order_relaxed);
        }
        m_wr.store(0, std::memory_order_relaxed);
        m_last_gr.store(0.0f, std::memory_order_relaxed);
    }

    // gr_db is positive magnitude of reduction in dB (e.g., 6.0 means -6.0 dB GR)
    inline void push_point(float in_db, float out_db, float gr_db) noexcept {
        const uint32_t idx = m_wr.load(std::memory_order_relaxed) % kHistoryPts;
        m_in_db[idx].store(std::clamp(in_db, -60.0f, 6.0f), std::memory_order_relaxed);
        m_out_db[idx].store(std::clamp(out_db, -60.0f, 6.0f), std::memory_order_relaxed);
        const float g = std::clamp(gr_db, 0.0f, 36.0f);
        m_gr_db[idx].store(g, std::memory_order_relaxed);
        m_last_gr.store(g, std::memory_order_relaxed);
        m_wr.store((idx + 1u) % kHistoryPts, std::memory_order_release);
    }

    void draw(CadCanvas &c, Rect r, const Palette &p, float max_gr_db = 24.0f) const noexcept {
        c.stroke_rect_sharp(r, p.border);
        const float span = std::max(6.0f, max_gr_db);
        const float y_top = r.y + 15.0f;
        const float plot_h = std::max(16.0f, r.bottom() - y_top - 1.0f);
        c.draw_hline(r.x + 1.0f, r.right() - 1.0f, y_top - 1.0f, p.grid);

        // Horizontal GR ruler ticks (0, -6, -12, -18, -24 dB)
        for (int k = 1; k <= 4; ++k) {
            const float db = (span * 0.25f) * static_cast<float>(k);
            const float gy = y_top + (db / span) * plot_h;
            if (k < 4) c.draw_hline(r.x + 1.0f, r.right() - 1.0f, gy, p.grid);
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "-%.0F", db);
            c.draw_text(r.x - 4.0f, gy - 3.0f, lbl, 5.4f, p.text_dim, CadCanvas::Align::Right, 0.9f);
        }
        // Subtle vertical time divisions
        for (int g = 1; g < 4; ++g) {
            c.draw_vline(r.x + r.w * (g * 0.25f), y_top, r.bottom() - 1.0f, p.grid_sub);
        }

        const uint32_t head = m_wr.load(std::memory_order_acquire);
        float lx = 0.0f, l_in = 0.0f, l_out = 0.0f, l_gr = 0.0f;
        float peak_gr = 0.0f;

        for (int i = 0; i < kHistoryPts; ++i) {
            const uint32_t idx = (head + static_cast<uint32_t>(i)) % kHistoryPts;
            const float u = static_cast<float>(i) / static_cast<float>(kHistoryPts - 1);
            const float px = r.x + 1.0f + u * (r.w - 2.0f);

            const float idb = m_in_db[idx].load(std::memory_order_relaxed);
            const float odb = m_out_db[idx].load(std::memory_order_relaxed);
            const float gr  = m_gr_db[idx].load(std::memory_order_relaxed);
            peak_gr = std::max(peak_gr, gr);

            const float y_in  = r.bottom() - 1.0f - std::clamp((idb + 48.0f) / 48.0f, 0.0f, 1.0f) * plot_h;
            const float y_out = r.bottom() - 1.0f - std::clamp((odb + 48.0f) / 48.0f, 0.0f, 1.0f) * plot_h;
            const float y_gr  = y_top + std::clamp(gr / span, 0.0f, 1.0f) * plot_h;

            if (gr > 0.08f && (i % 2) == 0) {
                c.draw_vline(px, y_top, y_gr, p.accent.with_alpha(38));
            }
            if (i > 0) {
                c.draw_line_aa(lx, l_in,  px, y_in,  0.48f, p.text_dim.with_alpha(120));
                c.draw_line_aa(lx, l_out, px, y_out, 0.65f, p.accent2.with_alpha(190));
                c.draw_line_aa(lx, l_gr,  px, y_gr,  0.88f, p.accent);
            }
            lx = px; l_in = y_in; l_out = y_out; l_gr = y_gr;
        }

        char hud[48]{};
        std::snprintf(hud, sizeof(hud), "GR:-%.1F DB  PK:-%.1F",
                      m_last_gr.load(std::memory_order_relaxed), peak_gr);
        c.draw_text(r.x + 6.0f, r.y + 4.5f, "GR TRACE", 5.4f, p.text_dim, CadCanvas::Align::Left, 0.9f);
        c.draw_text(r.right() - 6.0f, r.y + 4.5f, hud, 5.6f, p.accent, CadCanvas::Align::Right, 1.05f);
    }

private:
    std::array<std::atomic<float>, kHistoryPts> m_in_db{};
    std::array<std::atomic<float>, kHistoryPts> m_out_db{};
    std::array<std::atomic<float>, kHistoryPts> m_gr_db{};
    std::atomic<uint32_t> m_wr{0};
    std::atomic<float> m_last_gr{0.0f};
};

// ============================================================================
// 3. StereoVectorscopeWidget — 45-deg M/S Lissajous + Phase Correlation Bar
//
// Audio thread calls push_stereo(l, r) (lock-free).
// UI thread calls draw(canvas, rect, palette).
// ============================================================================
template <int kPts = 256>
class StereoVectorscopeWidget {
public:
    static_assert((kPts & (kPts - 1)) == 0, "kPts must be power of two");
    static constexpr int kMask = kPts - 1;

    StereoVectorscopeWidget() { reset(); }

    void reset() noexcept {
        for (int i = 0; i < kPts; ++i) {
            m_l[i].store(0.0f, std::memory_order_relaxed);
            m_r[i].store(0.0f, std::memory_order_relaxed);
        }
        m_wr.store(0, std::memory_order_relaxed);
        m_corr.store(1.0f, std::memory_order_relaxed);
        m_s_ll = m_s_rr = m_s_lr = 0.0f;
        m_decim = 0;
    }

    inline void push_stereo(float l, float r) noexcept {
        // Smooth Pearson correlation estimator (~80 ms)
        constexpr float a = 0.00045f;
        m_s_ll += a * (l * l - m_s_ll);
        m_s_rr += a * (r * r - m_s_rr);
        m_s_lr += a * (l * r - m_s_lr);
        if (++m_decim >= 4) {
            m_decim = 0;
            const uint32_t w = m_wr.load(std::memory_order_relaxed);
            m_l[w & kMask].store(l, std::memory_order_relaxed);
            m_r[w & kMask].store(r, std::memory_order_relaxed);
            m_wr.store(w + 1u, std::memory_order_release);
            const float denom = std::sqrt(m_s_ll * m_s_rr);
            const float corr = (denom > 1e-8f) ? std::clamp(m_s_lr / denom, -1.0f, 1.0f) : 1.0f;
            m_corr.store(corr, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] float correlation() const noexcept { return m_corr.load(std::memory_order_relaxed); }

    void draw(CadCanvas &c, Rect r, const Palette &p) const noexcept {
        c.stroke_rect_sharp(r, p.border);
        const float hdr_h = 15.0f;
        const float bar_h = 18.0f;
        c.draw_hline(r.x + 1.0f, r.right() - 1.0f, r.y + hdr_h - 1.0f, p.grid);
        c.draw_text(r.x + 6.0f, r.y + 4.5f, "VECTORSCOPE", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
        c.draw_text(r.right() - 6.0f, r.y + 4.5f, "M/S", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);

        const Rect scope{r.x + 2.0f, r.y + hdr_h, r.w - 4.0f, std::max(24.0f, r.h - hdr_h - bar_h - 2.0f)};
        const float cx = scope.cx();
        const float cy = scope.cy();
        const float rad = std::min(scope.w, scope.h) * 0.44f;

        // Calibrated M/S reticle axes + L/R 45-degree diagonals
        c.draw_vline(cx, scope.y + 4.0f, scope.bottom() - 4.0f, p.grid);
        c.draw_hline(scope.x + 4.0f, scope.right() - 4.0f, cy, p.grid);
        const float d = rad * 0.70710678f;
        c.draw_line_aa(cx - d, cy - d, cx + d, cy + d, 0.40f, p.grid);
        c.draw_line_aa(cx + d, cy - d, cx - d, cy + d, 0.40f, p.grid);
        c.draw_text(cx + 3.0f, scope.y + 3.0f, "+M", 5.0f, p.text_dim, CadCanvas::Align::Left, 0.85f);
        c.draw_text(scope.right() - 5.0f, cy - 8.0f, "S", 5.0f, p.text_dim, CadCanvas::Align::Right, 0.85f);

        // Plot 45-deg rotated M/S Lissajous trace: X = (L - R)*0.707, Y = -(L + R)*0.707
        const uint32_t head = m_wr.load(std::memory_order_acquire);
        float px0 = 0.0f, py0 = 0.0f;
        for (int i = 0; i < kPts; ++i) {
            const uint32_t idx = (head + static_cast<uint32_t>(i)) & kMask;
            const float l = std::clamp(m_l[idx].load(std::memory_order_relaxed), -1.2f, 1.2f);
            const float rr = std::clamp(m_r[idx].load(std::memory_order_relaxed), -1.2f, 1.2f);
            const float s_axis = (l - rr) * 0.70710678f;
            const float m_axis = (l + rr) * 0.70710678f;
            const float px = cx + s_axis * rad;
            const float py = cy - m_axis * rad;
            const uint8_t alpha = static_cast<uint8_t>(45 + (i * 190) / kPts);
            if (i > 0) {
                c.draw_line_aa(px0, py0, px, py, 0.52f, p.accent2.with_alpha(alpha));
            }
            px0 = px; py0 = py;
        }

        // Bottom Calibrated Phase Correlation Bar (-1 .. 0 .. +1)
        const float by = r.bottom() - bar_h;
        c.draw_hline(r.x, r.right(), by, p.border);
        const float bx0 = r.x + 22.0f, bw = std::max(20.0f, r.w - 44.0f);
        const float mid = bx0 + bw * 0.5f;
        const float corr = m_corr.load(std::memory_order_relaxed);
        c.draw_text(r.x + 5.0f, by + 6.0f, "-1", 5.0f, p.text_dim, CadCanvas::Align::Left, 0.85f);
        c.draw_text(r.right() - 5.0f, by + 6.0f, "+1", 5.0f, p.text_dim, CadCanvas::Align::Right, 0.85f);
        c.fill_rect(bx0, by + 7.5f, bw, 3.0f, p.track_bg);
        c.draw_vline(mid, by + 5.0f, by + 13.0f, p.border_hi);
        const float cx_val = mid + corr * (bw * 0.5f);
        const Color col = (corr < 0.0f) ? p.warn : p.text_pri;
        c.fill_rect(std::min(mid, cx_val), by + 7.5f, std::abs(cx_val - mid), 3.0f, col);
        c.fill_rect(std::round(cx_val) - 1.0f, by + 5.0f, 3.0f, 8.0f, (corr < 0.0f) ? p.warn : p.accent);
    }

private:
    std::array<std::atomic<float>, kPts> m_l{};
    std::array<std::atomic<float>, kPts> m_r{};
    std::atomic<uint32_t> m_wr{0};
    std::atomic<float> m_corr{1.0f};
    float m_s_ll{0.0f}, m_s_rr{0.0f}, m_s_lr{0.0f};
    int m_decim{0};
};

// ============================================================================
// 4. InteractiveNodePlot — Draggable Calibrated EQ / Crossover / Repair Nodes
//
// Drop into any plugin's stage for FabFilter-grade direct manipulation on
// calibrated Log-Hz (20..20k) x dB (-18..+18 dB) plots!
// ============================================================================
struct PlotNode {
    const char *label{"1"};
    float freq_hz{1000.0f};
    float gain_db{0.0f};
    float q{1.0f};
    float min_hz{20.0f};
    float max_hz{20000.0f};
    float min_db{-18.0f};
    float max_db{+18.0f};
    bool enabled{true};
    bool use_accent{false};
};

class InteractiveNodePlot {
public:
    static float hz_to_x(const Rect &plot, float hz) noexcept {
        const float u = std::clamp(std::log10(std::max(20.0f, hz) / 20.0f) / 3.0f, 0.0f, 1.0f);
        return plot.x + u * plot.w;
    }

    static float x_to_hz(const Rect &plot, float x) noexcept {
        const float u = std::clamp((x - plot.x) / std::max(10.0f, plot.w), 0.0f, 1.0f);
        return 20.0f * std::pow(1000.0f, u);
    }

    static float db_to_y(const Rect &plot, float db, float span_db = 18.0f) noexcept {
        const float n = std::clamp((db + span_db) / (2.0f * span_db), 0.0f, 1.0f);
        return plot.y + (1.0f - n) * plot.h;
    }

    static float y_to_db(const Rect &plot, float y, float span_db = 18.0f) noexcept {
        const float n = std::clamp(1.0f - (y - plot.y) / std::max(10.0f, plot.h), 0.0f, 1.0f);
        return (n * 2.0f - 1.0f) * span_db;
    }

    int hit_test(const Rect &plot, const std::vector<PlotNode> &nodes,
                 float x, float y, float radius = 11.0f, float span_db = 18.0f) const noexcept {
        int best = -1;
        float best_d = radius;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (!nodes[i].enabled) continue;
            const float nx = hz_to_x(plot, nodes[i].freq_hz);
            const float ny = db_to_y(plot, nodes[i].gain_db, span_db);
            const float d = std::hypot(x - nx, y - ny);
            if (d < best_d) {
                best_d = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    }

    void draw_nodes(CadCanvas &c, const Rect &plot, const Palette &p,
                    const std::vector<PlotNode> &nodes,
                    int active_idx, int hover_idx, float span_db = 18.0f) const noexcept {
        const float y0 = db_to_y(plot, 0.0f, span_db);
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto &nd = nodes[i];
            if (!nd.enabled) continue;
            const float nx = hz_to_x(plot, nd.freq_hz);
            const float ny = db_to_y(plot, nd.gain_db, span_db);
            const bool is_act = (static_cast<int>(i) == active_idx);
            const bool is_hov = (static_cast<int>(i) == hover_idx);
            const Color col = (is_act || nd.use_accent) ? p.accent : p.text_pri;

            if (is_act || is_hov) {
                c.draw_dashed_vline(nx, plot.y + 1.0f, plot.bottom() - 1.0f, 3.0f, 3.0f, col.with_alpha(95));
                c.draw_dashed_hline(plot.x + 1.0f, plot.right() - 1.0f, ny, 3.0f, 3.0f, col.with_alpha(95));
            }
            // Stem from 0 dB line to node
            c.draw_vline(nx, std::min(y0, ny), std::max(y0, ny), col.with_alpha(110));

            // Sharp architectural CAD node square + label
            const float sz = (is_act || is_hov) ? 13.0f : 11.0f;
            const float half = sz * 0.5f;
            c.fill_rect(std::round(nx - half), std::round(ny - half), sz, sz, is_act ? p.accent : p.inv_bg);
            c.stroke_rect_sharp({std::round(nx - half), std::round(ny - half), sz, sz}, col);
            c.draw_text(std::round(nx), std::round(ny) - 2.5f, nd.label, 5.5f,
                        is_act ? Color::hex(0xF6F7F9) : p.inv_fg, CadCanvas::Align::Center, 1.15f);

            if (is_act || is_hov) {
                char badge[64]{};
                if (nd.freq_hz >= 1000.0f) {
                    std::snprintf(badge, sizeof(badge), "%.2FKHZ %+.1FDB Q:%.1F",
                                  nd.freq_hz * 0.001f, nd.gain_db, nd.q);
                } else {
                    std::snprintf(badge, sizeof(badge), "%.0FHZ %+.1FDB Q:%.1F",
                                  nd.freq_hz, nd.gain_db, nd.q);
                }
                const float bx = std::clamp(nx + 10.0f, plot.x + 4.0f, plot.right() - 118.0f);
                const float by = std::clamp(ny - 18.0f, plot.y + 4.0f, plot.bottom() - 16.0f);
                c.fill_rect(bx, by, 114.0f, 13.0f, p.inv_bg);
                c.draw_text(bx + 57.0f, by + 3.5f, badge, 5.3f, p.inv_fg, CadCanvas::Align::Center, 1.0f);
            }
        }
    }
};

} // namespace aethel_ui::widgets
