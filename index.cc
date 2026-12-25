#ifdef __linux__
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <napi.h>
#include "src/linux_helper_client.h"

Napi::Object InitModule(Napi::Env env, Napi::Object exports) {
    return electron_mpv::LinuxHelperMpvPlayer::Init(env, exports);
}

NODE_API_MODULE(electron_libmpv, InitModule)
#else
#include <napi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "src/mpv_loader.h"
#include "src/gpu_backend.h"
#include "src/gpu_backend_sw.h"
#include "src/vsync_pacer.h"
#ifdef _WIN32
#include "src/gpu_backend_win.h"
#elif defined(__APPLE__)
#include "src/gpu_backend_mac.h"
#endif

namespace electron_mpv {

namespace {

Napi::Value MpvNodeToJs(Napi::Env env, const mpv_node& node) {
    switch (node.format) {
        case MPV_FORMAT_STRING:
            return node.u.string ? Napi::String::New(env, node.u.string) : env.Null();
        case MPV_FORMAT_FLAG:
            return Napi::Boolean::New(env, node.u.flag != 0);
        case MPV_FORMAT_INT64:
            return Napi::Number::New(env, static_cast<double>(node.u.int64));
        case MPV_FORMAT_DOUBLE:
            return Napi::Number::New(env, node.u.double_);
        case MPV_FORMAT_NODE_ARRAY: {
            if (!node.u.list) return Napi::Array::New(env, 0);
            Napi::Array arr = Napi::Array::New(env, static_cast<size_t>(node.u.list->num));
            for (int i = 0; i < node.u.list->num; ++i) {
                arr.Set(static_cast<uint32_t>(i), MpvNodeToJs(env, node.u.list->values[i]));
            }
            return arr;
        }
        case MPV_FORMAT_NODE_MAP: {
            Napi::Object obj = Napi::Object::New(env);
            if (!node.u.list) return obj;
            for (int i = 0; i < node.u.list->num; ++i) {
                if (node.u.list->keys && node.u.list->keys[i]) {
                    obj.Set(node.u.list->keys[i], MpvNodeToJs(env, node.u.list->values[i]));
                }
            }
            return obj;
        }
        case MPV_FORMAT_NONE:
        default:
            return env.Null();
    }
}

const char* EndFileReasonToString(int reason) {
    switch (reason) {
        case MPV_END_FILE_REASON_EOF: return "eof";
        case MPV_END_FILE_REASON_STOP: return "stop";
        case MPV_END_FILE_REASON_QUIT: return "quit";
        case MPV_END_FILE_REASON_ERROR: return "error";
        case MPV_END_FILE_REASON_REDIRECT: return "redirect";
        default: return "other";
    }
}

mpv_format ParseObserveFormat(const std::string& fmt) {
    if (fmt == "double" || fmt == "number") return MPV_FORMAT_DOUBLE;
    if (fmt == "flag" || fmt == "bool" || fmt == "boolean") return MPV_FORMAT_FLAG;
    if (fmt == "int64") return MPV_FORMAT_INT64;
    if (fmt == "node" || fmt == "json") return MPV_FORMAT_NODE;
    return MPV_FORMAT_STRING;
}

std::vector<std::unique_ptr<RenderBackend>> CreateGpuBackends() {
    std::vector<std::unique_ptr<RenderBackend>> candidates;
#ifdef _WIN32
    // Electron <= 43 bundles libEGL.dll / libGLESv2.dll; Electron 44+ statically links ANGLE,
    // so fall back seamlessly to WGL + WGL_NV_DX_interop2 -> D3D11 shared NT handle.
    candidates.push_back(std::make_unique<WinAngleD3D11Backend>());
    candidates.push_back(std::make_unique<WinWglD3D11Backend>());
#elif defined(__APPLE__)
    candidates.push_back(std::make_unique<MacIOSurfaceBackend>());
#endif
    return candidates;
}

struct DispatchedFrame {
    FrameDescriptor frame;
    uint64_t generation = 0;
    std::shared_ptr<std::atomic<bool>> alive;

    ~DispatchedFrame() {
#ifdef _WIN32
        if (frame.owns_nt_handle && frame.nt_handle != 0) {
            CloseHandle(reinterpret_cast<HANDLE>(frame.nt_handle));
            frame.nt_handle = 0;
            frame.owns_nt_handle = false;
        }
#elif defined(__APPLE__)
        if (frame.owns_io_surface && frame.io_surface != 0) {
            CFRelease(reinterpret_cast<IOSurfaceRef>(frame.io_surface));
            frame.io_surface = 0;
            frame.owns_io_surface = false;
        }
#endif
    }
};

struct EventDispatch {
    bool is_wakeup = true;
    std::string err_msg;
    std::shared_ptr<std::atomic<bool>> alive;
};

struct InitOutcome {
    bool ok = false;
    std::string error;
    std::string backend;
    bool shared_texture = false;
    bool hdr_supported = false;
    uint32_t adapter_vendor_id = 0;
    uint32_t adapter_device_id = 0;
    std::string adapter_description;
    bool cross_adapter_bridge = false;
    std::string libmpv_path;
    std::string gpu_error;
};

}  // namespace

class MpvPlayer : public Napi::ObjectWrap<MpvPlayer> {
public:
    static Napi::Object Init(Napi::Env env, Napi::Object exports);
    explicit MpvPlayer(const Napi::CallbackInfo& info);
    ~MpvPlayer() override;

private:
    class InitAsyncWorker;

    Napi::Value Initialize(const Napi::CallbackInfo& info);
    Napi::Value InitializeAsync(const Napi::CallbackInfo& info);
    Napi::Value Resize(const Napi::CallbackInfo& info);
    Napi::Value ReleaseFrame(const Napi::CallbackInfo& info);
    Napi::Value SetRenderEnabled(const Napi::CallbackInfo& info);
    Napi::Value EnableSoftwareFallback(const Napi::CallbackInfo& info);
    Napi::Value Command(const Napi::CallbackInfo& info);
    Napi::Value SetProperty(const Napi::CallbackInfo& info);
    Napi::Value GetProperty(const Napi::CallbackInfo& info);
    Napi::Value GetProperties(const Napi::CallbackInfo& info);
    Napi::Value ObserveProperty(const Napi::CallbackInfo& info);
    Napi::Value UnobserveAll(const Napi::CallbackInfo& info);
    Napi::Value GetBackendInfo(const Napi::CallbackInfo& info);
    Napi::Value Destroy(const Napi::CallbackInfo& info);

    void ParseInitOptions(const Napi::CallbackInfo& info, int& w, int& h, bool& hdr, bool& prefer_gpu, uint32_t& vendor_id, uint32_t& device_id);
    InitOutcome InitializeCore(int w, int h, bool hdr, bool prefer_gpu, uint32_t vendor_id, uint32_t device_id);
    static Napi::Object OutcomeToJs(Napi::Env env, const InitOutcome& out);

    void ShutdownInternal(bool from_cleanup_hook = false);
    void SyncDisplayFpsFromMpv();
    void DrainMpvEvents(Napi::Env env, Napi::Function js_callback);
    void RenderThreadMain(bool prefer_gpu);

    static void OnMpvWakeup(void* ctx);
    static void OnRenderUpdate(void* ctx);
    static void OnEnvCleanup(void* arg);
    static void CallFrameJs(Napi::Env env, Napi::Function js_cb, MpvPlayer* ctx, DispatchedFrame* data);
    static void CallEventJs(Napi::Env env, Napi::Function js_cb, MpvPlayer* ctx, EventDispatch* data);

    using FrameTsfn = Napi::TypedThreadSafeFunction<MpvPlayer, DispatchedFrame, &MpvPlayer::CallFrameJs>;
    using EventTsfn = Napi::TypedThreadSafeFunction<MpvPlayer, EventDispatch, &MpvPlayer::CallEventJs>;

    MpvApi api_;
    mpv_handle* mpv_ = nullptr;
    mpv_render_context* render_ctx_ = nullptr;
    std::unique_ptr<RenderBackend> backend_;
    std::mutex backend_mutex_;

