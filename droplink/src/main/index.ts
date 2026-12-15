import { app, BrowserWindow, dialog, ipcMain, shell } from "electron";
import path from "path";
import { IPC_CHANNELS } from "../shared/constants";
import {
  AppSettings,
  AppStateSnapshot,
  IncomingOfferPrompt,
  RespondOfferRequest,
  SendFilesRequest,
  TransferProgress
} from "../shared/types";
import { DeviceCertificate, loadOrCreateCertificate } from "./cert";
import { DiscoveryManager, getPrimaryLocalIpv4 } from "./discovery";
import { DropLinkServer } from "./server";
import { SettingsStore } from "./settings";
import { TransferClient } from "./transferClient";
import { TransferServer } from "./transferServer";

interface LaunchArgs {
  port: number;
  userDataDir?: string;
  deviceName?: string;
}

function parseLaunchArgs(argv: string[]): LaunchArgs {
  let port = Number(process.env.DROPLINK_PORT || 0);
  let userDataDir = process.env.DROPLINK_USER_DATA_DIR || undefined;
  let deviceName = process.env.DROPLINK_NAME || undefined;

  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg.startsWith("--port=")) {
      port = Number(arg.slice("--port=".length));
    } else if (arg === "--port" && argv[i + 1]) {
      port = Number(argv[++i]);
    } else if (arg.startsWith("--user-data-dir=")) {
      userDataDir = arg.slice("--user-data-dir=".length);
    } else if (arg.startsWith("--name=")) {
      deviceName = arg.slice("--name=".length);
    } else if (arg === "--name" && argv[i + 1]) {
      deviceName = argv[++i];
    }
  }

  return {
    port: Number.isFinite(port) && port >= 0 ? port : 0,
    userDataDir,
    deviceName
  };
}

const launchArgs = parseLaunchArgs(process.argv);
if (launchArgs.userDataDir) {
  app.setPath("userData", path.resolve(launchArgs.userDataDir));
}

let mainWindow: BrowserWindow | null = null;
let store: SettingsStore;
let cert: DeviceCertificate;
let server: DropLinkServer;
let discovery: DiscoveryManager;
let transferServer: TransferServer;
let transferClient: TransferClient;

function getActiveTransfer(): TransferProgress | null {
  return transferClient.getActiveTransfer() || transferServer.getActiveTransfer();
}

function getSnapshot(): AppStateSnapshot {
  return {
    settings: store.getSettings(),
    localPort: server.getPort(),
    localIp: getPrimaryLocalIpv4(),
    localFingerprint: cert.fingerprint,
    peers: discovery.getPeers(),
    contacts: store.getContacts(),
    history: store.getHistory(),
    activeTransfer: getActiveTransfer(),
    pendingOffer: transferServer.getPendingOffer(),
    firewall: server.getFirewallStatus()
  };
}

function broadcastState(): void {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send(IPC_CHANNELS.STATE_UPDATED, getSnapshot());
  }
}

function sendToRenderer(channel: string, payload: unknown): void {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send(channel, payload);
  }
}

function showAndFocusWindow(): void {
  if (!mainWindow || mainWindow.isDestroyed()) {
    return;
  }
  if (mainWindow.isMinimized()) {
    mainWindow.restore();
  }
  if (!mainWindow.isVisible()) {
    mainWindow.show();
  }
  mainWindow.focus();
}

function createWindow(): void {
  mainWindow = new BrowserWindow({
    width: 980,
    height: 680,
    minWidth: 800,
    minHeight: 560,
    title: "DropLink",
    webPreferences: {
      preload: path.join(__dirname, "preload.js"),
      contextIsolation: true,
      nodeIntegration: false
    }
  });

  if (process.env.NODE_ENV === "development") {
    void mainWindow.loadURL("http://localhost:5173");
  } else {
    void mainWindow.loadFile(path.join(__dirname, "../../renderer/index.html"));
  }

  mainWindow.on("closed", () => {
    mainWindow = null;
  });
}

