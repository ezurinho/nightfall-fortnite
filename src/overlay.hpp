#pragma once

#include <windows.h>
#include <d3d11.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "theme.hpp"

#include <cstdio>
#include <cmath>
#include <cstring>
#include <cwchar>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

// Declared in imgui_impl_win32.h only inside an '#if 0' block, so forward it here.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace wraith {

// Layered, click-through overlay pinned to the game client area.
//
// D3D11 renders into an offscreen target, the pixels are read back into a DIB
// section and UpdateLayeredWindow composites it with per-pixel alpha. A DXGI
// swap chain cannot be used here: DXGI refuses one on a layered window, and the
// DWM-glass alternative drops the alpha channel on this desktop.
class Overlay {
public:
    Overlay() = default;
    ~Overlay() { shutdown(); }
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool init(DWORD pid, bool capturable = false, bool solid = false)
    {
        solid_ = solid;
        targetPid_ = pid;
        target_ = findGameWindow(pid);
        if (!target_) {
            std::printf("[overlay] game window not found\n");
            return false;
        }

        // Per-run class name and title: nothing in the window census points
        // back to a known tool name or a fixed string pattern.
        uint64_t seed = GetTickCount64() ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 17);
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        seed ^= static_cast<uint64_t>(qpc.QuadPart) * 0x9E3779B97F4A7C15ull;
        seed ^= reinterpret_cast<uintptr_t>(this);
        if (seed == 0) seed = 0xA5A5A5A5A5A5A5A5ull;
        makeWord(className_, 32, 8, 12, seed);
        makeWord(title_, 32, 5, 9, seed ^ 0xD1B54A32D192ED03ull);
        hInstance_ = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &Overlay::wndProc;
        wc.hInstance = hInstance_;
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        wc.lpszClassName = className_;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            std::printf("[overlay] RegisterClassEx failed %lu\n", GetLastError());
            return false;
        }
        classRegistered_ = true;

        RECT client{};
        GetClientRect(target_, &client);

        // WS_EX_LAYERED is required for UpdateLayeredWindow; it is what DXGI
        // cannot work with, which is why there is no swap chain here.
        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            className_, title_, WS_POPUP,
            0, 0, client.right - client.left, client.bottom - client.top,
            nullptr, nullptr, wc.hInstance, this);
        if (!hwnd_) {
            std::printf("[overlay] CreateWindowEx failed %lu\n", GetLastError());
            return false;
        }

        if (!createDevice()) return false;

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ImGui::StyleColorsDark();
        theme::applyStyle();
        theme::loadFonts();
        ImGui_ImplWin32_Init(hwnd_);
        ImGui_ImplDX11_Init(device_, context_);

        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd_);

        // Keeps the overlay out of screenshots, recordings and stream captures.
        // --capturable turns it off so the overlay can be diagnosed on screen.
        if (!capturable && !SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE))
            SetWindowDisplayAffinity(hwnd_, WDA_MONITOR);

        imguiReady_ = true;
        if (!resizeSurface(width_ = client.right - client.left, height_ = client.bottom - client.top))
            return false;

        RECT placed{};
        GetWindowRect(hwnd_, &placed);
        std::printf("[overlay] placed %ld,%ld %ldx%ld visible %d\n",
            placed.left, placed.top, placed.right - placed.left, placed.bottom - placed.top,
            IsWindowVisible(hwnd_) ? 1 : 0);
        return true;
    }

    void shutdown()
    {
        if (imguiReady_) {
            ImGui_ImplDX11_Shutdown();
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
            imguiReady_ = false;
        }
        releaseSurface();
        if (context_) { context_->Release(); context_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
        if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        if (classRegistered_ && hInstance_) {
            UnregisterClassW(className_, hInstance_);
            classRegistered_ = false;
        }
    }

    bool running() const { return target_ && IsWindow(target_) && IsWindow(hwnd_); }
    HWND hwnd() const { return hwnd_; }
    int width() const { return width_; }
    int height() const { return height_; }

    // 1.24: FPS cap (30..240). The overlay loop paces frames with the same
    // Sleep-based wait it always had; the cap only changes the interval.
    void setFrameLimit(float fps)
    {
        if (!std::isfinite(fps)) fps = 60.f;
        if (fps < 30.f) fps = 30.f;
        if (fps > 240.f) fps = 240.f;
        frameIntervalMs_ = 1000.f / fps;
    }

    // 1.24: render scale (0.5..1.5). Sizes the D3D render target; the present
    // path stretches it back onto the full-size DIB. Changing the scale forces
    // a surface resize on the next frame.
    void setRenderScale(float scale)
    {
        if (!std::isfinite(scale) || scale <= 0.f) scale = 1.f;
        if (scale < 0.5f) scale = 0.5f;
        if (scale > 1.5f) scale = 1.5f;
        if (std::fabs(scale - renderScale_) < 0.001f) return;
        renderScale_ = scale;
        surfaceW_ = 0; // forces resizeSurface on the next beginFrame
    }

    // Returns false when the caller should skip the frame.
    bool beginFrame()
    {
        if (!running()) return false;
        pumpMessages();
        if (!running()) return false;

        fitToGame();
        if (width_ <= 0 || height_ <= 0) return false;
        if (!renderTarget_ || width_ != surfaceW_ || height_ != surfaceH_) {
            if (!resizeSurface(width_, height_)) return false;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        // 1.24: with a render scale the ImGui space is the scaled target, so
        // DisplaySize and the mouse coordinates (window pixels) must agree.
        if (renderScale_ != 1.f) {
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(renderW_), static_cast<float>(renderH_));
            io.MousePos = ImVec2(io.MousePos.x * renderScale_, io.MousePos.y * renderScale_);
            io.MouseDelta = ImVec2(io.MouseDelta.x * renderScale_, io.MouseDelta.y * renderScale_);
        }
        return true;
    }

    void endFrame()
    {
        if (!context_ || !renderTarget_ || !staging_ || !dibBits_) return;
        ImGui::Render();

        const float clear[4]{ solid_ ? 0.15f : 0.f, solid_ ? 0.05f : 0.f,
            solid_ ? 0.25f : 0.f, solid_ ? 1.f : 0.f };
        context_->OMSetRenderTargets(1, &renderTarget_, nullptr);
        context_->ClearRenderTargetView(renderTarget_, clear);

        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(renderW_);
        vp.Height = static_cast<float>(renderH_);
        vp.MaxDepth = 1.f;
        context_->RSSetViewports(1, &vp);
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffff);

        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        context_->CopyResource(staging_, texture_);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(staging_, 0, D3D11_MAP_READ, 0, &mapped))) {
            // 1.24: scale == 1 keeps the row memcpy fast path; otherwise a
            // nearest-neighbour stretch maps the scaled target back onto the
            // full-size DIB (UpdateLayeredWindow cannot stretch).
            if (renderW_ == width_ && renderH_ == height_) {
                const size_t rowBytes = static_cast<size_t>(width_) * 4u;
                for (int y = 0; y < height_; ++y) {
                    std::memcpy(static_cast<uint8_t*>(dibBits_) + static_cast<size_t>(y) * rowBytes,
                        static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                        rowBytes);
                }
            } else {
                const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
                uint32_t* dst = static_cast<uint32_t*>(dibBits_);
                for (int y = 0; y < height_; ++y) {
                    const int sy = static_cast<int>(static_cast<long long>(y) * renderH_ / height_);
                    const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(sy) * mapped.RowPitch);
                    uint32_t* dstRow = dst + static_cast<size_t>(y) * static_cast<size_t>(width_);
                    for (int x = 0; x < width_; ++x) {
                        const int sx = static_cast<int>(static_cast<long long>(x) * renderW_ / width_);
                        dstRow[x] = srcRow[sx];
                    }
                }
            }
            context_->Unmap(staging_, 0);
        }

        present();

        // 1.24: FPS cap. 60 fps default keeps the read-back cost predictable
        // (the old hard-coded 15 ms wait), 30..240 follows the slider.
        const auto now = GetTickCount64();
        const LONG interval = static_cast<LONG>(frameIntervalMs_);
        if (lastFrameTick_ && now - lastFrameTick_ < interval)
            Sleep(static_cast<DWORD>(interval - (now - lastFrameTick_)));
        lastFrameTick_ = GetTickCount64();
    }

    void pumpMessages()
    {
        MSG msg{};
        while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    // Controls whether the mouse passes through to the game.
    void setInteractive(bool interactive)
    {
        if (!hwnd_) return;
        LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        if (interactive)
            style &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
        else
            style |= static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, style);
        interactive_ = interactive;
    }

    bool interactive() const { return interactive_; }

    // 1.29: live stream-proof toggle. WDA_EXCLUDEFROMCAPTURE keeps the overlay
    // out of screenshots and captures; WDA_NONE makes it visible again for
    // diagnosing. Falls back silently on old Windows builds that refuse it.
    void setCapturable(bool capturable)
    {
        if (!hwnd_) return;
        if (capturable) SetWindowDisplayAffinity(hwnd_, WDA_NONE);
        else if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE))
            SetWindowDisplayAffinity(hwnd_, WDA_MONITOR);
        capturable_ = capturable;
    }

    bool capturable() const { return capturable_; }

