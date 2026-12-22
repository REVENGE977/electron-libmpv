const { app, BrowserWindow, ipcMain, sharedTexture } = require("electron");
const path = require("path");

const Mpv = require("../index.js");

let mainWindow;
let player;

app.commandLine.appendSwitch('use-angle', 'd3d11');
app.commandLine.appendSwitch('ignore-gpu-blocklist');
app.commandLine.appendSwitch('enable-zero-copy');
app.commandLine.appendSwitch('enable-gpu-rasterization');
app.commandLine.appendSwitch('enable-accelerated-video-decode');

function createWindow() {
	mainWindow = new BrowserWindow({
		width: 1200,
		height: 800,
		webPreferences: {
			nodeIntegration: true,
			contextIsolation: false
		}
	});

	player = new Mpv({
		onEvent: (evt) => {
			if (mainWindow && !mainWindow.isDestroyed()) {
				mainWindow.webContents.send("mpv-event", evt);
			}
		},
		onFrame: (frame) => {
			try {
				if (frame.kind === "sharedTexture" && frame.handle && sharedTexture && typeof sharedTexture.importSharedTexture === "function") {
					// Synchronously import frame.handle inside onFrame before releasing the slot.
					const imported = sharedTexture.importSharedTexture({
						textureInfo: {
							pixelFormat: frame.pixelFormat,
							codedSize: { width: frame.width, height: frame.height },
							handle: frame.handle,
						},
					});
					if (imported && typeof imported.release === "function") {
						imported.release();
					}
				}
			} catch (_) {
				// Ignore import errors in the minimal example host.
			} finally {
				player.releaseFrame(frame.slotId, frame.generation);
			}
		}
	});

	ipcMain.on("mpv-init", (event, width, height) => {
		const w = Math.max(16, Math.round(Number(width) || 1280));
		const h = Math.max(16, Math.round(Number(height) || 720));
		event.returnValue = player.initialize({ width: w, height: h, preferGpu: true });
	});

	ipcMain.on("mpv-resize", (event, width, height) => {
		player.resize(Number(width), Number(height));
	});

	ipcMain.on("mpv-command", (event, ...args) => {
		player.command(...args);
	});

	ipcMain.on("mpv-set-property", (event, name, value) => {
		player.property(name, value);
	});

	ipcMain.on("mpv-get-property", (event, name) => {
		event.returnValue = player.getRawProperty(name);
	});

	ipcMain.handle("show-open-dialog", async () => {
		const { dialog } = require("electron");
		return dialog.showOpenDialog(mainWindow, {
			properties: ["openFile"],
			filters: [
				{ name: "Video Files", extensions: ["mp4", "mkv", "avi", "mov", "webm"] },
				{ name: "All Files", extensions: ["*"] }
			]
		});
	});

	mainWindow.on("closed", () => {
		if (player) {
			player.destroy();
			player = null;
		}
		mainWindow = null;
	});

	mainWindow.loadFile(path.join(__dirname, "index.html"));
}

app.whenReady().then(createWindow);

app.on("before-quit", () => {
	if (player) {
		player.destroy();
		player = null;
	}
});

app.on("window-all-closed", () => {
	if (process.platform !== "darwin") app.quit();
});