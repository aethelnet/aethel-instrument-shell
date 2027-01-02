#pragma once

#include "aethel_cad_ui.hpp"
#include <clap/clap.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

#if defined(__APPLE__)
namespace aethel_ui {
void *cocoa_create_view(void *parent_nsview, AethelCadUi *ui);
void cocoa_destroy_view(void *view_handle);
void cocoa_show_view(void *view_handle, bool show);
void cocoa_resize_view(void *view_handle, uint32_t w, uint32_t h);
void cocoa_request_redraw(void *view_handle);
std::string cocoa_get_clipboard();
void cocoa_set_clipboard(const std::string &text);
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
#ifndef WM_DROPFILES
#define WM_DROPFILES 0x0233
#endif
#ifndef CF_HDROP
#define CF_HDROP 15
#endif
#else
#include <dlfcn.h>
#include <cstdint>
#include <cstdio>
#endif

namespace aethel_ui {

// Cross-platform zero-dependency clipboard helpers for formula paste/copy
inline std::string read_clipboard_text() {
#if defined(__APPLE__)
    return cocoa_get_clipboard();
#elif defined(_WIN32)
    // Dynamic shell32 helpers for file drag-and-drop & Explorer Ctrl+C (CF_HDROP) with zero extra link deps
    struct Win32ShellDrop {
        using FnDragAcceptFiles = void (WINAPI *)(HWND, BOOL);
        using FnDragQueryFileA  = UINT (WINAPI *)(HANDLE, UINT, LPSTR, UINT);
        using FnDragFinish      = void (WINAPI *)(HANDLE);
        FnDragAcceptFiles accept{nullptr};
        FnDragQueryFileA  query{nullptr};
        FnDragFinish      finish{nullptr};
        static const Win32ShellDrop &get() noexcept {
            static Win32ShellDrop api = []() {
                Win32ShellDrop s{};
                if (HMODULE m = LoadLibraryA("shell32.dll")) {
                    s.accept = reinterpret_cast<FnDragAcceptFiles>(GetProcAddress(m, "DragAcceptFiles"));
                    s.query  = reinterpret_cast<FnDragQueryFileA>(GetProcAddress(m, "DragQueryFileA"));
                    s.finish = reinterpret_cast<FnDragFinish>(GetProcAddress(m, "DragFinish"));
                }
                return s;
            }();
            return api;
        }
    };
    std::string out;
    if (OpenClipboard(nullptr)) {
        if (HANDLE h = GetClipboardData(CF_TEXT)) {
            if (const char *p = static_cast<const char *>(GlobalLock(h))) {
                out.assign(p);
                GlobalUnlock(h);
            }
        }
        if (out.empty()) {
            const auto &sh = Win32ShellDrop::get();
            if (sh.query) {
                if (HANDLE hd = GetClipboardData(CF_HDROP)) {
                    char path_buf[4096]{};
                    if (sh.query(hd, 0, path_buf, static_cast<UINT>(sizeof(path_buf))) > 0) {
                        out.assign(path_buf);
                    }
                }
            }
        }
        CloseClipboard();
    }
    return out;
#else
    static constexpr const char *kCmds[] = {
        "wl-paste -n 2>/dev/null",
        "wl-paste -n -t text/uri-list 2>/dev/null",
        "xclip -o -selection clipboard 2>/dev/null",
        "xclip -o -selection clipboard -t text/uri-list 2>/dev/null",
        "xsel -ob 2>/dev/null"
    };
    for (const char *cmd : kCmds) {
        FILE *fp = popen(cmd, "r");
        if (!fp) continue;
        std::string out;
        char buf[4096];
        while (size_t n = std::fread(buf, 1, sizeof(buf), fp)) {
            out.append(buf, n);
            if (out.size() > 524288) break;
        }
        const int rc = pclose(fp);
        if (rc == 0 && !out.empty()) return out;
    }
    return {};
#endif
}

inline void write_clipboard_text(const std::string &text) {
#if defined(__APPLE__)
    cocoa_set_clipboard(text);
#elif defined(_WIN32)
    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
        if (hg) {
            if (void *dst = GlobalLock(hg)) {
                std::memcpy(dst, text.c_str(), text.size() + 1);
                GlobalUnlock(hg);
            }
            SetClipboardData(CF_TEXT, hg);
        }
        CloseClipboard();
    }
#else
    static constexpr const char *kCmds[] = {
        "wl-copy 2>/dev/null",
        "xclip -i -selection clipboard 2>/dev/null",
        "xsel -ib 2>/dev/null"
    };
    for (const char *cmd : kCmds) {
        FILE *fp = popen(cmd, "w");
        if (!fp) continue;
        std::fwrite(text.data(), 1, text.size(), fp);
        if (pclose(fp) == 0) return;
    }
#endif
}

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
#if defined(_WIN32)
        if (m_shell32) {
            FreeLibrary(m_shell32);
            m_shell32 = nullptr;
        }
#elif !defined(__APPLE__)
        if (m_x11.lib) {
            dlclose(m_x11.lib);
            m_x11.lib = nullptr;
        }
#endif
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