    napi_env env_ = nullptr;
    bool has_cleanup_hook_ = false;
    EventTsfn event_tsfn_;
    FrameTsfn frame_tsfn_;
    bool has_event_tsfn_ = false;
    bool has_frame_tsfn_ = false;

    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> destroyed_{false};
    std::atomic<bool> initialized_{false};
    std::atomic<bool> event_wakeup_pending_{false};

    // Render thread synchronization
    std::mutex init_mutex_;
    std::thread render_thread_;
    std::mutex render_mutex_;
    std::condition_variable render_cv_;
    std::condition_variable init_cv_;
    bool render_stop_ = false;
    bool render_frame_pending_ = false;
    bool render_resize_pending_ = false;
    bool render_redraw_pending_ = false;
    bool render_fallback_requested_ = false;
    bool render_init_done_ = false;
    bool render_init_ok_ = false;
    std::string render_init_error_;
    std::string gpu_init_error_;
    std::string backend_name_ = "uninitialized";
    bool backend_shared_texture_ = false;
    bool backend_hdr_supported_ = false;
    bool api_loaded_snapshot_ = false;
    std::string api_loaded_path_snapshot_;
    std::string api_last_error_snapshot_;
    uint32_t preferred_adapter_vendor_id_ = 0;
    uint32_t preferred_adapter_device_id_ = 0;
    uint32_t backend_adapter_vendor_id_ = 0;
    uint32_t backend_adapter_device_id_ = 0;
    std::string backend_adapter_description_;
    bool backend_cross_adapter_bridge_ = false;

    int target_width_ = 1280;
    int target_height_ = 720;
    bool target_hdr_ = false;
    std::atomic<uint64_t> surface_generation_{1};
    std::atomic<bool> render_enabled_{true};
    std::atomic<double> display_fps_{0.0};
    VsyncPacer vsync_pacer_;

    // Main-thread caches (only accessed on JS thread inside CallFrameJs / ShutdownInternal)
    uint64_t cached_handle_gen_ = 0;
    std::array<Napi::ObjectReference, kSurfacePoolSize> cached_handles_;
    bool external_buffers_unsupported_ = false;

    std::string custom_libmpv_path_;
    std::string mpv_config_path_;
    std::string app_name_ = "electron-libmpv";
};

Napi::Object MpvPlayer::Init(Napi::Env env, Napi::Object exports) {
    Napi::Function func = DefineClass(env, "MpvPlayer", {
        InstanceMethod("initialize", &MpvPlayer::Initialize),
        InstanceMethod("initializeAsync", &MpvPlayer::InitializeAsync),
        InstanceMethod("resize", &MpvPlayer::Resize),
        InstanceMethod("releaseFrame", &MpvPlayer::ReleaseFrame),
        InstanceMethod("setRenderEnabled", &MpvPlayer::SetRenderEnabled),
        InstanceMethod("enableSoftwareFallback", &MpvPlayer::EnableSoftwareFallback),
        InstanceMethod("command", &MpvPlayer::Command),
        InstanceMethod("setProperty", &MpvPlayer::SetProperty),
        InstanceMethod("getProperty", &MpvPlayer::GetProperty),
        InstanceMethod("getProperties", &MpvPlayer::GetProperties),
        InstanceMethod("observeProperty", &MpvPlayer::ObserveProperty),
        InstanceMethod("unobserveAll", &MpvPlayer::UnobserveAll),
        InstanceMethod("getBackendInfo", &MpvPlayer::GetBackendInfo),
        InstanceMethod("destroy", &MpvPlayer::Destroy),
    });

    auto* constructor = new Napi::FunctionReference();
    *constructor = Napi::Persistent(func);
    env.SetInstanceData(constructor);

    exports.Set("MpvPlayer", func);
    return exports;
}

MpvPlayer::MpvPlayer(const Napi::CallbackInfo& info) : Napi::ObjectWrap<MpvPlayer>(info) {
    Napi::Env env = info.Env();
    env_ = env;
    napi_add_env_cleanup_hook(env_, &MpvPlayer::OnEnvCleanup, this);
    has_cleanup_hook_ = true;

    bool defer_load = false;
    if (info.Length() > 0 && info[0].IsObject()) {
        Napi::Object opts = info[0].As<Napi::Object>();

        if (opts.Has("deferLoad") && opts.Get("deferLoad").IsBoolean()) {
            defer_load = opts.Get("deferLoad").As<Napi::Boolean>().Value();
        }
        if (opts.Has("libmpvPath") && opts.Get("libmpvPath").IsString()) {
            custom_libmpv_path_ = opts.Get("libmpvPath").As<Napi::String>().Utf8Value();
        }
        if (opts.Has("configPath") && opts.Get("configPath").IsString()) {
            mpv_config_path_ = opts.Get("configPath").As<Napi::String>().Utf8Value();
        }
        if (opts.Has("appName") && opts.Get("appName").IsString()) {
            std::string name = opts.Get("appName").As<Napi::String>().Utf8Value();
            if (!name.empty()) app_name_ = std::move(name);
        }
        if (opts.Has("width") && opts.Get("width").IsNumber()) {
            double d = opts.Get("width").As<Napi::Number>().DoubleValue();
            if (std::isfinite(d)) {
                target_width_ = std::clamp(static_cast<int>(std::lround(d)), 16, kMaxSurfaceDim);
            }
        }
        if (opts.Has("height") && opts.Get("height").IsNumber()) {
            double d = opts.Get("height").As<Napi::Number>().DoubleValue();
            if (std::isfinite(d)) {
                target_height_ = std::clamp(static_cast<int>(std::lround(d)), 16, kMaxSurfaceDim);
            }
        }
        if (opts.Has("onEvent") && opts.Get("onEvent").IsFunction()) {
            event_tsfn_ = EventTsfn::New(
                env, opts.Get("onEvent").As<Napi::Function>(), "MpvEvents", 0, 1, this
            );
            event_tsfn_.Unref(env);
            has_event_tsfn_ = true;
        }
        if (opts.Has("onFrame") && opts.Get("onFrame").IsFunction()) {
            frame_tsfn_ = FrameTsfn::New(
                env, opts.Get("onFrame").As<Napi::Function>(), "MpvFrames", 0, 1, this
            );
            frame_tsfn_.Unref(env);
            has_frame_tsfn_ = true;
        }
    }

    // Load libmpv dynamically unless deferred for off-thread initializeAsync().
    if (!defer_load) {
        api_.load(custom_libmpv_path_);
        std::lock_guard<std::mutex> lock(render_mutex_);
        api_loaded_snapshot_ = api_.loaded;
        api_loaded_path_snapshot_ = api_.loaded_path;
        api_last_error_snapshot_ = api_.last_error;
    }
}

MpvPlayer::~MpvPlayer() {
    ShutdownInternal(false);
}

void MpvPlayer::OnEnvCleanup(void* arg) {
    auto* self = static_cast<MpvPlayer*>(arg);
    if (self) {
        self->ShutdownInternal(true);
    }
}

void MpvPlayer::ShutdownInternal(bool from_cleanup_hook) {
    bool expected = false;
    if (!destroyed_.compare_exchange_strong(expected, true)) {
        return;
    }
    alive_->store(false, std::memory_order_release);

    if (has_cleanup_hook_) {
        if (!from_cleanup_hook && env_) {
            napi_remove_env_cleanup_hook(env_, &MpvPlayer::OnEnvCleanup, this);
        }
        has_cleanup_hook_ = false;
    }

    // Signal render thread and any pending InitializeCore before acquiring init_mutex_.
    vsync_pacer_.cancel();
    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        render_stop_ = true;
    }
    render_cv_.notify_all();
    init_cv_.notify_all();

    std::lock_guard<std::mutex> init_lock(init_mutex_);

    if (render_thread_.joinable()) {
        render_thread_.join();
    }

    if (mpv_ && api_.loaded) {
        api_.set_wakeup_callback(mpv_, nullptr, nullptr);
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
    }

    if (has_event_tsfn_) {
        event_tsfn_.Abort();
        event_tsfn_.Release();
        has_event_tsfn_ = false;
    }
    if (has_frame_tsfn_) {
        frame_tsfn_.Abort();
        frame_tsfn_.Release();
        has_frame_tsfn_ = false;
    }
    for (auto& ref : cached_handles_) {
        ref.Reset();
    }
    cached_handle_gen_ = 0;
}

