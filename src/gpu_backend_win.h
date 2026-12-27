#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "gpu_backend.h"

namespace electron_mpv {

// Minimal EGL/GLES2 types & ANGLE constants so Windows builds have zero external EGL header dependencies.
typedef void* EGLDisplay;
typedef void* EGLConfig;
typedef void* EGLContext;
typedef void* EGLSurface;
typedef void* EGLImageKHR;
typedef void* EGLClientBuffer;
typedef void* EGLDeviceEXT;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef int32_t EGLint;
typedef intptr_t EGLAttrib;

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;

constexpr EGLDisplay kEglNoDisplay = nullptr;
constexpr EGLContext kEglNoContext = nullptr;
constexpr EGLSurface kEglNoSurface = nullptr;
constexpr EGLImageKHR kEglNoImage = nullptr;
constexpr EGLint kEglNone = 0x3038;
constexpr EGLint kEglRedSize = 0x3024;
constexpr EGLint kEglGreenSize = 0x3023;
constexpr EGLint kEglBlueSize = 0x3022;
constexpr EGLint kEglAlphaSize = 0x3021;
constexpr EGLint kEglSurfaceType = 0x3033;
constexpr EGLint kEglPbufferBit = 0x0001;
constexpr EGLint kEglRenderableType = 0x3040;
constexpr EGLint kEglOpenglEs3Bit = 0x0040;
constexpr EGLint kEglContextClientVersion = 0x3098;
constexpr EGLint kEglExtensions = 0x3055;
constexpr EGLenum kEglOpenglEsApi = 0x30A0;
constexpr EGLint kEglBindToTextureRgba = 0x303A;
constexpr EGLint kEglTextureFormat = 0x3080;
constexpr EGLint kEglTextureTarget = 0x3081;
constexpr EGLint kEglTextureRgba = 0x305E;
constexpr EGLint kEglTexture2d = 0x305F;
constexpr EGLint kEglBackBuffer = 0x3084;
constexpr EGLint kEglWidth = 0x3057;
constexpr EGLint kEglHeight = 0x3056;
constexpr EGLenum kEglPlatformDeviceExt = 0x313F;
constexpr EGLenum kEglD3d11DeviceAngle = 0x33A1;
constexpr EGLenum kEglD3dTextureAngle = 0x33A3;
constexpr EGLenum kEglD3d11TextureAngle = 0x3484;

constexpr GLenum kGlTexture2d = 0x0DE1;
constexpr GLenum kGlTextureMinFilter = 0x2801;
constexpr GLenum kGlTextureMagFilter = 0x2800;
constexpr GLenum kGlTextureWrapS = 0x2802;
constexpr GLenum kGlTextureWrapT = 0x2803;
constexpr GLint kGlLinear = 0x2601;
constexpr GLint kGlClampToEdge = 0x812F;
constexpr GLenum kGlFramebuffer = 0x8D40;
constexpr GLenum kGlColorAttachment0 = 0x8CE0;
constexpr GLenum kGlFramebufferComplete = 0x8CD5;
constexpr GLint kGlRgba8 = 0x8058;
constexpr GLint kGlRgba16f = 0x881A;

inline HANDLE DuplicateWinNtHandle(HANDLE src) {
    if (!src) return nullptr;
    HANDLE dup = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), src, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        return nullptr;
    }
    return dup;
}

inline void QueryD3D11AdapterInfo(
    ID3D11Device* device,
    uint32_t& out_vendor,
    uint32_t& out_device,
    std::string& out_desc
) {
    out_vendor = 0;
    out_device = 0;
    out_desc.clear();
    if (!device) return;

    IDXGIDevice* dxgi_dev = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi_dev))) || !dxgi_dev) {
        return;
    }
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dxgi_dev->GetAdapter(&adapter)) && adapter) {
        DXGI_ADAPTER_DESC desc = {};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            out_vendor = desc.VendorId;
            out_device = desc.DeviceId;
            int needed = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
            if (needed > 1) {
                std::string utf8(static_cast<size_t>(needed - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, utf8.data(), needed, nullptr, nullptr);
                out_desc = std::move(utf8);
            }
        }
        adapter->Release();
    }
    dxgi_dev->Release();
}

inline bool CreateD3D11DeviceForAdapter(
    IDXGIAdapter* adapter,
    ID3D11Device** out_device,
    ID3D11DeviceContext** out_context
) {
    *out_device = nullptr;
    *out_context = nullptr;

    UINT create_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    D3D_FEATURE_LEVEL chosen_level = D3D_FEATURE_LEVEL_11_0;
    D3D_DRIVER_TYPE driver_type = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;

    HRESULT hr = D3D11CreateDevice(
        adapter,
        driver_type,
        nullptr,
        create_flags,
        feature_levels,
        static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
        D3D11_SDK_VERSION,
        out_device,
        &chosen_level,
        out_context
    );
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            adapter,
            driver_type,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &feature_levels[1],
            1,
            D3D11_SDK_VERSION,
            out_device,
            &chosen_level,
            out_context
        );
    }
    if (FAILED(hr) || !*out_device || !*out_context) {
        if (*out_context) { (*out_context)->Release(); *out_context = nullptr; }
        if (*out_device) { (*out_device)->Release(); *out_device = nullptr; }
        return false;
    }

    ID3D11Multithread* mt = nullptr;
    if (SUCCEEDED((*out_device)->QueryInterface(__uuidof(ID3D11Multithread), reinterpret_cast<void**>(&mt))) && mt) {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }
    return true;
}

inline IDXGIAdapter1* FindDxgiAdapterByIds(uint32_t vendor_id, uint32_t device_id) {
    if (vendor_id == 0) return nullptr;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
        return nullptr;
    }
    IDXGIAdapter1* fallback_vendor_match = nullptr;
    IDXGIAdapter1* exact_match = nullptr;
    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc = {};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            if (desc.VendorId == vendor_id && (device_id == 0 || desc.DeviceId == device_id)) {
                exact_match = adapter;
                break;
            }
            if (!fallback_vendor_match && desc.VendorId == vendor_id) {
                fallback_vendor_match = adapter;
                continue;
            }
        }
        adapter->Release();
    }
    factory->Release();
    if (exact_match) {
        if (fallback_vendor_match) fallback_vendor_match->Release();
        return exact_match;
    }
    return fallback_vendor_match;
}

class WinAngleD3D11Backend final : public RenderBackend {
public:
    ~WinAngleD3D11Backend() override {
        destroySurfaces();
        cleanupContext();
    }

    const char* name() const override { return "angle-d3d11"; }
    bool supportsSharedTexture() const override { return true; }
    bool supportsHdr() const override { return hdr_supported_; }
    uint32_t adapterVendorId() const override { return adapter_vendor_id_; }
    uint32_t adapterDeviceId() const override { return adapter_device_id_; }
    std::string adapterDescription() const override { return adapter_description_; }
    void setPreferredAdapter(uint32_t vendor_id, uint32_t device_id) override {
        preferred_vendor_id_ = vendor_id;
        preferred_device_id_ = device_id;
    }

