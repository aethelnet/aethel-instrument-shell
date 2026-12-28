#pragma once

#include "aethel_cad_ui.hpp"
#include <clap/clap.h>

#include <cstring>
#include <memory>

#if defined(__APPLE__)
namespace aethel_ui {
void *cocoa_create_view(void *parent_nsview, AethelCadUi *ui);
void cocoa_destroy_view(void *view_handle);
void cocoa_show_view(void *view_handle, bool show);
void cocoa_resize_view(void *view_handle, uint32_t w, uint32_t h);
void cocoa_request_redraw(void *view_handle);
} // namespace aethel_ui
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#else
#include <dlfcn.h>
#include <cstdint>
#endif

namespace aethel_ui {

// ============================================================================
// NativeWindowBridge — Zero-Dependency Cross-Platform CLAP_EXT_GUI Blitter
//
// Embeds AethelCadUi's pure RGBA software canvas into:
//   - Linux:   X11 via runtime dlopen("libX11.so.6") (zero compile-time Xlib.h needed!)
//   - Windows: Win32 child HWND + StretchDIBits 32-bit BI_RGB
//   - macOS:   Cocoa NSView + CGContextDrawImage (aethel_gui_cocoa.mm)
//
// Automatically wrapped by clap-wrapper into CLAP, VST3 (IPlugView) & AUv2 (NSView)!
// ============================================================================
class NativeWindowBridge {
public:
    NativeWindowBridge(const clap_host_t *host, std::unique_ptr<AethelCadUi> ui)
        : m_host(host), m_ui(std::move(ui)) {
        if (m_ui) {
            m_ui->set_resize_callback([this](uint32_t nw, uint32_t nh) -> bool {
                return this->resize_native(nw, nh);
            });
        }
    }

    ~NativeWindowBridge() {
        detach();
    }

    static bool is_api_supported(const char *api, bool is_floating) noexcept {
        if (!api || is_floating) return false;
#if defined(_WIN32)
        return std::strcmp(api, CLAP_WINDOW_API_WIN32) == 0;
#elif defined(__APPLE__)
        return std::strcmp(api, CLAP_WINDOW_API_COCOA) == 0;
#else
        return std::strcmp(api, CLAP_WINDOW_API_X11) == 0;
#endif
    }

    static const char *preferred_api() noexcept {
#if defined(_WIN32)
        return CLAP_WINDOW_API_WIN32;
#elif defined(__APPLE__)
        return CLAP_WINDOW_API_COCOA;
#else
        return CLAP_WINDOW_API_X11;
#endif
    }

    bool get_size(uint32_t *w, uint32_t *h) const noexcept {
        if (!w || !h || !m_ui) return false;
        *w = static_cast<uint32_t>(m_ui->width());
        *h = static_cast<uint32_t>(m_ui->height());
        return true;
    }

    bool set_size(uint32_t w, uint32_t h) {
        if (!m_ui || w < 64 || h < 64) return false;
        m_ui->set_viewport_size(static_cast<int>(w), static_cast<int>(h));
        apply_os_window_size(w, h);
        return true;
    }

    void set_dpi_scale(float dpi) {
        if (m_ui) m_ui->set_backing_scale(std::max(1.5f, dpi));
    }

    bool resize_native(uint32_t nw, uint32_t nh) {
        bool accepted = false;
        if (m_host) {
            const auto *hgui = static_cast<const clap_host_gui_t *>(m_host->get_extension(m_host, CLAP_EXT_GUI));
            if (hgui && hgui->request_resize) {
                accepted = hgui->request_resize(m_host, nw, nh);
            }
        }
        if (accepted) {
            m_resize_cooldown = 8; // Let host/WM finish resizing parent_win before polling XGetGeometry
            m_ui->set_viewport_size(static_cast<int>(nw), static_cast<int>(nh));
            apply_os_window_size(nw, nh);
        }
        return accepted;
    }