void MpvPlayer::SyncDisplayFpsFromMpv() {
    if (!mpv_ || !api_.loaded) return;
    double fps = 0.0;
    if (api_.get_property(mpv_, "display-fps-override", MPV_FORMAT_DOUBLE, &fps) >= 0 &&
        std::isfinite(fps) && fps > 0.0) {
        display_fps_.store(fps, std::memory_order_release);
    } else if (api_.get_property(mpv_, "display-fps", MPV_FORMAT_DOUBLE, &fps) >= 0 &&
               std::isfinite(fps) && fps > 0.0) {
        display_fps_.store(fps, std::memory_order_release);
    } else {
        display_fps_.store(0.0, std::memory_order_release);
    }
}

void MpvPlayer::CallEventJs(Napi::Env env, Napi::Function js_cb, MpvPlayer* ctx, EventDispatch* data) {
    std::unique_ptr<EventDispatch> guard(data);
    if (!env || !js_cb || js_cb.IsEmpty() || !guard || !guard->alive ||
        !guard->alive->load(std::memory_order_acquire) || !ctx ||
        ctx->destroyed_.load(std::memory_order_acquire)) {
        return;
    }
    if (guard->is_wakeup) {
        ctx->event_wakeup_pending_.store(false, std::memory_order_release);
        ctx->DrainMpvEvents(env, js_cb);
    } else {
        Napi::Object payload = Napi::Object::New(env);
        payload.Set("type", "log-message");
        payload.Set("prefix", "electron-libmpv");
        payload.Set("level", "error");
        payload.Set("text", guard->err_msg);
        js_cb.Call({ payload });
    }
}

void MpvPlayer::CallFrameJs(Napi::Env env, Napi::Function js_cb, MpvPlayer* ctx, DispatchedFrame* data) {
    std::unique_ptr<DispatchedFrame> guard(data);
    if (!guard || !guard->alive || !guard->alive->load(std::memory_order_acquire) || !ctx ||
        ctx->destroyed_.load(std::memory_order_acquire)) {
        return;
    }
    if (!env || !js_cb || js_cb.IsEmpty()) {
        if (env) {
            bool should_notify = false;
            {
                std::lock_guard<std::mutex> blk(ctx->backend_mutex_);
                if (ctx->backend_ && guard->generation == ctx->surface_generation_.load(std::memory_order_acquire)) {
                    ctx->backend_->releaseSlot(guard->frame.slot_id);
                    should_notify = true;
                }
            }
            if (should_notify) {
                std::lock_guard<std::mutex> lock(ctx->render_mutex_);
                if (ctx->render_redraw_pending_) {
                    ctx->render_cv_.notify_one();
                }
            }
        }
        return;
    }
    if (guard->generation != ctx->surface_generation_.load(std::memory_order_acquire)) {
        // Surface pool was resized or switched while this frame was queued; drop cleanly.
        // ~DispatchedFrame() closes our duplicated NT handle / releases our retained IOSurface.
        return;
    }

    const FrameDescriptor& f = guard->frame;
    Napi::Object obj = Napi::Object::New(env);
    obj.Set("slotId", Napi::Number::New(env, f.slot_id));
    obj.Set("generation", Napi::Number::New(env, static_cast<double>(guard->generation)));
    obj.Set("width", Napi::Number::New(env, f.width));
    obj.Set("height", Napi::Number::New(env, f.height));
    obj.Set("pixelFormat", Napi::String::New(env, f.pixel_format));
    obj.Set("hdr", Napi::Boolean::New(env, f.hdr));
    obj.Set("timestamp", Napi::Number::New(env, static_cast<double>(f.timestamp_us)));

    if (f.type == FrameHandleType::WinNtHandle || f.type == FrameHandleType::MacIOSurface) {
        obj.Set("kind", "sharedTexture");
        if (ctx->cached_handle_gen_ != guard->generation) {
            for (auto& ref : ctx->cached_handles_) ref.Reset();
            ctx->cached_handle_gen_ = guard->generation;
        }
        Napi::Object handle;
        const bool can_cache = (f.slot_id >= 0 && f.slot_id < kSurfacePoolSize && !f.owns_nt_handle && !f.owns_io_surface);
        if (can_cache && !ctx->cached_handles_[f.slot_id].IsEmpty()) {
            handle = ctx->cached_handles_[f.slot_id].Value();
        } else {
            handle = Napi::Object::New(env);
            if (f.type == FrameHandleType::WinNtHandle) {
                uintptr_t raw = f.nt_handle;
                handle.Set("ntHandle", Napi::Buffer<uint8_t>::Copy(env, reinterpret_cast<const uint8_t*>(&raw), sizeof(uintptr_t)));
            } else {
                uintptr_t raw = f.io_surface;
                handle.Set("ioSurface", Napi::Buffer<uint8_t>::Copy(env, reinterpret_cast<const uint8_t*>(&raw), sizeof(uintptr_t)));
            }
            if (can_cache) {
                ctx->cached_handles_[f.slot_id] = Napi::Persistent(handle);
            }
        }
        obj.Set("handle", handle);
    } else if (f.type == FrameHandleType::SoftwareRgba) {
        obj.Set("kind", "software");
        obj.Set("stride", Napi::Number::New(env, static_cast<double>(f.sw_stride)));
        if (f.sw_ptr && f.sw_size > 0) {
            bool set_external = false;
            if (!ctx->external_buffers_unsupported_ && f.sw_owner) {
                auto* owner_copy = new std::shared_ptr<void>(f.sw_owner);
                napi_value ext_buf = nullptr;
                napi_status ext_st = napi_create_external_buffer(
                    env,
                    f.sw_size,
                    const_cast<uint8_t*>(f.sw_ptr),
                    [](napi_env /*env*/, void* /*data*/, void* hint) {
                        delete static_cast<std::shared_ptr<void>*>(hint);
                    },
                    owner_copy,
                    &ext_buf
                );
                if (ext_st == napi_ok && ext_buf) {
                    obj.Set("buffer", Napi::Value(env, ext_buf));
                    set_external = true;
                } else {
                    delete owner_copy;
                    if (ext_st == napi_no_external_buffers_allowed) {
                        ctx->external_buffers_unsupported_ = true;
                    }
                }
            }
            if (!set_external) {
                obj.Set("buffer", Napi::Buffer<uint8_t>::Copy(env, f.sw_ptr, f.sw_size));
            }
        } else {
            obj.Set("buffer", Napi::Buffer<uint8_t>::New(env, 0));
        }
    }

    js_cb.Call({ obj });
}

void MpvPlayer::OnMpvWakeup(void* ctx) {
    auto* self = static_cast<MpvPlayer*>(ctx);
    if (!self || self->destroyed_.load(std::memory_order_acquire) || !self->has_event_tsfn_) return;

    bool expected = false;
    if (!self->event_wakeup_pending_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }

    auto* ev = new EventDispatch{ true, {}, self->alive_ };
    if (self->event_tsfn_.NonBlockingCall(ev) != napi_ok) {
        delete ev;
        self->event_wakeup_pending_.store(false, std::memory_order_release);
    }
}

