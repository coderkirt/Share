import { contextBridge, ipcRenderer, webUtils } from "electron";
import type { IPC_CHANNELS as SharedChannels } from "../shared/constants";
import type {
  AppSettings,
  AppStateSnapshot,
  DropLinkApi,
  FirewallStatus,
  IncomingOfferPrompt,
  RespondOfferRequest,
  SendFilesRequest,
  TransferFinishedSummary,
  TransferProgress,
  TrustedContact
} from "../shared/types";

const IPC_CHANNELS: typeof SharedChannels = {
  GET_STATE: "droplink:get-state",
  UPDATE_SETTINGS: "droplink:update-settings",
  REFRESH_DISCOVERY: "droplink:refresh-discovery",
  PICK_FILES: "droplink:pick-files",
  PICK_FOLDER: "droplink:pick-folder",
  PICK_DOWNLOAD_DIR: "droplink:pick-download-dir",
  OPEN_FOLDER: "droplink:open-folder",
  SEND_FILES: "droplink:send-files",
  RESPOND_OFFER: "droplink:respond-offer",
  CANCEL_TRANSFER: "droplink:cancel-transfer",
  REMOVE_CONTACT: "droplink:remove-contact",
  TRUST_CONTACT: "droplink:trust-contact",
  CLEAR_HISTORY: "droplink:clear-history",
  STATE_UPDATED: "droplink:state-updated",
  INCOMING_OFFER: "droplink:incoming-offer",
  TRANSFER_PROGRESS: "droplink:transfer-progress",
  TRANSFER_FINISHED: "droplink:transfer-finished",
  FIREWALL_WARNING: "droplink:firewall-warning"
};

const api: DropLinkApi = {
  getState: (): Promise<AppStateSnapshot> => ipcRenderer.invoke(IPC_CHANNELS.GET_STATE),
  updateSettings: (patch: Partial<AppSettings>): Promise<AppSettings> =>
    ipcRenderer.invoke(IPC_CHANNELS.UPDATE_SETTINGS, patch),
  refreshDiscovery: (): Promise<void> => ipcRenderer.invoke(IPC_CHANNELS.REFRESH_DISCOVERY),
  pickFiles: (): Promise<string[]> => ipcRenderer.invoke(IPC_CHANNELS.PICK_FILES),
  pickFolder: (): Promise<string[]> => ipcRenderer.invoke(IPC_CHANNELS.PICK_FOLDER),
  pickDownloadDir: (): Promise<string | null> => ipcRenderer.invoke(IPC_CHANNELS.PICK_DOWNLOAD_DIR),
  openFolder: (dirPath?: string): Promise<void> =>
    ipcRenderer.invoke(IPC_CHANNELS.OPEN_FOLDER, dirPath),
  sendFiles: (req: SendFilesRequest): Promise<void> =>
    ipcRenderer.invoke(IPC_CHANNELS.SEND_FILES, req),
  respondOffer: (req: RespondOfferRequest): Promise<void> =>
    ipcRenderer.invoke(IPC_CHANNELS.RESPOND_OFFER, req),
  cancelTransfer: (transferId: string): Promise<void> =>
    ipcRenderer.invoke(IPC_CHANNELS.CANCEL_TRANSFER, transferId),
  removeContact: (contactId: string): Promise<TrustedContact[]> =>
    ipcRenderer.invoke(IPC_CHANNELS.REMOVE_CONTACT, contactId),
  clearHistory: (): Promise<void> => ipcRenderer.invoke(IPC_CHANNELS.CLEAR_HISTORY),
  getPathForFile: (file: File): string => webUtils.getPathForFile(file),

  onStateUpdated: (cb: (state: AppStateSnapshot) => void): (() => void) => {
    const listener = (_event: Electron.IpcRendererEvent, state: AppStateSnapshot) => cb(state);
    ipcRenderer.on(IPC_CHANNELS.STATE_UPDATED, listener);
    return () => ipcRenderer.removeListener(IPC_CHANNELS.STATE_UPDATED, listener);
  },

  onIncomingOffer: (cb: (offer: IncomingOfferPrompt) => void): (() => void) => {
    const listener = (_event: Electron.IpcRendererEvent, offer: IncomingOfferPrompt) => cb(offer);
    ipcRenderer.on(IPC_CHANNELS.INCOMING_OFFER, listener);
    return () => ipcRenderer.removeListener(IPC_CHANNELS.INCOMING_OFFER, listener);
  },

  onTransferProgress: (cb: (progress: TransferProgress) => void): (() => void) => {
    const listener = (_event: Electron.IpcRendererEvent, progress: TransferProgress) =>
      cb(progress);
    ipcRenderer.on(IPC_CHANNELS.TRANSFER_PROGRESS, listener);
    return () => ipcRenderer.removeListener(IPC_CHANNELS.TRANSFER_PROGRESS, listener);
  },

  onTransferFinished: (cb: (summary: TransferFinishedSummary) => void): (() => void) => {
    const listener = (_event: Electron.IpcRendererEvent, summary: TransferFinishedSummary) =>
      cb(summary);
    ipcRenderer.on(IPC_CHANNELS.TRANSFER_FINISHED, listener);
    return () => ipcRenderer.removeListener(IPC_CHANNELS.TRANSFER_FINISHED, listener);
  },

  onFirewallWarning: (cb: (warning: FirewallStatus) => void): (() => void) => {
    const listener = (_event: Electron.IpcRendererEvent, warning: FirewallStatus) => cb(warning);
    ipcRenderer.on(IPC_CHANNELS.FIREWALL_WARNING, listener);
    return () => ipcRenderer.removeListener(IPC_CHANNELS.FIREWALL_WARNING, listener);
  }
};

contextBridge.exposeInMainWorld("droplink", api);
