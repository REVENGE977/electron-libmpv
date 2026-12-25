"use strict";

const path = require("path");
const binaryPath = path.join(__dirname, "build", "Release", "electron-libmpv.node");
const { MpvPlayer } = require(binaryPath);

const MAX_SURFACE_DIM = 16384;

function clampDim(val, fallback) {
    if (typeof val !== "number" || !Number.isFinite(val)) return fallback;
    return Math.min(MAX_SURFACE_DIM, Math.max(16, Math.round(val)));
}

class Mpv {
    constructor(options = {}) {
        this.player = new MpvPlayer({
            libmpvPath: options.libmpvPath || "",
            configPath: options.configPath || "",
            appName: (typeof options.appName === "string" && options.appName.length > 0) ? options.appName : "electron-libmpv",
            width: clampDim(options.width, 1280),
            height: clampDim(options.height, 720),
            deferLoad: Boolean(options.deferLoad),
            onEvent: options.onEvent || (() => {}),
            onFrame: options.onFrame || (() => {}),
        });
    }

    _buildInitOpts(options = {}) {
        const initOpts = {
            width: clampDim(options.width, 1280),
            height: clampDim(options.height, 720),
            hdr: Boolean(options.hdr),
            preferGpu: options.preferGpu !== false,
        };
        if (typeof options.preferredAdapterVendorId === "number" && options.preferredAdapterVendorId > 0) {
            initOpts.preferredAdapterVendorId = options.preferredAdapterVendorId >>> 0;
        }
        if (typeof options.preferredAdapterDeviceId === "number" && options.preferredAdapterDeviceId > 0) {
            initOpts.preferredAdapterDeviceId = options.preferredAdapterDeviceId >>> 0;
        }
        return initOpts;
    }

    initialize(options = {}) {
        if (!this.player) return { ok: false, error: "Player destroyed" };
        return this.player.initialize(this._buildInitOpts(options));
    }

    initializeAsync(options = {}) {
        if (!this.player) return Promise.resolve({ ok: false, error: "Player destroyed" });
        const initOpts = this._buildInitOpts(options);
        if (typeof this.player.initializeAsync === "function") {
            return this.player.initializeAsync(initOpts);
        }
        return Promise.resolve(this.player.initialize(initOpts));
    }

    resize(width, height, hdr) {
        if (!this.player) return;
        if (typeof width !== "number" || !Number.isFinite(width) ||
            typeof height !== "number" || !Number.isFinite(height)) {
            return;
        }
        const w = clampDim(width, 16);
        const h = clampDim(height, 16);
        if (typeof hdr === "boolean") {
            this.player.resize(w, h, hdr);
        } else {
            this.player.resize(w, h);
        }
    }

    releaseFrame(slotId, generation) {
        if (!this.player) return;
        if (typeof slotId !== "number" || !Number.isFinite(slotId)) return;
        if (typeof generation === "number" && Number.isFinite(generation)) {
            this.player.releaseFrame(slotId, generation);
        } else {
            this.player.releaseFrame(slotId);
        }
    }

    setRenderEnabled(enabled) {
        if (!this.player || typeof this.player.setRenderEnabled !== "function") return;
        this.player.setRenderEnabled(Boolean(enabled));
    }

    enableSoftwareFallback() {
        return this.player ? this.player.enableSoftwareFallback() : false;
    }

    command(...args) {
        return this.player ? this.player.command(...args.map(a => String(a))) : -1;
    }

    property(name, value) {
        return this.player ? this.player.setProperty(name, value) : -1;
    }

    getRawProperty(name, format = "string") {
        return this.player ? this.player.getProperty(name, format) : null;
    }

    getProperties(specs) {
        if (!this.player || !Array.isArray(specs)) return {};
        if (typeof this.player.getProperties === "function") {
            return this.player.getProperties(specs);
        }
        const out = {};
        for (const spec of specs) {
            if (typeof spec === "string") {
                out[spec] = this.player.getProperty(spec, "string");
            } else if (Array.isArray(spec) && typeof spec[0] === "string") {
                out[spec[0]] = this.player.getProperty(spec[0], spec[1] || "string");
            }
        }
        return out;
    }

    observeProperty(name, format = "string") {
        return this.player ? this.player.observeProperty(name, format) : -1;
    }

    unobserveAll() {
        return this.player ? this.player.unobserveAll() : -1;
    }

    getBackendInfo() {
        return this.player ? this.player.getBackendInfo() : {
            libmpvLoaded: false,
            libmpvPath: "",
            libmpvError: "Player destroyed",
            initialized: false,
            backend: "none",
            sharedTexture: false,
            hdrSupported: false,
            adapterVendorId: 0,
            adapterDeviceId: 0,
            adapterDescription: "",
            crossAdapterBridge: false,
        };
    }

    destroy() {
        if (this.player) {
            this.player.destroy();
            this.player = null;
        }
    }
}

module.exports = Mpv;