void MpvPlayer::DrainMpvEvents(Napi::Env env, Napi::Function js_callback) {
    if (!mpv_ || !api_.loaded) return;

    // Coalesce burst updates to continuous scalar properties within a single drain cycle
    // so the JS thread never processes obsolete intermediate positions or cache timestamps.
    bool has_time_pos = false;
    bool time_pos_null = false;
    double latest_time_pos = 0.0;
    bool has_cache_time = false;
    bool cache_time_null = false;
    double latest_cache_time = 0.0;
    bool has_buf_state = false;
    bool buf_state_null = false;
    double latest_buf_state = 0.0;

    auto flushCoalesced = [&]() -> bool {
        if (!js_callback || js_callback.IsEmpty()) return true;
        auto emitScalar = [&](const char* prop_name, bool is_null, double val) -> bool {
            Napi::Object p = Napi::Object::New(env);
            p.Set("type", "property-change");
            p.Set("name", prop_name);
            p.Set("value", is_null ? env.Null() : Napi::Number::New(env, val));
            js_callback.Call({ p });
            return !env.IsExceptionPending();
        };
        if (has_time_pos) {
            has_time_pos = false;
            if (!emitScalar("time-pos", time_pos_null, latest_time_pos)) return false;
        }
        if (has_cache_time) {
            has_cache_time = false;
            if (!emitScalar("demuxer-cache-time", cache_time_null, latest_cache_time)) return false;
        }
        if (has_buf_state) {
            has_buf_state = false;
            if (!emitScalar("cache-buffering-state", buf_state_null, latest_buf_state)) return false;
        }
        return true;
    };

    while (mpv_event* ev = api_.wait_event(mpv_, 0.0)) {
        if (ev->event_id == MPV_EVENT_NONE) break;

        if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE && ev->reply_userdata != 2) {
            auto* prop = static_cast<mpv_event_property*>(ev->data);
            if (prop && prop->name && (prop->format == MPV_FORMAT_DOUBLE || !prop->data)) {
                if (std::strcmp(prop->name, "time-pos") == 0) {
                    has_time_pos = true;
                    time_pos_null = (!prop->data);
                    if (prop->data) latest_time_pos = *static_cast<double*>(prop->data);
                    continue;
                }
                if (std::strcmp(prop->name, "demuxer-cache-time") == 0) {
                    has_cache_time = true;
                    cache_time_null = (!prop->data);
                    if (prop->data) latest_cache_time = *static_cast<double*>(prop->data);
                    continue;
                }
                if (std::strcmp(prop->name, "cache-buffering-state") == 0) {
                    has_buf_state = true;
                    buf_state_null = (!prop->data);
                    if (prop->data) latest_buf_state = *static_cast<double*>(prop->data);
                    continue;
                }
            }
        }

        // Preserve ordering around lifecycle transitions before delivering discrete events.
        if (ev->event_id == MPV_EVENT_START_FILE || ev->event_id == MPV_EVENT_FILE_LOADED ||
            ev->event_id == MPV_EVENT_PLAYBACK_RESTART || ev->event_id == MPV_EVENT_END_FILE) {
            if (!flushCoalesced()) return;
        }

        Napi::Object payload = Napi::Object::New(env);
        bool emit = true;

        switch (ev->event_id) {
            case MPV_EVENT_START_FILE:
                payload.Set("type", "start-file");
                break;

            case MPV_EVENT_FILE_LOADED:
                SyncDisplayFpsFromMpv();
                payload.Set("type", "file-loaded");
                break;

            case MPV_EVENT_PLAYBACK_RESTART:
                SyncDisplayFpsFromMpv();
                payload.Set("type", "playback-restart");
                break;

            case MPV_EVENT_END_FILE: {
                auto* ef = static_cast<mpv_event_end_file*>(ev->data);
                payload.Set("type", "end-file");
                payload.Set("reason", ef ? EndFileReasonToString(ef->reason) : "other");
                if (ef && ef->error < 0) {
                    payload.Set("error", api_.error_string(ef->error));
                }
                break;
            }

            case MPV_EVENT_PROPERTY_CHANGE: {
                if (ev->reply_userdata == 2) {
                    SyncDisplayFpsFromMpv();
                    emit = false;
                    break;
                }
                auto* prop = static_cast<mpv_event_property*>(ev->data);
                if (!prop || !prop->name) {
                    emit = false;
                    break;
                }
                payload.Set("type", "property-change");
                payload.Set("name", prop->name);
                if (!prop->data) {
                    payload.Set("value", env.Null());
                } else {
                    switch (prop->format) {
                        case MPV_FORMAT_STRING: {
                            const char* str = *static_cast<const char**>(prop->data);
                            payload.Set("value", str ? Napi::String::New(env, str) : env.Null());
                            break;
                        }
                        case MPV_FORMAT_FLAG: {
                            int flag = *static_cast<int*>(prop->data);
                            payload.Set("value", Napi::Boolean::New(env, flag != 0));
                            break;
                        }
                        case MPV_FORMAT_INT64: {
                            int64_t val = *static_cast<int64_t*>(prop->data);
                            payload.Set("value", Napi::Number::New(env, static_cast<double>(val)));
                            break;
                        }
                        case MPV_FORMAT_DOUBLE: {
                            double val = *static_cast<double*>(prop->data);
                            payload.Set("value", Napi::Number::New(env, val));
                            break;
                        }
                        case MPV_FORMAT_NODE: {
                            auto* node = static_cast<mpv_node*>(prop->data);
                            payload.Set("value", MpvNodeToJs(env, *node));
                            break;
                        }
                        default:
                            payload.Set("value", env.Null());
                            break;
                    }
                }
                break;
            }

            case MPV_EVENT_LOG_MESSAGE: {
                auto* lm = static_cast<mpv_event_log_message*>(ev->data);
                if (!lm || !lm->text) {
                    emit = false;
                    break;
                }
                payload.Set("type", "log-message");
                payload.Set("prefix", lm->prefix ? lm->prefix : "");
                payload.Set("level", lm->level ? lm->level : "");
                payload.Set("text", lm->text);
                break;
            }

            default:
                emit = false;
                break;
        }

        if (emit && js_callback && !js_callback.IsEmpty()) {
            js_callback.Call({ payload });
            if (env.IsExceptionPending()) {
                return;
            }
        }
    }

    flushCoalesced();
}

void MpvPlayer::OnRenderUpdate(void* ctx) {
    auto* self = static_cast<MpvPlayer*>(ctx);
    if (!self || self->destroyed_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lock(self->render_mutex_);
        self->render_frame_pending_ = true;
    }
    self->render_cv_.notify_one();
}

