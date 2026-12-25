#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#ifdef _WIN32
#include <malloc.h>
#elif defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "gpu_backend.h"

namespace electron_mpv {

constexpr int kMaxSwSurfaceDim = 8192;

struct SwSurfacePool {
    struct Slot {
        uint8_t* data = nullptr;
        size_t size = 0;
#ifdef __linux__
        int memfd = -1;
        bool is_mmap = false;
#endif
    };

    int width = 0;
    int height = 0;
    size_t stride = 0;
    size_t slot_size = 0;
    bool has_memfd = false;
    std::array<Slot, kSurfacePoolSize> slots;

    ~SwSurfacePool() {
        for (auto& s : slots) {
            if (!s.data) continue;
#ifdef _WIN32
            _aligned_free(s.data);
#elif defined(__linux__)
            if (s.is_mmap) {
                munmap(s.data, s.size);
            } else {
                std::free(s.data);
            }
            if (s.memfd >= 0) {
                close(s.memfd);
                s.memfd = -1;
            }
#else
            std::free(s.data);
#endif
            s.data = nullptr;
            s.size = 0;
        }
    }
};

class SoftwareRenderBackend final : public RenderBackend {
public:
    const char* name() const override { return "software"; }
    bool supportsSharedTexture() const override { return false; }
    bool supportsHdr() const override { return false; }

    bool init(const MpvApi& api, mpv_handle* mpv, mpv_render_context** out_ctx, std::string& out_error) override {
        char api_type[] = MPV_RENDER_API_TYPE_SW;
        mpv_render_param params[] = {
            { MPV_RENDER_PARAM_API_TYPE, api_type },
            { MPV_RENDER_PARAM_INVALID, nullptr },
        };

        int err = api.render_context_create(out_ctx, mpv, params);
        if (err < 0) {
            out_error = std::string("mpv_render_context_create (sw) failed: ") + api.error_string(err);
            return false;
        }
        return true;
    }

    bool ensureSurface(int width, int height, bool /*hdr*/, bool& out_recreated, std::string& out_error) override {
        width = std::clamp(width, 16, kMaxSwSurfaceDim);
        height = std::clamp(height, 16, kMaxSwSurfaceDim);
        if (pool_ && width == width_ && height == height_) {
            out_recreated = false;
            return true;
        }

        // 64-byte aligned stride for SIMD efficiency (see mpv/render.h).
        size_t stride = ((static_cast<size_t>(width) * 4 + 63) / 64) * 64;
        size_t total = stride * static_cast<size_t>(height);
        if (total == 0) {
            out_error = "Invalid software surface allocation size";
            out_recreated = false;
            return false;
        }

        auto new_pool = std::make_shared<SwSurfacePool>();
        new_pool->width = width;
        new_pool->height = height;
        new_pool->stride = stride;
        new_pool->slot_size = total;

#ifdef __linux__
        bool all_memfd = true;
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            int fd = memfd_create("electron-libmpv-sw", MFD_CLOEXEC);
            if (fd < 0) {
                all_memfd = false;
                break;
            }
            if (ftruncate(fd, static_cast<off_t>(total)) != 0) {
                close(fd);
                all_memfd = false;
                break;
            }
            void* mapped = mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (mapped == MAP_FAILED || !mapped) {
                close(fd);
                all_memfd = false;
                break;
            }
            new_pool->slots[i].data = static_cast<uint8_t*>(mapped);
            new_pool->slots[i].size = total;
            new_pool->slots[i].memfd = fd;
            new_pool->slots[i].is_mmap = true;
        }
        if (all_memfd) {
            new_pool->has_memfd = true;
        } else {
            // Clean up any partial memfd slots before falling back to posix_memalign.
            new_pool = std::make_shared<SwSurfacePool>();
            new_pool->width = width;
            new_pool->height = height;
            new_pool->stride = stride;
            new_pool->slot_size = total;
            new_pool->has_memfd = false;
            for (int i = 0; i < kSurfacePoolSize; ++i) {
                void* ptr = nullptr;
                if (posix_memalign(&ptr, 64, total) != 0 || !ptr) {
                    out_error = "Failed to allocate 64-byte-aligned software surface buffer";
                    out_recreated = false;
                    return false;
                }
                new_pool->slots[i].data = static_cast<uint8_t*>(ptr);
                new_pool->slots[i].size = total;
            }
        }
#elif defined(_WIN32)
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            void* ptr = _aligned_malloc(total, 64);
            if (!ptr) {
                out_error = "Failed to allocate 64-byte-aligned software surface buffer";
                out_recreated = false;
                return false;
            }
            new_pool->slots[i].data = static_cast<uint8_t*>(ptr);
            new_pool->slots[i].size = total;
        }
#else
        for (int i = 0; i < kSurfacePoolSize; ++i) {
            void* ptr = nullptr;
            if (posix_memalign(&ptr, 64, total) != 0 || !ptr) {
                out_error = "Failed to allocate 64-byte-aligned software surface buffer";
                out_recreated = false;
                return false;
            }
            new_pool->slots[i].data = static_cast<uint8_t*>(ptr);
            new_pool->slots[i].size = total;
        }
#endif

