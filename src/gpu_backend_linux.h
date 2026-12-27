#pragma once

#ifdef __linux__

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unistd.h>
#include <vector>

#include "gpu_backend.h"

namespace electron_mpv {

// Minimal self-contained EGL / GLES2 / GBM definitions so Linux builds have zero
// compile-time dependency on libgbm-dev, libegl-dev, or libgles2-mesa-dev.
typedef void* EGLDisplay;
typedef void* EGLConfig;
typedef void* EGLContext;
typedef void* EGLSurface;
typedef void* EGLImageKHR;
typedef void* EGLClientBuffer;
typedef void* EGLNativeDisplayType;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef int32_t EGLint;
typedef intptr_t EGLAttrib;
typedef uint64_t EGLuint64KHR;
typedef void (*__eglMustCastToProperFunctionPointerType)(void);

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLubyte;

struct gbm_device;
struct gbm_bo;

constexpr EGLDisplay kLinuxEglNoDisplay = nullptr;
constexpr EGLContext kLinuxEglNoContext = nullptr;
constexpr EGLSurface kLinuxEglNoSurface = nullptr;
constexpr EGLImageKHR kLinuxEglNoImage = nullptr;
constexpr EGLConfig kLinuxEglNoConfig = nullptr;

constexpr EGLint kLinuxEglNone = 0x3038;
constexpr EGLint kLinuxEglRedSize = 0x3024;
constexpr EGLint kLinuxEglGreenSize = 0x3023;
constexpr EGLint kLinuxEglBlueSize = 0x3022;
constexpr EGLint kLinuxEglAlphaSize = 0x3021;
constexpr EGLint kLinuxEglRenderableType = 0x3040;
constexpr EGLint kLinuxEglOpenglBit = 0x0008;
constexpr EGLint kLinuxEglOpenglEs3Bit = 0x0040;
constexpr EGLint kLinuxEglExtensions = 0x3055;
constexpr EGLint kLinuxEglWidth = 0x3057;
constexpr EGLint kLinuxEglHeight = 0x3056;
constexpr EGLint kLinuxEglContextClientVersion = 0x3098;
constexpr EGLint kLinuxEglContextMajorVersion = 0x3098;
constexpr EGLint kLinuxEglContextMinorVersion = 0x30FB;
constexpr EGLint kLinuxEglContextOpenglProfileMask = 0x30FD;
constexpr EGLint kLinuxEglContextOpenglCoreProfileBit = 0x00000001;
constexpr EGLenum kLinuxEglOpenglApi = 0x30A2;
constexpr EGLenum kLinuxEglOpenglEsApi = 0x30A0;
constexpr EGLenum kLinuxEglPlatformGbmKhr = 0x31D7;
constexpr EGLenum kLinuxEglLinuxDmaBufExt = 0x3270;
constexpr EGLint kLinuxEglLinuxDrmFourccExt = 0x3271;
constexpr EGLint kLinuxEglDmaBufPlane0FdExt = 0x3272;
constexpr EGLint kLinuxEglDmaBufPlane0OffsetExt = 0x3273;
constexpr EGLint kLinuxEglDmaBufPlane0PitchExt = 0x3274;
constexpr EGLint kLinuxEglDmaBufPlane0ModifierLoExt = 0x3443;
constexpr EGLint kLinuxEglDmaBufPlane0ModifierHiExt = 0x3444;

constexpr GLenum kLinuxGlVendor = 0x1F00;
constexpr GLenum kLinuxGlRenderer = 0x1F01;
constexpr GLenum kLinuxGlTexture2d = 0x0DE1;
constexpr GLenum kLinuxGlTextureMinFilter = 0x2801;
constexpr GLenum kLinuxGlTextureMagFilter = 0x2800;
constexpr GLenum kLinuxGlTextureWrapS = 0x2802;
constexpr GLenum kLinuxGlTextureWrapT = 0x2803;
constexpr GLint kLinuxGlLinear = 0x2601;
constexpr GLint kLinuxGlClampToEdge = 0x812F;
constexpr GLenum kLinuxGlFramebuffer = 0x8D40;
constexpr GLenum kLinuxGlColorAttachment0 = 0x8CE0;
constexpr GLenum kLinuxGlFramebufferComplete = 0x8CD5;
constexpr GLint kLinuxGlRgba8 = 0x8058;
constexpr GLint kLinuxGlRgba16f = 0x881A;

constexpr uint64_t kDrmFormatModInvalid = ((1ULL << 56) - 1);
constexpr uint64_t kDrmFormatModLinear = 0ULL;
constexpr uint32_t kGbmFormatArgb8888 = 0x34325241U;        // fourcc('A','R','2','4')
constexpr uint32_t kGbmFormatAbgr8888 = 0x34324241U;        // fourcc('A','B','2','4')
constexpr uint32_t kGbmFormatAbgr16161616f = 0x48344241U;   // fourcc('A','B','4','H')
constexpr uint32_t kGbmBoUseScanout = (1U << 0);
constexpr uint32_t kGbmBoUseRendering = (1U << 2);
constexpr uint32_t kGbmBoUseLinear = (1U << 4);
constexpr uint32_t kGbmBoImportFdModifier = 0x5504;

// ABI mirror of `struct gbm_import_fd_modifier_data` from gbm.h (GBM_MAX_PLANES == 4).
struct GbmImportFdModifierData {
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t num_fds;
    int fds[4];
    int strides[4];
    int offsets[4];
    uint64_t modifier;
};

typedef EGLDisplay (*PfnEglGetPlatformDisplayExt)(EGLenum, void*, const EGLint*);
typedef EGLImageKHR (*PfnEglCreateImageKhr)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint*);
typedef EGLBoolean (*PfnEglDestroyImageKhr)(EGLDisplay, EGLImageKHR);
typedef EGLBoolean (*PfnEglQueryDmaBufModifiersExt)(EGLDisplay, EGLint, EGLint, EGLuint64KHR*, EGLBoolean*, EGLint*);
typedef void (*PfnGlEglImageTargetTexture2dOes)(GLenum, EGLImageKHR);

class LinuxDmaBufBackend final : public RenderBackend {
public:
    ~LinuxDmaBufBackend() override {
        destroySurfaces();
        cleanupContext();
    }

    const char* name() const override { return "egl-dmabuf"; }
    bool supportsSharedTexture() const override { return true; }
    bool supportsHdr() const override { return hdr_supported_; }
    uint32_t adapterVendorId() const override { return adapter_vendor_id_; }
    uint32_t adapterDeviceId() const override { return adapter_device_id_; }
    std::string adapterDescription() const override { return adapter_description_; }
    void setPreferredAdapter(uint32_t vendor_id, uint32_t device_id) override {
        preferred_vendor_id_ = vendor_id;
        preferred_device_id_ = device_id;
    }

    static bool envFlag(const char* name) {
        const char* value = std::getenv(name);
        return value && value[0] != '\0' && std::strcmp(value, "0") != 0;
    }

    static bool readSysfsHex(const std::string& path, uint32_t& out) {
        FILE* f = std::fopen(path.c_str(), "r");
        if (!f) return false;
        unsigned int val = 0;
        bool ok = (std::fscanf(f, "%x", &val) == 1);
        std::fclose(f);
        if (ok) out = static_cast<uint32_t>(val);
        return ok;
    }