void MpvPlayer::RenderThreadMain(bool prefer_gpu) {
    std::string init_error;
    bool init_ok = false;

    std::string gpu_error;
    if (prefer_gpu) {
        auto candidates = CreateGpuBackends();
        for (auto& candidate : candidates) {
            candidate->setPreferredAdapter(preferred_adapter_vendor_id_, preferred_adapter_device_id_);
            std::string candidate_err;
            if (candidate->init(api_, mpv_, &render_ctx_, candidate_err)) {
                {
                    std::lock_guard<std::mutex> blk(backend_mutex_);
                    backend_ = std::move(candidate);
                }
                gpu_error.clear();
                init_ok = true;
                break;
            }
            if (!candidate_err.empty()) {
                if (!gpu_error.empty()) gpu_error += " | ";
                gpu_error += std::string(candidate->name()) + ": " + candidate_err;
            }
        }
        if (!init_ok) {
            init_error = gpu_error;
        }
    }

    if (!init_ok) {
        std::string sw_error;
        auto sw = std::make_unique<SoftwareRenderBackend>();
        if (sw->init(api_, mpv_, &render_ctx_, sw_error)) {
            {
                std::lock_guard<std::mutex> blk(backend_mutex_);
                backend_ = std::move(sw);
            }
            init_ok = true;
        } else {
            init_error = init_error.empty() ? sw_error : (init_error + " | SW fallback: " + sw_error);
            std::lock_guard<std::mutex> blk(backend_mutex_);
            backend_.reset();
        }
    }

    if (init_ok && backend_ && render_ctx_) {
        std::string surf_err;
        bool recreated = false;
        if (!backend_->ensureSurface(target_width_, target_height_, target_hdr_, recreated, surf_err)) {
            if (backend_->supportsSharedTexture()) {
                gpu_error = gpu_error.empty() ? surf_err : (gpu_error + " | " + surf_err);
                backend_->shutdown(api_, render_ctx_);
                render_ctx_ = nullptr;
                {
                    std::lock_guard<std::mutex> blk(backend_mutex_);
                    backend_ = std::make_unique<SoftwareRenderBackend>();
                }
                std::string sw_err;
                bool sw_recreated = false;
                if (backend_->init(api_, mpv_, &render_ctx_, sw_err)) {
                    if (!backend_->ensureSurface(target_width_, target_height_, false, sw_recreated, sw_err)) {
                        init_ok = false;
                        init_error = surf_err + " | SW surface: " + sw_err;
                        backend_->shutdown(api_, render_ctx_);
                        render_ctx_ = nullptr;
                        std::lock_guard<std::mutex> blk(backend_mutex_);
                        backend_.reset();
                    }
                } else {
                    init_ok = false;
                    init_error = surf_err + " | SW fallback: " + sw_err;
                    std::lock_guard<std::mutex> blk(backend_mutex_);
                    backend_.reset();
                }
            } else {
                init_ok = false;
                init_error = surf_err;
            }
        }
    }

    if (init_ok && render_ctx_ && backend_) {
        api_.render_context_set_update_callback(render_ctx_, &MpvPlayer::OnRenderUpdate, this);
    }

    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        render_init_done_ = true;
        render_init_ok_ = init_ok;
        render_init_error_ = init_error;
        gpu_init_error_ = gpu_error;
        if (init_ok && backend_) {
            backend_name_ = backend_->name();
            backend_shared_texture_ = backend_->supportsSharedTexture();
            backend_hdr_supported_ = backend_->supportsHdr();
            backend_adapter_vendor_id_ = backend_->adapterVendorId();
            backend_adapter_device_id_ = backend_->adapterDeviceId();
            backend_adapter_description_ = backend_->adapterDescription();
            backend_cross_adapter_bridge_ = backend_->usesCrossAdapterBridge();
        }
    }
    init_cv_.notify_all();

    if (!init_ok || !render_ctx_ || !backend_) {
        return;
    }

    int consecutive_render_errors = 0;
    constexpr int kRenderErrorFallbackThreshold = 10;

    while (true) {
        bool do_frame = false;
        bool do_resize = false;
        bool do_fallback = false;
        bool force_redraw = false;
        int req_w = 0;
        int req_h = 0;
        bool req_hdr = false;

        {
            std::unique_lock<std::mutex> lock(render_mutex_);
            render_cv_.wait(lock, [this]() {
                return render_stop_ || render_frame_pending_ || render_resize_pending_ ||
                       render_redraw_pending_ || render_fallback_requested_;
            });

            if (render_stop_) break;

            req_w = target_width_;
            req_h = target_height_;
            req_hdr = target_hdr_;

            if (render_fallback_requested_) {
                do_fallback = true;
                render_fallback_requested_ = false;
            }
            if (render_resize_pending_) {
                do_resize = true;
                render_resize_pending_ = false;
            }
            if (render_redraw_pending_) {
                force_redraw = true;
                render_redraw_pending_ = false;
            }
            if (render_frame_pending_) {
                do_frame = true;
                render_frame_pending_ = false;
            }
        }

        if (do_fallback && backend_->supportsSharedTexture()) {
            api_.render_context_set_update_callback(render_ctx_, nullptr, nullptr);
            surface_generation_.fetch_add(1, std::memory_order_acq_rel);
            std::unique_ptr<RenderBackend> old_backend;
            {
                std::lock_guard<std::mutex> blk(backend_mutex_);
                old_backend = std::move(backend_);
            }
            old_backend->shutdown(api_, render_ctx_);
            old_backend.reset();
            render_ctx_ = nullptr;

            auto sw_backend = std::make_unique<SoftwareRenderBackend>();
            std::string sw_err;
            if (sw_backend->init(api_, mpv_, &render_ctx_, sw_err)) {
                bool sw_recreated = false;
                if (!sw_backend->ensureSurface(req_w, req_h, false, sw_recreated, sw_err)) {
                    sw_backend->shutdown(api_, render_ctx_);
                    render_ctx_ = nullptr;
                    break;
                }
                {
                    std::lock_guard<std::mutex> blk(backend_mutex_);
                    backend_ = std::move(sw_backend);
                }
                api_.render_context_set_update_callback(render_ctx_, &MpvPlayer::OnRenderUpdate, this);
                {
                    std::lock_guard<std::mutex> lock(render_mutex_);
                    backend_name_ = backend_->name();
                    backend_shared_texture_ = false;
                    backend_hdr_supported_ = false;
                    backend_adapter_vendor_id_ = 0;
                    backend_adapter_device_id_ = 0;
                    backend_adapter_description_.clear();
                    backend_cross_adapter_bridge_ = false;
                }
                consecutive_render_errors = 0;
                do_resize = false;
                force_redraw = true;
            } else {
                break;
            }
        }

        if (do_resize && backend_) {
            std::string resize_err;
            bool recreated = false;
            if (backend_->ensureSurface(req_w, req_h, req_hdr, recreated, resize_err)) {
                if (recreated) {
                    surface_generation_.fetch_add(1, std::memory_order_acq_rel);
                    force_redraw = true;
                }
            }
        }

        uint64_t update_flags = api_.render_context_update(render_ctx_);
        bool has_update_frame = (update_flags & MPV_RENDER_UPDATE_FRAME) != 0;
        bool should_render = has_update_frame || force_redraw;
        if (!should_render) continue;

        bool block_vsync = false;
        if (has_update_frame && api_.render_context_get_info) {
            mpv_render_frame_info frame_info = {};
            mpv_render_param info_param = { MPV_RENDER_PARAM_NEXT_FRAME_INFO, &frame_info };
            if (api_.render_context_get_info(render_ctx_, info_param) >= 0) {
                block_vsync = (frame_info.flags & MPV_RENDER_FRAME_INFO_BLOCK_VSYNC) != 0;
            }
        }
        if (!block_vsync) {
            vsync_pacer_.reset();
        }

        const uint64_t current_gen = surface_generation_.load(std::memory_order_acquire);

        if (!render_enabled_.load(std::memory_order_acquire)) {
            if (has_update_frame) {
                int skip = 1;
                mpv_render_param skip_params[] = {
                    { MPV_RENDER_PARAM_SKIP_RENDERING, &skip },
                    { MPV_RENDER_PARAM_INVALID, nullptr },
                };
                api_.render_context_render(render_ctx_, skip_params);
                if (block_vsync) {
                    if (!vsync_pacer_.waitForNextTick(
                            display_fps_.load(std::memory_order_acquire),
                            render_mutex_,
                            render_cv_,
                            render_stop_
                        )) {
                        break;
                    }
                }
                api_.render_context_report_swap(render_ctx_);
            }
            continue;
        }

        int slot = backend_->acquireFreeSlot();
        if (slot < 0) {
            if (has_update_frame) {
                // All triple-buffer slots are held by Electron's GPU process; skip draw so audio stays locked.
                int skip = 1;
                mpv_render_param skip_params[] = {
                    { MPV_RENDER_PARAM_SKIP_RENDERING, &skip },
                    { MPV_RENDER_PARAM_INVALID, nullptr },
                };
                api_.render_context_render(render_ctx_, skip_params);
                if (block_vsync) {
                    if (!vsync_pacer_.waitForNextTick(
                            display_fps_.load(std::memory_order_acquire),
                            render_mutex_,
                            render_cv_,
                            render_stop_
                        )) {
                        break;
                    }
                }
                api_.render_context_report_swap(render_ctx_);
            }
            if (force_redraw) {
                std::lock_guard<std::mutex> lock(render_mutex_);
                render_redraw_pending_ = true;
            }
            continue;
        }

        auto* dispatched = new DispatchedFrame();
        dispatched->generation = current_gen;
        dispatched->alive = alive_;

        std::string render_err;
        if (!backend_->renderFrame(api_, render_ctx_, slot, dispatched->frame, render_err)) {
            backend_->releaseSlot(slot);
            delete dispatched;
            ++consecutive_render_errors;
            if (consecutive_render_errors >= kRenderErrorFallbackThreshold && backend_->supportsSharedTexture()) {
                if (has_event_tsfn_ && !destroyed_.load(std::memory_order_acquire)) {
                    auto* ev = new EventDispatch{
                        false,
                        "Repeated GPU renderFrame failures (" + render_err + "); switching to software fallback",
                        alive_
                    };
                    if (event_tsfn_.NonBlockingCall(ev) != napi_ok) {
                        delete ev;
                    }
                }
                std::lock_guard<std::mutex> lock(render_mutex_);
                render_fallback_requested_ = true;
            }
            continue;
        }
        consecutive_render_errors = 0;

        if (has_update_frame) {
            if (block_vsync) {
                if (!vsync_pacer_.waitForNextTick(
                        display_fps_.load(std::memory_order_acquire),
                        render_mutex_,
                        render_cv_,
                        render_stop_
                    )) {
                    backend_->releaseSlot(slot);
                    delete dispatched;
                    break;
                }
                auto now = std::chrono::steady_clock::now().time_since_epoch();
                dispatched->frame.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
            }
            api_.render_context_report_swap(render_ctx_);
        }

        if (!has_frame_tsfn_ || destroyed_.load(std::memory_order_acquire)) {
            backend_->releaseSlot(slot);
            delete dispatched;
            continue;
        }

        napi_status status = frame_tsfn_.NonBlockingCall(dispatched);

        if (status != napi_ok) {
            backend_->releaseSlot(slot);
            delete dispatched;
        }
    }

    if (render_ctx_) {
        api_.render_context_set_update_callback(render_ctx_, nullptr, nullptr);
    }
    std::unique_ptr<RenderBackend> final_backend;
    {
        std::lock_guard<std::mutex> blk(backend_mutex_);
        final_backend = std::move(backend_);
    }
    if (final_backend) {
        final_backend->shutdown(api_, render_ctx_);
        render_ctx_ = nullptr;
        final_backend.reset();
    }
}