    AethelCadUi *ui() noexcept { return m_ui.get(); }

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
            m_win_dirty = true;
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
        if (m_hwnd) {
            m_win_dirty = true;
            ShowWindow(m_hwnd, SW_SHOW);
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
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
            m_win_pending_dt = std::min(0.1f, m_win_pending_dt + 0.033f);
            m_win_dirty = true;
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
            // ONLY redraw when real user input or Expose occurred (NEVER on XPutImage NoExpose replies -> eliminates 100% CPU spin!)
            if (pump_x11_events() && m_visible) {
                const auto now = std::chrono::steady_clock::now();
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_x11_last_blit).count();
                if (ms >= 15) {
                    render_and_blit_x11(0.0f);
                }
            }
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
        destroy_win32_dib();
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
    // Offscreen 32-bit top-down DIBSection for single atomic flicker-free BitBlt!
    bool ensure_win32_dib(HDC ref_dc, int w, int h) noexcept {
        if (w <= 0 || h <= 0) return false;
        if (m_mem_dc && m_dib_bmp && m_dib_bits && m_dib_w == w && m_dib_h == h) return true;
        if (!m_mem_dc) {
            m_mem_dc = CreateCompatibleDC(ref_dc);
            if (!m_mem_dc) return false;
        }
        if (m_dib_bmp) {
            if (m_old_bmp) { SelectObject(m_mem_dc, m_old_bmp); m_old_bmp = nullptr; }
            DeleteObject(m_dib_bmp);
            m_dib_bmp = nullptr;
            m_dib_bits = nullptr;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = w;
        bmi.bmiHeader.biHeight      = -h; // top-down BGRA matches CadCanvas::pack_bgra 1:1
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        m_dib_bmp = CreateDIBSection(m_mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!m_dib_bmp || !bits) {
            if (m_dib_bmp) { DeleteObject(m_dib_bmp); m_dib_bmp = nullptr; }
            m_dib_bits = nullptr;
            m_dib_w = m_dib_h = 0;
            return false;
        }
        m_old_bmp  = static_cast<HBITMAP>(SelectObject(m_mem_dc, m_dib_bmp));
        m_dib_bits = static_cast<uint32_t *>(bits);
        m_dib_w    = w;
        m_dib_h    = h;
        m_win_dirty = true;
        return true;
    }

    void destroy_win32_dib() noexcept {
        if (m_mem_dc && m_old_bmp) {
            SelectObject(m_mem_dc, m_old_bmp);
            m_old_bmp = nullptr;
        }
        if (m_dib_bmp) {
            DeleteObject(m_dib_bmp);
            m_dib_bmp = nullptr;
        }
        if (m_mem_dc) {
            DeleteDC(m_mem_dc);
            m_mem_dc = nullptr;
        }
        m_dib_bits = nullptr;
        m_dib_w = m_dib_h = 0;
    }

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
                    self->m_win_pending_dt = std::min(0.1f, self->m_win_pending_dt + 0.033f);
                    self->m_win_dirty = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_SIZE: {
                const int nw = static_cast<int>(LOWORD(lp));
                const int nh = static_cast<int>(HIWORD(lp));
                if (nw >= 64 && nh >= 64 && (nw != self->m_ui->width() || nh != self->m_ui->height())) {
                    self->m_ui->set_viewport_size(nw, nh);
                    self->m_win_dirty = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int dw = std::max(1, static_cast<int>(rc.right - rc.left));
                const int dh = std::max(1, static_cast<int>(rc.bottom - rc.top));
                if (dw != self->m_ui->width() || dh != self->m_ui->height()) {
                    self->m_ui->set_viewport_size(dw, dh);
                    self->m_win_dirty = true;
                }
                if (self->ensure_win32_dib(hdc, dw, dh)) {
                    if (self->m_win_dirty || self->m_win_pending_dt > 0.0f) {
                        const float dt = std::min(0.1f, self->m_win_pending_dt);
                        self->m_win_pending_dt = 0.0f;
                        self->m_win_dirty = false;
                        self->m_ui->render(dt);
                        self->m_ui->canvas().downsample_to_ptr(self->m_dib_bits, dw, dh);
                    }
                    // Single atomic 1:1 hardware-accelerated BitBlt (zero FillRect wipe, zero StretchDIBits!)
                    BitBlt(hdc, 0, 0, dw, dh, self->m_mem_dc, 0, 0, SRCCOPY);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                SetFocus(hwnd);
                SetCapture(hwnd);
                self->m_ui->on_mouse_down(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0, false);
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_KEYDOWN: {
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                uint32_t kc = Key_None;
                char ch = 0;
                switch (wp) {
                    case VK_BACK:   kc = Key_Backspace; break;
                    case VK_TAB:    kc = Key_Tab;       break;
                    case VK_RETURN: kc = Key_Return;    break;
                    case VK_ESCAPE: kc = Key_Escape;    break;
                    case VK_LEFT:   kc = Key_Left;      break;
                    case VK_RIGHT:  kc = Key_Right;     break;
                    case VK_UP:     kc = Key_Up;        break;
                    case VK_DOWN:   kc = Key_Down;      break;
                    case VK_HOME:   kc = Key_Home;      break;
                    case VK_END:    kc = Key_End;       break;
                    case VK_DELETE: kc = Key_Delete;    break;
                    default:
                        if (ctrl && wp >= 'A' && wp <= 'Z') {
                            ch = static_cast<char>(wp - 'A' + 'a');
                        }
                        break;
                }
                if ((kc != Key_None || ch != 0) && self->m_ui->on_key_down(kc, ch, ctrl, shift)) {
                    self->m_win_dirty = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                return DefWindowProcW(hwnd, msg, wp, lp);
            }
            case WM_CHAR: {
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                if (!ctrl && wp >= 32 && wp <= 126) {
                    if (self->m_ui->on_key_down(Key_None, static_cast<char>(wp), false, shift)) {
                        self->m_win_dirty = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                return DefWindowProcW(hwnd, msg, wp, lp);
            }
            case WM_RBUTTONDOWN:
                self->m_ui->on_mouse_down(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0, true);
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSEMOVE:
                self->m_ui->on_mouse_move(static_cast<float>(GET_X_LPARAM(lp)),
                                          static_cast<float>(GET_Y_LPARAM(lp)),
                                          (wp & MK_SHIFT) != 0);
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_LBUTTONUP:
                if (GetCapture() == hwnd) ReleaseCapture();
                self->m_ui->on_mouse_up();
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_CAPTURECHANGED:
                self->m_ui->on_mouse_up();
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSEWHEEL: {
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(hwnd, &pt);
                const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / 120.0f;
                self->m_ui->on_mouse_wheel(static_cast<float>(pt.x), static_cast<float>(pt.y),
                                           delta, (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0);
                self->m_win_dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_DROPFILES: {
                using FnDragQueryFileA = UINT (WINAPI *)(HANDLE, UINT, LPSTR, UINT);
                using FnDragFinish     = void (WINAPI *)(HANDLE);
                if (HMODULE m = GetModuleHandleA("shell32.dll")) {
                    auto qfn = reinterpret_cast<FnDragQueryFileA>(GetProcAddress(m, "DragQueryFileA"));
                    auto ffn = reinterpret_cast<FnDragFinish>(GetProcAddress(m, "DragFinish"));
                    HANDLE hd = reinterpret_cast<HANDLE>(wp);
                    if (qfn) {
                        char path_buf[4096]{};
                        if (qfn(hd, 0, path_buf, static_cast<UINT>(sizeof(path_buf))) > 0 && path_buf[0]) {
                            self->m_ui->on_file_drop(std::string(path_buf));
                            self->m_win_dirty = true;
                            InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    }
                    if (ffn) ffn(hd);
                }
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
        // Prevent DAW container (e.g. Ableton Live 12) from erasing over our child plugin HWND!
        const LONG_PTR pstyle = GetWindowLongPtrW(parent, GWL_STYLE);
        if ((pstyle & WS_CLIPCHILDREN) == 0) {
            SetWindowLongPtrW(parent, GWL_STYLE, pstyle | WS_CLIPCHILDREN);
        }

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = hinst;
        wc.hbrBackground = nullptr;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        wc.lpszClassName = L"AethelCadPluginWnd";
        RegisterClassExW(&wc);

        int init_w = m_ui->width();
        int init_h = m_ui->height();
        RECT prc{};
        if (GetClientRect(parent, &prc)) {
            const int pw = static_cast<int>(prc.right - prc.left);
            const int ph = static_cast<int>(prc.bottom - prc.top);
            if (pw >= 160 && ph >= 120) {
                init_w = pw;
                init_h = ph;
                m_ui->set_viewport_size(init_w, init_h);
            }
        }

        m_hwnd = CreateWindowExW(
            0, L"AethelCadPluginWnd", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
            0, 0, init_w, init_h,
            parent, nullptr, hinst, this);
        if (!m_hwnd) return false;
        HMODULE sm = GetModuleHandleA("shell32.dll");
        if (!sm) {
            if (!m_shell32) m_shell32 = LoadLibraryA("shell32.dll");
            sm = m_shell32;
        }
        if (sm) {
            using FnDragAcceptFiles = void (WINAPI *)(HWND, BOOL);
            if (auto afn = reinterpret_cast<FnDragAcceptFiles>(GetProcAddress(sm, "DragAcceptFiles"))) {
                afn(m_hwnd, TRUE);
            }
        }
        m_win_dirty = true;
        m_win_pending_dt = 0.0f;
        // Single clean 30 Hz Win32 timer (never race a duplicate CLAP host timer against WM_TIMER!)
        SetTimer(m_hwnd, 1, 33, nullptr);
        return true;
    }

    HWND m_hwnd{nullptr};
    HMODULE m_shell32{nullptr};
    HDC m_mem_dc{nullptr};
    HBITMAP m_dib_bmp{nullptr};
    HBITMAP m_old_bmp{nullptr};
    uint32_t *m_dib_bits{nullptr};
    int m_dib_w{0};
    int m_dib_h{0};
    bool m_win_dirty{true};
    float m_win_pending_dt{0.0f};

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
    struct XKeyEventStub {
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
        unsigned int keycode;
        int same_screen;
    };
    union XEventStub {
        int type;
        XAnyEventStub xany;
        XKeyEventStub xkey;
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
        int (*XLookupString)(XKeyEventStub *, char *, int, unsigned long *, void *){nullptr};
        int (*XSetInputFocus)(void *, unsigned long, int, unsigned long){nullptr};
    } m_x11;
    int m_x11_fd{-1};
    bool m_has_fd{false};
    const clap_host_posix_fd_support_t *m_host_fd{nullptr};
    std::chrono::steady_clock::time_point m_x11_last_blit{};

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
        m_x11.XLookupString  = reinterpret_cast<decltype(m_x11.XLookupString)>(dlsym(m_x11.lib, "XLookupString"));
        m_x11.XSetInputFocus = reinterpret_cast<decltype(m_x11.XSetInputFocus)>(dlsym(m_x11.lib, "XSetInputFocus"));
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

        // KeyPressMask (1<<0) | ExposureMask (1<<15) | ButtonPressMask (1<<2) | ButtonReleaseMask (1<<3) | PointerMotionMask (1<<6)
        constexpr long kMask = (1L << 0) | (1L << 15) | (1L << 2) | (1L << 3) | (1L << 6);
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

    bool pump_x11_events() {
        if (!m_x11.dpy || !m_ui) return false;
        XEventStub ev{};
        bool has_motion = false;
        bool had_ui_event = false;
        XMotionEventStub last_motion{};
        auto flush_motion = [&]() {
            if (!has_motion) return;
            has_motion = false;
            had_ui_event = true;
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
            if (ev.type == 12) { // Expose
                had_ui_event = true;
            } else if (ev.type == 2) { // KeyPress
                had_ui_event = true;
                if (m_x11.XLookupString) {
                    char buf[16]{};
                    unsigned long ks = 0;
                    const int n = m_x11.XLookupString(&ev.xkey, buf, static_cast<int>(sizeof(buf) - 1), &ks, nullptr);
                    const bool shift = (ev.xkey.state & 1u) != 0;
                    const bool ctrl  = (ev.xkey.state & 4u) != 0;
                    uint32_t kc = Key_None;
                    char ch = 0;
                    switch (ks) {
                        case 0xFF08ul: kc = Key_Backspace; break;
                        case 0xFF09ul: kc = Key_Tab;       break;
                        case 0xFF0Dul:
                        case 0xFF8Dul: kc = Key_Return;    break;
                        case 0xFF1Bul: kc = Key_Escape;    break;
                        case 0xFF51ul: kc = Key_Left;      break;
                        case 0xFF52ul: kc = Key_Up;        break;
                        case 0xFF53ul: kc = Key_Right;     break;
                        case 0xFF54ul: kc = Key_Down;      break;
                        case 0xFF50ul: kc = Key_Home;      break;
                        case 0xFF57ul: kc = Key_End;       break;
                        case 0xFFFFul: kc = Key_Delete;    break;
                        default:
                            if (ctrl && ks >= 0x20ul && ks <= 0x7Eul) {
                                ch = static_cast<char>(ks);
                                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
                            } else if (n > 0 && static_cast<unsigned char>(buf[0]) >= 32u && static_cast<unsigned char>(buf[0]) <= 126u) {
                                ch = buf[0];
                            }
                            break;
                    }
                    if (kc != Key_None || ch != 0) {
                        m_ui->on_key_down(kc, ch, ctrl, shift);
                    }
                }
            } else if (ev.type == 4) { // ButtonPress
                had_ui_event = true;
                const bool shift = (ev.xbutton.state & 1u) != 0;
                const float x = static_cast<float>(ev.xbutton.x);
                const float y = static_cast<float>(ev.xbutton.y);
                if (ev.xbutton.button == 1) {
                    if (m_x11.XSetInputFocus) m_x11.XSetInputFocus(m_x11.dpy, m_x11.win, 2 /*RevertToParent*/, 0 /*CurrentTime*/);
                    m_ui->on_mouse_down(x, y, shift, false);
                }
                else if (ev.xbutton.button == 3) m_ui->on_mouse_down(x, y, shift, true);
                else if (ev.xbutton.button == 4) m_ui->on_mouse_wheel(x, y, +1.0f, shift);
                else if (ev.xbutton.button == 5) m_ui->on_mouse_wheel(x, y, -1.0f, shift);
            } else if (ev.type == 5) { // ButtonRelease
                had_ui_event = true;
                if (ev.xbutton.button == 1) m_ui->on_mouse_up();
            }
        }
        flush_motion();
        return had_ui_event;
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
        m_x11_last_blit = std::chrono::steady_clock::now();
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
