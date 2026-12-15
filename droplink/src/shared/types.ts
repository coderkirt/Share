export type ReceivingMode = "off" | "contacts" | "everyone";

export interface PeerDevice {
  id: string;
  name: string;
  host: string;
  ip: string;
  port: number;
  fingerprint: string;
  receivingMode: ReceivingMode;
  platform: string;
  lastSeen: number;
}

export interface TrustedContact {
  id: string;
  name: string;
  fingerprint: string;
  addedAt: number;
}

export interface FileManifestItem {
  index: number;
  relativePath: string;
  size: number;
}

export interface IncomingOfferPrompt {
  transferId: string;
  senderId: string;
  senderName: string;
  senderIp: string;
  senderFingerprint: string;
  totalBytes: number;
  files: FileManifestItem[];
  isTrustedContact: boolean;
}

export type TransferDirection = "send" | "receive";
export type TransferStatus =
  | "pending"
  | "transferring"
  | "completed"
  | "declined"
  | "cancelled"
  | "failed";

export interface TransferProgress {
  transferId: string;
  direction: TransferDirection;
  peerId: string;
  peerName: string;
  fileName: string;
  fileIndex: number;
  fileCount: number;
  bytesTransferred: number;
  totalBytes: number;
  speedBytesPerSec: number;
  etaSeconds: number;
  status: TransferStatus;
  error?: string;
}

export interface TransferHistoryItem {
  id: string;
  direction: TransferDirection;
  peerName: string;
  peerId: string;
  fileName: string;
  fileCount: number;
  totalBytes: number;
  status: TransferStatus;
  verified: boolean;
  timestamp: number;
  savedDir?: string;
  error?: string;
}

export interface AppSettings {
  deviceId: string;
  deviceName: string;
  receivingMode: ReceivingMode;
  downloadDir: string;
}

export interface FirewallStatus {
  hasIssue: boolean;
  message: string;
  port: number;
}

export interface SendFilesRequest {
  peerId: string;
  filePaths: string[];
}

export interface RespondOfferRequest {
  transferId: string;
  accepted: boolean;
  trustSender?: boolean;
}

export interface TransferFinishedSummary {
  transferId: string;
  status: TransferStatus;
  error?: string;
}

export interface DropLinkApi {
  getState: () => Promise<AppStateSnapshot>;
  updateSettings: (patch: Partial<AppSettings>) => Promise<AppSettings>;
  refreshDiscovery: () => Promise<void>;
  pickFiles: () => Promise<string[]>;
  pickFolder: () => Promise<string[]>;
  pickDownloadDir: () => Promise<string | null>;
  openFolder: (dirPath?: string) => Promise<void>;
  sendFiles: (req: SendFilesRequest) => Promise<void>;
  respondOffer: (req: RespondOfferRequest) => Promise<void>;
  cancelTransfer: (transferId: string) => Promise<void>;
  removeContact: (contactId: string) => Promise<TrustedContact[]>;
  clearHistory: () => Promise<void>;
  getPathForFile: (file: File) => string;
  onStateUpdated: (cb: (state: AppStateSnapshot) => void) => () => void;
  onIncomingOffer: (cb: (offer: IncomingOfferPrompt) => void) => () => void;
  onTransferProgress: (cb: (progress: TransferProgress) => void) => () => void;
  onTransferFinished: (cb: (summary: TransferFinishedSummary) => void) => () => void;
  onFirewallWarning: (cb: (warning: FirewallStatus) => void) => () => void;
}

export interface AppStateSnapshot {
  settings: AppSettings;
  localPort: number;
  localIp: string;
  localFingerprint: string;
  peers: PeerDevice[];
  contacts: TrustedContact[];
  history: TransferHistoryItem[];
  activeTransfer: TransferProgress | null;
  pendingOffer: IncomingOfferPrompt | null;
  firewall: FirewallStatus;
}