private:
    // Lowercase random word, length in [minLen, maxLen], written into out.
    static void makeWord(wchar_t* out, size_t cap, int minLen, int maxLen, uint64_t seed)
    {
        uint64_t s = seed ? seed : 0x9E3779B97F4A7C15ull;
        const auto next = [&s]() {
            s ^= s >> 12;
            s ^= s << 25;
            s ^= s >> 27;
            return static_cast<uint32_t>((s * 0x2545F4914F6CDD1Dull) >> 32);
        };
        int len = minLen + static_cast<int>(next() % static_cast<uint32_t>(maxLen - minLen + 1));
        if (len < 1) len = 1;
        if (static_cast<size_t>(len) >= cap) len = static_cast<int>(cap - 1);
        // Keep a vowel in the word so it reads like an ordinary window name.
        const wchar_t vowels[] = L"aeiou";
        for (int i = 0; i < len; ++i) {
            if (i == len / 2) out[i] = vowels[next() % 5u];
            else out[i] = static_cast<wchar_t>(L'a' + static_cast<wchar_t>(next() % 26u));
        }
        out[len] = L'\0';
    }

    struct EnumCtx {
        DWORD pid = 0;
        HWND found = nullptr;
    };

    static BOOL CALLBACK enumProc(HWND hwnd, LPARAM param)
    {
        auto* ctx = reinterpret_cast<EnumCtx*>(param);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;

        wchar_t cls[256]{};
        GetClassNameW(hwnd, cls, 256);
        wchar_t title[128]{};
        GetWindowTextW(hwnd, title, 128);
        // Unreal ships its game window under the "UnrealWindow" class; keep a
        // title fallback for the launcher / borderless wrapper.
        if (_wcsicmp(cls, L"UnrealWindow") != 0 && wcsstr(title, L"Fortnite") == nullptr) return TRUE;

        RECT r{};
        GetClientRect(hwnd, &r);
        if (r.right - r.left < 320 || r.bottom - r.top < 240) return TRUE;

        ctx->found = hwnd;
        return FALSE;
    }

    static HWND findGameWindow(DWORD pid)
    {
        EnumCtx ctx{};
        ctx.pid = pid;
        EnumWindows(&Overlay::enumProc, reinterpret_cast<LPARAM>(&ctx));
        return ctx.found;
    }

    bool createDevice()
    {
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        const D3D_FEATURE_LEVEL levels[]{ D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
        const HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            levels, 2, D3D11_SDK_VERSION, &device_, nullptr, &context_);
        if (FAILED(hr)) {
            std::printf("[overlay] D3D11CreateDevice 0x%08lX\n", static_cast<unsigned long>(hr));
            return false;
        }
        return true;
    }

    bool resizeSurface(int w, int h)
    {
        if (w <= 0 || h <= 0) return false;
        releaseSurface();

        // 1.24: render target at the scaled size; the DIB stays full size and
        // the present path stretches (or at scale 1, memcpys) between them.
        int rw = w, rh = h;
        if (renderScale_ != 1.f) {
            rw = std::max(1, static_cast<int>(std::lround(static_cast<double>(w) * renderScale_)));
            rh = std::max(1, static_cast<int>(std::lround(static_cast<double>(h) * renderScale_)));
        }
        renderW_ = rw;
        renderH_ = rh;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(rw);
        desc.Height = static_cast<UINT>(rh);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &texture_))) return false;
        if (FAILED(device_->CreateRenderTargetView(texture_, nullptr, &renderTarget_))) return false;

        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &staging_))) return false;

        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h; // top-down: matches the D3D row order
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        dib_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
        if (!dib_) return false;

        surfaceW_ = w;
        surfaceH_ = h;
        return true;
    }

    void releaseSurface()
    {
        if (renderTarget_) { renderTarget_->Release(); renderTarget_ = nullptr; }
        if (staging_) { staging_->Release(); staging_ = nullptr; }
        if (texture_) { texture_->Release(); texture_ = nullptr; }
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; dibBits_ = nullptr; }
        surfaceW_ = 0;
        surfaceH_ = 0;
    }

    void present()
    {
        if (!hwnd_ || !dib_ || !dibBits_) return;

        RECT client{};
        GetClientRect(target_, &client);
        POINT origin{ client.left, client.top };
        ClientToScreen(target_, &origin);

        const HDC screen = GetDC(nullptr);
        const HDC memory = CreateCompatibleDC(screen);
        const HGDIOBJ previous = SelectObject(memory, dib_);

        POINT destination{ origin.x, origin.y };
        SIZE size{ width_, height_ };
        POINT source{ 0, 0 };
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;
        if (!UpdateLayeredWindow(hwnd_, screen, &destination, &size, memory, &source, 0, &blend,
                ULW_ALPHA)
            && !layerReported_) {
            layerReported_ = true;
            std::printf("[overlay] UpdateLayeredWindow failed %lu\n", GetLastError());
        }

        SelectObject(memory, previous);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
    }

    void fitToGame()
    {
        if (!target_ || !hwnd_) return;
        RECT client{};
        GetClientRect(target_, &client);
        POINT origin{ client.left, client.top };
        ClientToScreen(target_, &origin);

        const int w = client.right - client.left;
        const int h = client.bottom - client.top;
        if (w <= 0 || h <= 0) return;

        if (w != width_ || h != height_) {
            width_ = w;
            height_ = h;
        }
        // UpdateLayeredWindow positions the surface; this only keeps the window
        // topmost and the right size for hit-testing when the menu is open.
        SetWindowPos(hwnd_, HWND_TOPMOST, origin.x, origin.y, w, h,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (ImGui::GetCurrentContext() != nullptr) {
            if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
        }
        if (msg == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND hwnd_ = nullptr;
    HWND target_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    wchar_t className_[32]{};
    wchar_t title_[32]{};
    bool classRegistered_ = false;
    DWORD targetPid_ = 0;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11Texture2D* texture_ = nullptr;
    ID3D11Texture2D* staging_ = nullptr;
    ID3D11RenderTargetView* renderTarget_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* dibBits_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int surfaceW_ = 0;
    int surfaceH_ = 0;
    int renderW_ = 0; // 1.24: scaled render target size (render scale)
    int renderH_ = 0;
    float renderScale_ = 1.f;
    float frameIntervalMs_ = 15.f; // 1.24: FPS cap interval (default matches the old 66 fps wait)
    bool interactive_ = false;
    bool capturable_ = false; // 1.29: live stream-proof toggle state
    bool imguiReady_ = false;
    bool solid_ = false;
    bool layerReported_ = false;
    ULONGLONG lastFrameTick_ = 0;
};

} // namespace wraith