    bool init(const MpvApi& api, mpv_handle* mpv, mpv_render_context** out_ctx, std::string& out_error) override {
        if (!loadLibs(out_error)) {
            cleanupContext();
            return false;
        }

        force_linear_ = envFlag("ELECTRON_LIBMPV_FORCE_LINEAR");
        skip_import_check_ = envFlag("ELECTRON_LIBMPV_SKIP_IMPORT_CHECK");

        // Open DRM render node for headless GBM + separate DRM file description for zero-copy VAAPI.
        // CRITICAL: libva/iHD MUST use its own independent open() of /dev/dri/renderD* (separate
        // kernel struct drm_file and GEM handle table) — sharing gbm_device's fd causes Mesa's
        // GEM_CLOSE on imported EGLImages to destroy iHD's active VAAPI decode surfaces
        // ("Failed to end picture decode issue: 23" / "vaExportSurfaceHandle() failed").
        // Honor optional ELECTRON_LIBMPV_DRM_DEVICE override for multi-GPU systems.
        struct DrmCandidate {
            std::string path;
            int priority;
            uint32_t vendor;
            uint32_t device;
        };
        std::vector<DrmCandidate> drm_candidates;
        const char* env_drm = std::getenv("ELECTRON_LIBMPV_DRM_DEVICE");
        if (env_drm && env_drm[0] != '\0') {
            std::string ep(env_drm);
            std::string base = ep.substr(ep.find_last_of('/') + 1);
            uint32_t v = 0, d = 0;
            readSysfsHex("/sys/class/drm/" + base + "/device/vendor", v);
            readSysfsHex("/sys/class/drm/" + base + "/device/device", d);
            drm_candidates.push_back({ ep, 0, v, d });
        }
        for (int idx = 128; idx <= 135; ++idx) {
            std::string base = "renderD" + std::to_string(idx);
            std::string path = "/dev/dri/" + base;
            uint32_t v = 0, d = 0;
            readSysfsHex("/sys/class/drm/" + base + "/device/vendor", v);
            readSysfsHex("/sys/class/drm/" + base + "/device/device", d);
            int prio = 3;
            if (preferred_vendor_id_ != 0 && v == preferred_vendor_id_) {
                prio = (preferred_device_id_ != 0 && d == preferred_device_id_) ? 1 : 2;
            }
            drm_candidates.push_back({ path, prio, v, d });
        }
        std::stable_sort(drm_candidates.begin(), drm_candidates.end(),
                         [](const DrmCandidate& a, const DrmCandidate& b) { return a.priority < b.priority; });

        for (const auto& cand : drm_candidates) {
            int fd = open(cand.path.c_str(), O_RDWR | O_CLOEXEC);
            if (fd >= 0) {
                gbm_device* dev = gbm_create_device_(fd);
                if (dev) {
                    drm_fd_ = fd;
                    gbm_dev_ = dev;
                    adapter_vendor_id_ = cand.vendor;
                    adapter_device_id_ = cand.device;
                    adapter_description_ = cand.path;
                    drm_device_path_ = cand.path;
                    vaapi_drm_fd_ = open(cand.path.c_str(), O_RDWR | O_CLOEXEC);
                    openImportProbeDevice(cand.path);
                    break;
                }
                close(fd);
            }
        }

        if (!gbm_dev_) {
            out_error = "Failed to open any /dev/dri/renderD* GBM device";
            cleanupContext();
            return false;
        }

        // Create GBM EGL display.
        if (eglGetPlatformDisplay_) {
            egl_display_ = eglGetPlatformDisplay_(kLinuxEglPlatformGbmKhr, gbm_dev_, nullptr);
        }
        if (egl_display_ == kLinuxEglNoDisplay && eglGetPlatformDisplayEXT_) {
            egl_display_ = eglGetPlatformDisplayEXT_(kLinuxEglPlatformGbmKhr, gbm_dev_, nullptr);
        }
        if (egl_display_ == kLinuxEglNoDisplay) {
            egl_display_ = eglGetDisplay_(reinterpret_cast<EGLNativeDisplayType>(gbm_dev_));
        }

        if (egl_display_ == kLinuxEglNoDisplay) {
            out_error = "Failed to get GBM EGLDisplay";
            cleanupContext();
            return false;
        }

        EGLint major = 0, minor = 0;
        if (!eglInitialize_(egl_display_, &major, &minor)) {
            out_error = "eglInitialize failed";
            cleanupContext();
            return false;
        }

        const char* exts = eglQueryString_(egl_display_, kLinuxEglExtensions);
        std::string ext_str = exts ? exts : "";
        has_dmabuf_modifiers_ = ext_str.find("EGL_EXT_image_dma_buf_import_modifiers") != std::string::npos;
        const bool has_no_config = ext_str.find("EGL_KHR_no_config_context") != std::string::npos;

        if (ext_str.find("EGL_EXT_image_dma_buf_import") == std::string::npos) {
            out_error = "EGL_EXT_image_dma_buf_import not supported";
            cleanupContext();
            return false;
        }

        // Prefer Desktop OpenGL first (best VAAPI + libmpv compatibility), fall back to GLES 3.0.
        // Note: Mesa GBM does not advertise EGL_PBUFFER_BIT configs; use EGL_NO_CONFIG_KHR when available.
        auto tryCreateContext = [&](EGLenum api_enum, EGLint renderable_bit, const EGLint* ctx_attribs, const EGLint* fallback_ctx_attribs) -> bool {
            if (!eglBindAPI_(api_enum)) return false;

            if (has_no_config) {
                egl_context_ = eglCreateContext_(egl_display_, kLinuxEglNoConfig, kLinuxEglNoContext, ctx_attribs);
                if (egl_context_ == kLinuxEglNoContext && fallback_ctx_attribs) {
                    egl_context_ = eglCreateContext_(egl_display_, kLinuxEglNoConfig, kLinuxEglNoContext, fallback_ctx_attribs);
                }
                if (egl_context_ != kLinuxEglNoContext) return true;
            }

            const EGLint cfg_attribs[] = {
                kLinuxEglRenderableType, renderable_bit,
                kLinuxEglRedSize, 8,
                kLinuxEglGreenSize, 8,
                kLinuxEglBlueSize, 8,
                kLinuxEglAlphaSize, 8,
                kLinuxEglNone
            };
            EGLConfig cfg = nullptr;
            EGLint num_cfg = 0;
            if (eglChooseConfig_(egl_display_, cfg_attribs, &cfg, 1, &num_cfg) && num_cfg > 0) {
                egl_context_ = eglCreateContext_(egl_display_, cfg, kLinuxEglNoContext, ctx_attribs);
                if (egl_context_ == kLinuxEglNoContext && fallback_ctx_attribs) {
                    egl_context_ = eglCreateContext_(egl_display_, cfg, kLinuxEglNoContext, fallback_ctx_attribs);
                }
                if (egl_context_ != kLinuxEglNoContext) return true;
            }
            return false;
        };

        bool ctx_ok = false;
        if (gl_lib_) {
            static const EGLint gl_ctx_attribs[] = {
                kLinuxEglContextMajorVersion, 3,
                kLinuxEglContextMinorVersion, 2,
                kLinuxEglContextOpenglProfileMask, kLinuxEglContextOpenglCoreProfileBit,
                kLinuxEglNone
            };
            static const EGLint gl_fallback_attribs[] = { kLinuxEglNone };
            if (tryCreateContext(kLinuxEglOpenglApi, kLinuxEglOpenglBit, gl_ctx_attribs, gl_fallback_attribs)) {
                using_gles_ = false;
                ctx_ok = true;
            }
        }

        if (!ctx_ok && gles_lib_) {
            static const EGLint gles_ctx_attribs[] = {
                kLinuxEglContextClientVersion, 3,
                kLinuxEglNone
            };
            if (tryCreateContext(kLinuxEglOpenglEsApi, kLinuxEglOpenglEs3Bit, gles_ctx_attribs, nullptr)) {
                using_gles_ = true;
                ctx_ok = true;
            }
        }

        if (!ctx_ok || !eglMakeCurrent_(egl_display_, kLinuxEglNoSurface, kLinuxEglNoSurface, egl_context_)) {
            out_error = "Failed to create or bind surfaceless EGL context";
            cleanupContext();
            return false;
        }

        if (!resolveGlFunctions(out_error)) {
            cleanupContext();
            return false;
        }

        // Check GL vendor so we only force vaapi EGL interop on VAAPI-capable drivers (Intel/AMD/Mesa),
        // which also prevents mpv's drmprime-overlay probe from logging EBADF on headless render_fd.
        bool is_nvidia = false;
        if (glGetString_) {
            const char* vendor = reinterpret_cast<const char*>(glGetString_(kLinuxGlVendor));
            if (vendor && (std::strstr(vendor, "NVIDIA") != nullptr || std::strstr(vendor, "nvidia") != nullptr)) {
                is_nvidia = true;
            }
            const char* renderer = reinterpret_cast<const char*>(glGetString_(kLinuxGlRenderer));
            if (renderer && renderer[0] != '\0') {
                adapter_description_ = renderer;
            }
        }
        if (!is_nvidia && api.set_property_string) {
            api.set_property_string(mpv, "gpu-hwdec-interop", "vaapi");
        }

        mpv_opengl_init_params gl_init = {
            &LinuxDmaBufBackend::getProcAddress,
            this
        };
        mpv_opengl_drm_params_v2 drm_params = {
            -1,             // fd (not KMS)
            0,              // crtc_id
            0,              // connector_id
            nullptr,        // atomic_request_ptr
            vaapi_drm_fd_   // independent render_fd (own kernel drm_file) for zero-copy VAAPI interop
        };
        char api_type[] = MPV_RENDER_API_TYPE_OPENGL;
        int advanced = 1;

        int err = -1;
        if (vaapi_drm_fd_ >= 0) {
            mpv_render_param params[] = {
                { MPV_RENDER_PARAM_API_TYPE, api_type },
                { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                { MPV_RENDER_PARAM_DRM_DISPLAY_V2, &drm_params },
                { MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced },
                { MPV_RENDER_PARAM_INVALID, nullptr },
            };
            err = api.render_context_create(out_ctx, mpv, params);
            if (err == MPV_ERROR_INVALID_PARAMETER || err == MPV_ERROR_NOT_IMPLEMENTED) {
                mpv_render_param legacy_params[] = {
                    { MPV_RENDER_PARAM_API_TYPE, api_type },
                    { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                    { MPV_RENDER_PARAM_DRM_DISPLAY_V2, &drm_params },
                    { MPV_RENDER_PARAM_INVALID, nullptr },
                };
                err = api.render_context_create(out_ctx, mpv, legacy_params);
            }
        }
        if (err < 0) {
            // Fallback without DRM_DISPLAY_V2 in case an older libmpv rejects it.
            mpv_render_param fallback_params[] = {
                { MPV_RENDER_PARAM_API_TYPE, api_type },
                { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                { MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced },
                { MPV_RENDER_PARAM_INVALID, nullptr },
            };
            err = api.render_context_create(out_ctx, mpv, fallback_params);
            if (err == MPV_ERROR_INVALID_PARAMETER || err == MPV_ERROR_NOT_IMPLEMENTED) {
                mpv_render_param legacy_fallback[] = {
                    { MPV_RENDER_PARAM_API_TYPE, api_type },
                    { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init },
                    { MPV_RENDER_PARAM_INVALID, nullptr },
                };
                err = api.render_context_create(out_ctx, mpv, legacy_fallback);
            }
        }
        if (err < 0) {
            out_error = std::string("mpv_render_context_create (Linux EGL) failed: ") + api.error_string(err);
            cleanupContext();
            return false;
        }

        // Probe whether 16-bit float GBM allocation works for HDR.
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
            if (!createLiveSlot(slots_[i], width_, height_, hdr_active_, out_error)) {
                if (hdr_active_) {
                    // Gracefully fall back to 8-bit SDR if 16F DMA-BUF import fails on this GPU.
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
        logSurfaceLayout();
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
            out_error = "Linux DMA-BUF surfaces not ready";
            return false;
        }

        const SurfaceSlot& s = slots_[slot];
        mpv_opengl_fbo fbo = {
            static_cast<int>(s.fbo),
            width_,
            height_,
            s.gl_internal_format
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
            out_error = std::string("mpv_render_context_render (Linux EGL) failed: ") + api.error_string(err);
            return false;
        }

        // Flush GL commands to the kernel DRM driver so the DMA-BUF's kernel dma_resv write
        // fence is queued before Electron's GPU process imports it — avoids CPU glFinish() stalls.
        if (glFlush_) {
            glFlush_();
        } else {
            glFinish_();
        }

        out_frame.type = FrameHandleType::LinuxNativePixmap;
        out_frame.slot_id = slot;
        out_frame.width = width_;
        out_frame.height = height_;
        out_frame.pixel_format = s.pixel_format;
        out_frame.hdr = hdr_active_;
        out_frame.dmabuf_fd = s.dmabuf_fd;
        out_frame.stride = s.stride;
        out_frame.offset = s.offset;
        out_frame.size = s.size;
        out_frame.modifier = s.modifier;
        out_frame.supports_zero_copy_webgpu = false;

        auto now = std::chrono::steady_clock::now().time_since_epoch();
        out_frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        return true;
    }

    struct ExportedSlot {
        int dmabuf_fd = -1;
        uint32_t stride = 0;
        uint64_t offset = 0;
        uint64_t size = 0;
        uint64_t modifier = kDrmFormatModInvalid;
        std::string pixel_format = "bgra";
    };

    bool getExportedSlot(int slot, ExportedSlot& out) const {
        if (!surfaces_ready_ || slot < 0 || slot >= kSurfacePoolSize) return false;
        const SurfaceSlot& s = slots_[slot];
        out.dmabuf_fd = s.dmabuf_fd;
        out.stride = s.stride;
        out.offset = s.offset;
        out.size = s.size;
        out.modifier = s.modifier;
        out.pixel_format = s.pixel_format;
        return s.dmabuf_fd >= 0;
    }

    int currentWidth() const { return width_; }
    int currentHeight() const { return height_; }
    bool currentHdr() const { return hdr_active_; }

    void shutdown(const MpvApi& api, mpv_render_context* ctx) override {
        if (egl_display_ != kLinuxEglNoDisplay && egl_context_ != kLinuxEglNoContext) {
            eglMakeCurrent_(egl_display_, kLinuxEglNoSurface, kLinuxEglNoSurface, egl_context_);
        }
        if (ctx) {
            api.render_context_free(ctx);
        }
        destroySurfaces();
        cleanupContext();
    }

private:
    struct SurfaceSlot {
        gbm_bo* bo = nullptr;
        int dmabuf_fd = -1;
        uint32_t stride = 0;
        uint64_t offset = 0;
        uint64_t size = 0;
        uint64_t modifier = kDrmFormatModInvalid;
        EGLImageKHR egl_image = kLinuxEglNoImage;
        GLuint texture = 0;
        GLuint fbo = 0;
        int gl_internal_format = kLinuxGlRgba8;
        std::string pixel_format = "bgra";
    };

    static void* getProcAddress(void* ctx, const char* name) {
        auto* self = static_cast<LinuxDmaBufBackend*>(ctx);
        if (!self || !name) return nullptr;
        void* sym = self->eglGetProcAddress_ ? reinterpret_cast<void*>(self->eglGetProcAddress_(name)) : nullptr;
        if (sym) return sym;
        void* primary = self->using_gles_ ? self->gles_lib_ : self->gl_lib_;
        if (primary) {
            sym = dlsym(primary, name);
            if (sym) return sym;
        }
        if (self->egl_lib_) {
            sym = dlsym(self->egl_lib_, name);
            if (sym) return sym;
        }
        return nullptr;
    }

    bool loadLibs(std::string& out_error) {
        gbm_lib_ = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!gbm_lib_) gbm_lib_ = dlopen("libgbm.so", RTLD_NOW | RTLD_LOCAL);
        if (!gbm_lib_) {
            out_error = "Failed to dlopen libgbm.so.1";
            return false;
        }

        egl_lib_ = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!egl_lib_) egl_lib_ = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
        if (!egl_lib_) {
            out_error = "Failed to dlopen libEGL.so.1";
            return false;
        }

        gl_lib_ = dlopen("libOpenGL.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!gl_lib_) gl_lib_ = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
        gles_lib_ = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!gl_lib_ && !gles_lib_) {
            out_error = "Failed to dlopen libGL.so.1 or libGLESv2.so.2";
            return false;
        }

        gbm_create_device_ = reinterpret_cast<decltype(gbm_create_device_)>(dlsym(gbm_lib_, "gbm_create_device"));
        gbm_device_destroy_ = reinterpret_cast<decltype(gbm_device_destroy_)>(dlsym(gbm_lib_, "gbm_device_destroy"));
        gbm_bo_create_ = reinterpret_cast<decltype(gbm_bo_create_)>(dlsym(gbm_lib_, "gbm_bo_create"));
        gbm_bo_create_with_modifiers_ = reinterpret_cast<decltype(gbm_bo_create_with_modifiers_)>(dlsym(gbm_lib_, "gbm_bo_create_with_modifiers"));
        gbm_bo_create_with_modifiers2_ = reinterpret_cast<decltype(gbm_bo_create_with_modifiers2_)>(dlsym(gbm_lib_, "gbm_bo_create_with_modifiers2"));
        gbm_bo_destroy_ = reinterpret_cast<decltype(gbm_bo_destroy_)>(dlsym(gbm_lib_, "gbm_bo_destroy"));
        gbm_bo_get_fd_ = reinterpret_cast<decltype(gbm_bo_get_fd_)>(dlsym(gbm_lib_, "gbm_bo_get_fd"));
        gbm_bo_get_stride_ = reinterpret_cast<decltype(gbm_bo_get_stride_)>(dlsym(gbm_lib_, "gbm_bo_get_stride"));
        gbm_bo_get_offset_ = reinterpret_cast<decltype(gbm_bo_get_offset_)>(dlsym(gbm_lib_, "gbm_bo_get_offset"));
        gbm_bo_get_modifier_ = reinterpret_cast<decltype(gbm_bo_get_modifier_)>(dlsym(gbm_lib_, "gbm_bo_get_modifier"));
        gbm_bo_get_plane_count_ = reinterpret_cast<decltype(gbm_bo_get_plane_count_)>(dlsym(gbm_lib_, "gbm_bo_get_plane_count"));
        gbm_device_is_format_supported_ = reinterpret_cast<decltype(gbm_device_is_format_supported_)>(dlsym(gbm_lib_, "gbm_device_is_format_supported"));
        gbm_bo_import_ = reinterpret_cast<decltype(gbm_bo_import_)>(dlsym(gbm_lib_, "gbm_bo_import"));

        eglGetDisplay_ = reinterpret_cast<decltype(eglGetDisplay_)>(dlsym(egl_lib_, "eglGetDisplay"));
        eglGetPlatformDisplay_ = reinterpret_cast<decltype(eglGetPlatformDisplay_)>(dlsym(egl_lib_, "eglGetPlatformDisplay"));
        eglInitialize_ = reinterpret_cast<decltype(eglInitialize_)>(dlsym(egl_lib_, "eglInitialize"));
        eglTerminate_ = reinterpret_cast<decltype(eglTerminate_)>(dlsym(egl_lib_, "eglTerminate"));
        eglBindAPI_ = reinterpret_cast<decltype(eglBindAPI_)>(dlsym(egl_lib_, "eglBindAPI"));
        eglChooseConfig_ = reinterpret_cast<decltype(eglChooseConfig_)>(dlsym(egl_lib_, "eglChooseConfig"));
        eglCreateContext_ = reinterpret_cast<decltype(eglCreateContext_)>(dlsym(egl_lib_, "eglCreateContext"));
        eglDestroyContext_ = reinterpret_cast<decltype(eglDestroyContext_)>(dlsym(egl_lib_, "eglDestroyContext"));
        eglMakeCurrent_ = reinterpret_cast<decltype(eglMakeCurrent_)>(dlsym(egl_lib_, "eglMakeCurrent"));
        eglQueryString_ = reinterpret_cast<decltype(eglQueryString_)>(dlsym(egl_lib_, "eglQueryString"));
        eglGetError_ = reinterpret_cast<decltype(eglGetError_)>(dlsym(egl_lib_, "eglGetError"));
        eglGetProcAddress_ = reinterpret_cast<decltype(eglGetProcAddress_)>(dlsym(egl_lib_, "eglGetProcAddress"));

        if (!gbm_create_device_ || !gbm_device_destroy_ || !gbm_bo_create_ || !gbm_bo_destroy_ ||
            !gbm_bo_get_fd_ || !gbm_bo_get_stride_ || !eglGetDisplay_ || !eglInitialize_ ||
            !eglTerminate_ || !eglBindAPI_ || !eglChooseConfig_ || !eglCreateContext_ ||
            !eglDestroyContext_ || !eglMakeCurrent_ || !eglQueryString_ || !eglGetProcAddress_) {
            out_error = "Missing required GBM/EGL symbols";
            return false;
        }

        eglGetPlatformDisplayEXT_ = reinterpret_cast<PfnEglGetPlatformDisplayExt>(eglGetProcAddress_("eglGetPlatformDisplayEXT"));
        eglCreateImageKHR_ = reinterpret_cast<PfnEglCreateImageKhr>(eglGetProcAddress_("eglCreateImageKHR"));
        eglDestroyImageKHR_ = reinterpret_cast<PfnEglDestroyImageKhr>(eglGetProcAddress_("eglDestroyImageKHR"));
        eglQueryDmaBufModifiersEXT_ = reinterpret_cast<PfnEglQueryDmaBufModifiersExt>(eglGetProcAddress_("eglQueryDmaBufModifiersEXT"));

        if (!eglCreateImageKHR_ || !eglDestroyImageKHR_) {
            out_error = "Missing eglCreateImageKHR/eglDestroyImageKHR";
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
        glGetString_ = reinterpret_cast<decltype(glGetString_)>(getProcAddress(this, "glGetString"));
        glFlush_ = reinterpret_cast<decltype(glFlush_)>(getProcAddress(this, "glFlush"));
        glFinish_ = reinterpret_cast<decltype(glFinish_)>(getProcAddress(this, "glFinish"));
        glEGLImageTargetTexture2DOES_ = reinterpret_cast<PfnGlEglImageTargetTexture2dOes>(
            getProcAddress(this, "glEGLImageTargetTexture2DOES")
        );

        if (!glGenTextures_ || !glDeleteTextures_ || !glBindTexture_ || !glTexParameteri_ ||
            !glGenFramebuffers_ || !glDeleteFramebuffers_ || !glBindFramebuffer_ ||
            !glFramebufferTexture2D_ || !glCheckFramebufferStatus_ || !glFinish_ ||
            !glEGLImageTargetTexture2DOES_) {
            out_error = "Missing required OpenGL/EGLImage functions";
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

    struct FormatCandidate {
        uint32_t gbm_fmt;
        int gl_internal;
        const char* electron_fmt;
    };

    // Both allocators update `usage` to the flags the returned BO was really allocated with.
    gbm_bo* allocBoWithModifiers(int w, int h, uint32_t gbm_fmt, const uint64_t* mods, unsigned int count, uint32_t& usage) const {
        if (!mods || count == 0) return nullptr;
        gbm_bo* bo = nullptr;
        if (gbm_bo_create_with_modifiers2_) {
            bo = gbm_bo_create_with_modifiers2_(
                gbm_dev_, static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                gbm_fmt, mods, count, usage
            );
        }
        if (!bo && gbm_bo_create_with_modifiers_) {
            bo = gbm_bo_create_with_modifiers_(
                gbm_dev_, static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                gbm_fmt, mods, count
            );
            if (bo) usage = kGbmBoUseScanout;  // Implied by the older entry point.
        }
        return bo;
    }

    // Electron imports every buffer for scanout, so ask for a displayable layout first and only fall
    // back to a plain render target when the driver cannot allocate one.
    gbm_bo* allocBoPreferScanout(int w, int h, uint32_t gbm_fmt, uint32_t& usage) const {
        const uint32_t width = static_cast<uint32_t>(w);
        const uint32_t height = static_cast<uint32_t>(h);
        gbm_bo* bo = gbm_bo_create_(gbm_dev_, width, height, gbm_fmt, usage | kGbmBoUseScanout);
        if (bo) {
            usage |= kGbmBoUseScanout;
            return bo;
        }
        return gbm_bo_create_(gbm_dev_, width, height, gbm_fmt, usage);
    }

    std::vector<uint64_t> queryRenderableTiledModifiers(uint32_t gbm_fmt) const {
        std::vector<uint64_t> result;
        if (!has_dmabuf_modifiers_ || !eglQueryDmaBufModifiersEXT_) return result;

        EGLint count = 0;
        if (!eglQueryDmaBufModifiersEXT_(egl_display_, static_cast<EGLint>(gbm_fmt), 0, nullptr, nullptr, &count) ||
            count <= 0) {
            return result;
        }
        constexpr EGLint kMaxQueriedModifiers = 256;
        if (count > kMaxQueriedModifiers) count = kMaxQueriedModifiers;

        std::vector<EGLuint64KHR> mods(static_cast<size_t>(count), kDrmFormatModInvalid);
        std::vector<EGLBoolean> external_only(static_cast<size_t>(count), 1);
        EGLint returned = 0;
        if (!eglQueryDmaBufModifiersEXT_(
                egl_display_, static_cast<EGLint>(gbm_fmt), count, mods.data(), external_only.data(), &returned) ||
            returned <= 0) {
            return result;
        }
        if (returned > count) returned = count;

        // Usage step 1 of createSlot() allocates with; see allocBoWithModifiers().
        const uint32_t usage = gbm_bo_create_with_modifiers2_ ? kGbmBoUseRendering : kGbmBoUseScanout;
        result.reserve(static_cast<size_t>(returned));
        for (EGLint i = 0; i < returned; ++i) {
            if (external_only[i] != 0) continue;
            uint64_t mod = static_cast<uint64_t>(mods[i]);
            if (mod == kDrmFormatModInvalid || mod == kDrmFormatModLinear) continue;
            auto known = layout_usable_.find(LayoutKey{ gbm_fmt, mod, usage });
            if (known != layout_usable_.end() && !known->second) continue;
            result.push_back(mod);
        }
        return result;
    }

    // Opens a second GBM device used only by isImportableByElectron(), with its own open() so probe
    // imports do not share the render device's DRM file description.
    void openImportProbeDevice(const std::string& path) {
        if (skip_import_check_ || !gbm_bo_import_) return;
        probe_drm_fd_ = open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (probe_drm_fd_ < 0) return;
        probe_gbm_dev_ = gbm_create_device_(probe_drm_fd_);
        if (!probe_gbm_dev_) {
            close(probe_drm_fd_);
            probe_drm_fd_ = -1;
        }
    }

    // Repeats the import Electron's GPU process performs on every frame (Chromium
    // ui/gfx/linux/gbm_wrapper.cc, CreateBufferFromHandle). Chromium always asks for
    // GBM_BO_USE_SCANOUT, and Mesa's radeonsi rejects layouts its display engine cannot scan out:
    // e.g. on Renoir/Cezanne the 64K_D_X modifier renders fine here but is not displayable at 32bpp.
    // Electron reports that failure only in its GPU process log, never to JS, so an unimportable
    // layout shows up as a permanently black video. This assumes Electron renders on the same GPU.
    // Verdicts are cached so resizing does not repeat the import. The key includes the allocation
    // usage because one modifier can be importable only when allocated for scanout, and because
    // DRM_FORMAT_MOD_INVALID covers both linear and tiled BOs.
    bool isImportableByElectron(
        int fd, int w, int h, uint32_t gbm_fmt, uint32_t stride, uint64_t offset, uint64_t modifier,
        uint32_t usage
    ) {
        if (offset != 0) return false;  // Chromium requires plane 0 at offset 0.
        if (!probe_gbm_dev_) return true;  // Cannot check; keep the previous behaviour.

        const LayoutKey key{ gbm_fmt, modifier, usage };
        auto known = layout_usable_.find(key);
        if (known != layout_usable_.end()) return known->second;

        GbmImportFdModifierData data = {};
        data.width = static_cast<uint32_t>(w);
        data.height = static_cast<uint32_t>(h);
        data.format = gbm_fmt;
        data.num_fds = 1;
        data.fds[0] = fd;
        data.strides[0] = static_cast<int>(stride);
        data.modifier = modifier;
        gbm_bo* imported = gbm_bo_import_(probe_gbm_dev_, kGbmBoImportFdModifier, &data, kGbmBoUseScanout);
        layout_usable_[key] = imported != nullptr;
        if (!imported) return false;
        gbm_bo_destroy_(imported);
        import_probed_ = true;
        return true;
    }

    // Some drivers (Chromium names NVIDIA) misbehave when a BO keeps being used after an import of it
    // was destroyed. If creating this slot ran a probe, discard the probed BO and allocate a fresh
    // one, which then uses the cached verdict.
    bool createLiveSlot(SurfaceSlot& slot, int w, int h, bool hdr, std::string& out_error) {
        constexpr int kMaxProbePasses = 4;
        for (int pass = 0; pass < kMaxProbePasses; ++pass) {
            import_probed_ = false;
            if (!createSlot(slot, w, h, hdr, out_error)) return false;
            if (!import_probed_) return true;
            destroySlot(slot);
        }
        out_error = "GBM returned a different buffer layout on every allocation";
        return false;
    }

    // Written to stderr, which the helper inherits from Electron, so it appears in terminal logs.
    // Only logged when the layout changes, not on every resize.
    void logSurfaceLayout() {
        const SurfaceSlot& s = slots_[0];
        if (layout_logged_ && s.modifier == logged_modifier_ && s.pixel_format == logged_format_) return;
        layout_logged_ = true;
        logged_modifier_ = s.modifier;
        logged_format_ = s.pixel_format;
        std::fprintf(
            stderr,
            "[electron-libmpv] DMA-BUF surfaces: device=%s format=%s modifier=0x%llx (%s) import-check=%s%s\n",
            drm_device_path_.c_str(),
            s.pixel_format.c_str(),
            static_cast<unsigned long long>(s.modifier),
            s.modifier == kDrmFormatModLinear ? "linear" : (s.modifier == kDrmFormatModInvalid ? "implicit" : "tiled"),
            probe_gbm_dev_ ? "passed" : (skip_import_check_ ? "skipped" : "unavailable"),
            force_linear_ ? " force-linear" : ""
        );
    }

    // Takes ownership of `bo`: stores it in `slot.bo` on success, destroys it on failure.
    bool tryAttachBo(
        SurfaceSlot& slot,
        gbm_bo* bo,
        const FormatCandidate& cand,
        int w,
        int h,
        uint32_t usage,
        std::string& last_diag
    ) {
        if (!bo) return false;

        int fd = gbm_bo_get_fd_(bo);
        if (fd < 0) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "gbm_bo_get_fd failed (fmt=0x%08x)", cand.gbm_fmt);
            last_diag = buf;
            gbm_bo_destroy_(bo);
            return false;
        }

        uint32_t stride = gbm_bo_get_stride_(bo);
        uint64_t offset = gbm_bo_get_offset_ ? static_cast<uint64_t>(gbm_bo_get_offset_(bo, 0)) : 0;
        uint64_t modifier = gbm_bo_get_modifier_ ? gbm_bo_get_modifier_(bo) : kDrmFormatModInvalid;
        off_t fd_size = lseek(fd, 0, SEEK_END);
        if (fd_size > 0) lseek(fd, 0, SEEK_SET);
        uint64_t size = std::max<uint64_t>(
            static_cast<uint64_t>(stride) * static_cast<uint64_t>(h),
            fd_size > 0 ? static_cast<uint64_t>(fd_size) : 0
        );

        if (!isImportableByElectron(fd, w, h, cand.gbm_fmt, stride, offset, modifier, usage)) {
            char buf[128];
            std::snprintf(
                buf, sizeof(buf),
                "not importable by Electron (fmt=0x%08x, mod=0x%llx)",
                cand.gbm_fmt,
                static_cast<unsigned long long>(modifier)
            );
            last_diag = buf;
            close(fd);
            gbm_bo_destroy_(bo);
            return false;
        }

        std::vector<EGLint> attribs = {
            kLinuxEglWidth, w,
            kLinuxEglHeight, h,
            kLinuxEglLinuxDrmFourccExt, static_cast<EGLint>(cand.gbm_fmt),
            kLinuxEglDmaBufPlane0FdExt, fd,
            kLinuxEglDmaBufPlane0OffsetExt, static_cast<EGLint>(offset),
            kLinuxEglDmaBufPlane0PitchExt, static_cast<EGLint>(stride),
        };
        if (has_dmabuf_modifiers_ && modifier != kDrmFormatModInvalid) {
            attribs.push_back(kLinuxEglDmaBufPlane0ModifierLoExt);
            attribs.push_back(static_cast<EGLint>(modifier & 0xffffffffULL));
            attribs.push_back(kLinuxEglDmaBufPlane0ModifierHiExt);
            attribs.push_back(static_cast<EGLint>((modifier >> 32) & 0xffffffffULL));
        }
        attribs.push_back(kLinuxEglNone);

        EGLImageKHR image = eglCreateImageKHR_(
            egl_display_, kLinuxEglNoContext, kLinuxEglLinuxDmaBufExt, nullptr, attribs.data()
        );
        if (image == kLinuxEglNoImage) {
            EGLint egl_err = eglGetError_ ? eglGetError_() : 0;
            char buf[128];
            std::snprintf(
                buf, sizeof(buf),
                "eglCreateImageKHR failed (0x%x, fmt=0x%08x, mod=0x%llx)",
                static_cast<unsigned int>(egl_err),
                cand.gbm_fmt,
                static_cast<unsigned long long>(modifier)
            );
            last_diag = buf;
            close(fd);
            gbm_bo_destroy_(bo);
            return false;
        }

        GLuint tex = 0, fbo = 0;
        glGenTextures_(1, &tex);
        glBindTexture_(kLinuxGlTexture2d, tex);
        glTexParameteri_(kLinuxGlTexture2d, kLinuxGlTextureMinFilter, kLinuxGlLinear);
        glTexParameteri_(kLinuxGlTexture2d, kLinuxGlTextureMagFilter, kLinuxGlLinear);
        glTexParameteri_(kLinuxGlTexture2d, kLinuxGlTextureWrapS, kLinuxGlClampToEdge);
        glTexParameteri_(kLinuxGlTexture2d, kLinuxGlTextureWrapT, kLinuxGlClampToEdge);
        glEGLImageTargetTexture2DOES_(kLinuxGlTexture2d, image);
        glBindTexture_(kLinuxGlTexture2d, 0);

        glGenFramebuffers_(1, &fbo);
        glBindFramebuffer_(kLinuxGlFramebuffer, fbo);
        glFramebufferTexture2D_(kLinuxGlFramebuffer, kLinuxGlColorAttachment0, kLinuxGlTexture2d, tex, 0);
        GLenum status = glCheckFramebufferStatus_(kLinuxGlFramebuffer);
        glBindFramebuffer_(kLinuxGlFramebuffer, 0);

        if (status != kLinuxGlFramebufferComplete) {
            char buf[128];
            std::snprintf(
                buf, sizeof(buf),
                "FBO incomplete (0x%x, fmt=0x%08x, mod=0x%llx)",
                static_cast<unsigned int>(status),
                cand.gbm_fmt,
                static_cast<unsigned long long>(modifier)
            );
            last_diag = buf;
            glDeleteFramebuffers_(1, &fbo);
            glDeleteTextures_(1, &tex);
            eglDestroyImageKHR_(egl_display_, image);
            close(fd);
            gbm_bo_destroy_(bo);
            return false;
        }

        slot.bo = bo;
        slot.dmabuf_fd = fd;
        slot.stride = stride;
        slot.offset = offset;
        slot.size = size;
        slot.modifier = modifier;
        slot.egl_image = image;
        slot.texture = tex;
        slot.fbo = fbo;
        slot.gl_internal_format = cand.gl_internal;
        slot.pixel_format = cand.electron_fmt;
        return true;
    }

    bool createSlot(SurfaceSlot& slot, int w, int h, bool hdr, std::string& out_error) {
        std::vector<FormatCandidate> candidates;
        if (hdr) {
            candidates.push_back({ kGbmFormatAbgr16161616f, kLinuxGlRgba16f, "rgbaf16" });
        } else {
            candidates.push_back({ kGbmFormatArgb8888, kLinuxGlRgba8, "bgra" });
            candidates.push_back({ kGbmFormatAbgr8888, kLinuxGlRgba8, "rgba" });
        }

        std::string last_diag;

        for (const auto& cand : candidates) {
            // Chromium makes the same check before importing, so skip formats it would refuse.
            if (probe_gbm_dev_ && gbm_device_is_format_supported_ &&
                !gbm_device_is_format_supported_(probe_gbm_dev_, cand.gbm_fmt, kGbmBoUseScanout)) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "format not supported for scanout (fmt=0x%08x)", cand.gbm_fmt);
                last_diag = buf;
                continue;
            }

            // 1. Prefer explicit GPU-native single-plane tiled modifiers advertised as
            //    non-external-only by EGL. Using gbm_bo_create_with_modifiers(2) avoids
            //    implicit gbm_bo_create() modifier bugs (e.g. Mesa 26.3.2 iris) and skips
            //    multi-plane CCS modifiers while retaining fast tiled FBO bandwidth.
            //    tryAttachBo() also rejects layouts Electron could not import; the loop then retries
            //    with the driver's next preferred modifier. Scanout is not requested here: radeonsi
            //    ignores it when picking a modifier, and other drivers may reject the whole list.
            if (!force_linear_ && has_dmabuf_modifiers_ && (gbm_bo_create_with_modifiers2_ || gbm_bo_create_with_modifiers_)) {
                std::vector<uint64_t> tiled_mods = queryRenderableTiledModifiers(cand.gbm_fmt);
                const size_t max_attempts = tiled_mods.size();
                for (size_t attempt = 0; attempt < max_attempts && !tiled_mods.empty(); ++attempt) {
                    uint32_t usage = kGbmBoUseRendering;
                    gbm_bo* bo = allocBoWithModifiers(
                        w, h, cand.gbm_fmt, tiled_mods.data(), static_cast<unsigned int>(tiled_mods.size()), usage
                    );
                    if (!bo) break;
                    int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(bo) : 1;
                    uint64_t chosen = gbm_bo_get_modifier_ ? gbm_bo_get_modifier_(bo) : kDrmFormatModInvalid;
                    if (planes == 1 && chosen != kDrmFormatModInvalid) {
                        if (tryAttachBo(slot, bo, cand, w, h, usage, last_diag)) {
                            return true;
                        }
                    } else {
                        if (planes != 1 && chosen != kDrmFormatModInvalid) {
                            layout_usable_[LayoutKey{ cand.gbm_fmt, chosen, usage }] = false;
                        }
                        gbm_bo_destroy_(bo);
                    }
                    auto it = std::find(tiled_mods.begin(), tiled_mods.end(), chosen);
                    if (it == tiled_mods.end()) {
                        break;
                    }
                    tiled_mods.erase(it);
                }
            }

            // 2. Implicit single-plane tiled layout when explicit modifier query was unavailable
            //    or returned no usable tiled modifiers. If import/FBO creation fails, fall through
            //    to linear for the same format instead of skipping directly to the next format.
            bool tried_implicit_rendering = false;
            if (!force_linear_ && has_dmabuf_modifiers_ && implicit_unusable_.count(cand.gbm_fmt) == 0) {
                uint32_t usage = kGbmBoUseRendering;
                gbm_bo* tiled = allocBoPreferScanout(w, h, cand.gbm_fmt, usage);
                if (tiled) {
                    int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(tiled) : 1;
                    uint64_t mod = gbm_bo_get_modifier_ ? gbm_bo_get_modifier_(tiled) : kDrmFormatModInvalid;
                    if (planes == 1 && mod != kDrmFormatModInvalid) {
                        tried_implicit_rendering = true;
                        if (tryAttachBo(slot, tiled, cand, w, h, usage, last_diag)) {
                            return true;
                        }
                    } else {
                        implicit_unusable_.insert(cand.gbm_fmt);  // Do not retry on every resize.
                        gbm_bo_destroy_(tiled);
                    }
                }
            }

            // 3. Explicit linear modifier fallback (highest cross-driver compatibility).
            if (gbm_bo_create_with_modifiers2_ || gbm_bo_create_with_modifiers_) {
                uint64_t linear_mod = kDrmFormatModLinear;
                uint32_t usage = kGbmBoUseRendering | kGbmBoUseScanout;
                gbm_bo* bo = allocBoWithModifiers(w, h, cand.gbm_fmt, &linear_mod, 1, usage);
                if (!bo) {
                    usage = kGbmBoUseRendering;
                    bo = allocBoWithModifiers(w, h, cand.gbm_fmt, &linear_mod, 1, usage);
                }
                if (bo) {
                    int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(bo) : 1;
                    if (planes == 1) {
                        if (tryAttachBo(slot, bo, cand, w, h, usage, last_diag)) {
                            return true;
                        }
                    } else {
                        gbm_bo_destroy_(bo);
                    }
                }
            }

            // 4. Legacy linear flag fallback.
            {
                uint32_t usage = kGbmBoUseRendering | kGbmBoUseLinear;
                gbm_bo* bo = allocBoPreferScanout(w, h, cand.gbm_fmt, usage);
                if (bo) {
                    int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(bo) : 1;
                    if (planes == 1) {
                        if (tryAttachBo(slot, bo, cand, w, h, usage, last_diag)) {
                            return true;
                        }
                    } else {
                        gbm_bo_destroy_(bo);
                    }
                }
            }

            // 5. Last-resort implicit rendering BO fallback (drivers without modifier support
            //    or returning DRM_FORMAT_MOD_INVALID).
            if (!force_linear_ && !tried_implicit_rendering) {
                uint32_t usage = kGbmBoUseRendering;
                gbm_bo* bo = allocBoPreferScanout(w, h, cand.gbm_fmt, usage);
                if (bo) {
                    int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(bo) : 1;
                    if (planes == 1) {
                        if (tryAttachBo(slot, bo, cand, w, h, usage, last_diag)) {
                            return true;
                        }
                    } else {
                        gbm_bo_destroy_(bo);
                    }
                }
            }
        }

        out_error = last_diag.empty()
            ? "Failed to allocate renderable GBM DMA-BUF framebuffer"
            : ("Failed to allocate renderable GBM DMA-BUF framebuffer (" + last_diag + ")");
        return false;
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
        if (s.egl_image != kLinuxEglNoImage && eglDestroyImageKHR_ && egl_display_ != kLinuxEglNoDisplay) {
            eglDestroyImageKHR_(egl_display_, s.egl_image);
            s.egl_image = kLinuxEglNoImage;
        }
        if (s.dmabuf_fd >= 0) {
            close(s.dmabuf_fd);
            s.dmabuf_fd = -1;
        }
        if (s.bo && gbm_bo_destroy_) {
            gbm_bo_destroy_(s.bo);
            s.bo = nullptr;
        }
    }

    void destroySurfaces() {
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            destroySlot(slots_[i]);
        }
        surfaces_ready_ = false;
    }