class MpvPlayer::InitAsyncWorker : public Napi::AsyncWorker {
public:
    InitAsyncWorker(
        Napi::Env env,
        MpvPlayer* player,
        Napi::Object self_obj,
        int w,
        int h,
        bool hdr,
        bool prefer_gpu,
        uint32_t vendor_id,
        uint32_t device_id
    )
        : Napi::AsyncWorker(env),
          player_(player),
          self_ref_(Napi::Persistent(self_obj)),
          deferred_(Napi::Promise::Deferred::New(env)),
          w_(w),
          h_(h),
          hdr_(hdr),
          prefer_gpu_(prefer_gpu),
          vendor_id_(vendor_id),
          device_id_(device_id) {}

    Napi::Promise Promise() { return deferred_.Promise(); }

    void Execute() override {
        outcome_ = player_->InitializeCore(w_, h_, hdr_, prefer_gpu_, vendor_id_, device_id_);
    }

    void OnOK() override {
        Napi::Env env = Env();
        deferred_.Resolve(MpvPlayer::OutcomeToJs(env, outcome_));
        self_ref_.Reset();
    }

    void OnError(const Napi::Error& e) override {
        deferred_.Reject(e.Value());
        self_ref_.Reset();
    }

private:
    MpvPlayer* player_;
    Napi::ObjectReference self_ref_;
    Napi::Promise::Deferred deferred_;
    int w_;
    int h_;
    bool hdr_;
    bool prefer_gpu_;
    uint32_t vendor_id_;
    uint32_t device_id_;
    InitOutcome outcome_;
};

void MpvPlayer::ParseInitOptions(
    const Napi::CallbackInfo& info,
    int& w,
    int& h,
    bool& hdr,
    bool& prefer_gpu,
    uint32_t& vendor_id,
    uint32_t& device_id
) {
    w = target_width_;
    h = target_height_;
    hdr = target_hdr_;
    prefer_gpu = true;
    vendor_id = preferred_adapter_vendor_id_;
    device_id = preferred_adapter_device_id_;

    if (info.Length() > 0 && info[0].IsObject()) {
        Napi::Object opts = info[0].As<Napi::Object>();
        if (opts.Has("width") && opts.Get("width").IsNumber()) {
            double d = opts.Get("width").As<Napi::Number>().DoubleValue();
            if (std::isfinite(d)) {
                w = std::clamp(static_cast<int>(std::lround(d)), 16, kMaxSurfaceDim);
            }
        }
        if (opts.Has("height") && opts.Get("height").IsNumber()) {
            double d = opts.Get("height").As<Napi::Number>().DoubleValue();
            if (std::isfinite(d)) {
                h = std::clamp(static_cast<int>(std::lround(d)), 16, kMaxSurfaceDim);
            }
        }
        if (opts.Has("hdr") && opts.Get("hdr").IsBoolean()) {
            hdr = opts.Get("hdr").As<Napi::Boolean>().Value();
        }
        if (opts.Has("preferGpu") && opts.Get("preferGpu").IsBoolean()) {
            prefer_gpu = opts.Get("preferGpu").As<Napi::Boolean>().Value();
        }
        if (opts.Has("preferredAdapterVendorId") && opts.Get("preferredAdapterVendorId").IsNumber()) {
            vendor_id = opts.Get("preferredAdapterVendorId").As<Napi::Number>().Uint32Value();
        }
        if (opts.Has("preferredAdapterDeviceId") && opts.Get("preferredAdapterDeviceId").IsNumber()) {
            device_id = opts.Get("preferredAdapterDeviceId").As<Napi::Number>().Uint32Value();
        }
    }
}

Napi::Object MpvPlayer::OutcomeToJs(Napi::Env env, const InitOutcome& out) {
    Napi::Object result = Napi::Object::New(env);
    result.Set("ok", out.ok);
    if (!out.ok) {
        result.Set("error", out.error);
        return result;
    }
    result.Set("backend", out.backend);
    result.Set("sharedTexture", out.shared_texture);
    result.Set("hdrSupported", out.hdr_supported);
    result.Set("adapterVendorId", Napi::Number::New(env, out.adapter_vendor_id));
    result.Set("adapterDeviceId", Napi::Number::New(env, out.adapter_device_id));
    result.Set("adapterDescription", out.adapter_description);
    result.Set("crossAdapterBridge", out.cross_adapter_bridge);
    result.Set("libmpvPath", out.libmpv_path);
    if (!out.gpu_error.empty()) {
        result.Set("gpuError", out.gpu_error);
    }
    return result;
}

InitOutcome MpvPlayer::InitializeCore(
    int w,
    int h,
    bool hdr,
    bool prefer_gpu,
    uint32_t vendor_id,
    uint32_t device_id
) {
    InitOutcome out;
    std::lock_guard<std::mutex> init_lock(init_mutex_);

    if (destroyed_.load(std::memory_order_acquire)) {
        out.ok = false;
        out.error = "Player destroyed";
        return out;
    }

    if (initialized_.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(render_mutex_);
        out.ok = true;
        out.backend = backend_name_;
        out.shared_texture = backend_shared_texture_;
        out.hdr_supported = backend_hdr_supported_;
        out.adapter_vendor_id = backend_adapter_vendor_id_;
        out.adapter_device_id = backend_adapter_device_id_;
        out.adapter_description = backend_adapter_description_;
        out.cross_adapter_bridge = backend_cross_adapter_bridge_;
        out.libmpv_path = api_.loaded_path;
        out.gpu_error = gpu_init_error_;
        return out;
    }

    if (!api_.loaded) {
        api_.load(custom_libmpv_path_);
        std::lock_guard<std::mutex> lock(render_mutex_);
        api_loaded_snapshot_ = api_.loaded;
        api_loaded_path_snapshot_ = api_.loaded_path;
        api_last_error_snapshot_ = api_.last_error;
    }
    if (!api_.loaded) {
        out.ok = false;
        out.error = api_.last_error;
        return out;
    }

    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        target_width_ = w;
        target_height_ = h;
        target_hdr_ = hdr;
        preferred_adapter_vendor_id_ = vendor_id;
        preferred_adapter_device_id_ = device_id;
    }

    std::setlocale(LC_NUMERIC, "C");
    mpv_ = api_.create();
    if (!mpv_) {
        out.ok = false;
        out.error = "mpv_create() returned null";
        return out;
    }

    // Core embedded rendering, streaming resilience, and fast GPU-friendly defaults
    // for smooth 4K 10-bit HDR (set BEFORE user mpv.conf so users can override).
    api_.set_option_string(mpv_, "title", app_name_.c_str());
    api_.set_option_string(mpv_, "audio-client-name", app_name_.c_str());
    api_.set_option_string(mpv_, "video-timing-offset", "0");
    api_.set_option_string(mpv_, "video-sync", "audio");
    api_.set_option_string(mpv_, "hwdec", "auto-safe");
#ifdef _WIN32
    api_.set_option_string(mpv_, "d3d11va-zero-copy", "yes");