        pool_ = std::move(new_pool);
        width_ = width;
        height_ = height;
        stride_ = stride;
        resetSlots();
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
        if (!pool_ || width_ <= 0 || height_ <= 0 || slot < 0 || slot >= kSurfacePoolSize) {
            out_error = "Software surface pool not ready";
            return false;
        }

        auto& s = pool_->slots[slot];
        if (!s.data || s.size == 0) {
            out_error = "Software surface slot buffer is null";
            return false;
        }

        int size[2] = { width_, height_ };
        size_t stride = stride_;
        void* ptr = s.data;

        auto doRender = [&](const char* fmt_name) -> int {
            mpv_render_param params[] = {
                { MPV_RENDER_PARAM_SW_SIZE, size },
                { MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>(fmt_name) },
                { MPV_RENDER_PARAM_SW_STRIDE, &stride },
                { MPV_RENDER_PARAM_SW_POINTER, ptr },
                { MPV_RENDER_PARAM_INVALID, nullptr },
            };
            return api.render_context_render(ctx, params);
        };

        int err = 0;
        if (!use_rgb0_fallback_) {
            err = doRender("rgba");
            if (err == MPV_ERROR_UNSUPPORTED || err == MPV_ERROR_INVALID_PARAMETER) {
                use_rgb0_fallback_ = true;
                err = doRender("rgb0");
            }
        } else {
            err = doRender("rgb0");
        }

        if (err < 0) {
            out_error = std::string("mpv_render_context_render (sw) failed: ") + api.error_string(err);
            return false;
        }

        if (use_rgb0_fallback_) {
            // 32-bit aligned opaque alpha fill (auto-vectorizes to SSE2/AVX2/NEON).
            for (int y = 0; y < height_; ++y) {
                uint32_t* row32 = reinterpret_cast<uint32_t*>(s.data + static_cast<size_t>(y) * stride_);
                for (int x = 0; x < width_; ++x) {
                    row32[x] |= 0xFF000000U;
                }
            }
        }

        out_frame.type = FrameHandleType::SoftwareRgba;
        out_frame.slot_id = slot;
        out_frame.width = width_;
        out_frame.height = height_;
        out_frame.pixel_format = "rgba";
        out_frame.hdr = false;
        out_frame.sw_stride = stride_;
        out_frame.sw_ptr = s.data;
        out_frame.sw_size = s.size;
        out_frame.sw_owner = pool_;

        auto now = std::chrono::steady_clock::now().time_since_epoch();
        out_frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        return true;
    }

    void shutdown(const MpvApi& api, mpv_render_context* ctx) override {
        if (ctx) {
            api.render_context_free(ctx);
        }
        pool_.reset();
    }

#ifdef __linux__
    bool usesMemfd() const { return pool_ && pool_->has_memfd; }
    int getMemfd(int slot) const {
        if (!pool_ || !pool_->has_memfd || slot < 0 || slot >= kSurfacePoolSize) return -1;
        return pool_->slots[slot].memfd;
    }
    int currentWidth() const { return width_; }
    int currentHeight() const { return height_; }
    size_t currentStride() const { return stride_; }
    size_t currentSlotSize() const { return pool_ ? pool_->slot_size : 0; }
#endif

private:
    int width_ = 0;
    int height_ = 0;
    size_t stride_ = 0;
    bool use_rgb0_fallback_ = false;
    std::shared_ptr<SwSurfacePool> pool_;
};

}  // namespace electron_mpv