    void cleanupContext() {
        if (egl_display_ != kLinuxEglNoDisplay) {
            if (eglMakeCurrent_) eglMakeCurrent_(egl_display_, kLinuxEglNoSurface, kLinuxEglNoSurface, kLinuxEglNoContext);
            if (egl_context_ != kLinuxEglNoContext && eglDestroyContext_) {
                eglDestroyContext_(egl_display_, egl_context_);
                egl_context_ = kLinuxEglNoContext;
            }
            if (eglTerminate_) eglTerminate_(egl_display_);
            egl_display_ = kLinuxEglNoDisplay;
        }
        if (probe_gbm_dev_ && gbm_device_destroy_) {
            gbm_device_destroy_(probe_gbm_dev_);
            probe_gbm_dev_ = nullptr;
        }
        if (probe_drm_fd_ >= 0) {
            close(probe_drm_fd_);
            probe_drm_fd_ = -1;
        }
        if (gbm_dev_ && gbm_device_destroy_) {
            gbm_device_destroy_(gbm_dev_);
            gbm_dev_ = nullptr;
        }
        if (vaapi_drm_fd_ >= 0) {
            close(vaapi_drm_fd_);
            vaapi_drm_fd_ = -1;
        }
        if (drm_fd_ >= 0) {
            close(drm_fd_);
            drm_fd_ = -1;
        }
        if (gles_lib_) { dlclose(gles_lib_); gles_lib_ = nullptr; }
        if (gl_lib_) { dlclose(gl_lib_); gl_lib_ = nullptr; }
        if (egl_lib_) { dlclose(egl_lib_); egl_lib_ = nullptr; }
        if (gbm_lib_) { dlclose(gbm_lib_); gbm_lib_ = nullptr; }
    }

