# electron-libmpv Audit & Handoff Plan

## Instructions for the Implementer

- **Execute items strictly in severity order** (`Critical` → `High` → `Medium` → `Low`, in numbered order within each tier) without re-auditing the whole repository.
- **Only read the files explicitly listed for each task** unless a compiler error, `#include`, or type signature forces you to inspect an adjacent header.
- **Keep edits minimal and scoped to each task**; do not refactor, reformat, or rewrite unrelated code.
- **Preserve ABI/API compatibility** with `index.js`, `index.d.ts`, Electron's `sharedTexture` handle formats (`ntHandle`, `ioSurface`, `nativePixmap` with base-10 string `modifier`), and Electron's V8 Sandbox (never create external `Napi::Buffer` backing stores pointing to raw C++ heap memory).
- **Verify cross-platform compilation** after each tier (`npm run build` on the current OS, and carefully check `#ifdef _WIN32` / `#ifdef __APPLE__` / `#ifdef __linux__` preprocessor guards so no platform breaks).

---

## Critical

### C1. [DONE] Replace Per-Frame `glFinish()` CPU–GPU Stalls with Non-Blocking Flushes (Windows & macOS)

1. **Locations**
   - `src/gpu_backend_win.h`: `WinAngleD3D11Backend::renderFrame` (~L388–L444, `glFinish_()` at L421), `WinAngleD3D11Backend::resolveGlFunctions` (~L534–L555), member declarations (~L760–L772).
   - `src/gpu_backend_win.h`: `WinWglD3D11Backend::renderFrame` (~L878–L948, `glFinish_()` at L905), `WinWglD3D11Backend::resolveGlFunctions` (~L1094–L1112), member declarations (~L1408–L1420).
   - `src/gpu_backend_mac.h`: `MacIOSurfaceBackend::renderFrame` (~L137–L192, `glFinish()` at L176).
   - Reference (already fixed, do not regress): `src/gpu_backend_linux.h` (`LinuxDmaBufBackend::renderFrame`, ~L378–L385).
2. **Root Cause**
   - `WinAngleD3D11Backend::renderFrame`, `WinWglD3D11Backend::renderFrame`, and `MacIOSurfaceBackend::renderFrame` call `glFinish()` on every video frame. This forces a full synchronous CPU wait until the GPU completes the entire frame (3–12 ms at 4K HDR), defeating triple buffering, starving CPU/GPU overlap, delaying `mpv_render_context_report_swap()`, and causing dropped frames at 4K 60/120fps.
   - `WinWglD3D11Backend` calls `glFinish_()` immediately before `wglDXUnlockObjectsNV_()`, which per the `WGL_NV_DX_interop` spec already performs the GL→D3D synchronization barrier.
3. **Exact Fix**
   - **Windows (`src/gpu_backend_win.h`)**:
     - Add `void (__stdcall* glFlush_)(void) = nullptr;` to both `WinAngleD3D11Backend` and `WinWglD3D11Backend`.
     - Resolve `glFlush_` in both `resolveGlFunctions()` methods via `getProcAddress(this, "glFlush")` (optional fallback to `glFinish_` if null, matching Linux).
     - In `WinAngleD3D11Backend::renderFrame` (L421): replace `glFinish_();` with `if (glFlush_) glFlush_(); else glFinish_();`, keeping `d3d_context_->Flush();` immediately after so WDDM submits and orders the shared NT handle DMA buffer before Electron's GPU process reads it.
     - In `WinWglD3D11Backend::renderFrame` (L905): replace `glFinish_();` with `if (glFlush_) glFlush_(); else glFinish_();` before `wglDXUnlockObjectsNV_(gl_dx_device_, 1, &s.dx_object);`, keeping `d3d_context_->Flush()` / `export_d3d_context_->Flush()` after `CopyResource`.
   - **macOS (`src/gpu_backend_mac.h`)**:
     - In `MacIOSurfaceBackend::renderFrame` (L176): replace `glFinish();` with `glFlush();` (Apple CGL/IOSurface commits the command buffer and kernel IOSurface synchronization fence on `glFlush()` without stalling the CPU).
   - **Linux (`src/gpu_backend_linux.h`)**:
     - Already implements `if (glFlush_) glFlush_(); else glFinish_();` (~L381–L385); no change needed.
4. **Constraints & Invariants**
   - Do **not** remove `d3d_context_->Flush()` or `export_d3d_context_->Flush()` on Windows (required for WDDM cross-device shared-texture ordering without a keyed mutex).
   - Do **not** alter `wglDXLockObjectsNV_` / `wglDXUnlockObjectsNV_` pairing in `WinWglD3D11Backend::renderFrame` (must still unlock on `render_context_render` error).
   - Do **not** change `flip_y`, `DXGI_FORMAT`, `pixel_format`, or `CGLTexImageIOSurface2D` arguments.
5. **Verification**
   - Build on each platform (`npm run build`).
   - Play a 4K 60fps HDR stream/file in Electron and verify zero visual tearing/corruption while measuring lower render-thread frame time and reduced dropped frames (`vo-delayed-frame-count` / `frame-drop-count` via `getRawProperty`).

---

### C2. [DONE] Migrate `ThreadSafeFunction` to `TypedThreadSafeFunction` (Fix Shutdown Handle/Memory Leaks + Remove Per-Frame Wrapper Allocations) and Add Environment Cleanup Hook

1. **Locations**
   - `index.cc`: `MpvPlayer` class fields (~L162–L175), `MpvPlayer::MpvPlayer` (~L234–L266), `MpvPlayer::ShutdownInternal` (~L272–L306), `MpvPlayer::OnMpvWakeup` (~L321–L339), `MpvPlayer::RenderThreadMain` (~L694–L794).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer` class fields (~L900–L915), `LinuxHelperMpvPlayer::LinuxHelperMpvPlayer` (~L143–L177), `LinuxHelperMpvPlayer::ShutdownInternal` (~L642–L660), `LinuxHelperMpvPlayer::readerThreadMain` (~L344–L545).
2. **Root Cause**
   - `node-addon-api`'s untyped `Napi::ThreadSafeFunction::CallJS` (`napi-inl.h:6646`) returns early without invoking the lambda or deleting `CallbackWrapper` when `env == nullptr && jsCallback == nullptr` during Node/Electron teardown. Any queued `DispatchedFrame` (Windows duplicated `HANDLE`, macOS retained `IOSurfaceRef`), Linux `GpuDispatch` (`shared_ptr<CachedPool>` holding DMA-BUF FDs), `SwDispatch` (multi-MB pixel vector), or event payload is permanently leaked.
   - Untyped `NonBlockingCall(data, lambda)` also heap-allocates a `CallbackWrapper` + `std::function` on every single frame and event.
   - Neither `MpvPlayer` nor `LinuxHelperMpvPlayer` registers an `napi_add_env_cleanup_hook`; if an Electron app quits without calling `player.destroy()`, the ref'd TSFNs and background threads/helper process can hang exit or leak an orphan helper.
3. **Exact Fix**
   - **Windows & macOS (`index.cc`)**:
     - Define concrete dispatch types:
       - `FrameTsfn = Napi::TypedThreadSafeFunction<MpvPlayer, DispatchedFrame, &MpvPlayer::CallFrameJs>;`
       - `EventTsfn = Napi::TypedThreadSafeFunction<MpvPlayer, EventDispatch, &MpvPlayer::CallEventJs>;` (where `EventDispatch` represents either a wakeup drain or a synthetic log message).
     - In `CallFrameJs(Napi::Env env, Napi::Function js_cb, MpvPlayer* ctx, DispatchedFrame* data)`: wrap `data` in `std::unique_ptr<DispatchedFrame> guard(data);` **first**, before checking `if (!env || !js_cb || js_cb.IsEmpty() || !ctx || ctx->destroyed_.load(std::memory_order_acquire))` so `~DispatchedFrame()` ALWAYS closes duplicated NT handles / `CFRelease`s `IOSurfaceRef` even on teardown.
     - Same `std::unique_ptr<EventDispatch>` guard first in `CallEventJs`.
     - Replace `NonBlockingCall(dispatched, lambda)` with `frame_tsfn_.NonBlockingCall(dispatched)` (zero `CallbackWrapper` allocation).
     - In `MpvPlayer` constructor, store `napi_env env_ = env;` and register `napi_add_env_cleanup_hook(env_, &MpvPlayer::OnEnvCleanup, this)` (`has_cleanup_hook_ = true`). In `ShutdownInternal()`, remove the hook with `napi_remove_env_cleanup_hook` if `has_cleanup_hook_` (only when NOT called from `OnEnvCleanup`), and `Abort()`/`Release()` both TSFNs cleanly after joining `render_thread_` and destroying `mpv_`.
   - **Linux (`src/linux_helper_client.h`)**:
     - Apply the exact same `TypedThreadSafeFunction` migration for `frame_tsfn_` (using a single `FrameDispatch` struct covering both GPU and SW frames) and `event_tsfn_` (`std::vector<uint8_t>` payload), always taking `std::unique_ptr` ownership before any early return on `env == nullptr`.
     - Register/remove `napi_add_env_cleanup_hook` invoking `ShutdownInternal()` so the helper process is always terminated and reaped on Electron exit even if `destroy()` is omitted.
4. **Constraints & Invariants**
   - `ShutdownInternal()` must remain idempotent (`destroyed_.compare_exchange_strong`).
   - Do **not** call `napi_remove_env_cleanup_hook` from inside the cleanup hook callback itself (set a flag/parameter `from_cleanup_hook` so Node-API does not complain).
   - Keep `OnMpvWakeup` resetting `event_wakeup_pending_ = false` if `event_tsfn_.NonBlockingCall(...) != napi_ok`.
   - Keep `NAPI_DISABLE_CPP_EXCEPTIONS` compatibility (do not use `try`/`catch` for N-API calls).
5. **Verification**
   - Run `npm run build` on Windows, macOS, and Linux.
   - Start playback, then quit Electron immediately without calling `player.destroy()` (and also test calling `player.destroy()` mid-playback 20 times in a loop): verify clean process exit within <500ms, zero orphan `electron-libmpv-helper` processes (`pgrep electron-libmpv-helper` on Linux), and stable Windows Handle count / macOS `lsof` / Linux `/proc/<pid>/fd` count.

---

### C3. [DONE] Fix Linux Bidirectional Unix Socket Deadlock, Shutdown Main-Thread Hang, and Split-Syscall IPC

1. **Locations**
   - `src/linux_ipc_proto.h`: `SendMessage` (~L122–L165), `RecvMessage` (~L167–L242).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::spawnHelper` (~L185–L231), `LinuxHelperMpvPlayer::stopHelperProcess` (~L590–L640), `LinuxHelperMpvPlayer::sendCmd` (~L179–L183).
   - `src/mpv_helper_linux.cc`: `HelperApp::sendMsg` (~L127–L131).