    bool init(const MpvApi& api, mpv_handle* mpv, mpv_render_context** out_ctx, std::string& out_error) override {
        if (!loadAngleLibs(api, out_error)) {
            cleanupContext();
            return false;
        }

        bool created = false;
        if (preferred_vendor_id_ != 0) {
            IDXGIAdapter1* preferred = FindDxgiAdapterByIds(preferred_vendor_id_, preferred_device_id_);
            if (preferred) {
                created = CreateD3D11DeviceForAdapter(preferred, &d3d_device_, &d3d_context_);
                preferred->Release();
            }
        }
        if (!created) {
            created = CreateD3D11DeviceForAdapter(nullptr, &d3d_device_, &d3d_context_);
        }
        if (!created || !d3d_device_ || !d3d_context_) {
            out_error = "D3D11CreateDevice failed";
            cleanupContext();
            return false;
        }
        QueryD3D11AdapterInfo(d3d_device_, adapter_vendor_id_, adapter_device_id_, adapter_description_);

        egl_device_ = eglCreateDeviceANGLE_(kEglD3d11DeviceAngle, d3d_device_, nullptr);
        if (!egl_device_) {
            out_error = "eglCreateDeviceANGLE(EGL_D3D11_DEVICE_ANGLE) failed";
            cleanupContext();
            return false;
        }

        egl_display_ = eglGetPlatformDisplayEXT_(kEglPlatformDeviceExt, egl_device_, nullptr);
        if (egl_display_ == kEglNoDisplay) {
            out_error = "eglGetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT) failed";
            cleanupContext();
            return false;
        }

        EGLint major = 0, minor = 0;
        if (!eglInitialize_(egl_display_, &major, &minor)) {
            out_error = "ANGLE eglInitialize failed";
            cleanupContext();
            return false;
        }

        const char* exts = eglQueryString_(egl_display_, kEglExtensions);
        std::string ext_str = exts ? exts : "";
        has_d3d11_image_ = ext_str.find("EGL_ANGLE_image_d3d11_texture") != std::string::npos;
        has_d3d_pbuffer_ = ext_str.find("EGL_ANGLE_d3d_texture_client_buffer") != std::string::npos;

        if (!has_d3d11_image_ && !has_d3d_pbuffer_) {
            out_error = "ANGLE lacks both EGL_ANGLE_image_d3d11_texture and EGL_ANGLE_d3d_texture_client_buffer";
            cleanupContext();
            return false;
        }

        eglBindAPI_(kEglOpenglEsApi);

        static const EGLint cfg_attribs[] = {
            kEglSurfaceType, kEglPbufferBit,
            kEglRenderableType, kEglOpenglEs3Bit,
            kEglRedSize, 8,
            kEglGreenSize, 8,
            kEglBlueSize, 8,
            kEglAlphaSize, 8,
            kEglBindToTextureRgba, 1,
            kEglNone
        };
        EGLint num_cfg = 0;
        if (!eglChooseConfig_(egl_display_, cfg_attribs, &egl_config_, 1, &num_cfg) || num_cfg == 0) {
            out_error = "ANGLE eglChooseConfig failed";
            cleanupContext();
            return false;
        }

        static const EGLint ctx_attribs[] = {
            kEglContextClientVersion, 3,
            kEglNone
        };
        egl_context_ = eglCreateContext_(egl_display_, egl_config_, kEglNoContext, ctx_attribs);
        if (egl_context_ == kEglNoContext) {
            out_error = "ANGLE eglCreateContext (ES3) failed";
            cleanupContext();
            return false;
        }

        // Create a tiny dummy pbuffer surface so MakeCurrent succeeds even without surfaceless extension.
        static const EGLint pbuf_attribs[] = { kEglWidth, 1, kEglHeight, 1, kEglNone };
        dummy_surface_ = eglCreatePbufferSurface_(egl_display_, egl_config_, pbuf_attribs);

        if (!eglMakeCurrent_(egl_display_, dummy_surface_, dummy_surface_, egl_context_)) {
            out_error = "ANGLE eglMakeCurrent failed";
            cleanupContext();
            return false;
        }

        if (!resolveGlFunctions(out_error)) {
            cleanupContext();
            return false;
        }

        mpv_opengl_init_params gl_init = {
            &WinAngleD3D11Backend::getProcAddress,
            this
        };
        char api_type[] = MPV_RENDER_API_TYPE_OPENGL;
        int advanced = 1;

        mpv_render_param params[] = {
            { MPV_RENDER_PARAM_API_TYPE, api_type },
            { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
            { MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced },
            { MPV_RENDER_PARAM_INVALID, nullptr },
        };

        // Avoid probing legacy D3D9 dxva2-egl on a pure-D3D11 ANGLE context (which logs a noisy
        // "Failed to create EGL surface" error at startup) unless the user explicitly configured
        // gpu-hwdec-interop in mpv.conf. Restore "auto" if render_context_create fails so fallback
        // backends (e.g. WinWglD3D11Backend) start with default interop probing.
        bool forced_d3d11_egl_interop = false;
        if (api.get_property_string && api.free && api.set_property_string) {
            char* cur_interop = api.get_property_string(mpv, "gpu-hwdec-interop");
            bool is_auto = !cur_interop || std::strcmp(cur_interop, "auto") == 0;
            if (cur_interop) api.free(cur_interop);
            if (is_auto && api.set_property_string(mpv, "gpu-hwdec-interop", "d3d11-egl") >= 0) {
                forced_d3d11_egl_interop = true;
            }
        }

        int err = api.render_context_create(out_ctx, mpv, params);
        if (err == MPV_ERROR_INVALID_PARAMETER || err == MPV_ERROR_NOT_IMPLEMENTED) {
            mpv_render_param legacy_params[] = {
                { MPV_RENDER_PARAM_API_TYPE, api_type },
                { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                { MPV_RENDER_PARAM_INVALID, nullptr },
            };
            err = api.render_context_create(out_ctx, mpv, legacy_params);
        }
        if (err < 0) {
            if (forced_d3d11_egl_interop && api.set_property_string) {
                api.set_property_string(mpv, "gpu-hwdec-interop", "auto");
            }
            out_error = std::string("mpv_render_context_create (Windows ANGLE) failed: ") + api.error_string(err);
            cleanupContext();
            return false;
        }

        hdr_supported_ = probeHdrSupport();
        return true;
    }

    bool ensureSurface(int width, int height, bool hdr, bool& out_recreated, std::string& out_error) override {
        width = std::clamp(width, 16, kMaxSurfaceDim);
        height = std::clamp(height, 16, kMaxSurfaceDim);
        bool use_hdr = hdr && hdr_supported_;

        if (width == width_ && height == height_ && use_hdr == hdr_active_ && surfaces_ready_) {
            out_recreated = false;
            return true;
        }

        destroySurfaces();
        resetSlots();

        width_ = width;
        height_ = height;
        hdr_active_ = use_hdr;

        for (int i = 0; i < kSurfacePoolSize; ++i) {
            if (!createSlot(slots_[i], width_, height_, hdr_active_, out_error)) {
                if (hdr_active_) {
                    destroySurfaces();
                    hdr_supported_ = false;
                    hdr_active_ = false;
                    return ensureSurface(width, height, false, out_recreated, out_error);
                }
                destroySurfaces();
                out_recreated = false;
                return false;
            }
        }

        surfaces_ready_ = true;
        out_recreated = true;
        return true;
    }

    bool renderFrame(
        const MpvApi& api,
        mpv_render_context* ctx,
        int slot,
        FrameDescriptor& out_frame,
        std::string& out_error
    ) override {
        if (!surfaces_ready_ || slot < 0 || slot >= kSurfacePoolSize) {
            out_error = "Windows D3D11 surfaces not ready";
            return false;
        }

        const SurfaceSlot& s = slots_[slot];
        mpv_opengl_fbo fbo = {
            static_cast<int>(s.fbo),
            width_,
            height_,
            hdr_active_ ? kGlRgba16f : kGlRgba8
        };
        int flip_y = 0;
        int depth = hdr_active_ ? 16 : 8;

        mpv_render_param params[] = {
            { MPV_RENDER_PARAM_OPENGL_FBO, &fbo },
            { MPV_RENDER_PARAM_FLIP_Y, &flip_y },
            { MPV_RENDER_PARAM_DEPTH, &depth },
            { MPV_RENDER_PARAM_INVALID, nullptr },
        };

        int err = api.render_context_render(ctx, params);
        if (err < 0) {
            out_error = std::string("mpv_render_context_render (Windows ANGLE) failed: ") + api.error_string(err);
            return false;
        }

        if (glFlush_) glFlush_();
        else glFinish_();
        d3d_context_->Flush();

        HANDLE dup = DuplicateWinNtHandle(s.nt_handle);
        if (!dup) {
            out_error = "DuplicateHandle failed for Windows D3D11 shared texture";
            return false;
        }

        out_frame.type = FrameHandleType::WinNtHandle;
        out_frame.slot_id = slot;
        out_frame.width = width_;
        out_frame.height = height_;
        out_frame.pixel_format = hdr_active_ ? "rgbaf16" : "bgra";
        out_frame.hdr = hdr_active_;
        out_frame.nt_handle = reinterpret_cast<uintptr_t>(dup);
        out_frame.owns_nt_handle = true;

        auto now = std::chrono::steady_clock::now().time_since_epoch();
        out_frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        return true;
    }

    void shutdown(const MpvApi& api, mpv_render_context* ctx) override {
        if (egl_display_ != kEglNoDisplay && egl_context_ != kEglNoContext) {
            eglMakeCurrent_(egl_display_, dummy_surface_, dummy_surface_, egl_context_);
        }
        if (ctx) {
            api.render_context_free(ctx);
        }
        destroySurfaces();
        cleanupContext();
    }

private:
    struct SurfaceSlot {
        ID3D11Texture2D* d3d_tex = nullptr;
        HANDLE nt_handle = nullptr;
        EGLImageKHR egl_image = kEglNoImage;
        EGLSurface pbuffer = kEglNoSurface;
        GLuint texture = 0;
        GLuint fbo = 0;
    };

    static void* getProcAddress(void* ctx, const char* name) {
        auto* self = static_cast<WinAngleD3D11Backend*>(ctx);
        if (!self || !name) return nullptr;
        void* sym = self->eglGetProcAddress_ ? reinterpret_cast<void*>(self->eglGetProcAddress_(name)) : nullptr;
        if (sym) return sym;
        if (self->gles_lib_) {
            sym = reinterpret_cast<void*>(GetProcAddress(self->gles_lib_, name));
            if (sym) return sym;
        }
        if (self->egl_lib_) {
            sym = reinterpret_cast<void*>(GetProcAddress(self->egl_lib_, name));
            if (sym) return sym;
        }
        return nullptr;
    }

    static HMODULE loadDllFromPath(const std::wstring& full_path) {
        if (full_path.empty() || GetFileAttributesW(full_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return nullptr;
        }
        HMODULE mod = LoadLibraryExW(
            full_path.c_str(),
            nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
        );
        if (!mod) {
            mod = LoadLibraryExW(full_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        return mod;
    }

    static void addCandidateDir(std::vector<std::wstring>& dirs, std::wstring dir) {
        if (dir.empty()) return;
        if (dir.back() != L'\\' && dir.back() != L'/') {
            dir.push_back(L'\\');
        }
        for (const auto& existing : dirs) {
            if (_wcsicmp(existing.c_str(), dir.c_str()) == 0) return;
        }
        dirs.push_back(std::move(dir));
    }

    bool loadAngleLibs(const MpvApi& api, std::string& out_error) {
        // Electron <= 43 bundles libEGL.dll and libGLESv2.dll next to electron.exe, while
        // Electron 44+ statically links ANGLE into electron.exe without exporting EGL symbols.
        // Search alongside libmpv-2.dll (e.g. resources\libmpv\) first so apps can bundle
        // standalone ANGLE DLLs isolated from electron.exe, then fall back to <exeDir>.
        std::vector<std::wstring> candidate_dirs;
        if (api.lib_handle) {
            addCandidateDir(candidate_dirs, MpvApi::getModuleDirWide(api.lib_handle));
        }
        if (!api.loaded_path.empty()) {
            std::wstring loaded_wide = MpvApi::utf8ToWide(api.loaded_path);
            size_t slash = loaded_wide.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                addCandidateDir(candidate_dirs, loaded_wide.substr(0, slash + 1));
            }
        }
        std::wstring exe_dir = MpvApi::getExeDirWide();
        if (!exe_dir.empty()) {
            addCandidateDir(candidate_dirs, exe_dir + L"resources\\libmpv\\");
            addCandidateDir(candidate_dirs, exe_dir);
        }

        // Load libGLESv2.dll BEFORE libEGL.dll from the same directory:
        // 1. ANGLE's libEGL.dll dynamically calls LoadLibraryW(L"libGLESv2.dll") by bare name;
        //    preloading libGLESv2.dll ensures it binds to the matching bundled binary.
        // 2. Preloading libEGL.dll into the process module table ensures libmpv's d3d11-egl
        //    interop (LoadLibraryA("libEGL.dll")) reuses our active ANGLE module & EGLDisplay.
        for (const auto& dir : candidate_dirs) {
            gles_lib_ = loadDllFromPath(dir + L"libGLESv2.dll");
            if (!gles_lib_) continue;
            egl_lib_ = loadDllFromPath(dir + L"libEGL.dll");
            if (egl_lib_) break;
            FreeLibrary(gles_lib_);
            gles_lib_ = nullptr;
        }

        if (!egl_lib_ || !gles_lib_) {
            constexpr DWORD kSafeBareFlags =
                LOAD_LIBRARY_SEARCH_APPLICATION_DIR |
                LOAD_LIBRARY_SEARCH_SYSTEM32 |
                LOAD_LIBRARY_SEARCH_USER_DIRS;
            gles_lib_ = LoadLibraryExW(L"libGLESv2.dll", nullptr, kSafeBareFlags);
            if (gles_lib_) {
                egl_lib_ = LoadLibraryExW(L"libEGL.dll", nullptr, kSafeBareFlags);
                if (!egl_lib_) {
                    FreeLibrary(gles_lib_);
                    gles_lib_ = nullptr;
                }
            }
        }

        if (!egl_lib_ || !gles_lib_) {
            out_error = "Failed to load ANGLE (libGLESv2.dll / libEGL.dll)";
            return false;
        }

        eglInitialize_ = reinterpret_cast<decltype(eglInitialize_)>(GetProcAddress(egl_lib_, "eglInitialize"));
        eglTerminate_ = reinterpret_cast<decltype(eglTerminate_)>(GetProcAddress(egl_lib_, "eglTerminate"));
        eglBindAPI_ = reinterpret_cast<decltype(eglBindAPI_)>(GetProcAddress(egl_lib_, "eglBindAPI"));
        eglChooseConfig_ = reinterpret_cast<decltype(eglChooseConfig_)>(GetProcAddress(egl_lib_, "eglChooseConfig"));
        eglCreateContext_ = reinterpret_cast<decltype(eglCreateContext_)>(GetProcAddress(egl_lib_, "eglCreateContext"));
        eglDestroyContext_ = reinterpret_cast<decltype(eglDestroyContext_)>(GetProcAddress(egl_lib_, "eglDestroyContext"));
        eglMakeCurrent_ = reinterpret_cast<decltype(eglMakeCurrent_)>(GetProcAddress(egl_lib_, "eglMakeCurrent"));
        eglQueryString_ = reinterpret_cast<decltype(eglQueryString_)>(GetProcAddress(egl_lib_, "eglQueryString"));
        eglGetProcAddress_ = reinterpret_cast<decltype(eglGetProcAddress_)>(GetProcAddress(egl_lib_, "eglGetProcAddress"));
        eglCreatePbufferSurface_ = reinterpret_cast<decltype(eglCreatePbufferSurface_)>(GetProcAddress(egl_lib_, "eglCreatePbufferSurface"));
        eglCreatePbufferFromClientBuffer_ = reinterpret_cast<decltype(eglCreatePbufferFromClientBuffer_)>(GetProcAddress(egl_lib_, "eglCreatePbufferFromClientBuffer"));
        eglDestroySurface_ = reinterpret_cast<decltype(eglDestroySurface_)>(GetProcAddress(egl_lib_, "eglDestroySurface"));
        eglBindTexImage_ = reinterpret_cast<decltype(eglBindTexImage_)>(GetProcAddress(egl_lib_, "eglBindTexImage"));
        eglReleaseTexImage_ = reinterpret_cast<decltype(eglReleaseTexImage_)>(GetProcAddress(egl_lib_, "eglReleaseTexImage"));

        if (!eglInitialize_ || !eglTerminate_ || !eglBindAPI_ || !eglChooseConfig_ ||
            !eglCreateContext_ || !eglDestroyContext_ || !eglMakeCurrent_ || !eglQueryString_ ||
            !eglGetProcAddress_ || !eglCreatePbufferSurface_ || !eglDestroySurface_) {
            out_error = "Missing core EGL symbols in libEGL.dll";
            return false;
        }

        eglCreateDeviceANGLE_ = reinterpret_cast<decltype(eglCreateDeviceANGLE_)>(eglGetProcAddress_("eglCreateDeviceANGLE"));
        eglReleaseDeviceANGLE_ = reinterpret_cast<decltype(eglReleaseDeviceANGLE_)>(eglGetProcAddress_("eglReleaseDeviceANGLE"));
        eglGetPlatformDisplayEXT_ = reinterpret_cast<decltype(eglGetPlatformDisplayEXT_)>(eglGetProcAddress_("eglGetPlatformDisplayEXT"));
        eglCreateImageKHR_ = reinterpret_cast<decltype(eglCreateImageKHR_)>(eglGetProcAddress_("eglCreateImageKHR"));
        eglDestroyImageKHR_ = reinterpret_cast<decltype(eglDestroyImageKHR_)>(eglGetProcAddress_("eglDestroyImageKHR"));

        if (!eglCreateDeviceANGLE_ || !eglGetPlatformDisplayEXT_) {
            out_error = "Missing ANGLE device extensions in libEGL.dll";
            return false;
        }
        return true;
    }

    bool resolveGlFunctions(std::string& out_error) {
        glGenTextures_ = reinterpret_cast<decltype(glGenTextures_)>(getProcAddress(this, "glGenTextures"));
        glDeleteTextures_ = reinterpret_cast<decltype(glDeleteTextures_)>(getProcAddress(this, "glDeleteTextures"));
        glBindTexture_ = reinterpret_cast<decltype(glBindTexture_)>(getProcAddress(this, "glBindTexture"));
        glTexParameteri_ = reinterpret_cast<decltype(glTexParameteri_)>(getProcAddress(this, "glTexParameteri"));
        glGenFramebuffers_ = reinterpret_cast<decltype(glGenFramebuffers_)>(getProcAddress(this, "glGenFramebuffers"));
        glDeleteFramebuffers_ = reinterpret_cast<decltype(glDeleteFramebuffers_)>(getProcAddress(this, "glDeleteFramebuffers"));
        glBindFramebuffer_ = reinterpret_cast<decltype(glBindFramebuffer_)>(getProcAddress(this, "glBindFramebuffer"));
        glFramebufferTexture2D_ = reinterpret_cast<decltype(glFramebufferTexture2D_)>(getProcAddress(this, "glFramebufferTexture2D"));
        glCheckFramebufferStatus_ = reinterpret_cast<decltype(glCheckFramebufferStatus_)>(getProcAddress(this, "glCheckFramebufferStatus"));
        glFlush_ = reinterpret_cast<decltype(glFlush_)>(getProcAddress(this, "glFlush"));
        glFinish_ = reinterpret_cast<decltype(glFinish_)>(getProcAddress(this, "glFinish"));
        glEGLImageTargetTexture2DOES_ = reinterpret_cast<decltype(glEGLImageTargetTexture2DOES_)>(
            getProcAddress(this, "glEGLImageTargetTexture2DOES")
        );

        if (!glGenTextures_ || !glDeleteTextures_ || !glBindTexture_ || !glTexParameteri_ ||
            !glGenFramebuffers_ || !glDeleteFramebuffers_ || !glBindFramebuffer_ ||
            !glFramebufferTexture2D_ || !glCheckFramebufferStatus_ || (!glFlush_ && !glFinish_)) {
            out_error = "Missing core GLES2/3 symbols in libGLESv2.dll";
            return false;
        }
        return true;
    }

    bool probeHdrSupport() {
        SurfaceSlot probe;
        std::string ignore_err;
        bool ok = createSlot(probe, 64, 64, true, ignore_err);
        destroySlot(probe);
        return ok;
    }

    bool createSlot(SurfaceSlot& slot, int w, int h, bool hdr, std::string& out_error) {
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = static_cast<UINT>(w);
        desc.Height = static_cast<UINT>(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        // Electron's sharedTexture expects NT HANDLE without keyed mutex for bgra/rgba/rgbaf16.
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;

        HRESULT hr = d3d_device_->CreateTexture2D(&desc, nullptr, &slot.d3d_tex);
        if (FAILED(hr) || !slot.d3d_tex) {
            out_error = "ID3D11Device::CreateTexture2D failed";
            return false;
        }

        IDXGIResource1* dxgi_res = nullptr;
        hr = slot.d3d_tex->QueryInterface(__uuidof(IDXGIResource1), reinterpret_cast<void**>(&dxgi_res));
        if (FAILED(hr) || !dxgi_res) {
            out_error = "QueryInterface(IDXGIResource1) failed";
            destroySlot(slot);
            return false;
        }

        hr = dxgi_res->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr, &slot.nt_handle);
        dxgi_res->Release();
        if (FAILED(hr) || !slot.nt_handle) {
            out_error = "IDXGIResource1::CreateSharedHandle failed";
            destroySlot(slot);
            return false;
        }

        glGenTextures_(1, &slot.texture);
        glBindTexture_(kGlTexture2d, slot.texture);
        glTexParameteri_(kGlTexture2d, kGlTextureMinFilter, kGlLinear);
        glTexParameteri_(kGlTexture2d, kGlTextureMagFilter, kGlLinear);
        glTexParameteri_(kGlTexture2d, kGlTextureWrapS, kGlClampToEdge);
        glTexParameteri_(kGlTexture2d, kGlTextureWrapT, kGlClampToEdge);

        bool bound = false;
        if (has_d3d11_image_ && eglCreateImageKHR_ && glEGLImageTargetTexture2DOES_) {
            static const EGLint img_attribs[] = { kEglNone };
            slot.egl_image = eglCreateImageKHR_(
                egl_display_, kEglNoContext, kEglD3d11TextureAngle,
                reinterpret_cast<EGLClientBuffer>(slot.d3d_tex), img_attribs
            );
            if (slot.egl_image != kEglNoImage) {
                glEGLImageTargetTexture2DOES_(kGlTexture2d, slot.egl_image);
                bound = true;
            }
        }

        if (!bound && has_d3d_pbuffer_ && eglCreatePbufferFromClientBuffer_ && eglBindTexImage_) {
            static const EGLint pb_attribs[] = { kEglNone };
            slot.pbuffer = eglCreatePbufferFromClientBuffer_(
                egl_display_, kEglD3dTextureAngle,
                reinterpret_cast<EGLClientBuffer>(slot.d3d_tex), egl_config_, pb_attribs
            );
            if (slot.pbuffer != kEglNoSurface) {
                bound = eglBindTexImage_(egl_display_, slot.pbuffer, kEglBackBuffer) != 0;
            }
        }
        glBindTexture_(kGlTexture2d, 0);

        if (!bound) {
            out_error = "Failed to bind D3D11 texture into ANGLE GL texture";
            destroySlot(slot);
            return false;
        }

        glGenFramebuffers_(1, &slot.fbo);
        glBindFramebuffer_(kGlFramebuffer, slot.fbo);
        glFramebufferTexture2D_(kGlFramebuffer, kGlColorAttachment0, kGlTexture2d, slot.texture, 0);
        GLenum status = glCheckFramebufferStatus_(kGlFramebuffer);
        glBindFramebuffer_(kGlFramebuffer, 0);

        if (status != kGlFramebufferComplete) {
            out_error = "ANGLE D3D11 FBO is incomplete";
            destroySlot(slot);
            return false;
        }
        return true;
    }

    void destroySlot(SurfaceSlot& s) {
        if (s.fbo && glDeleteFramebuffers_) {
            glDeleteFramebuffers_(1, &s.fbo);
            s.fbo = 0;
        }
        if (s.texture && glDeleteTextures_) {
            glDeleteTextures_(1, &s.texture);
            s.texture = 0;
        }
        if (s.egl_image != kEglNoImage && eglDestroyImageKHR_ && egl_display_ != kEglNoDisplay) {
            eglDestroyImageKHR_(egl_display_, s.egl_image);
            s.egl_image = kEglNoImage;
        }
        if (s.pbuffer != kEglNoSurface && eglDestroySurface_ && egl_display_ != kEglNoDisplay) {
            if (eglReleaseTexImage_) {
                eglReleaseTexImage_(egl_display_, s.pbuffer, kEglBackBuffer);
            }
            eglDestroySurface_(egl_display_, s.pbuffer);
            s.pbuffer = kEglNoSurface;
        }
        if (s.nt_handle) {
            CloseHandle(s.nt_handle);
            s.nt_handle = nullptr;
        }
        if (s.d3d_tex) {
            s.d3d_tex->Release();
            s.d3d_tex = nullptr;
        }
    }

    void destroySurfaces() {
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            destroySlot(slots_[i]);
        }
        surfaces_ready_ = false;
    }

    void cleanupContext() {
        if (egl_display_ != kEglNoDisplay) {
            if (eglMakeCurrent_) eglMakeCurrent_(egl_display_, kEglNoSurface, kEglNoSurface, kEglNoContext);
            if (dummy_surface_ != kEglNoSurface && eglDestroySurface_) {
                eglDestroySurface_(egl_display_, dummy_surface_);
                dummy_surface_ = kEglNoSurface;
            }
            if (egl_context_ != kEglNoContext && eglDestroyContext_) {
                eglDestroyContext_(egl_display_, egl_context_);
                egl_context_ = kEglNoContext;
            }
            if (eglTerminate_) eglTerminate_(egl_display_);
            egl_display_ = kEglNoDisplay;
        }
        if (egl_device_ && eglReleaseDeviceANGLE_) {
            eglReleaseDeviceANGLE_(egl_device_);
            egl_device_ = nullptr;
        }
        if (d3d_context_) { d3d_context_->Release(); d3d_context_ = nullptr; }
        if (d3d_device_) { d3d_device_->Release(); d3d_device_ = nullptr; }
        if (egl_lib_) { FreeLibrary(egl_lib_); egl_lib_ = nullptr; }
        if (gles_lib_) { FreeLibrary(gles_lib_); gles_lib_ = nullptr; }
    }

    ID3D11Device* d3d_device_ = nullptr;
    ID3D11DeviceContext* d3d_context_ = nullptr;
    uint32_t preferred_vendor_id_ = 0;
    uint32_t preferred_device_id_ = 0;
    uint32_t adapter_vendor_id_ = 0;
    uint32_t adapter_device_id_ = 0;
    std::string adapter_description_;
    EGLDeviceEXT egl_device_ = nullptr;
    EGLDisplay egl_display_ = kEglNoDisplay;
    EGLConfig egl_config_ = nullptr;
    EGLContext egl_context_ = kEglNoContext;
    EGLSurface dummy_surface_ = kEglNoSurface;

    bool has_d3d11_image_ = false;
    bool has_d3d_pbuffer_ = false;
    bool hdr_supported_ = false;
    bool hdr_active_ = false;
    bool surfaces_ready_ = false;
    int width_ = 0;
    int height_ = 0;
    std::array<SurfaceSlot, kSurfacePoolSize> slots_;

    HMODULE egl_lib_ = nullptr;
    HMODULE gles_lib_ = nullptr;

    EGLBoolean (__stdcall* eglInitialize_)(EGLDisplay, EGLint*, EGLint*) = nullptr;
    EGLBoolean (__stdcall* eglTerminate_)(EGLDisplay) = nullptr;
    EGLBoolean (__stdcall* eglBindAPI_)(EGLenum) = nullptr;
    EGLBoolean (__stdcall* eglChooseConfig_)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = nullptr;
    EGLContext (__stdcall* eglCreateContext_)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = nullptr;
    EGLBoolean (__stdcall* eglDestroyContext_)(EGLDisplay, EGLContext) = nullptr;
    EGLBoolean (__stdcall* eglMakeCurrent_)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    const char* (__stdcall* eglQueryString_)(EGLDisplay, EGLint) = nullptr;
    void* (__stdcall* eglGetProcAddress_)(const char*) = nullptr;
    EGLSurface (__stdcall* eglCreatePbufferSurface_)(EGLDisplay, EGLConfig, const EGLint*) = nullptr;
    EGLSurface (__stdcall* eglCreatePbufferFromClientBuffer_)(EGLDisplay, EGLenum, EGLClientBuffer, EGLConfig, const EGLint*) = nullptr;
    EGLBoolean (__stdcall* eglDestroySurface_)(EGLDisplay, EGLSurface) = nullptr;
    EGLBoolean (__stdcall* eglBindTexImage_)(EGLDisplay, EGLSurface, EGLint) = nullptr;
    EGLBoolean (__stdcall* eglReleaseTexImage_)(EGLDisplay, EGLSurface, EGLint) = nullptr;
    EGLDeviceEXT (__stdcall* eglCreateDeviceANGLE_)(EGLint, void*, const EGLAttrib*) = nullptr;
    EGLBoolean (__stdcall* eglReleaseDeviceANGLE_)(EGLDeviceEXT) = nullptr;
    EGLDisplay (__stdcall* eglGetPlatformDisplayEXT_)(EGLenum, void*, const EGLint*) = nullptr;
    EGLImageKHR (__stdcall* eglCreateImageKHR_)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint*) = nullptr;
    EGLBoolean (__stdcall* eglDestroyImageKHR_)(EGLDisplay, EGLImageKHR) = nullptr;

    void (__stdcall* glGenTextures_)(GLsizei, GLuint*) = nullptr;
    void (__stdcall* glDeleteTextures_)(GLsizei, const GLuint*) = nullptr;
    void (__stdcall* glBindTexture_)(GLenum, GLuint) = nullptr;
    void (__stdcall* glTexParameteri_)(GLenum, GLenum, GLint) = nullptr;
    void (__stdcall* glGenFramebuffers_)(GLsizei, GLuint*) = nullptr;
    void (__stdcall* glDeleteFramebuffers_)(GLsizei, const GLuint*) = nullptr;
    void (__stdcall* glBindFramebuffer_)(GLenum, GLuint) = nullptr;
    void (__stdcall* glFramebufferTexture2D_)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (__stdcall* glCheckFramebufferStatus_)(GLenum) = nullptr;
    void (__stdcall* glFlush_)(void) = nullptr;
    void (__stdcall* glFinish_)(void) = nullptr;
    void (__stdcall* glEGLImageTargetTexture2DOES_)(GLenum, EGLImageKHR) = nullptr;
};

// WGL + WGL_NV_DX_interop2 D3D11 backend for Electron 44+ where ANGLE is statically linked
// into electron.exe (no separate libEGL.dll / libGLESv2.dll shipped).
constexpr int kWglContextMajorVersionArb = 0x2091;
constexpr int kWglContextMinorVersionArb = 0x2092;
constexpr int kWglContextProfileMaskArb = 0x9126;
constexpr int kWglContextCoreProfileBitArb = 0x00000001;
constexpr GLenum kWglAccessReadWriteNv = 0x0001;

class WinWglD3D11Backend final : public RenderBackend {
public:
    ~WinWglD3D11Backend() override {
        destroySurfaces();
        cleanupContext();
    }

    const char* name() const override { return "wgl-d3d11"; }
    bool supportsSharedTexture() const override { return true; }
    bool supportsHdr() const override { return hdr_supported_; }
    uint32_t adapterVendorId() const override { return adapter_vendor_id_; }
    uint32_t adapterDeviceId() const override { return adapter_device_id_; }
    std::string adapterDescription() const override { return adapter_description_; }
    bool usesCrossAdapterBridge() const override { return cross_adapter_bridge_; }
    void setPreferredAdapter(uint32_t vendor_id, uint32_t device_id) override {
        preferred_vendor_id_ = vendor_id;
        preferred_device_id_ = device_id;
    }

    bool init(const MpvApi& api, mpv_handle* mpv, mpv_render_context** out_ctx, std::string& out_error) override {
        if (!initWglContext(out_error)) {
            cleanupContext();
            return false;
        }

        if (!resolveGlFunctions(out_error)) {
            cleanupContext();
            return false;
        }

        if (!initD3D11Interop(out_error)) {
            cleanupContext();
            return false;
        }

        mpv_opengl_init_params gl_init = {
            &WinWglD3D11Backend::getProcAddress,
            this
        };
        char api_type[] = MPV_RENDER_API_TYPE_OPENGL;
        int advanced = 1;

        mpv_render_param params[] = {
            { MPV_RENDER_PARAM_API_TYPE, api_type },
            { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
            { MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced },
            { MPV_RENDER_PARAM_INVALID, nullptr },
        };

        int err = api.render_context_create(out_ctx, mpv, params);
        if (err == MPV_ERROR_INVALID_PARAMETER || err == MPV_ERROR_NOT_IMPLEMENTED) {
            mpv_render_param legacy_params[] = {
                { MPV_RENDER_PARAM_API_TYPE, api_type },
                { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                { MPV_RENDER_PARAM_INVALID, nullptr },
            };
            err = api.render_context_create(out_ctx, mpv, legacy_params);
        }
        if (err < 0) {
            out_error = std::string("mpv_render_context_create (Windows WGL) failed: ") + api.error_string(err);
            cleanupContext();
            return false;
        }

        hdr_supported_ = probeHdrSupport();
        return true;
    }

    bool ensureSurface(int width, int height, bool hdr, bool& out_recreated, std::string& out_error) override {
        width = std::clamp(width, 16, kMaxSurfaceDim);
        height = std::clamp(height, 16, kMaxSurfaceDim);
        bool use_hdr = hdr && hdr_supported_;

        if (width == width_ && height == height_ && use_hdr == hdr_active_ && surfaces_ready_) {
            out_recreated = false;
            return true;
        }

        destroySurfaces();
        resetSlots();

        width_ = width;
        height_ = height;
        hdr_active_ = use_hdr;

        for (int i = 0; i < kSurfacePoolSize; ++i) {
            if (!createSlot(slots_[i], width_, height_, hdr_active_, out_error)) {
                if (hdr_active_) {
                    destroySurfaces();
                    hdr_supported_ = false;
                    hdr_active_ = false;
                    return ensureSurface(width, height, false, out_recreated, out_error);
                }
                destroySurfaces();
                out_recreated = false;
                return false;
            }
        }

        surfaces_ready_ = true;
        out_recreated = true;
        return true;
    }

    bool renderFrame(
        const MpvApi& api,
        mpv_render_context* ctx,
        int slot,
        FrameDescriptor& out_frame,
        std::string& out_error
    ) override {
        if (!surfaces_ready_ || slot < 0 || slot >= kSurfacePoolSize) {
            out_error = "Windows WGL/D3D11 surfaces not ready";
            return false;
        }

        SurfaceSlot& s = slots_[slot];
        if (!wglDXLockObjectsNV_(gl_dx_device_, 1, &s.dx_object)) {
            out_error = "wglDXLockObjectsNV failed";
            return false;
        }

        mpv_opengl_fbo fbo = {
            static_cast<int>(s.fbo),
            width_,
            height_,
            hdr_active_ ? kGlRgba16f : kGlRgba8
        };
        int flip_y = 0;
        int depth = hdr_active_ ? 16 : 8;

        mpv_render_param params[] = {
            { MPV_RENDER_PARAM_OPENGL_FBO, &fbo },
            { MPV_RENDER_PARAM_FLIP_Y, &flip_y },
            { MPV_RENDER_PARAM_DEPTH, &depth },
            { MPV_RENDER_PARAM_INVALID, nullptr },
        };

        int err = api.render_context_render(ctx, params);
        if (glFlush_) glFlush_();
        else glFinish_();
        wglDXUnlockObjectsNV_(gl_dx_device_, 1, &s.dx_object);

        if (!is_message_window_ && hwnd_) {
            MSG msg = {};
            while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        if (err < 0) {
            out_error = std::string("mpv_render_context_render (Windows WGL) failed: ") + api.error_string(err);
            return false;
        }

        if (export_d3d_device_ && export_d3d_context_ && s.staging_tex && s.upload_tex && s.render_tex) {
            d3d_context_->CopyResource(s.staging_tex, s.render_tex);
            D3D11_MAPPED_SUBRESOURCE src_map = {};
            HRESULT hr = d3d_context_->Map(s.staging_tex, 0, D3D11_MAP_READ, 0, &src_map);
            if (FAILED(hr) || !src_map.pData) {
                out_error = "Failed to map cross-adapter staging texture";
                return false;
            }
            D3D11_MAPPED_SUBRESOURCE dst_map = {};
            hr = export_d3d_context_->Map(s.upload_tex, 0, D3D11_MAP_WRITE, 0, &dst_map);
            if (FAILED(hr) || !dst_map.pData) {
                d3d_context_->Unmap(s.staging_tex, 0);
                out_error = "Failed to map cross-adapter upload texture";
                return false;
            }
            const size_t row_bytes = static_cast<size_t>(width_) * (hdr_active_ ? 8U : 4U);
            if (src_map.RowPitch == dst_map.RowPitch) {
                std::memcpy(dst_map.pData, src_map.pData, static_cast<size_t>(src_map.RowPitch) * static_cast<size_t>(height_));
            } else {
                const uint8_t* src_ptr = static_cast<const uint8_t*>(src_map.pData);
                uint8_t* dst_ptr = static_cast<uint8_t*>(dst_map.pData);
                for (int y = 0; y < height_; ++y) {
                    std::memcpy(dst_ptr, src_ptr, row_bytes);
                    src_ptr += src_map.RowPitch;
                    dst_ptr += dst_map.RowPitch;
                }
            }
            export_d3d_context_->Unmap(s.upload_tex, 0);
            d3d_context_->Unmap(s.staging_tex, 0);
            export_d3d_context_->CopyResource(s.d3d_tex, s.upload_tex);
            export_d3d_context_->Flush();
        } else {
            if (s.render_tex) {
                d3d_context_->CopyResource(s.d3d_tex, s.render_tex);
            }
            d3d_context_->Flush();
        }

        HANDLE dup = DuplicateWinNtHandle(s.nt_handle);
        if (!dup) {
            out_error = "DuplicateHandle failed for Windows WGL/D3D11 shared texture";
            return false;
        }

        out_frame.type = FrameHandleType::WinNtHandle;
        out_frame.slot_id = slot;
        out_frame.width = width_;
        out_frame.height = height_;
        out_frame.pixel_format = hdr_active_ ? "rgbaf16" : "bgra";
        out_frame.hdr = hdr_active_;
        out_frame.nt_handle = reinterpret_cast<uintptr_t>(dup);
        out_frame.owns_nt_handle = true;

        auto now = std::chrono::steady_clock::now().time_since_epoch();
        out_frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        return true;
    }

    void shutdown(const MpvApi& api, mpv_render_context* ctx) override {
        if (hdc_ && hglrc_ && wglMakeCurrent_) {
            wglMakeCurrent_(hdc_, hglrc_);
        }
        if (ctx) {
            api.render_context_free(ctx);
        }
        destroySurfaces();
        cleanupContext();
    }

private:
    struct SurfaceSlot {
        ID3D11Texture2D* d3d_tex = nullptr;
        ID3D11Texture2D* render_tex = nullptr;   // Non-shared WGL_NV_DX_interop2 render target on d3d_device_
        ID3D11Texture2D* staging_tex = nullptr;  // Cross-adapter CPU readback staging texture (only when WGL != Electron GPU)
        ID3D11Texture2D* upload_tex = nullptr;   // Cross-adapter CPU write staging texture on export_d3d_device_
        HANDLE nt_handle = nullptr;
        HANDLE dx_object = nullptr;
        GLuint texture = 0;
        GLuint fbo = 0;
    };

    static bool isValidWglProc(void* p) {
        uintptr_t v = reinterpret_cast<uintptr_t>(p);
        return v != 0 && v != 1 && v != 2 && v != 3 && v != static_cast<uintptr_t>(-1);
    }

    static void* getProcAddress(void* ctx, const char* name) {
        auto* self = static_cast<WinWglD3D11Backend*>(ctx);
        if (!self || !name) return nullptr;
        if (self->wglGetProcAddress_) {
            void* sym = reinterpret_cast<void*>(self->wglGetProcAddress_(name));
            if (isValidWglProc(sym)) return sym;
        }
        if (self->opengl32_lib_) {
            void* sym = reinterpret_cast<void*>(GetProcAddress(self->opengl32_lib_, name));
            if (sym) return sym;
        }
        return nullptr;
    }

    bool initWglContext(std::string& out_error) {
        opengl32_lib_ = LoadLibraryA("opengl32.dll");
        if (!opengl32_lib_) {
            out_error = "Failed to load opengl32.dll";
            return false;
        }

        wglCreateContext_ = reinterpret_cast<decltype(wglCreateContext_)>(GetProcAddress(opengl32_lib_, "wglCreateContext"));
        wglDeleteContext_ = reinterpret_cast<decltype(wglDeleteContext_)>(GetProcAddress(opengl32_lib_, "wglDeleteContext"));
        wglMakeCurrent_ = reinterpret_cast<decltype(wglMakeCurrent_)>(GetProcAddress(opengl32_lib_, "wglMakeCurrent"));
        wglGetProcAddress_ = reinterpret_cast<decltype(wglGetProcAddress_)>(GetProcAddress(opengl32_lib_, "wglGetProcAddress"));

        if (!wglCreateContext_ || !wglDeleteContext_ || !wglMakeCurrent_ || !wglGetProcAddress_) {
            out_error = "Missing core WGL symbols in opengl32.dll";
            return false;
        }

        static std::once_flag class_once;
        static bool class_ok = false;
        HINSTANCE hinst = GetModuleHandleW(nullptr);
        std::call_once(class_once, [hinst]() {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.style = CS_OWNDC;
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = hinst;
            wc.lpszClassName = L"ElectronLibmpvWglHidden";
            ATOM atom = RegisterClassExW(&wc);
            class_ok = (atom != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS);
        });
        if (!class_ok) {
            out_error = "Failed to register CS_OWNDC window class for WGL";
            return false;
        }

        auto tryCreateAndSetPixelFormat = [&](bool use_message_only) -> bool {
            hwnd_ = CreateWindowExW(
                use_message_only ? 0 : (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW),
                L"ElectronLibmpvWglHidden",
                L"",
                WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                0, 0, 1, 1,
                use_message_only ? HWND_MESSAGE : nullptr,
                nullptr, hinst, nullptr
            );
            if (!hwnd_) return false;
            is_message_window_ = use_message_only;

            hdc_ = GetDC(hwnd_);
            if (!hdc_) {
                DestroyWindow(hwnd_);
                hwnd_ = nullptr;
                return false;
            }

            PIXELFORMATDESCRIPTOR pfd = {};
            pfd.nSize = sizeof(pfd);
            pfd.nVersion = 1;
            pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
            pfd.iPixelType = PFD_TYPE_RGBA;
            pfd.cColorBits = 32;
            pfd.cAlphaBits = 8;
            pfd.iLayerType = PFD_MAIN_PLANE;

            int pf = ChoosePixelFormat(hdc_, &pfd);
            if (pf == 0 || !SetPixelFormat(hdc_, pf, &pfd)) {
                ReleaseDC(hwnd_, hdc_);
                hdc_ = nullptr;
                DestroyWindow(hwnd_);
                hwnd_ = nullptr;
                return false;
            }
            return true;
        };

        if (!tryCreateAndSetPixelFormat(true) && !tryCreateAndSetPixelFormat(false)) {
            out_error = "Failed to create hidden WGL window or set pixel format";
            return false;
        }

        HGLRC legacy_ctx = wglCreateContext_(hdc_);
        if (!legacy_ctx) {
            out_error = "wglCreateContext failed";
            return false;
        }

        if (!wglMakeCurrent_(hdc_, legacy_ctx)) {
            wglDeleteContext_(legacy_ctx);
            out_error = "wglMakeCurrent failed";
            return false;
        }

        // Upgrade to a modern OpenGL Core Profile context if supported by the driver.
        using WglCreateContextAttribsArbFn = HGLRC (WINAPI*)(HDC, HGLRC, const int*);
        auto create_attribs = reinterpret_cast<WglCreateContextAttribsArbFn>(getProcAddress(this, "wglCreateContextAttribsARB"));
        HGLRC chosen_ctx = legacy_ctx;
        if (create_attribs) {
            static const int versions[][2] = { { 4, 5 }, { 4, 0 }, { 3, 3 } };
            for (const auto& ver : versions) {
                int attribs[] = {
                    kWglContextMajorVersionArb, ver[0],
                    kWglContextMinorVersionArb, ver[1],
                    kWglContextProfileMaskArb, kWglContextCoreProfileBitArb,
                    0
                };
                HGLRC core_ctx = create_attribs(hdc_, nullptr, attribs);
                if (core_ctx) {
                    if (wglMakeCurrent_(hdc_, core_ctx)) {
                        wglDeleteContext_(legacy_ctx);
                        chosen_ctx = core_ctx;
                        break;
                    }
                    wglDeleteContext_(core_ctx);
                    wglMakeCurrent_(hdc_, legacy_ctx);
                }
            }
        }
        hglrc_ = chosen_ctx;

        wglDXOpenDeviceNV_ = reinterpret_cast<decltype(wglDXOpenDeviceNV_)>(getProcAddress(this, "wglDXOpenDeviceNV"));
        wglDXCloseDeviceNV_ = reinterpret_cast<decltype(wglDXCloseDeviceNV_)>(getProcAddress(this, "wglDXCloseDeviceNV"));
        wglDXRegisterObjectNV_ = reinterpret_cast<decltype(wglDXRegisterObjectNV_)>(getProcAddress(this, "wglDXRegisterObjectNV"));
        wglDXUnregisterObjectNV_ = reinterpret_cast<decltype(wglDXUnregisterObjectNV_)>(getProcAddress(this, "wglDXUnregisterObjectNV"));
        wglDXLockObjectsNV_ = reinterpret_cast<decltype(wglDXLockObjectsNV_)>(getProcAddress(this, "wglDXLockObjectsNV"));
        wglDXUnlockObjectsNV_ = reinterpret_cast<decltype(wglDXUnlockObjectsNV_)>(getProcAddress(this, "wglDXUnlockObjectsNV"));

        if (!wglDXOpenDeviceNV_ || !wglDXCloseDeviceNV_ || !wglDXRegisterObjectNV_ ||
            !wglDXUnregisterObjectNV_ || !wglDXLockObjectsNV_ || !wglDXUnlockObjectsNV_) {
            out_error = "OpenGL driver does not expose WGL_NV_DX_interop2";
            return false;
        }
        return true;
    }

    bool resolveGlFunctions(std::string& out_error) {
        glGenTextures_ = reinterpret_cast<decltype(glGenTextures_)>(getProcAddress(this, "glGenTextures"));
        glDeleteTextures_ = reinterpret_cast<decltype(glDeleteTextures_)>(getProcAddress(this, "glDeleteTextures"));
        glBindTexture_ = reinterpret_cast<decltype(glBindTexture_)>(getProcAddress(this, "glBindTexture"));
        glTexParameteri_ = reinterpret_cast<decltype(glTexParameteri_)>(getProcAddress(this, "glTexParameteri"));
        glGenFramebuffers_ = reinterpret_cast<decltype(glGenFramebuffers_)>(getProcAddress(this, "glGenFramebuffers"));
        glDeleteFramebuffers_ = reinterpret_cast<decltype(glDeleteFramebuffers_)>(getProcAddress(this, "glDeleteFramebuffers"));
        glBindFramebuffer_ = reinterpret_cast<decltype(glBindFramebuffer_)>(getProcAddress(this, "glBindFramebuffer"));
        glFramebufferTexture2D_ = reinterpret_cast<decltype(glFramebufferTexture2D_)>(getProcAddress(this, "glFramebufferTexture2D"));
        glCheckFramebufferStatus_ = reinterpret_cast<decltype(glCheckFramebufferStatus_)>(getProcAddress(this, "glCheckFramebufferStatus"));
        glFlush_ = reinterpret_cast<decltype(glFlush_)>(getProcAddress(this, "glFlush"));
        glFinish_ = reinterpret_cast<decltype(glFinish_)>(getProcAddress(this, "glFinish"));

        if (!glGenTextures_ || !glDeleteTextures_ || !glBindTexture_ || !glTexParameteri_ ||
            !glGenFramebuffers_ || !glDeleteFramebuffers_ || !glBindFramebuffer_ ||
            !glFramebufferTexture2D_ || !glCheckFramebufferStatus_ || (!glFlush_ && !glFinish_)) {
            out_error = "Missing core OpenGL FBO symbols in WGL context";
            return false;
        }
        return true;
    }

    bool tryCreateD3D11Device(IDXGIAdapter* adapter) {
        if (!CreateD3D11DeviceForAdapter(adapter, &d3d_device_, &d3d_context_)) {
            return false;
        }

        gl_dx_device_ = wglDXOpenDeviceNV_(d3d_device_);
        if (!gl_dx_device_) {
            d3d_context_->Release(); d3d_context_ = nullptr;
            d3d_device_->Release(); d3d_device_ = nullptr;
            return false;
        }
        return true;
    }

    bool initD3D11Interop(std::string& out_error) {
        bool ok = false;
        if (preferred_vendor_id_ != 0) {
            IDXGIAdapter1* preferred = FindDxgiAdapterByIds(preferred_vendor_id_, preferred_device_id_);
            if (preferred) {
                ok = tryCreateD3D11Device(preferred);
                preferred->Release();
            }
        }
        if (!ok) {
            ok = tryCreateD3D11Device(nullptr);
        }

        // On multi-GPU systems (e.g. hybrid iGPU + dGPU), WGL may be bound to a non-default adapter.
        if (!ok) {
            IDXGIFactory1* factory = nullptr;
            if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
                for (UINT i = 0; ; ++i) {
                    IDXGIAdapter1* adapter = nullptr;
                    if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) {
                        break;
                    }
                    DXGI_ADAPTER_DESC1 desc = {};
                    bool is_sw = SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE);
                    ok = !is_sw && tryCreateD3D11Device(adapter);
                    adapter->Release();
                    if (ok) {
                        break;
                    }
                }
                factory->Release();
            }
        }

        if (!ok) {
            out_error = "wglDXOpenDeviceNV failed for all hardware D3D11 adapters";
            return false;
        }

        QueryD3D11AdapterInfo(d3d_device_, adapter_vendor_id_, adapter_device_id_, adapter_description_);

        // If WGL's OpenGL ICD is bound to a different physical GPU than Electron's GPU process
        // (common on hybrid Intel/AMD + NVIDIA laptops with "Let Windows decide"), create a
        // lightweight D3D11 export device on Electron's GPU so the shared NT handle lives on the
        // exact adapter Electron opens it from (avoiding silent cross-adapter black frames).
        bool adapter_mismatch = preferred_vendor_id_ != 0 && (
            adapter_vendor_id_ != preferred_vendor_id_ ||
            (preferred_device_id_ != 0 && adapter_device_id_ != preferred_device_id_)
        );
        if (adapter_mismatch) {
            IDXGIAdapter1* target = FindDxgiAdapterByIds(preferred_vendor_id_, preferred_device_id_);
            if (target) {
                if (CreateD3D11DeviceForAdapter(target, &export_d3d_device_, &export_d3d_context_)) {
                    cross_adapter_bridge_ = true;
                    QueryD3D11AdapterInfo(export_d3d_device_, adapter_vendor_id_, adapter_device_id_, adapter_description_);
                }
                target->Release();
            }
        }
        return true;
    }

    bool probeHdrSupport() {
        SurfaceSlot probe;
        std::string ignore_err;
        bool ok = createSlot(probe, 64, 64, true, ignore_err);
        destroySlot(probe);
        return ok;
    }

    bool createSlot(SurfaceSlot& slot, int w, int h, bool hdr, std::string& out_error) {
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = static_cast<UINT>(w);
        desc.Height = static_cast<UINT>(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;

        ID3D11Device* shared_device = export_d3d_device_ ? export_d3d_device_ : d3d_device_;
        HRESULT hr = shared_device->CreateTexture2D(&desc, nullptr, &slot.d3d_tex);
        if (FAILED(hr) || !slot.d3d_tex) {
            out_error = "ID3D11Device::CreateTexture2D failed";
            return false;
        }

        IDXGIResource1* dxgi_res = nullptr;
        hr = slot.d3d_tex->QueryInterface(__uuidof(IDXGIResource1), reinterpret_cast<void**>(&dxgi_res));
        if (FAILED(hr) || !dxgi_res) {
            out_error = "QueryInterface(IDXGIResource1) failed";
            destroySlot(slot);
            return false;
        }

        hr = dxgi_res->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr, &slot.nt_handle);
        dxgi_res->Release();
        if (FAILED(hr) || !slot.nt_handle) {
            out_error = "IDXGIResource1::CreateSharedHandle failed";
            destroySlot(slot);
            return false;
        }

        glGenTextures_(1, &slot.texture);

        // Always render into a non-shared D3D11 texture registered with WGL_NV_DX_interop2 and
        // copy into the SHARED_NTHANDLE texture via CopyResource (or cross-adapter staging).
        // Many Windows 10 Intel/AMD drivers accept SHARED_NTHANDLE in wglDXRegisterObjectNV
        // yet silently produce black frames when read cross-process by Chromium.
        D3D11_TEXTURE2D_DESC render_desc = desc;
        render_desc.MiscFlags = 0;
        hr = d3d_device_->CreateTexture2D(&render_desc, nullptr, &slot.render_tex);
        if (SUCCEEDED(hr) && slot.render_tex) {
            slot.dx_object = wglDXRegisterObjectNV_(
                gl_dx_device_, slot.render_tex, slot.texture, kGlTexture2d, kWglAccessReadWriteNv
            );
            if (!slot.dx_object) {
                slot.render_tex->Release();
                slot.render_tex = nullptr;
            }
        }

        if (!slot.dx_object && !export_d3d_device_) {
            slot.dx_object = wglDXRegisterObjectNV_(
                gl_dx_device_, slot.d3d_tex, slot.texture, kGlTexture2d, kWglAccessReadWriteNv
            );
        }

        if (!slot.dx_object) {
            out_error = "wglDXRegisterObjectNV failed for D3D11 texture";
            destroySlot(slot);
            return false;
        }

        if (export_d3d_device_) {
            D3D11_TEXTURE2D_DESC staging_desc = desc;
            staging_desc.Usage = D3D11_USAGE_STAGING;
            staging_desc.BindFlags = 0;
            staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            staging_desc.MiscFlags = 0;
            hr = d3d_device_->CreateTexture2D(&staging_desc, nullptr, &slot.staging_tex);
            if (FAILED(hr) || !slot.staging_tex) {
                out_error = "ID3D11Device::CreateTexture2D (cross-adapter staging) failed";
                destroySlot(slot);
                return false;
            }
            D3D11_TEXTURE2D_DESC upload_desc = desc;
            upload_desc.Usage = D3D11_USAGE_STAGING;
            upload_desc.BindFlags = 0;
            upload_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            upload_desc.MiscFlags = 0;
            hr = export_d3d_device_->CreateTexture2D(&upload_desc, nullptr, &slot.upload_tex);
            if (FAILED(hr) || !slot.upload_tex) {
                out_error = "ID3D11Device::CreateTexture2D (cross-adapter upload) failed";
                destroySlot(slot);
                return false;
            }
        }

        if (!wglDXLockObjectsNV_(gl_dx_device_, 1, &slot.dx_object)) {
            out_error = "wglDXLockObjectsNV failed during FBO setup";
            destroySlot(slot);
            return false;
        }

        glBindTexture_(kGlTexture2d, slot.texture);
        glTexParameteri_(kGlTexture2d, kGlTextureMinFilter, kGlLinear);
        glTexParameteri_(kGlTexture2d, kGlTextureMagFilter, kGlLinear);
        glTexParameteri_(kGlTexture2d, kGlTextureWrapS, kGlClampToEdge);
        glTexParameteri_(kGlTexture2d, kGlTextureWrapT, kGlClampToEdge);
        glBindTexture_(kGlTexture2d, 0);

        glGenFramebuffers_(1, &slot.fbo);
        glBindFramebuffer_(kGlFramebuffer, slot.fbo);
        glFramebufferTexture2D_(kGlFramebuffer, kGlColorAttachment0, kGlTexture2d, slot.texture, 0);
        GLenum status = glCheckFramebufferStatus_(kGlFramebuffer);
        glBindFramebuffer_(kGlFramebuffer, 0);

        wglDXUnlockObjectsNV_(gl_dx_device_, 1, &slot.dx_object);

        if (status != kGlFramebufferComplete) {
            out_error = "WGL/D3D11 FBO is incomplete";
            destroySlot(slot);
            return false;
        }
        return true;
    }

    void destroySlot(SurfaceSlot& s) {
        if (s.fbo && glDeleteFramebuffers_) {
            glDeleteFramebuffers_(1, &s.fbo);
            s.fbo = 0;
        }
        if (s.dx_object && gl_dx_device_ && wglDXUnregisterObjectNV_) {
            wglDXUnregisterObjectNV_(gl_dx_device_, s.dx_object);
            s.dx_object = nullptr;
        }
        if (s.texture && glDeleteTextures_) {
            glDeleteTextures_(1, &s.texture);
            s.texture = 0;
        }
        if (s.nt_handle) {
            CloseHandle(s.nt_handle);
            s.nt_handle = nullptr;
        }
        if (s.upload_tex) {
            s.upload_tex->Release();
            s.upload_tex = nullptr;
        }
        if (s.staging_tex) {
            s.staging_tex->Release();
            s.staging_tex = nullptr;
        }
        if (s.render_tex) {
            s.render_tex->Release();
            s.render_tex = nullptr;
        }
        if (s.d3d_tex) {
            s.d3d_tex->Release();
            s.d3d_tex = nullptr;
        }
    }

    void destroySurfaces() {
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            destroySlot(slots_[i]);
        }
        surfaces_ready_ = false;
    }

    void cleanupContext() {
        if (gl_dx_device_ && wglDXCloseDeviceNV_) {
            wglDXCloseDeviceNV_(gl_dx_device_);
            gl_dx_device_ = nullptr;
        }
        if (wglMakeCurrent_) {
            wglMakeCurrent_(nullptr, nullptr);
        }
        if (hglrc_ && wglDeleteContext_) {
            wglDeleteContext_(hglrc_);
            hglrc_ = nullptr;
        }
        if (hwnd_ && hdc_) {
            ReleaseDC(hwnd_, hdc_);
            hdc_ = nullptr;
        }
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        is_message_window_ = true;
        if (export_d3d_context_) { export_d3d_context_->Release(); export_d3d_context_ = nullptr; }
        if (export_d3d_device_) { export_d3d_device_->Release(); export_d3d_device_ = nullptr; }
        cross_adapter_bridge_ = false;
        if (d3d_context_) { d3d_context_->Release(); d3d_context_ = nullptr; }
        if (d3d_device_) { d3d_device_->Release(); d3d_device_ = nullptr; }
        if (opengl32_lib_) { FreeLibrary(opengl32_lib_); opengl32_lib_ = nullptr; }
    }

    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    HMODULE opengl32_lib_ = nullptr;
    bool is_message_window_ = true;

    ID3D11Device* d3d_device_ = nullptr;
    ID3D11DeviceContext* d3d_context_ = nullptr;
    ID3D11Device* export_d3d_device_ = nullptr;
    ID3D11DeviceContext* export_d3d_context_ = nullptr;
    HANDLE gl_dx_device_ = nullptr;

    uint32_t preferred_vendor_id_ = 0;
    uint32_t preferred_device_id_ = 0;
    uint32_t adapter_vendor_id_ = 0;
    uint32_t adapter_device_id_ = 0;
    std::string adapter_description_;
    bool cross_adapter_bridge_ = false;

    bool hdr_supported_ = false;
    bool hdr_active_ = false;
    bool surfaces_ready_ = false;
    int width_ = 0;
    int height_ = 0;
    std::array<SurfaceSlot, kSurfacePoolSize> slots_;

    HGLRC (WINAPI* wglCreateContext_)(HDC) = nullptr;
    BOOL (WINAPI* wglDeleteContext_)(HGLRC) = nullptr;
    BOOL (WINAPI* wglMakeCurrent_)(HDC, HGLRC) = nullptr;
    PROC (WINAPI* wglGetProcAddress_)(LPCSTR) = nullptr;

    HANDLE (WINAPI* wglDXOpenDeviceNV_)(void*) = nullptr;
    BOOL (WINAPI* wglDXCloseDeviceNV_)(HANDLE) = nullptr;
    HANDLE (WINAPI* wglDXRegisterObjectNV_)(HANDLE, void*, GLuint, GLenum, GLenum) = nullptr;
    BOOL (WINAPI* wglDXUnregisterObjectNV_)(HANDLE, HANDLE) = nullptr;
    BOOL (WINAPI* wglDXLockObjectsNV_)(HANDLE, GLint, HANDLE*) = nullptr;
    BOOL (WINAPI* wglDXUnlockObjectsNV_)(HANDLE, GLint, HANDLE*) = nullptr;

    void (__stdcall* glGenTextures_)(GLsizei, GLuint*) = nullptr;
    void (__stdcall* glDeleteTextures_)(GLsizei, const GLuint*) = nullptr;
    void (__stdcall* glBindTexture_)(GLenum, GLuint) = nullptr;
    void (__stdcall* glTexParameteri_)(GLenum, GLenum, GLint) = nullptr;
    void (__stdcall* glGenFramebuffers_)(GLsizei, GLuint*) = nullptr;
    void (__stdcall* glDeleteFramebuffers_)(GLsizei, const GLuint*) = nullptr;
    void (__stdcall* glBindFramebuffer_)(GLenum, GLuint) = nullptr;
    void (__stdcall* glFramebufferTexture2D_)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (__stdcall* glCheckFramebufferStatus_)(GLenum) = nullptr;
    void (__stdcall* glFlush_)(void) = nullptr;
    void (__stdcall* glFinish_)(void) = nullptr;
};

}  // namespace electron_mpv

#endif  // _WIN32