    int drm_fd_ = -1;
    int vaapi_drm_fd_ = -1;
    uint32_t preferred_vendor_id_ = 0;
    uint32_t preferred_device_id_ = 0;
    uint32_t adapter_vendor_id_ = 0;
    uint32_t adapter_device_id_ = 0;
    std::string adapter_description_;
    gbm_device* gbm_dev_ = nullptr;
    gbm_device* probe_gbm_dev_ = nullptr;
    int probe_drm_fd_ = -1;
    std::string drm_device_path_;
    using LayoutKey = std::tuple<uint32_t, uint64_t, uint32_t>;  // GBM format, modifier, allocation usage
    std::map<LayoutKey, bool> layout_usable_;
    std::set<uint32_t> implicit_unusable_;  // GBM formats whose implicit layout cannot be exported
    bool import_probed_ = false;
    bool force_linear_ = false;
    bool skip_import_check_ = false;
    bool layout_logged_ = false;
    uint64_t logged_modifier_ = kDrmFormatModInvalid;
    std::string logged_format_;
    EGLDisplay egl_display_ = kLinuxEglNoDisplay;
    EGLContext egl_context_ = kLinuxEglNoContext;
    bool using_gles_ = false;
    bool has_dmabuf_modifiers_ = false;
    bool hdr_supported_ = false;
    bool hdr_active_ = false;
    bool surfaces_ready_ = false;
    int width_ = 0;
    int height_ = 0;
    std::array<SurfaceSlot, kSurfacePoolSize> slots_;