2. **Root Cause**
   - On Linux, `HelperApp::renderThreadMain` holds `write_mutex_` while pushing multi-MB `EVT_SW_FRAME` payloads over a blocking `AF_UNIX` socket. Concurrently, `HelperApp::handleCommand` blocks on `write_mutex_` to send `EVT_GET_PROP_RESULT` and stops draining incoming commands, while the parent blocks in `sendCmd()`, creating a bidirectional socket deadlock.
   - In `stopHelperProcess()` (L595), the parent calls blocking `SendMessage(CMD_SHUTDOWN)` on the Electron main thread **before** `shutdown(sock_fd_, SHUT_RDWR)` with no timeout, hanging Electron's main thread indefinitely if the helper is stalled and the socket buffer is full.
   - `SendMessage` makes two syscalls (`sendmsg` for the 8-byte header + `send` for the payload) for every IPC message (250–500 msgs/sec during 60–120fps playback).
3. **Exact Fix**
   - **Linux (`src/linux_ipc_proto.h`)**:
     - Combine header + payload into a single `sendmsg()` call using a 2-element `struct iovec iov[2]` (`hdr` + `payload`), advancing across both `iov` segments on partial writes (only attaching `SCM_RIGHTS` on the first `sendmsg` iteration).
     - Add an optional `int extra_flags = 0` parameter to `SendMessage(...)` (OR'd with `MSG_NOSIGNAL`, e.g., `MSG_DONTWAIT` for best-effort shutdown).
   - **Linux (`src/linux_helper_client.h`, `src/mpv_helper_linux.cc`)**:
     - In `spawnHelper()` and `HelperApp` startup, set `SO_SNDTIMEO` (e.g., 2 seconds) via `setsockopt()` on both ends of the `AF_UNIX` socket so no broken peer can hang a thread forever.
     - In `stopHelperProcess()` (~L591–L598): send `CMD_SHUTDOWN` with `MSG_DONTWAIT` (ignoring `EAGAIN`/`EWOULDBLOCK` since `shutdown(sock_fd_, SHUT_RDWR)` immediately follows and wakes the helper with EOF anyway).
     - Pair with **H1** (shared-memory `memfd_create` for Linux SW frames) so socket messages remain tiny (<4 KB) and never fill the kernel socket buffer.
   - **Windows & macOS**: No changes (files are guarded by `#ifdef __linux__`).
4. **Constraints & Invariants**
   - `SCM_RIGHTS` FDs MUST still be attached to the first byte of the `FrameHeader` so `RecvMessage`'s header-reading loop receives them on the exact message boundary (`AF_UNIX` `SOCK_STREAM` does not coalesce bytes across `SCM_RIGHTS`).
   - Do not close `sock_fd_` before joining `reader_thread_`; `shutdown(sock_fd_, SHUT_RDWR)` must run first to unblock `recvmsg()`.
5. **Verification**
   - Build on Linux (`npm run build`).
   - Stress-test rapid `getRawProperty()` + `command()` + `resize()` + `destroy()` during active playback, and test `destroy()` while `kill -STOP <helper_pid>` (simulating a hung helper): verify Electron's main thread never hangs and reaps the helper via `SIGKILL` within the bounded timeout.

---

### C4. [DONE] Fix Double-Close of DMA-BUF File Descriptors in Linux `EVT_SURFACE_POOL` Error Path

1. **Locations**
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::readerThreadMain` (`EVT_SURFACE_POOL` case ~L296–L327 and end-of-loop FD cleanup ~L543).
2. **Root Cause**
   - Inside `EVT_SURFACE_POOL`, `s.dmabuf_fd = fds[i]` copies each FD into `CachedPool` before all fields are parsed. If parsing fails midway (`parse_ok == false`), `~CachedPool()` closes `fds[0..i]`, and then `fds` is not cleared so line 543 (`for (int fd : fds) close(fd);`) closes those exact FDs a second time—potentially closing unrelated FDs opened concurrently by Electron/Chromium threads.
3. **Exact Fix**
   - **Linux (`src/linux_helper_client.h`)**:
     - When assigning each slot FD inside the `EVT_SURFACE_POOL` loop, transfer ownership atomically: `s.dmabuf_fd = fds[i]; fds[i] = -1;`.
     - Remove the `fds.clear();` dependency on `parse_ok` (all transferred slots are already `-1`, and any untransferred `fds[j]` remain `>= 0`).
     - At end-of-loop cleanup (~L543), change `for (int fd : fds) close(fd);` to `for (int fd : fds) { if (fd >= 0) close(fd); }`.
   - **Windows & macOS**: No changes (`#ifdef __linux__`).
4. **Constraints & Invariants**
   - Do not alter the `EVT_SURFACE_POOL` wire layout unless coordinated with **H8**.
5. **Verification**
   - Build on Linux (`npm run build`).
   - Inspect all paths exiting `EVT_SURFACE_POOL` (short payload, wrong `count`, `fds.size() != count`, mid-loop parse failure) to confirm every FD in `fds` is closed exactly once.

---

### C5. [DONE] Guard `Initialize()` and All Operational Methods Against Post-`Destroy()` Calls

1. **Locations**
   - `index.cc`: `MpvPlayer::Initialize` (~L813–L923), `MpvPlayer::Resize` (~L926), `MpvPlayer::ReleaseFrame` (~L977), `MpvPlayer::EnableSoftwareFallback` (~L991), `MpvPlayer::Command` (~L1002), `MpvPlayer::SetProperty` (~L1021), `MpvPlayer::GetProperty` (~L1064), `MpvPlayer::ObserveProperty` (~L1089), `MpvPlayer::UnobserveAll` (~L1101).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::Initialize` (~L662–L739) and corresponding methods (~L742–L882).
2. **Root Cause**
   - Neither `MpvPlayer::Initialize` nor `LinuxHelperMpvPlayer::Initialize` checks `destroyed_`. Calling `initialize()` after `destroy()` (directly on native `MpvPlayer` or via an async race) spawns a new `render_thread_` / `reader_thread_` and `mpv_` handle or helper process; when the destructor later calls `ShutdownInternal()`, `destroyed_` is already `true` so it returns early without joining the thread, triggering `std::terminate()`.
   - Additionally, `MpvPlayer::ReleaseFrame` does not check `initialized_` (allowing a race with initial `backend_` assignment), and calling `Initialize()` when already initialized returns an incomplete object missing `sharedTexture`, `hdrSupported`, `libmpvPath`, and adapter fields.
3. **Exact Fix**
   - **Windows & macOS (`index.cc`)**:
     - At the top of `Initialize()`: if `destroyed_.load(std::memory_order_acquire)` is true, return `{ ok: false, error: "Player destroyed" }`.
     - When `initialized_.load(std::memory_order_acquire)` is already true, populate all `MpvInitResult` fields (`ok`, `backend`, `sharedTexture`, `hdrSupported`, `adapterVendorId`, `adapterDeviceId`, `adapterDescription`, `crossAdapterBridge`, `libmpvPath`, and optional `gpuError`) under `render_mutex_`.
     - In `ReleaseFrame()`, return early if `!initialized_.load(std::memory_order_acquire) || destroyed_.load(std::memory_order_acquire)`.
     - Lock `backend_mutex_` when assigning `backend_` during `RenderThreadMain` init (~L505, L519) so `backend_` is always synchronized.
     - Guard `Resize`, `EnableSoftwareFallback`, `Command`, `SetProperty`, `GetProperty`, `ObserveProperty`, `UnobserveAll` with `destroyed_.load(std::memory_order_acquire)`.
   - **Linux (`src/linux_helper_client.h`)**:
     - Apply the exact same `destroyed_` check at the top of `Initialize()` and all operational methods, and populate all `MpvInitResult` fields when already initialized.
4. **Constraints & Invariants**
   - Keep `index.js` returning `{ ok: false, error: "Player destroyed" }` when `this.player` is null.
   - Ensure `Initialize()` can still be retried if a *prior* `Initialize()` failed (before `Destroy()` was called).
5. **Verification**
   - Run a small Node/Electron script that invokes native `MpvPlayer` directly: call `destroy()` then `initialize()`, `resize()`, `releaseFrame()`, `command()`, `getProperty()`, and let GC collect the object—verify zero crashes and `{ ok: false, error: "Player destroyed" }`.

---

## High

### H1. [DONE] Overhaul Software Fallback Path: Pre-Allocated 64-Byte-Aligned Slot Pools, Linux `memfd_create` Shared Memory, and Fix `"rgb0"` Alpha Bug

1. **Locations**
   - `src/gpu_backend_sw.h`: `SoftwareRenderBackend` (~L11–L104).
   - `src/gpu_backend.h`: `FrameDescriptor` (~L22–L50).
   - `index.cc`: `MpvPlayer::RenderThreadMain` (~L531–L555, L628–L632, L780–L786).
   - `src/linux_ipc_proto.h`: `MsgType` (~L16–L38).
   - `src/mpv_helper_linux.cc`: `HelperApp::renderThreadMain` (~L450–L475, L535–L575, L625–L645).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::readerThreadMain` (~L296–L328, L418–L470).
2. **Root Cause**
   - `SoftwareRenderBackend::renderFrame` calls `out_frame.sw_pixels.resize(stride_ * height_)` on every frame—allocating and zero-filling 8–33 MB/frame (causing page-fault storms) with only 8/16-byte alignment instead of the 64-byte pointer alignment required by `mpv/render.h` (L328) for SIMD fast paths.
   - On Linux, software frames undergo **6 full-frame copies** per frame (~200 MB/frame at 4K: `sw_pixels` → `Writer` → kernel socket → `RecvMessage` → `SwDispatch` → `Napi::Buffer::Copy`).
   - `SoftwareRenderBackend` requests `"rgb0"` from mpv (whose 4th byte is uninitialized garbage / `0x00` per `mpv/render.h:301`) while advertising `pixelFormat: "rgba"`, causing transparent/corrupted alpha when composited.
   - `ensureSurface()` return value is unchecked on software fallback transitions (`index.cc:545, 629`; `src/mpv_helper_linux.cc:461, 540`).
3. **Exact Fix**
   - **Shared (`src/gpu_backend_sw.h`, `src/gpu_backend.h`)**:
     - Store a `std::shared_ptr<SwSurfacePool>` inside `SoftwareRenderBackend` holding `kSurfacePoolSize` (3) pre-allocated **64-byte-aligned** buffers allocated once in `ensureSurface()` (returning `false` on allocation failure).
     - Add `std::shared_ptr<SwSurfacePool> sw_pool` (or raw `const uint8_t* sw_ptr` + `size_t sw_size` + `std::shared_ptr<void> sw_owner`) to `FrameDescriptor` so `renderFrame()` writes directly into `pool->slots[slot].data` with zero per-frame allocation or zero-fill.
     - Request `char fmt[] = "rgba";` first in `renderFrame()`; if `mpv_render_context_render` returns `< 0` (`MPV_ERROR_UNSUPPORTED`/`MPV_ERROR_INVALID_PARAMETER`), cache a `bool use_rgb0_fallback_ = true` flag, retry with `"rgb0"`, and fill every 4th byte with `0xFF`.
     - Check the return value of `ensureSurface()` on every software fallback path in `index.cc` and `src/mpv_helper_linux.cc`.
   - **Windows (`src/gpu_backend_sw.h`, `index.cc`)**:
     - Allocate each slot buffer with `_aligned_malloc(size, 64)` and free with `_aligned_free` in `~SwSurfacePool()`.
     - In `index.cc`'s `CallFrameJs`, call `Napi::Buffer<uint8_t>::Copy(env, f.sw_ptr, f.sw_size)` directly from the aligned slot (single copy into V8 sandbox, zero intermediate `std::vector`).
   - **macOS (`src/gpu_backend_sw.h`, `index.cc`)**:
     - Allocate each slot buffer with `posix_memalign(&ptr, 64, size)` and free with `free(ptr)` in `~SwSurfacePool()`.
     - Same single `Napi::Buffer<uint8_t>::Copy` in `index.cc`.
   - **Linux (`src/gpu_backend_sw.h`, `src/linux_ipc_proto.h`, `src/mpv_helper_linux.cc`, `src/linux_helper_client.h`)**:
     - Allocate each slot buffer in `SoftwareRenderBackend` via `memfd_create("electron-libmpv-sw", MFD_CLOEXEC)` + `ftruncate` + `mmap(PROT_READ|PROT_WRITE, MAP_SHARED)` (page-aligned = 4096-byte aligned, satisfying 64-byte SIMD alignment!), falling back to `posix_memalign` if `memfd_create` fails.
     - Add `EVT_SW_POOL = 108` to `linux_ipc::MsgType`. Whenever `SoftwareRenderBackend::ensureSurface` recreates slots, helper publishes the 3 `memfd` FDs once via `EVT_SW_POOL` (`SCM_RIGHTS`), and parent `mmap(PROT_READ, MAP_SHARED)`s them into a `CachedSwPool`.
     - `EVT_SW_FRAME` then sends only `{slot_id, gen, timestamp}` (20 bytes!), and parent's `CallFrameJs` calls `Napi::Buffer<uint8_t>::Copy` directly from `mmap`'d memory. Keep the inline-bytes fallback path if `memfd_create` was unavailable.
4. **Constraints & Invariants**
   - **CRITICAL Electron invariant**: NEVER use `Napi::Buffer<uint8_t>::New(env, raw_ptr, len, finalizer)` pointing outside V8's sandbox cage—Electron 21+ (including Electron 41) has V8 Sandbox enabled and rejects/aborts on external buffers. Always use `Napi::Buffer<uint8_t>::Copy`.
   - Ensure `SwSurfacePool` is held by `shared_ptr` in `DispatchedFrame` / `FrameDispatch` so a concurrent `resize()` freeing the old pool never causes use-after-free before `Napi::Buffer::Copy` finishes.
5. **Verification**
   - Initialize with `{ preferGpu: false, width: 1920, height: 1080 }` on Windows, macOS, and Linux.
   - Verify frames render with opaque alpha (`frame.buffer[3] === 0xFF` for non-transparent video), `frame.stride % 64 === 0`, and measure CPU usage + FPS vs before (especially on Linux at 1080p/4K).

---

### H2. [DONE] Enable `MPV_RENDER_PARAM_ADVANCED_CONTROL` Across All GPU Backends

1. **Locations**
   - `src/gpu_backend_win.h`: `WinAngleD3D11Backend::init` (~L327–L345), `WinWglD3D11Backend::init` (~L811–L830).
   - `src/gpu_backend_mac.h`: `MacIOSurfaceBackend::init` (~L74–L92).
   - `src/gpu_backend_linux.h`: `LinuxDmaBufBackend::init` (~L269–L300).
   - `index.cc`: `MpvPlayer::RenderThreadMain` (~L500–L560).
   - `src/mpv_helper_linux.cc`: `HelperApp::renderThreadMain` (~L430–L490).
2. **Root Cause**
   - None of the OpenGL GPU backends pass `{ MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced }` (`int advanced = 1`) to `mpv_render_context_create()`. Per `mpv/render.h:186–214`, omitting this disables direct rendering (`vd-lavc-dr`, adding an extra frame copy on software/copy-hwdec paths) and forces slow CPU screenshots.
3. **Exact Fix**
   - **Windows (`src/gpu_backend_win.h`), macOS (`src/gpu_backend_mac.h`), Linux (`src/gpu_backend_linux.h`)**:
     - Pass `int advanced = 1;` with `{ MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced }` in `mpv_render_param params[]` for `WinAngleD3D11Backend::init`, `WinWglD3D11Backend::init`, `MacIOSurfaceBackend::init`, and `LinuxDmaBufBackend::init`.
     - If `render_context_create` fails with `MPV_ERROR_INVALID_PARAMETER` / `MPV_ERROR_NOT_IMPLEMENTED`, fall back to creating without `MPV_RENDER_PARAM_ADVANCED_CONTROL` for legacy libmpv compatibility.
   - **Render thread (`index.cc` & `src/mpv_helper_linux.cc`)**:
     - Register `api_.render_context_set_update_callback(render_ctx_, ...)` immediately after `backend_->init()` succeeds (before `ensureSurface()`, or guaranteed before `init_cv_.notify_all()`), and verify `render_context_update()` is invoked on every wakeup even when `MPV_RENDER_UPDATE_FRAME` is unset (already done in both loops).
     - On runtime `do_fallback` or shutdown, keep `render_context_set_update_callback(render_ctx_, nullptr, nullptr)` and `backend_->shutdown(api_, render_ctx_)` calling `api_.render_context_free(render_ctx_)` on the render thread.
4. **Constraints & Invariants**
   - **CRITICAL `ADVANCED_CONTROL` threading contract (`mpv/render.h:58–94`)**: The render thread MUST NEVER call unsafe `mpv_*` functions (anything taking `mpv_handle*` except before `render_context_create`) and MUST NEVER wait on any thread that calls `mpv_*` functions. Note that `LinuxDmaBufBackend::init` calls `api.set_property_string(mpv, "gpu-hwdec-interop", "vaapi")` *before* `render_context_create`, which is safe—do not move it after `render_context_create`.
   - Do **not** pass `MPV_RENDER_PARAM_ADVANCED_CONTROL` to `SoftwareRenderBackend` (not applicable to `MPV_RENDER_API_TYPE_SW`).
5. **Verification**
   - Build and run playback on Windows, macOS, and Linux, including `command("screenshot-to-file", ...)` and rapid seek/resize/destroy cycles. Verify zero deadlocks and confirm `mpv` logs show no `"mpv_render_context_render() not being called or stuck"` warnings.

---

### H3. [DONE] Fix Windows WGL `render_tex` Black-Frame Overwrite Bug & Cross-Adapter Staging Double-Copy

1. **Locations**
   - `src/gpu_backend_win.h`: `WinWglD3D11Backend::createSlot` (~L1237–L1275), `WinWglD3D11Backend::renderFrame` (~L913–L930), `WinWglD3D11Backend::destroySlot` (~L1308–L1334), `WinWglD3D11Backend::SurfaceSlot` (~L962–L972).
2. **Root Cause**
   - In `createSlot()` (~L1243–L1254), if `d3d_device_->CreateTexture2D(&render_desc, ..., &slot.render_tex)` succeeds but `wglDXRegisterObjectNV_(gl_dx_device_, slot.render_tex, ...)` fails, the fallback registers `slot.d3d_tex` directly **without releasing and nulling `slot.render_tex`**. Every `renderFrame()` then executes `if (s.render_tex) d3d_context_->CopyResource(s.d3d_tex, s.render_tex);`, overwriting the rendered video with an uninitialized black texture.
   - In cross-adapter mode (~L913–L923), `export_d3d_context_->UpdateSubresource(s.d3d_tex, ...)` onto a `D3D11_USAGE_DEFAULT` texture allocates a temporary internal buffer inside D3D11 and copies the entire 8–66 MB frame an extra time on the CPU.
3. **Exact Fix**
   - **Windows (`src/gpu_backend_win.h`)**:
     - Immediately after `wglDXRegisterObjectNV_(..., slot.render_tex, ...)` fails (~L1249): release and clear `slot.render_tex` (`slot.render_tex->Release(); slot.render_tex = nullptr;`) before attempting the `slot.d3d_tex` fallback.
     - For cross-adapter bridge (`export_d3d_device_ != nullptr`), add `ID3D11Texture2D* upload_tex = nullptr;` (`D3D11_USAGE_STAGING`, `D3D11_CPU_ACCESS_WRITE`, `BindFlags = 0`) to `SurfaceSlot` created on `export_d3d_device_`. In `renderFrame()`, `Map(s.staging_tex, D3D11_MAP_READ)` and `Map(s.upload_tex, D3D11_MAP_WRITE)`, copy rows (`memcpy` directly when `RowPitch` matches, or row-by-row when pitches differ), `Unmap` both, then `export_d3d_context_->CopyResource(s.d3d_tex, s.upload_tex); export_d3d_context_->Flush();`. Release `s.upload_tex` in `destroySlot()`.
   - **macOS & Linux**: No changes (`#ifdef _WIN32`).
4. **Constraints & Invariants**
   - Keep `s.d3d_tex` as `D3D11_USAGE_DEFAULT` with `D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED` (required by Electron's `sharedTexture`).
   - Always `Unmap` `s.staging_tex` even if `Map(s.upload_tex)` fails.
5. **Verification**
   - Build on Windows (`npm run build`), force `WinWglD3D11Backend` (e.g., rename `libEGL.dll` temporarily or run under Electron 44+), verify video renders cleanly in both same-adapter and cross-adapter (hybrid GPU) configurations.

---

### H4. [DONE] Reduce `VsyncPacer` Busy-Wait CPU Burn Across All Platforms & Fix Windows Legacy Timer Granularity

1. **Locations**
   - `src/vsync_pacer.h`: `VsyncPacer::VsyncPacer` (~L32–L44), `VsyncPacer::~VsyncPacer` (~L46–L57), `VsyncPacer::waitForNextTick` (~L82–L179).
2. **Root Cause**
   - `waitForNextTick()` busy-spins in `cpuRelax()` for `1500 us` per frame on macOS (9% of a CPU core at 60Hz, 18% at 120Hz ProMotion), `600 us` on Windows, and `500 us` on Linux.
   - On Windows builds where `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` is unavailable, `CreateWaitableTimerW` falls back to 15.6 ms system timer ticks, causing severe VSync overshoot.
3. **Exact Fix**
   - **macOS (`src/vsync_pacer.h`)**:
     - Include `<mach/mach_time.h>` under `#ifdef __APPLE__`.
     - Use a two-stage wait: (1) if `remaining > 1500us`, wait interruptibly via `stop_cv.wait_until(lock, target - 1500us, ...)`; (2) recompute remaining time and if `> 200us` and `!cancelled_`, sleep with `mach_wait_until(mach_absolute_time() + ns_to_mach(remaining - 200us))` (bounded to <=1.5ms so shutdown remains instantaneous); (3) spin with `cpuRelax()` only for the final `<= 200us` (cuts macOS CPU burn by ~7.5x).
   - **Linux (`src/vsync_pacer.h`)**:
     - Reduce `kSpinMargin` from `500us` to `250us` (Linux futex/hrtimers wake within 50–200us).
   - **Windows (`src/vsync_pacer.h`)**:
     - Track `bool high_res_timer_ = false;` when `CreateWaitableTimerExW` succeeds.
     - When `high_res_timer_` is true, reduce `kSpinMargin` from `600us` to `250us`.
     - Only when `high_res_timer_` is false (pre-Win10 1803 fallback), dynamically load `timeBeginPeriod`/`timeEndPeriod` from `winmm.dll` to request 1ms timer resolution while `VsyncPacer` is alive (and keep `kSpinMargin = 1200us` on that legacy path).
4. **Constraints & Invariants**
   - `cancel()` must still abort any in-progress wait immediately (never let `mach_wait_until` sleep longer than ~1.5 ms without checking `cancelled_`).
   - Preserve exact phase accumulation and stall-resync behavior (`origin_`, `tick_count_`, `1000000` rebase).
5. **Verification**
   - Enable `video-sync=display-resample` + `interpolation=yes` + `display-fps-override=60` (and `120` on high-refresh displays) on Windows, macOS, and Linux. Measure render-thread CPU usage (expect <2% instead of 9–18% on macOS) and verify smooth A/V sync (`avsync` near 0, zero frame drops).

---

### H5. [DONE] Fix `force_redraw` Corrupting Swap Timing and Dropping Paused Resize Redraws

1. **Locations**
   - `index.cc`: `MpvPlayer::RenderThreadMain` (~L649–L720), `MpvPlayer::ReleaseFrame` (~L977–L990).
   - `src/mpv_helper_linux.cc`: `HelperApp::renderThreadMain` (~L564–L635), `HelperApp::handleCommand` (`CMD_RELEASE_FRAME`, ~L740–L752).
2. **Root Cause**
   - When `do_resize` or `do_fallback` sets `force_redraw = true` while `has_update_frame == false`, the render loop still calls `api_.render_context_report_swap(render_ctx_)` (injecting bogus swap timestamps into libmpv's timing estimator).
   - If all 3 slots are busy (`slot < 0`) during a `force_redraw` with `has_update_frame == false`, the loop erroneously calls `render_context_render(SKIP_RENDERING)` + `report_swap()` and drops the redraw permanently, leaving a resized paused video black.
3. **Exact Fix**
   - **Windows & macOS (`index.cc`)** and **Linux (`src/mpv_helper_linux.cc`)**:
     - Add `bool render_redraw_pending_ = false;` protected by `render_mutex_` (and include `render_redraw_pending_` in the `render_cv_.wait` predicate).
     - When `slot < 0`:
       - Only execute `SKIP_RENDERING` + `vsync_pacer_` + `render_context_report_swap()` if `has_update_frame` is true.
       - If `force_redraw` was true, set `render_redraw_pending_ = true` under `render_mutex_` and `continue;`.
     - After a successful `renderFrame()`: only execute `vsync_pacer_` and `api_.render_context_report_swap(render_ctx_)` when `has_update_frame` is true.
     - In `ReleaseFrame()` (`index.cc`) and `CMD_RELEASE_FRAME` (`src/mpv_helper_linux.cc`): after calling `backend_->releaseSlot(slot)`, check under `render_mutex_` if `render_redraw_pending_` is true and call `render_cv_.notify_one()`.
4. **Constraints & Invariants**
   - Do **not** hold `backend_mutex_` while acquiring `render_mutex_` (or acquire them in a single consistent order: release `backend_mutex_` before locking `render_mutex_` to prevent lock-order inversion).
   - Preserve `mpv_render_context_report_swap()` on EVERY frame where `has_update_frame` is true (both rendered and skipped).
5. **Verification**
   - Pause a playing video, hold all 3 slots briefly (or rapidly drag-resize the window on Windows, macOS, and Linux), then release slots: verify the paused video redraws to the new dimensions immediately and never stays black.

---

### H6. [DONE] Fix Unchecked `env.IsExceptionPending()` in `DrainMpvEvents`, Empty-Callback Slot Leak, and Missing Stale-Generation Drop on Linux

1. **Locations**
   - `index.cc`: `MpvPlayer::DrainMpvEvents` (~L341–L470), `MpvPlayer::RenderThreadMain` / `CallFrameJs` (~L720–L735).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::readerThreadMain` / `CallFrameJs` (`EVT_GPU_FRAME` ~L354–L400).
2. **Root Cause**
   - Because `binding.gyp` defines `NAPI_DISABLE_CPP_EXCEPTIONS`, throwing a JS exception inside `onEvent` leaves a pending exception on `env`. `DrainMpvEvents` continues looping and calling `Napi::Object::New(env)` / `js_callback.Call()` with a pending exception, violating Node-API's contract.
   - In `index.cc`, if `!js_callback || js_callback.IsEmpty()` while `alive` is still true, `CallFrameJs` returns without releasing `guard->frame.slot_id`, permanently leaking 1 of 3 slots.
   - In `src/linux_helper_client.h`, `EVT_GPU_FRAME`'s JS dispatch callback never verifies whether `guard->gen` still matches the current `active_pool_->generation` (unlike Windows/macOS `index.cc:727`), delivering stale pre-resize frames after a pool swap.
3. **Exact Fix**
   - **Windows & macOS (`index.cc`)**:
     - In `DrainMpvEvents`: after `js_callback.Call({ payload })`, check `if (env.IsExceptionPending()) break;`.
     - In `CallFrameJs`: if `!js_cb || js_cb.IsEmpty()` while `ctx && !ctx->destroyed_.load(std::memory_order_acquire)`, release `guard->frame.slot_id` (matching `surface_generation_`) under `backend_mutex_` before returning.
   - **Linux (`src/linux_helper_client.h`)**:
     - In `CallFrameJs` for GPU frames: check `guard->gen` against the current `active_pool_->generation` (under `pool_mutex_` or an `std::atomic<uint64_t> active_generation_`); if stale, send `CMD_RELEASE_FRAME` and return without calling JS.
4. **Constraints & Invariants**
   - Do not swallow JS exceptions in `DrainMpvEvents`—breaking out lets Node-API propagate the pending exception cleanly to the event loop's uncaughtException handler.
5. **Verification**
   - Throw an `Error` inside `onEvent` when multiple properties change simultaneously; verify Node/Electron reports the JS error cleanly without native `napi_pending_exception` crashes.
   - Rapidly resize on Linux and verify `onFrame` never receives a `generation` lower than a previously received `generation`.

---

### H7. [DONE] Add Repeated GPU Error Auto-Fallback & Helper-Crash Recovery on Linux

1. **Locations**
   - `src/mpv_helper_linux.cc`: `HelperApp::renderThreadMain` (~L490–L645).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::readerThreadMain` (~L546–L589).
2. **Root Cause**
   - Unlike Windows/macOS (`index.cc:559, 690–709`), `HelperApp::renderThreadMain` silently ignores `backend_->renderFrame()` errors forever without logging or falling back to `SoftwareRenderBackend`.
   - When `electron-libmpv-helper` crashes or is killed externally, `readerThreadMain` leaves `initialized_ = true`, leaves `child_pid_` as an unreaped zombie until `destroy()`, and emits no error event to JS.
3. **Exact Fix**
   - **Linux (`src/mpv_helper_linux.cc`)**:
     - Mirror `index.cc`: track `int consecutive_render_errors = 0; constexpr int kRenderErrorFallbackThreshold = 10;`.
     - On `renderFrame` failure, increment `consecutive_render_errors` (reset to 0 on success); at threshold while `backend_->supportsSharedTexture()`, send an `EVT_MPV_EVENT` (`MEVT_LOG_MESSAGE`, prefix `"electron-libmpv"`, level `"error"`) describing `render_err` and set `render_fallback_requested_ = true` under `render_mutex_`.
     - If `render_context_render` failed before reaching `report_swap` when `has_update_frame` was true, still honor `has_update_frame` skip/swap discipline only when needed; reset counter after fallback succeeds.
   - **Linux (`src/linux_helper_client.h`)**:
     - At the exit of `readerThreadMain()`, if `!destroyed_.load(std::memory_order_acquire)`:
       - Set `initialized_.store(false, std::memory_order_release)`.
       - Reap `child_pid_` non-blockingly (or collect exit status safely under a mutex shared with `stopHelperProcess()` so `waitpid` is never called twice on the same PID).
       - If `has_event_tsfn_` is set, emit a synthetic `log-message` event (`level: "error"`, `prefix: "electron-libmpv"`, `text: "electron-libmpv-helper exited unexpectedly"`).
   - **Windows & macOS**: No changes (`#ifdef __linux__`).
4. **Constraints & Invariants**
   - Guard `child_pid_` with a mutex between `readerThreadMain()` and `stopHelperProcess()` so `kill()`/`waitpid()` can never target a recycled PID after reaping.
5. **Verification**
   - Build on Linux, start playback, run `kill -9 $(pgrep electron-libmpv-helper)`: verify `getBackendInfo().initialized` becomes `false`, no `<defunct>` zombie remains (`ps aux | grep electron-libmpv-helper`), and `onEvent` receives the error log message.

---

### H8. [DONE] Linux Multi-GPU Adapter Selection, Multi-Plane Modifier Safety, Accurate DMA-BUF Size, and NVIDIA `hwdec`

1. **Locations**
   - `src/gpu_backend_linux.h`: `LinuxDmaBufBackend` (`init` ~L108–L145, `createSlot` ~L578–L635, adapter info overrides).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer::Initialize` (~L674–L739), `GetBackendInfo` (~L883–L896), `EVT_INIT_RESULT` (~L254–L278).
   - `src/mpv_helper_linux.cc`: `HelperApp::handleCommand` (`CMD_INIT` ~L605–L645), `HelperApp::sendInitResult` (~L590–L603), `renderThreadMain` (~L435–L450).
2. **Root Cause**
   - Linux ignores `preferredAdapterVendorId`/`preferredAdapterDeviceId` (causing cross-GPU tiled DMA-BUF import failures/black frames on hybrid laptops) and omits `adapterVendorId`/`adapterDeviceId`/`adapterDescription` in `Initialize()`/`GetBackendInfo()`.
   - In `LinuxDmaBufBackend::createSlot` (L614), the final fallback `gbm_bo_create_(..., kGbmBoUseRendering)` skips the `planes == 1` check, exporting plane 0 of multi-plane compressed BOs (e.g. Intel CCS) with a multi-plane modifier → corrupted output or EGL import failure.
   - `size` is computed as `stride * h` (~L625), which can underestimate padded tiled DMA-BUF allocations where kernel `lseek(fd, 0, SEEK_END)` is larger.
   - `src/mpv_helper_linux.cc` sets `hwdec=vaapi,vaapi-copy,auto-copy` (omitting zero-copy `nvdec` on NVIDIA proprietary drivers).
3. **Exact Fix**
   - **Linux (`src/linux_helper_client.h`, `src/mpv_helper_linux.cc`)**:
     - Pass `preferredAdapterVendorId` and `preferredAdapterDeviceId` (`uint32_t`) in `CMD_INIT` and forward them to `gpu->setPreferredAdapter(...)`.
     - Return `adapterVendorId`, `adapterDeviceId`, `adapterDescription`, and `crossAdapterBridge` (`false`) in `EVT_INIT_RESULT`, store them in `LinuxHelperMpvPlayer`, and include them in `Initialize()` and `GetBackendInfo()`.
     - Change default Linux `hwdec` option in `src/mpv_helper_linux.cc` (~L631) to `"vaapi,nvdec,vaapi-copy,nvdec-copy,auto-copy"`.
   - **Linux (`src/gpu_backend_linux.h`)**:
     - Implement `setPreferredAdapter`, `adapterVendorId`, `adapterDeviceId`, `adapterDescription` by reading `/sys/class/drm/renderD<N>/device/vendor` and `/sys/class/drm/renderD<N>/device/device` (hex `0xXXXX`). When `preferred_vendor_id_ != 0`, sort/prioritize matching `renderD*` nodes ahead of other `renderD128..135` nodes (still respecting `ELECTRON_LIBMPV_DRM_DEVICE` first).
     - In `createSlot()`: wrap the final fallback at L614 with the same `planes == 1` check (`int planes = gbm_bo_get_plane_count_ ? gbm_bo_get_plane_count_(bo) : 1; if (planes != 1) { gbm_bo_destroy_(bo); bo = nullptr; }`).
     - After `int fd = gbm_bo_get_fd_(bo);`, query kernel DMA-BUF size via `off_t fd_size = lseek(fd, 0, SEEK_END); if (fd_size > 0) lseek(fd, 0, SEEK_SET);` and set `size = std::max<uint64_t>(static_cast<uint64_t>(stride) * h, fd_size > 0 ? static_cast<uint64_t>(fd_size) : 0);`.
   - **Windows & macOS**: No changes (already implement adapter selection & reporting).
4. **Constraints & Invariants**
   - Keep `ELECTRON_LIBMPV_DRM_DEVICE` as highest priority override.
   - Keep the two independent `open(path, O_RDWR | O_CLOEXEC)` calls for `drm_fd_` and `vaapi_drm_fd_` (separate kernel `struct drm_file` prevents Mesa/iHD `GEM_CLOSE` conflicts).
5. **Verification**
   - Build on Linux (`npm run build`).
   - Verify `getBackendInfo()` returns non-zero `adapterVendorId`/`adapterDeviceId` matching `/sys/class/drm/renderD*/device/{vendor,device}`.
   - On Intel/AMD/NVIDIA Linux hosts, verify hardware decoding activates (`getRawProperty("hwdec-current")` shows `vaapi` on Intel/AMD or `nvdec` on NVIDIA) and frames import cleanly.

---

### H9. [DONE] Fix Dynamic Library Handle Leaks (`MpvApi` & GPU Backends) and Harden Windows DLL Loading

1. **Locations**
   - `src/mpv_loader.h`: `MpvApi` struct & `MpvApi::load` (~L25–L249).
   - `src/gpu_backend_win.h`: `WinAngleD3D11Backend` (~L206, L230, L481–L532), `WinWglD3D11Backend` (~L791).
   - `src/gpu_backend_mac.h`: `MacIOSurfaceBackend` (~L24).
   - `src/gpu_backend_linux.h`: `LinuxDmaBufBackend` (~L103, L109, L473–L535).
2. **Root Cause**
   - `MpvApi` calls `LoadLibraryW`/`dlopen` per `MpvPlayer` instance without caching or freeing `lib_handle`, leaking OS library refcounts and repeating 29 symbol lookups on every player creation.
   - `WinAngleD3D11Backend::init` (L230) and `LinuxDmaBufBackend::init` (L109) return early when `loadAngleLibs()`/`loadLibs()` fail without calling `cleanupContext()`, and none of the GPU backends have destructors to clean up partially acquired libraries/handles.
   - On Windows, `LoadLibraryW(candidate.c_str())` (`src/mpv_loader.h:141`) fails to resolve sibling dependent DLLs next to an absolute `custom_path`, and searches an untrusted current working directory for bare filenames (`L"libmpv-2.dll"`).
3. **Exact Fix**
   - **All Platforms (`src/mpv_loader.h`)**:
     - Introduce a process-wide `std::mutex`-protected cache (`static std::unordered_map<std::string, MpvApi>`) keyed by `custom_path` (normalized / resolved key) inside `MpvApi::load()`: on cache hit, copy the cached function pointers, `loaded_path`, and `loaded = true` without calling `LoadLibraryW`/`dlopen` again. This eliminates refcount leaks across unlimited `new Mpv()` / `destroy()` cycles AND avoids macOS/Linux `dlclose` hazards with libmpv static state.
   - **Windows (`src/mpv_loader.h`)**:
     - For candidates containing a path separator (`\\` or `/`), load with `LoadLibraryExW(candidate.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)` so dependent DLLs in the same directory as a custom `libmpvPath` resolve cleanly.
     - For bare filenames (`libmpv-2.dll`, `mpv-2.dll`, `mpv-1.dll`), try `LoadLibraryExW(candidate.c_str(), nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS)` first (preventing untrusted CWD hijacking), falling back to `LoadLibraryW` only if needed for legacy PATH setups (or check `PATH` via `SearchPathW`).
   - **All GPU Backends (`src/gpu_backend_win.h`, `src/gpu_backend_mac.h`, `src/gpu_backend_linux.h`)**:
     - Call `cleanupContext()` before `return false;` on `loadAngleLibs()` failure (`WinAngleD3D11Backend::init`) and `loadLibs()` failure (`LinuxDmaBufBackend::init`).
     - Add virtual destructors (`~WinAngleD3D11Backend() override { destroySurfaces(); cleanupContext(); }`, and equivalently in `WinWglD3D11Backend`, `MacIOSurfaceBackend`, `LinuxDmaBufBackend`) as safety nets (safe because `destroySurfaces()`/`cleanupContext()` are already idempotent).
4. **Constraints & Invariants**
   - Keep `shutdown(api, render_ctx)` calling `api.render_context_free(render_ctx)` BEFORE `destroySurfaces()` and `cleanupContext()` while the GL context is still current on the render thread.
   - Do not cache failed `load()` attempts (so a user can retry with a corrected path).
5. **Verification**
   - Instantiate and destroy `new Mpv()` 100 times in a loop on Windows, macOS, and Linux: verify no library handle/refcount leak and fast construction after the first instance.
   - On Windows, place a non-static `libmpv-2.dll` + sibling dependency DLLs in a separate directory and load via `libmpvPath`: verify loading succeeds.

---

## Medium

### M1. [DONE] Validate Native Numeric Arguments and Clamp Maximum Surface Dimensions (Prevent macOS `int32` Overflow & OOM)

1. **Locations**
   - `index.js`: `initialize` (~L19–L33), `resize` (~L35–L42), `releaseFrame` (~L44–L51).
   - `index.cc`: `MpvPlayer` ctor (~L234–L240), `Initialize` (~L829–L835), `Resize` (~L926–L943), `ReleaseFrame` (~L977–L990).
   - `src/linux_helper_client.h`: ctor (~L150–L156), `Initialize` (~L674–L681), `Resize` (~L742–L758), `ReleaseFrame` (~L760–L775).
   - `src/gpu_backend_mac.h`: `MacIOSurfaceBackend::createSlot` (~L204–L235).
   - `src/gpu_backend_win.h` (~L353–L355, L847–L849), `src/gpu_backend_linux.h` (~L311–L313), `src/gpu_backend_sw.h` (~L32–L34).
2. **Root Cause**
   - `Resize()` and `ReleaseFrame()` call `info[0].As<Napi::Number>()` without checking `IsNumber()`, which under `NAPI_DISABLE_CPP_EXCEPTIONS` produces silent invalid conversions (e.g., releasing slot `0` on `releaseFrame(null)`).
   - Surface dimensions only clamp the lower bound (`>= 16`) with no upper bound. In `MacIOSurfaceBackend::createSlot` (~L209), `int alloc_size = bytes_per_row * h;` overflows signed 32-bit `int` (UB) for large dimensions, and unbounded sizes can trigger OOM across all backends.
3. **Exact Fix**
   - Define `constexpr int kMaxSurfaceDim = 16384;` (and `constexpr int kMaxSwSurfaceDim = 8192;` in `SoftwareRenderBackend`) in `src/gpu_backend.h`.
   - **All Platforms (`index.cc`, `src/linux_helper_client.h`, `index.js`)**:
     - Check `info[i].IsNumber()` and `std::isfinite(d)` before extracting numeric arguments in `Resize()` and `ReleaseFrame()`; return early on invalid types (`NaN`, non-number).
     - Clamp all width/height inputs to `std::clamp(val, 16, kMaxSurfaceDim)` in JS and C++ (and in each backend's `ensureSurface()`).
   - **macOS (`src/gpu_backend_mac.h`)**:
     - Compute `int64_t bytes_per_row` and `int64_t alloc_size = bytes_per_row * static_cast<int64_t>(h);`, and pass `kIOSurfaceAllocSize` using `kCFNumberSInt64Type` (and reject `alloc_size <= 0`).
4. **Constraints & Invariants**
   - `16384` covers up to 16K/8K multi-monitor surfaces while staying within D3D11/Metal/OpenGL max texture limits (`D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION = 16384`).
5. **Verification**
   - Call `player.resize(NaN, NaN)`, `player.resize(1e9, 1e9)`, `player.resize(-10, 0)`, `player.releaseFrame(null)`, `player.releaseFrame("bad")` on Windows, macOS, and Linux: verify no crash, no slot-0 accidental release, and dimensions clamped safely.

---

### M2. [DONE] Fix Windows WGL Hidden Window Missing `CS_OWNDC` and Unpumped Top-Level Broadcast Stall

1. **Locations**
   - `src/gpu_backend_win.h`: `WinWglD3D11Backend::initWglContext` (~L1009–L1045), `WinWglD3D11Backend::cleanupContext` (~L1345–L1372).
2. **Root Cause**
   - Creating a hidden `"STATIC"` `WS_POPUP` window lacks the `CS_OWNDC` class style required by Microsoft's OpenGL/WGL specification, and creates an unpumped top-level window on the render thread that can stall system-wide `SendMessageTimeout(HWND_BROADCAST)` calls (e.g., `WM_DISPLAYCHANGE` / `WM_SETTINGCHANGE`) for up to 5 seconds.
3. **Exact Fix**
   - **Windows (`src/gpu_backend_win.h`)**:
     - Register a dedicated window class once via `std::call_once` (`WNDCLASSEXW` with `style = CS_OWNDC`, `lpfnWndProc = DefWindowProcW`, `lpszClassName = L"ElectronLibmpvWglHidden"`).
     - Create `hwnd_` with `CreateWindowExW(0, L"ElectronLibmpvWglHidden", L"", WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 1, 1, HWND_MESSAGE, nullptr, hInst, nullptr)` (message-only window avoids top-level broadcasts). If `SetPixelFormat` fails on `HWND_MESSAGE` on an unusual ICD, retry once with `hwndParent = nullptr` (`WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW`) and drain queued messages with non-blocking `PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)` in `renderFrame()`.
   - **macOS & Linux**: No changes (`#ifdef _WIN32`).
4. **Constraints & Invariants**
   - `DestroyWindow(hwnd_)` must still run on the same thread that created `hwnd_` (the render thread in `shutdown()` / `cleanupContext()`).
5. **Verification**
   - Build on Windows and run the WGL backend; trigger a display resolution/DPI change while playing and verify zero UI freeze or WGL context errors.

---

### M3. [DONE] Keep `VsyncPacer`'s `display_fps_` Synchronized When Changed via `command()` or Playback Events

1. **Locations**
   - `index.cc`: `MpvPlayer::Command` (~L1002–L1019), `MpvPlayer::DrainMpvEvents` (~L341–L370), `MpvPlayer::SyncDisplayFpsFromMpv` (~L308–L319).
   - `src/mpv_helper_linux.cc`: `HelperApp::handleCommand` (`CMD_COMMAND` ~L758–L771), `HelperApp::eventThreadMain` (~L185–L220), `HelperApp::syncDisplayFpsFromMpv` (~L170–L182).
2. **Root Cause**
   - `display_fps_` is only refreshed during `Initialize()` and in `SetProperty()` for `display-fps-override` / `override-display-fps`. Changes made via `command("set", "display-fps-override", "120")`, `command("cycle", ...)`, mpv profiles, or runtime `display-fps` updates leave `VsyncPacer` pacing at a stale refresh rate.
3. **Exact Fix**
   - **Windows & macOS (`index.cc`)** and **Linux (`src/mpv_helper_linux.cc`)**:
     - Call `SyncDisplayFpsFromMpv()` / `syncDisplayFpsFromMpv()` upon handling `MPV_EVENT_FILE_LOADED` and `MPV_EVENT_PLAYBACK_RESTART` (on the main/event thread—never the render thread!).
     - Also observe `"display-fps-override"` internally with a dedicated reply_userdata ID (e.g., `2`, distinct from user observers which use `1` so `unobserveAll()` only unobserves `1`!), updating `display_fps_` whenever that internal property-change event arrives without forwarding it to JS.
4. **Constraints & Invariants**
   - `unobserveAll()` uses `reply_userdata == 1`; using `reply_userdata == 2` for internal observation guarantees `unobserveAll()` does not break internal `display-fps-override` tracking, and `DrainMpvEvents` / `eventThreadMain` must suppress forwarding `reply_userdata == 2` events to JS!
   - Never call `api_.get_property` from the render thread (would violate `ADVANCED_CONTROL` rules).
5. **Verification**
   - Set `video-sync=display-resample`, then run `player.command("set", "display-fps-override", "120")` and call `player.unobserveAll()`: verify `VsyncPacer` updates to 120Hz and no unexpected `property-change` event is emitted to JS.

---

### M4. [DONE] Check `MSG_CTRUNC` in Linux `RecvMessage` and Eliminate Per-Frame `std::to_string(modifier)` & `Writer` Reallocations

1. **Locations**
   - `src/linux_ipc_proto.h`: `Writer` (~L61–L86), `RecvMessage` (~L167–L215).
   - `src/linux_helper_client.h`: `CachedSlot` (~L91–L100), `EVT_SURFACE_POOL` (~L296–L327), `EVT_GPU_FRAME` (~L380–L395).
2. **Root Cause**
   - `RecvMessage()` does not check `msg.msg_flags & MSG_CTRUNC`. Under FD limit (`EMFILE`) pressure, truncated `SCM_RIGHTS` control data is silently accepted with missing FDs.
   - `EVT_GPU_FRAME` calls `std::to_string(s.modifier)` on every frame (60–120 heap allocations/sec), and `Writer::buf_` starts at capacity 0 causing repeated small reallocations on every IPC packet.
3. **Exact Fix**
   - **Linux (`src/linux_ipc_proto.h`)**:
     - In `RecvMessage()` right after `recvmsg()`: if `(msg.msg_flags & MSG_CTRUNC) != 0`, close all received FDs (including any already in `out_fds` and any parsed from this `cmsg`), clear `out_fds`, and return `false`.
     - Add `Writer(size_t reserve_bytes = 64) { buf_.reserve(reserve_bytes); }` so typical control/frame messages perform at most one allocation (or zero reallocations).
   - **Linux (`src/linux_helper_client.h`)**:
     - Add `std::string modifier_str;` to `CachedSlot`, compute `s.modifier_str = std::to_string(s.modifier);` once in `EVT_SURFACE_POOL`, and reuse `s.modifier_str` in `EVT_GPU_FRAME`.
   - **Windows & macOS**: No changes (`#ifdef __linux__`).
4. **Constraints & Invariants**
   - `modifier_str` MUST remain base-10 decimal (`std::to_string(uint64_t)`) because Electron parses it with `base::StringToUint64`.
5. **Verification**
   - Build on Linux (`npm run build`) and verify `frame.handle.nativePixmap.modifier` matches base-10 string output identically to before.

---

### M5. [DONE] Remove Hardcoded `"Stremio Enhanced"` Identity Defaults

1. **Locations**
   - `index.cc`: `MpvPlayer::Initialize` (~L863–L864).
   - `src/mpv_helper_linux.cc`: `HelperApp::handleCommand` (`CMD_INIT` ~L626–L627).
   - `src/linux_helper_client.h`: `LinuxHelperMpvPlayer` ctor & `Initialize` (~L143–L177, L695–L710).
   - `index.js` (~L8–L16), `index.d.ts` (~L39–L46).
2. **Root Cause**
   - Both `index.cc` and `src/mpv_helper_linux.cc` hardcode `"Stremio Enhanced"` for `title` and `audio-client-name`, causing every third-party Electron app using `electron-libmpv` to appear as `"Stremio Enhanced"` in Windows WASAPI Volume Mixer, macOS CoreAudio, and Linux PulseAudio/PipeWire.
3. **Exact Fix**
   - **All Platforms**:
     - Add optional `appName?: string` to `MpvOptions` (`index.d.ts` and `index.js`, defaulting to `"electron-libmpv"`).
     - Store `app_name_ = "electron-libmpv"` in `MpvPlayer` (`index.cc`) and `LinuxHelperMpvPlayer` (`src/linux_helper_client.h`, passed via `CMD_INIT` to `src/mpv_helper_linux.cc`), overriding it when `options.appName` is a non-empty string.
     - Pass `app_name_.c_str()` to `title` and `audio-client-name` before `mpv.conf` is included (so user `mpv.conf` can still override both).
4. **Constraints & Invariants**
   - Fully backwards-compatible (`appName` is optional).
5. **Verification**
   - Build and play audio with default options and with `{ appName: "MyPlayer" }`: verify `getRawProperty("audio-client-name")` returns `"electron-libmpv"` by default and `"MyPlayer"` when configured.

---

## Low

### L1. [DONE] Repair Broken Example Application (`example/index.js` & `example/renderer.js`)

1. **Locations**
   - `example/index.js` (~L25–L74).
   - `example/renderer.js` (~L15–L126).
2. **Root Cause**
   - `example/index.js` calls removed legacy method `player.attach(handle, x, y, width, height)` and passes 4 arguments `(x, y, width, height)` to `player.resize()`, and never calls `player.destroy()` on `window-all-closed`/`before-quit`, so `npm run example` throws immediately.
3. **Exact Fix**
   - **All Platforms (`example/index.js`, `example/renderer.js`)**:
     - Update `example/index.js` to call `player.initialize({ width, height, preferGpu: true })`, handle `onFrame` (calling `player.releaseFrame(frame.slotId, frame.generation)` and forwarding shared texture / software frames to the renderer or demonstrating `sharedTexture.importSharedTexture`), forward 2-arg `player.resize(width, height)`, and call `player.destroy()` on `before-quit` / window close.
     - Update `example/renderer.js` to send `(width, height)` on resize and invoke `mpv-init` instead of `mpv-attach`.
4. **Constraints & Invariants**
   - Do not modify `package.json` dependencies; keep the example working with the installed `electron` version.
5. **Verification**
   - Run `npm run example` on Windows, macOS, or Linux, click Play / Open File, resize window, and close the window cleanly without console exceptions.

---

### L2. [DONE] Remove Unreachable Linux Dead Code in `index.cc` and Fix Duplicated/Stale `README.md`

1. **Locations**
   - `index.cc`: `#elif defined(__linux__)` blocks (~L32–L33, L95–L96, L755–L776) inside `#else` of `#ifdef __linux__` (L1–L13).
   - `README.md`: platform table (~L10), Linux build requirements (~L27), duplicated `## Usage` + `### API Summary` (~L113–L169).
2. **Root Cause**
   - `index.cc` branches on `#ifdef __linux__` at line 1 and compiles `LinuxHelperMpvPlayer` exclusively on Linux; the nested `#elif defined(__linux__)` includes/branches inside the `#else` block are permanently dead code.
   - `README.md` repeats the entire `## Usage` and `### API Summary` sections verbatim (L54–L110 and L113–L169), still claims Linux requires `libegl-dev libgles2-dev libgbm-dev` at build time (no longer true since `src/gpu_backend_linux.h` uses self-contained definitions + `dlopen`), omits the Windows `wgl-d3d11` backend fallback, and does not document that `frame.handle` must be imported synchronously inside `onFrame`.
3. **Exact Fix**
   - **All Platforms (`index.cc`)**:
     - Remove the unreachable `#elif defined(__linux__)` include (~L32–L33), `CreateGpuBackends()` branch (~L95–L96), and `FrameHandleType::LinuxNativePixmap` dispatch branch (~L755–L776) from the `#else` section of `index.cc`.
   - **Documentation (`README.md`)**:
     - Delete the duplicated lines L113–L169.
     - Update Linux build requirements to note headers are bundled/self-contained (only C++17 toolchain + `make` + Python needed at build time; `libgbm`/`libEGL` needed at runtime).
     - Document `wgl-d3d11` fallback on Windows (Electron 44+), optional `appName` / `preferredAdapterVendorId` / `preferredAdapterDeviceId`, and note that `frame.handle` must be imported synchronously inside `onFrame` before returning.
4. **Constraints & Invariants**
   - Do **not** remove `FrameHandleType::LinuxNativePixmap` from `src/gpu_backend.h` (it is actively used by `src/gpu_backend_linux.h` and `src/mpv_helper_linux.cc`).
5. **Verification**
   - Run `npm run build` on Windows, macOS, and Linux to verify clean compilation with zero warnings, and review rendered `README.md`.