#endif
    api_.set_option_string(
        mpv_,
        "stream-lavf-o",
        "reconnect=1,reconnect_streamed=1,reconnect_on_network_error=1,reconnect_on_http_error=408,429,500,502,503,504,reconnect_delay_max=15"
    );
    api_.set_option_string(mpv_, "keep-open", "no");
    api_.set_option_string(mpv_, "idle", "yes");
    api_.set_option_string(mpv_, "tone-mapping", "bt.2390");
    api_.set_option_string(mpv_, "hdr-compute-peak", "no");
    api_.set_option_string(mpv_, "deband", "no");
    api_.set_option_string(mpv_, "scale", "bilinear");
    api_.set_option_string(mpv_, "cscale", "bilinear");
    api_.set_option_string(mpv_, "dscale", "bilinear");
    api_.set_option_string(mpv_, "correct-downscaling", "no");
    api_.set_option_string(mpv_, "linear-downscaling", "no");
    api_.set_option_string(mpv_, "dither-depth", "no");
    api_.set_option_string(mpv_, "gpu-shader-cache", "yes");
    api_.set_option_string(mpv_, "vd-lavc-dr", "yes");
    api_.set_option_string(mpv_, "opengl-pbo", "yes");
    api_.set_option_string(mpv_, "cache", "yes");
    api_.set_option_string(mpv_, "cache-pause-initial", "no");
    api_.set_option_string(mpv_, "cache-pause-wait", "1");
    api_.set_option_string(mpv_, "demuxer-readahead-secs", "20");
    api_.set_option_string(mpv_, "demuxer-seekable-cache", "yes");
    api_.set_option_string(mpv_, "demuxer-max-bytes", "150MiB");
    api_.set_option_string(mpv_, "demuxer-max-back-bytes", "75MiB");

    if (!mpv_config_path_.empty()) {
        api_.set_option_string(mpv_, "include", mpv_config_path_.c_str());
    }

    // Always lock embedded rendering options after user config so mpv.conf cannot break embedded playback.
    api_.set_option_string(mpv_, "vo", "libmpv");
    api_.set_option_string(mpv_, "osc", "no");
    api_.set_option_string(mpv_, "input-default-bindings", "no");
    api_.set_option_string(mpv_, "input-vo-keyboard", "no");

    int err = api_.initialize(mpv_);
    if (err < 0) {
        std::string msg = std::string("mpv_initialize() failed: ") + api_.error_string(err);
        api_.destroy(mpv_);
        mpv_ = nullptr;
        out.ok = false;
        out.error = msg;
        return out;
    }

    if (destroyed_.load(std::memory_order_acquire)) {
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        out.ok = false;
        out.error = "Player destroyed";
        return out;
    }

    SyncDisplayFpsFromMpv();
    api_.observe_property(mpv_, 2, "display-fps-override", MPV_FORMAT_DOUBLE);
    api_.request_log_messages(mpv_, "warn");
    api_.set_wakeup_callback(mpv_, &MpvPlayer::OnMpvWakeup, this);

    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        render_init_done_ = false;
        render_init_ok_ = false;
        render_stop_ = false;
    }
    render_thread_ = std::thread(&MpvPlayer::RenderThreadMain, this, prefer_gpu);

    {
        std::unique_lock<std::mutex> lock(render_mutex_);
        init_cv_.wait(lock, [this]() { return render_init_done_ || render_stop_; });
    }

    if (!render_init_ok_ || destroyed_.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lock(render_mutex_);
            render_stop_ = true;
        }
        render_cv_.notify_all();
        if (render_thread_.joinable()) render_thread_.join();
        api_.set_wakeup_callback(mpv_, nullptr, nullptr);
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        out.ok = false;
        out.error = destroyed_.load(std::memory_order_acquire) ? "Player destroyed" : render_init_error_;
        return out;
    }

    initialized_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        out.ok = true;
        out.backend = backend_name_;
        out.shared_texture = backend_shared_texture_;
        out.hdr_supported = backend_hdr_supported_;
        out.adapter_vendor_id = backend_adapter_vendor_id_;
        out.adapter_device_id = backend_adapter_device_id_;
        out.adapter_description = backend_adapter_description_;
        out.cross_adapter_bridge = backend_cross_adapter_bridge_;
        out.libmpv_path = api_.loaded_path;
        out.gpu_error = gpu_init_error_;
    }
    return out;
}

Napi::Value MpvPlayer::Initialize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    int w, h;
    bool hdr, prefer_gpu;
    uint32_t vendor_id, device_id;
    ParseInitOptions(info, w, h, hdr, prefer_gpu, vendor_id, device_id);
    return OutcomeToJs(env, InitializeCore(w, h, hdr, prefer_gpu, vendor_id, device_id));
}

Napi::Value MpvPlayer::InitializeAsync(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    int w, h;
    bool hdr, prefer_gpu;
    uint32_t vendor_id, device_id;
    ParseInitOptions(info, w, h, hdr, prefer_gpu, vendor_id, device_id);
    auto* worker = new InitAsyncWorker(
        env, this, info.This().As<Napi::Object>(), w, h, hdr, prefer_gpu, vendor_id, device_id
    );
    Napi::Promise promise = worker->Promise();
    worker->Queue();
    return promise;
}

Napi::Value MpvPlayer::Resize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !initialized_.load(std::memory_order_acquire) || info.Length() < 2) {
        return env.Undefined();
    }

    if (!info[0].IsNumber() || !info[1].IsNumber()) {
        return env.Undefined();
    }
    double wd = info[0].As<Napi::Number>().DoubleValue();
    double hd = info[1].As<Napi::Number>().DoubleValue();
    if (!std::isfinite(wd) || !std::isfinite(hd)) {
        return env.Undefined();
    }
    int w = std::clamp(static_cast<int>(std::lround(wd)), 16, kMaxSurfaceDim);
    int h = std::clamp(static_cast<int>(std::lround(hd)), 16, kMaxSurfaceDim);
    bool has_hdr = (info.Length() >= 3 && info[2].IsBoolean());
    bool req_hdr = has_hdr ? info[2].As<Napi::Boolean>().Value() : false;

    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        bool hdr = has_hdr ? req_hdr : target_hdr_;
        if (w == target_width_ && h == target_height_ && hdr == target_hdr_) {
            return env.Undefined();
        }
        target_width_ = w;
        target_height_ = h;
        target_hdr_ = hdr;
        render_resize_pending_ = true;
    }
    render_cv_.notify_one();
    return env.Undefined();
}

Napi::Value MpvPlayer::ReleaseFrame(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !initialized_.load(std::memory_order_acquire) || info.Length() < 1) {
        return env.Undefined();
    }

    if (!info[0].IsNumber()) {
        return env.Undefined();
    }
    double slot_d = info[0].As<Napi::Number>().DoubleValue();
    if (!std::isfinite(slot_d)) {
        return env.Undefined();
    }
    int slot = static_cast<int>(slot_d);
    uint64_t gen = surface_generation_.load(std::memory_order_acquire);
    if (info.Length() >= 2 && info[1].IsNumber()) {
        double gen_d = info[1].As<Napi::Number>().DoubleValue();
        if (std::isfinite(gen_d) && gen_d >= 0.0) {
            gen = static_cast<uint64_t>(gen_d);
        } else {
            return env.Undefined();
        }
    }

    bool released = false;
    {
        std::lock_guard<std::mutex> blk(backend_mutex_);
        if (backend_ && gen == surface_generation_.load(std::memory_order_acquire)) {
            backend_->releaseSlot(slot);
            released = true;
        }
    }
    if (released) {
        std::lock_guard<std::mutex> lock(render_mutex_);
        if (render_redraw_pending_) {
            render_cv_.notify_one();
        }
    }
    return env.Undefined();
}

Napi::Value MpvPlayer::SetRenderEnabled(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || info.Length() < 1) {
        return env.Undefined();
    }
    bool next = info[0].ToBoolean().Value();
    bool prev = render_enabled_.exchange(next, std::memory_order_acq_rel);
    if (next && !prev && initialized_.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lock(render_mutex_);
            render_redraw_pending_ = true;
        }
        render_cv_.notify_one();
    }
    return env.Undefined();
}

Napi::Value MpvPlayer::EnableSoftwareFallback(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !initialized_.load(std::memory_order_acquire)) return Napi::Boolean::New(env, false);

    {
        std::lock_guard<std::mutex> lock(render_mutex_);
        render_fallback_requested_ = true;
    }
    render_cv_.notify_one();
    return Napi::Boolean::New(env, true);
}