    void* gbm_lib_ = nullptr;
    void* egl_lib_ = nullptr;
    void* gl_lib_ = nullptr;
    void* gles_lib_ = nullptr;

    gbm_device* (*gbm_create_device_)(int) = nullptr;
    void (*gbm_device_destroy_)(gbm_device*) = nullptr;
    gbm_bo* (*gbm_bo_create_)(gbm_device*, uint32_t, uint32_t, uint32_t, uint32_t) = nullptr;
    gbm_bo* (*gbm_bo_create_with_modifiers_)(gbm_device*, uint32_t, uint32_t, uint32_t, const uint64_t*, unsigned int) = nullptr;
    gbm_bo* (*gbm_bo_create_with_modifiers2_)(gbm_device*, uint32_t, uint32_t, uint32_t, const uint64_t*, unsigned int, uint32_t) = nullptr;
    void (*gbm_bo_destroy_)(gbm_bo*) = nullptr;
    int (*gbm_bo_get_fd_)(gbm_bo*) = nullptr;
    uint32_t (*gbm_bo_get_stride_)(gbm_bo*) = nullptr;
    uint32_t (*gbm_bo_get_offset_)(gbm_bo*, int) = nullptr;
    uint64_t (*gbm_bo_get_modifier_)(gbm_bo*) = nullptr;
    int (*gbm_bo_get_plane_count_)(gbm_bo*) = nullptr;
    int (*gbm_device_is_format_supported_)(gbm_device*, uint32_t, uint32_t) = nullptr;
    gbm_bo* (*gbm_bo_import_)(gbm_device*, uint32_t, void*, uint32_t) = nullptr;