function registerIpc(): void {
  ipcMain.handle(IPC_CHANNELS.GET_STATE, () => getSnapshot());

  ipcMain.handle(IPC_CHANNELS.UPDATE_SETTINGS, (_event, patch: Partial<AppSettings>) => {
    const updated = store.updateSettings(patch);
    discovery.updateMeta({
      deviceName: updated.deviceName,
      receivingMode: updated.receivingMode
    });
    broadcastState();
    return updated;
  });

  ipcMain.handle(IPC_CHANNELS.REFRESH_DISCOVERY, () => {
    discovery.refresh();
  });

  ipcMain.handle(IPC_CHANNELS.PICK_FILES, async () => {
    if (!mainWindow) {
      return [];
    }
    const result = await dialog.showOpenDialog(mainWindow, {
      properties: ["openFile", "multiSelections"]
    });
    return result.canceled ? [] : result.filePaths;
  });

  ipcMain.handle(IPC_CHANNELS.PICK_FOLDER, async () => {
    if (!mainWindow) {
      return [];
    }
    const result = await dialog.showOpenDialog(mainWindow, {
      properties: ["openDirectory", "multiSelections"]
    });
    return result.canceled ? [] : result.filePaths;
  });

  ipcMain.handle(IPC_CHANNELS.PICK_DOWNLOAD_DIR, async () => {
    if (!mainWindow) {
      return null;
    }
    const result = await dialog.showOpenDialog(mainWindow, {
      properties: ["openDirectory", "createDirectory"]
    });
    if (result.canceled || result.filePaths.length === 0) {
      return null;
    }
    const updated = store.updateSettings({ downloadDir: result.filePaths[0] });
    broadcastState();
    return updated.downloadDir;
  });

  ipcMain.handle(IPC_CHANNELS.OPEN_FOLDER, async (_event, targetDir?: string) => {
    const dir = targetDir || store.getSettings().downloadDir;
    await shell.openPath(dir);
  });

  ipcMain.handle(IPC_CHANNELS.SEND_FILES, async (_event, req: SendFilesRequest) => {
    const peer = discovery.getPeers().find((p) => p.id === req.peerId);
    if (!peer) {
      throw new Error("Target device is no longer visible on the network");
    }
    await transferClient.sendFiles(peer, req.filePaths);
  });

  ipcMain.handle(IPC_CHANNELS.RESPOND_OFFER, (_event, req: RespondOfferRequest) => {
    transferServer.respondToOffer(req.transferId, req.accepted, Boolean(req.trustSender));
  });

  ipcMain.handle(IPC_CHANNELS.CANCEL_TRANSFER, (_event, transferId: string) => {
    transferClient.cancelTransfer(transferId);
    transferServer.cancelTransfer(transferId);
  });

  ipcMain.handle(IPC_CHANNELS.CLEAR_HISTORY, () => {
    store.clearHistory();
    broadcastState();
  });

  ipcMain.handle(IPC_CHANNELS.REMOVE_CONTACT, (_event, contactId: string) => {
    const contacts = store.removeContact(contactId);
    broadcastState();
    return contacts;
  });
}

async function bootstrap(): Promise<void> {
  store = new SettingsStore(launchArgs.userDataDir);
  if (launchArgs.deviceName) {
    store.updateSettings({ deviceName: launchArgs.deviceName });
  }

  cert = loadOrCreateCertificate(launchArgs.userDataDir);
  server = new DropLinkServer(cert, launchArgs.port);
  transferServer = new TransferServer(server, store);
  transferClient = new TransferClient(store, cert);

  const settings = store.getSettings();
  discovery = new DiscoveryManager({
    deviceId: settings.deviceId,
    deviceName: settings.deviceName,
    receivingMode: settings.receivingMode,
    fingerprint: cert.fingerprint,
    port: 0
  });

  discovery.on("peers-changed", () => broadcastState());
  discovery.on("error", (errMsg: string) => {
    server.reportReceiveFailure(`mDNS discovery error: ${errMsg}`);
    broadcastState();
  });

  server.on("firewall-warning", (warning) => {
    sendToRenderer(IPC_CHANNELS.FIREWALL_WARNING, warning);
    broadcastState();
  });

  transferServer.on("incoming-offer", (offer: IncomingOfferPrompt) => {
    showAndFocusWindow();
    sendToRenderer(IPC_CHANNELS.INCOMING_OFFER, offer);
  });
  transferServer.on("transfer-progress", (progress: TransferProgress) => {
    sendToRenderer(IPC_CHANNELS.TRANSFER_PROGRESS, progress);
  });
  transferServer.on("transfer-finished", (summary) => {
    sendToRenderer(IPC_CHANNELS.TRANSFER_FINISHED, summary);
  });
  transferServer.on("state-changed", () => broadcastState());

  transferClient.on("transfer-progress", (progress: TransferProgress) => {
    sendToRenderer(IPC_CHANNELS.TRANSFER_PROGRESS, progress);
  });
  transferClient.on("transfer-finished", (summary) => {
    sendToRenderer(IPC_CHANNELS.TRANSFER_FINISHED, summary);
  });
  transferClient.on("state-changed", () => broadcastState());

  registerIpc();
  createWindow();

  try {
    const port = await server.start();
    discovery.updateMeta({ port });
    discovery.start();
    broadcastState();
  } catch {
    broadcastState();
  }
}

void app.whenReady().then(bootstrap);

app.on("window-all-closed", () => {
  discovery?.stop();
  server?.stop();
  if (process.platform !== "darwin") {
    app.quit();
  }
});