Napi::Value MpvPlayer::Command(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded || info.Length() == 0) return Napi::Number::New(env, -1);

    std::vector<std::string> args_str;
    args_str.reserve(info.Length());
    for (size_t i = 0; i < info.Length(); ++i) {
        args_str.push_back(info[i].ToString().Utf8Value());
    }

    std::vector<const char*> args_ptr;
    args_ptr.reserve(args_str.size() + 1);
    for (const auto& s : args_str) args_ptr.push_back(s.c_str());
    args_ptr.push_back(nullptr);

    int res = api_.command_async(mpv_, 0, args_ptr.data());
    return Napi::Number::New(env, res);
}

Napi::Value MpvPlayer::SetProperty(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded || info.Length() < 2) return Napi::Number::New(env, -1);

    std::string name = info[0].ToString().Utf8Value();
    Napi::Value val = info[1];
    int res = 0;

    if (val.IsBoolean()) {
        int flag = val.As<Napi::Boolean>().Value() ? 1 : 0;
        res = api_.set_property(mpv_, name.c_str(), MPV_FORMAT_FLAG, &flag);
        if (res < 0) {
            res = api_.set_property_string(mpv_, name.c_str(), flag ? "yes" : "no");
        }
    } else if (val.IsNumber()) {
        double num = val.As<Napi::Number>().DoubleValue();
        if (std::isfinite(num) && std::trunc(num) == num && std::abs(num) <= 9007199254740991.0) {
            int64_t i64 = static_cast<int64_t>(num);
            res = api_.set_property(mpv_, name.c_str(), MPV_FORMAT_INT64, &i64);
            if (res < 0) {
                res = api_.set_property(mpv_, name.c_str(), MPV_FORMAT_DOUBLE, &num);
            }
        } else {
            res = api_.set_property(mpv_, name.c_str(), MPV_FORMAT_DOUBLE, &num);
        }
        if (res < 0) {
            std::string str = val.ToString().Utf8Value();
            res = api_.set_property_string(mpv_, name.c_str(), str.c_str());
        }
    } else {
        std::string str = val.ToString().Utf8Value();
        res = api_.set_property_string(mpv_, name.c_str(), str.c_str());
    }

    if (res >= 0 && (name == "display-fps-override" || name == "override-display-fps")) {
        SyncDisplayFpsFromMpv();
    }

    return Napi::Number::New(env, res);
}

Napi::Value MpvPlayer::GetProperty(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded || info.Length() < 1) return env.Null();

    std::string name = info[0].ToString().Utf8Value();
    std::string fmt = (info.Length() >= 2 && info[1].IsString())
        ? info[1].As<Napi::String>().Utf8Value()
        : "string";

    if (fmt == "node" || fmt == "json") {
        mpv_node node = {};
        if (api_.get_property(mpv_, name.c_str(), MPV_FORMAT_NODE, &node) < 0) {
            return env.Null();
        }
        Napi::Value js_val = MpvNodeToJs(env, node);
        api_.free_node_contents(&node);
        return js_val;
    }

    char* result = api_.get_property_string(mpv_, name.c_str());
    if (!result) return env.Null();
    Napi::String js_result = Napi::String::New(env, result);
    api_.free(result);
    return js_result;
}

Napi::Value MpvPlayer::GetProperties(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    Napi::Object out = Napi::Object::New(env);
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded || info.Length() < 1 || !info[0].IsArray()) {
        return out;
    }

    Napi::Array specs = info[0].As<Napi::Array>();
    uint32_t len = specs.Length();
    for (uint32_t i = 0; i < len; ++i) {
        Napi::Value entry = specs.Get(i);
        std::string name;
        std::string fmt = "string";
        if (entry.IsString()) {
            name = entry.As<Napi::String>().Utf8Value();
        } else if (entry.IsArray()) {
            Napi::Array pair = entry.As<Napi::Array>();
            if (pair.Length() >= 1 && pair.Get(static_cast<uint32_t>(0)).IsString()) {
                name = pair.Get(static_cast<uint32_t>(0)).As<Napi::String>().Utf8Value();
            }
            if (pair.Length() >= 2 && pair.Get(static_cast<uint32_t>(1)).IsString()) {
                fmt = pair.Get(static_cast<uint32_t>(1)).As<Napi::String>().Utf8Value();
            }
        }
        if (name.empty()) continue;

        if (fmt == "node" || fmt == "json") {
            mpv_node node = {};
            if (api_.get_property(mpv_, name.c_str(), MPV_FORMAT_NODE, &node) >= 0) {
                out.Set(name, MpvNodeToJs(env, node));
                api_.free_node_contents(&node);
            } else {
                out.Set(name, env.Null());
            }
        } else if (fmt == "double" || fmt == "number") {
            double v = 0.0;
            if (api_.get_property(mpv_, name.c_str(), MPV_FORMAT_DOUBLE, &v) >= 0) {
                out.Set(name, Napi::Number::New(env, v));
            } else {
                out.Set(name, env.Null());
            }
        } else if (fmt == "int64") {
            int64_t v = 0;
            if (api_.get_property(mpv_, name.c_str(), MPV_FORMAT_INT64, &v) >= 0) {
                out.Set(name, Napi::Number::New(env, static_cast<double>(v)));
            } else {
                out.Set(name, env.Null());
            }
        } else if (fmt == "flag" || fmt == "bool" || fmt == "boolean") {
            int flag = 0;
            if (api_.get_property(mpv_, name.c_str(), MPV_FORMAT_FLAG, &flag) >= 0) {
                out.Set(name, Napi::Boolean::New(env, flag != 0));
            } else {
                out.Set(name, env.Null());
            }
        } else {
            char* res = api_.get_property_string(mpv_, name.c_str());
            if (res) {
                out.Set(name, Napi::String::New(env, res));
                api_.free(res);
            } else {
                out.Set(name, env.Null());
            }
        }
    }
    return out;
}

Napi::Value MpvPlayer::ObserveProperty(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded || info.Length() < 1) return Napi::Number::New(env, -1);

    std::string name = info[0].ToString().Utf8Value();
    std::string fmt = (info.Length() >= 2 && info[1].IsString())
        ? info[1].As<Napi::String>().Utf8Value()
        : "string";

    int res = api_.observe_property(mpv_, 1, name.c_str(), ParseObserveFormat(fmt));
    return Napi::Number::New(env, res);
}

Napi::Value MpvPlayer::UnobserveAll(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (destroyed_.load(std::memory_order_acquire) || !mpv_ || !api_.loaded) return Napi::Number::New(env, -1);
    return Napi::Number::New(env, api_.unobserve_property(mpv_, 1));
}

Napi::Value MpvPlayer::GetBackendInfo(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    Napi::Object obj = Napi::Object::New(env);
    std::lock_guard<std::mutex> lock(render_mutex_);
    obj.Set("libmpvLoaded", api_loaded_snapshot_);
    obj.Set("libmpvPath", api_loaded_path_snapshot_);
    obj.Set("libmpvError", api_last_error_snapshot_);
    obj.Set("initialized", initialized_.load(std::memory_order_acquire));
    obj.Set("backend", backend_name_);
    obj.Set("sharedTexture", backend_shared_texture_);
    obj.Set("hdrSupported", backend_hdr_supported_);
    obj.Set("adapterVendorId", Napi::Number::New(env, backend_adapter_vendor_id_));
    obj.Set("adapterDeviceId", Napi::Number::New(env, backend_adapter_device_id_));
    obj.Set("adapterDescription", backend_adapter_description_);
    obj.Set("crossAdapterBridge", backend_cross_adapter_bridge_);
    return obj;
}

Napi::Value MpvPlayer::Destroy(const Napi::CallbackInfo& info) {
    ShutdownInternal();
    return info.Env().Undefined();
}

}  // namespace electron_mpv

Napi::Object InitModule(Napi::Env env, Napi::Object exports) {
    return electron_mpv::MpvPlayer::Init(env, exports);
}

NODE_API_MODULE(electron_libmpv, InitModule)
#endif