    void apply_os_window_size(uint32_t nw, uint32_t nh, bool blit_now = true) {
#if defined(_WIN32)
        if (m_hwnd) {
            SetWindowPos(m_hwnd, nullptr, 0, 0, static_cast<int>(nw), static_cast<int>(nh),
                         SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
            if (blit_now) InvalidateRect(m_hwnd, nullptr, FALSE);
        }
#elif defined(__APPLE__)
        if (m_cocoa_view) {
            cocoa_resize_view(m_cocoa_view, nw, nh);
            if (blit_now) cocoa_request_redraw(m_cocoa_view);
        }
#else
        if (m_x11.dpy && m_x11.win && m_x11.XResizeWindow) {
            if (static_cast<int>(nw) == m_x11.win_w && static_cast<int>(nh) == m_x11.win_h && m_x11.img) {
                if (blit_now) render_and_blit_x11(0.0f);
                return;
            }
            m_x11.win_w = static_cast<int>(nw);
            m_x11.win_h = static_cast<int>(nh);
            m_x11.XResizeWindow(m_x11.dpy, m_x11.win, nw, nh);
            if (m_x11.img) {
                m_x11.img->data = nullptr;
                if (m_x11.XFree) m_x11.XFree(m_x11.img);
                m_x11.img = nullptr;
            }
            m_x11.blit_buf.assign(static_cast<size_t>(nw) * static_cast<size_t>(nh), 0xFF0D0E10u);
            const int scr = m_x11.XDefaultScreen(m_x11.dpy);
            m_x11.img = m_x11.XCreateImage(
                m_x11.dpy, m_x11.XDefaultVisual(m_x11.dpy, scr),
                static_cast<unsigned int>(m_x11.XDefaultDepth(m_x11.dpy, scr)),
                2, 0, reinterpret_cast<char *>(m_x11.blit_buf.data()),
                nw, nh, 32, static_cast<int>(nw * 4u));
            if (blit_now) render_and_blit_x11(0.0f);
        }
#endif
    }

    bool set_parent(const clap_window_t *window) {
        if (!window || !m_ui) return false;
        detach();

#if defined(_WIN32)
        if (!window->win32) return false;
        return attach_win32(static_cast<HWND>(window->win32));
#elif defined(__APPLE__)
        if (!window->cocoa) return false;
        m_cocoa_view = cocoa_create_view(window->cocoa, m_ui.get());
        return m_cocoa_view != nullptr;
#else
        if (!window->x11) return false;
        return attach_x11(static_cast<unsigned long>(window->x11));
#endif
    }

    bool show() {
        m_visible = true;
#if defined(_WIN32)
        if (m_hwnd) { ShowWindow(m_hwnd, SW_SHOW); InvalidateRect(m_hwnd, nullptr, FALSE); }
#elif defined(__APPLE__)
        if (m_cocoa_view) { cocoa_show_view(m_cocoa_view, true); cocoa_request_redraw(m_cocoa_view); }
#else
        if (m_x11.dpy && m_x11.win) {
            m_x11.XMapWindow(m_x11.dpy, m_x11.win);
            m_x11.XFlush(m_x11.dpy);
            render_and_blit_x11(0.016f);
        }
#endif
        return true;
    }

    bool hide() {
        m_visible = false;
#if defined(_WIN32)
        if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
#elif defined(__APPLE__)
        if (m_cocoa_view) cocoa_show_view(m_cocoa_view, false);
#else
        if (m_x11.dpy && m_x11.win) {
            m_x11.XUnmapWindow(m_x11.dpy, m_x11.win);
            m_x11.XFlush(m_x11.dpy);
        }
#endif
        return true;
    }

    void on_timer(clap_id timer_id) {
        if (timer_id != m_timer_id || !m_visible || !m_ui) return;
#if defined(_WIN32)
        if (m_hwnd) {
            m_ui->render(0.033f);
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
#elif defined(__APPLE__)
        if (m_cocoa_view) cocoa_request_redraw(m_cocoa_view);
#else
        pump_x11_events();
        if (m_resize_cooldown > 0) --m_resize_cooldown;
        else if (!m_ui->is_resizing()) sync_x11_parent_geometry();
        render_and_blit_x11(0.033f);
#endif
    }

    void on_posix_fd(int fd) {
#if !defined(_WIN32) && !defined(__APPLE__)
        if (fd == m_x11_fd && m_x11.dpy) {
            pump_x11_events();
            if (m_visible) render_and_blit_x11(0.008f);
        }
#else
        (void)fd;
#endif
    }

    void detach() {
        unregister_host_callbacks();
#if defined(_WIN32)
        if (m_hwnd) {
            KillTimer(m_hwnd, 1);
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
#elif defined(__APPLE__)
        if (m_cocoa_view) {
            cocoa_destroy_view(m_cocoa_view);
            m_cocoa_view = nullptr;
        }
#else
        detach_x11();
#endif
    }

private:
    void register_host_callbacks() {
        if (!m_host) return;
        m_host_timer = static_cast<const clap_host_timer_support_t *>(
            m_host->get_extension(m_host, CLAP_EXT_TIMER_SUPPORT));
        if (m_host_timer && m_host_timer->register_timer) {
            if (m_host_timer->register_timer(m_host, 33, &m_timer_id)) {
                m_has_timer = true;
            }
        }
#if !defined(_WIN32) && !defined(__APPLE__)
        m_host_fd = static_cast<const clap_host_posix_fd_support_t *>(
            m_host->get_extension(m_host, CLAP_EXT_POSIX_FD_SUPPORT));
        if (m_host_fd && m_host_fd->register_fd && m_x11_fd >= 0) {
            if (m_host_fd->register_fd(m_host, m_x11_fd, CLAP_POSIX_FD_READ)) {
                m_has_fd = true;
            }
        }
#endif
    }

    void unregister_host_callbacks() {
        if (m_has_timer && m_host && m_host_timer && m_host_timer->unregister_timer) {
            m_host_timer->unregister_timer(m_host, m_timer_id);
        }
        m_has_timer = false;
        m_timer_id = CLAP_INVALID_ID;
#if !defined(_WIN32) && !defined(__APPLE__)
        if (m_has_fd && m_host && m_host_fd && m_host_fd->unregister_fd && m_x11_fd >= 0) {
            m_host_fd->unregister_fd(m_host, m_x11_fd);
        }
        m_has_fd = false;
#endif
    }

#if defined(_WIN32)
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto *self = reinterpret_cast<NativeWindowBridge *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        if (!self || !self->m_ui) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
            case WM_TIMER:
                if (self->m_visible) {
                    self->m_ui->render(0.033f);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int dw = std::max(1, static_cast<int>(rc.right - rc.left));
                const int dh = std::max(1, static_cast<int>(rc.bottom - rc.top));
                if (dw != self->m_ui->width() || dh != self->m_ui->height()) {
                    self->m_ui->set_viewport_size(dw, dh);
                    self->m_ui->render(0.0f);
                }
                const auto &cv = self->m_ui->canvas();
                const auto &bg = self->m_ui->palette().bg;
                HBRUSH br = CreateSolidBrush(RGB(bg.r, bg.g, bg.b));
                FillRect(hdc, &rc, br);
                DeleteObject(br);
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = cv.width();
                bmi.bmiHeader.biHeight = -cv.height(); // top-down
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                SetStretchBltMode(hdc, HALFTONE);
                SetBrushOrgEx(hdc, 0, 0, nullptr);
                StretchDIBits(hdc, self->m_ui->fit_off_x(), self->m_ui->fit_off_y(),
                              self->m_ui->fit_width(), self->m_ui->fit_height(),
                              0, 0, cv.width(), cv.height(),
                              cv.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                SetCapture(hwnd);
                self->m_ui->on_mouse_down(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0, false);
                self->m_ui->render(0.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_RBUTTONDOWN:
                self->m_ui->on_mouse_down(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0, true);
                self->m_ui->render(0.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSEMOVE:
                self->m_ui->on_mouse_move(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0);
                self->m_ui->render(0.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_LBUTTONUP:
                ReleaseCapture();
                self->m_ui->on_mouse_up();
                self->m_ui->render(0.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSEWHEEL: {
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(hwnd, &pt);
                const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / 120.0f;
                self->m_ui->on_mouse_wheel(static_cast<float>(pt.x), static_cast<float>(pt.y),
                                           delta, (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0);
                self->m_ui->render(0.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_ERASEBKGND:
                return 1;
            default:
                return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }

    bool attach_win32(HWND parent) {
        HINSTANCE hinst = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&wnd_proc), &hinst);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        wc.lpszClassName = L"AethelCadPluginWnd";
        RegisterClassExW(&wc);

        m_hwnd = CreateWindowExW(
            0, L"AethelCadPluginWnd", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, m_ui->width(), m_ui->height(),
            parent, nullptr, hinst, this);
        if (!m_hwnd) return false;
        m_ui->render(0.0f);
        SetTimer(m_hwnd, 1, 33, nullptr);
        register_host_callbacks();
        return true;
    }

    HWND m_hwnd{nullptr};

#elif defined(__APPLE__)
    void *m_cocoa_view{nullptr};

#else
    // Minimal ABI-compatible X11 structs/types for runtime dlopen("libX11.so.6")
    struct XAnyEventStub {
        int type;
        unsigned long serial;
        int send_event;
        void *display;
        unsigned long window;
    };
    struct XButtonEventStub {
        int type;
        unsigned long serial;
        int send_event;
        void *display;
        unsigned long window;
        unsigned long root;
        unsigned long subwindow;
        unsigned long time;
        int x, y;
        int x_root, y_root;
        unsigned int state;
        unsigned int button;
        int same_screen;
    };
    struct XMotionEventStub {
        int type;
        unsigned long serial;
        int send_event;
        void *display;
        unsigned long window;
        unsigned long root;
        unsigned long subwindow;
        unsigned long time;
        int x, y;
        int x_root, y_root;
        unsigned int state;
        char is_hint;
        int same_screen;
    };
    union XEventStub {
        int type;
        XAnyEventStub xany;
        XButtonEventStub xbutton;
        XMotionEventStub xmotion;
        long pad[24];
    };
    struct XImageStub {
        int width, height;
        int xoffset;
        int format;
        char *data;
        int byte_order;
        int bitmap_unit;
        int bitmap_bit_order;
        int bitmap_pad;
        int depth;
        int bytes_per_line;
        int bits_per_pixel;
        unsigned long red_mask, green_mask, blue_mask;
        char *obdata;
        void *funcs[10];
    };

    struct X11Api {
        void *lib{nullptr};
        void *dpy{nullptr};
        unsigned long parent_win{0};
        unsigned long win{0};
        void *gc{nullptr};
        XImageStub *img{nullptr};
        int win_w{0};
        int win_h{0};
        std::vector<uint32_t> blit_buf;

        void *(*XOpenDisplay)(const char *){nullptr};
        int (*XCloseDisplay)(void *){nullptr};
        int (*XDefaultScreen)(void *){nullptr};
        void *(*XDefaultVisual)(void *, int){nullptr};
        int (*XDefaultDepth)(void *, int){nullptr};
        int (*XConnectionNumber)(void *){nullptr};
        unsigned long (*XCreateSimpleWindow)(void *, unsigned long, int, int, unsigned int, unsigned int,
                                             unsigned int, unsigned long, unsigned long){nullptr};
        int (*XDestroyWindow)(void *, unsigned long){nullptr};
        int (*XSelectInput)(void *, unsigned long, long){nullptr};
        int (*XMapWindow)(void *, unsigned long){nullptr};
        int (*XUnmapWindow)(void *, unsigned long){nullptr};
        void *(*XCreateGC)(void *, unsigned long, unsigned long, void *){nullptr};
        int (*XFreeGC)(void *, void *){nullptr};
        XImageStub *(*XCreateImage)(void *, void *, unsigned int, int, int, char *,
                                    unsigned int, unsigned int, int, int){nullptr};
        int (*XPutImage)(void *, unsigned long, void *, XImageStub *, int, int, int, int,
                         unsigned int, unsigned int){nullptr};
        int (*XPending)(void *){nullptr};
        int (*XNextEvent)(void *, XEventStub *){nullptr};
        int (*XFlush)(void *){nullptr};
        int (*XFree)(void *){nullptr};
        int (*XResizeWindow)(void *, unsigned long, unsigned int, unsigned int){nullptr};
        int (*XGetGeometry)(void *, unsigned long, unsigned long *, int *, int *,
                            unsigned int *, unsigned int *, unsigned int *, unsigned int *){nullptr};
    } m_x11;
    int m_x11_fd{-1};
    bool m_has_fd{false};
    const clap_host_posix_fd_support_t *m_host_fd{nullptr};

    bool load_x11_symbols() {
        if (m_x11.lib) return true;
        m_x11.lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (!m_x11.lib) m_x11.lib = dlopen("libX11.so", RTLD_LAZY | RTLD_LOCAL);
        if (!m_x11.lib) return false;
        #define LOAD_X(sym) m_x11.sym = reinterpret_cast<decltype(m_x11.sym)>(dlsym(m_x11.lib, #sym)); if (!m_x11.sym) return false
        LOAD_X(XOpenDisplay);
        LOAD_X(XCloseDisplay);
        LOAD_X(XDefaultScreen);
        LOAD_X(XDefaultVisual);
        LOAD_X(XDefaultDepth);
        LOAD_X(XConnectionNumber);
        LOAD_X(XCreateSimpleWindow);
        LOAD_X(XDestroyWindow);
        LOAD_X(XSelectInput);
        LOAD_X(XMapWindow);
        LOAD_X(XUnmapWindow);
        LOAD_X(XCreateGC);
        LOAD_X(XFreeGC);
        LOAD_X(XCreateImage);
        LOAD_X(XPutImage);
        LOAD_X(XPending);
        LOAD_X(XNextEvent);
        LOAD_X(XFlush);
        LOAD_X(XFree);
        LOAD_X(XResizeWindow);
        LOAD_X(XGetGeometry);
        #undef LOAD_X
        return true;
    }

    bool attach_x11(unsigned long parent_win) {
        if (!load_x11_symbols()) return false;
        m_x11.dpy = m_x11.XOpenDisplay(nullptr);
        if (!m_x11.dpy) return false;
        m_x11.parent_win = parent_win;

        const int scr = m_x11.XDefaultScreen(m_x11.dpy);
        const int depth = m_x11.XDefaultDepth(m_x11.dpy, scr);
        void *vis = m_x11.XDefaultVisual(m_x11.dpy, scr);

        m_x11.win_w = m_ui->width();
        m_x11.win_h = m_ui->height();
        m_x11.blit_buf.assign(static_cast<size_t>(m_x11.win_w) * static_cast<size_t>(m_x11.win_h), 0xFF0D0E10u);

        m_x11.win = m_x11.XCreateSimpleWindow(
            m_x11.dpy, parent_win, 0, 0,
            static_cast<unsigned int>(m_x11.win_w),
            static_cast<unsigned int>(m_x11.win_h),
            0, 0x0B0C0F, 0x0B0C0F);
        if (!m_x11.win) { detach_x11(); return false; }

        // ExposureMask (1<<15) | ButtonPressMask (1<<2) | ButtonReleaseMask (1<<3) | PointerMotionMask (1<<6)
        constexpr long kMask = (1L << 15) | (1L << 2) | (1L << 3) | (1L << 6);
        m_x11.XSelectInput(m_x11.dpy, m_x11.win, kMask);
        m_x11.gc = m_x11.XCreateGC(m_x11.dpy, m_x11.win, 0, nullptr);

        // ZPixmap = 2
        m_x11.img = m_x11.XCreateImage(
            m_x11.dpy, vis, static_cast<unsigned int>(depth), 2, 0,
            reinterpret_cast<char *>(m_x11.blit_buf.data()),
            static_cast<unsigned int>(m_x11.win_w),
            static_cast<unsigned int>(m_x11.win_h),
            32, m_x11.win_w * 4);

        m_x11.XMapWindow(m_x11.dpy, m_x11.win);
        m_x11.XFlush(m_x11.dpy);
        m_x11_fd = m_x11.XConnectionNumber(m_x11.dpy);
        register_host_callbacks();
        render_and_blit_x11(0.0f);
        return true;
    }

    void detach_x11() {
        if (m_x11.img) {
            m_x11.img->data = nullptr;
            if (m_x11.XFree) m_x11.XFree(m_x11.img);
            m_x11.img = nullptr;
        }
        if (m_x11.dpy) {
            if (m_x11.gc) { m_x11.XFreeGC(m_x11.dpy, m_x11.gc); m_x11.gc = nullptr; }
            if (m_x11.win) { m_x11.XDestroyWindow(m_x11.dpy, m_x11.win); m_x11.win = 0; }
            m_x11.XCloseDisplay(m_x11.dpy);
            m_x11.dpy = nullptr;
        }
        m_x11_fd = -1;
    }

    void pump_x11_events() {
        if (!m_x11.dpy || !m_ui) return;
        XEventStub ev{};
        bool has_motion = false;
        XMotionEventStub last_motion{};
        auto flush_motion = [&]() {
            if (!has_motion) return;
            has_motion = false;
            const bool shift = (last_motion.state & 1u) != 0;
            // Safety guard: if Button1 (0x100) was released outside our X11 child window, release drag!
            if ((last_motion.state & 0x100u) == 0u) {
                m_ui->on_mouse_up();
            }
            m_ui->on_mouse_move(static_cast<float>(last_motion.x),
                                static_cast<float>(last_motion.y), shift);
        };
        while (m_x11.XPending(m_x11.dpy) > 0) {
            m_x11.XNextEvent(m_x11.dpy, &ev);
            if (ev.type == 6) { // MotionNotify — coalesce bursts for smooth 1000Hz drags
                last_motion = ev.xmotion;
                has_motion = true;
                continue;
            }
            flush_motion();
            if (ev.type == 4) { // ButtonPress
                const bool shift = (ev.xbutton.state & 1u) != 0;
                const float x = static_cast<float>(ev.xbutton.x);
                const float y = static_cast<float>(ev.xbutton.y);
                if (ev.xbutton.button == 1) m_ui->on_mouse_down(x, y, shift, false);
                else if (ev.xbutton.button == 3) m_ui->on_mouse_down(x, y, shift, true);
                else if (ev.xbutton.button == 4) m_ui->on_mouse_wheel(x, y, +1.0f, shift);
                else if (ev.xbutton.button == 5) m_ui->on_mouse_wheel(x, y, -1.0f, shift);
            } else if (ev.type == 5) { // ButtonRelease
                if (ev.xbutton.button == 1) m_ui->on_mouse_up();
            }
        }
        flush_motion();
    }

    void sync_x11_parent_geometry() {
        if (!m_x11.dpy || !m_x11.parent_win || !m_x11.XGetGeometry || !m_ui) return;
        unsigned long root = 0;
        int rx = 0, ry = 0;
        unsigned int pw = 0, ph = 0, bw = 0, dep = 0;
        if (m_x11.XGetGeometry(m_x11.dpy, m_x11.parent_win, &root, &rx, &ry, &pw, &ph, &bw, &dep)) {
            if (pw >= 160u && ph >= 120u &&
                (static_cast<int>(pw) != m_x11.win_w || static_cast<int>(ph) != m_x11.win_h)) {
                m_ui->set_viewport_size(static_cast<int>(pw), static_cast<int>(ph));
                apply_os_window_size(pw, ph, false);
            }
        }
    }

    void render_and_blit_x11(float dt_sec) {
        if (!m_x11.dpy || !m_x11.win || !m_x11.gc || !m_x11.img || !m_ui) return;
        const int dw = m_x11.win_w;
        const int dh = m_x11.win_h;
        if (dw <= 0 || dh <= 0) return;
        m_ui->render(dt_sec);
        m_ui->canvas().downsample_centered_to(
            m_x11.blit_buf, dw, dh,
            m_ui->fit_off_x(), m_ui->fit_off_y(),
            m_ui->fit_width(), m_ui->fit_height(),
            m_ui->palette().bg);
        m_x11.img->data = reinterpret_cast<char *>(m_x11.blit_buf.data());
        m_x11.XPutImage(m_x11.dpy, m_x11.win, m_x11.gc, m_x11.img,
                        0, 0, 0, 0,
                        static_cast<unsigned int>(dw),
                        static_cast<unsigned int>(dh));
        m_x11.XFlush(m_x11.dpy);
    }
#endif

    const clap_host_t *m_host{nullptr};
    const clap_host_timer_support_t *m_host_timer{nullptr};
    std::unique_ptr<AethelCadUi> m_ui;
    clap_id m_timer_id{CLAP_INVALID_ID};
    bool m_has_timer{false};
    bool m_visible{false};
    int m_resize_cooldown{0};
};

} // namespace aethel_ui