    EGLDisplay (*eglGetDisplay_)(EGLNativeDisplayType) = nullptr;
    EGLDisplay (*eglGetPlatformDisplay_)(EGLenum, void*, const EGLAttrib*) = nullptr;
    PfnEglGetPlatformDisplayExt eglGetPlatformDisplayEXT_ = nullptr;
    EGLBoolean (*eglInitialize_)(EGLDisplay, EGLint*, EGLint*) = nullptr;
    EGLBoolean (*eglTerminate_)(EGLDisplay) = nullptr;
    EGLBoolean (*eglBindAPI_)(EGLenum) = nullptr;
    EGLBoolean (*eglChooseConfig_)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = nullptr;
    EGLContext (*eglCreateContext_)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = nullptr;
    EGLBoolean (*eglDestroyContext_)(EGLDisplay, EGLContext) = nullptr;
    EGLBoolean (*eglMakeCurrent_)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    const char* (*eglQueryString_)(EGLDisplay, EGLint) = nullptr;
    EGLint (*eglGetError_)(void) = nullptr;
    __eglMustCastToProperFunctionPointerType (*eglGetProcAddress_)(const char*) = nullptr;
    PfnEglCreateImageKhr eglCreateImageKHR_ = nullptr;
    PfnEglDestroyImageKhr eglDestroyImageKHR_ = nullptr;
    PfnEglQueryDmaBufModifiersExt eglQueryDmaBufModifiersEXT_ = nullptr;

    void (*glGenTextures_)(GLsizei, GLuint*) = nullptr;
    void (*glDeleteTextures_)(GLsizei, const GLuint*) = nullptr;
    void (*glBindTexture_)(GLenum, GLuint) = nullptr;
    void (*glTexParameteri_)(GLenum, GLenum, GLint) = nullptr;
    void (*glGenFramebuffers_)(GLsizei, GLuint*) = nullptr;
    void (*glDeleteFramebuffers_)(GLsizei, const GLuint*) = nullptr;
    void (*glBindFramebuffer_)(GLenum, GLuint) = nullptr;
    void (*glFramebufferTexture2D_)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (*glCheckFramebufferStatus_)(GLenum) = nullptr;
    const GLubyte* (*glGetString_)(GLenum) = nullptr;
    void (*glFlush_)(void) = nullptr;
    void (*glFinish_)(void) = nullptr;
    PfnGlEglImageTargetTexture2dOes glEGLImageTargetTexture2DOES_ = nullptr;
};

}  // namespace electron_mpv

#endif  // __linux__
