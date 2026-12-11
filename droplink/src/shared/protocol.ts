import { FileManifestItem } from "./types";

export interface HelloMessage {
  type: "hello";
  deviceId: string;
  deviceName: string;
  fingerprint: string;
}

export interface OfferMessage {
  type: "offer";
  transferId: string;
  senderId: string;
  senderName: string;
  senderFingerprint: string;
  totalBytes: number;
  files: FileManifestItem[];
}

export interface OfferResponseMessage {
  type: "offer-response";
  transferId: string;
  accepted: boolean;
  uploadToken?: string;
  reason?: string;
}

export interface FileCommitMessage {
  type: "file-commit";
  transferId: string;
  index: number;
  sha256: string;
}

export interface FileAckMessage {
  type: "file-ack";
  transferId: string;
  index: number;
  verified: boolean;
  error?: string;
}

export interface CancelMessage {
  type: "cancel";
  transferId: string;
  reason: string;
}

export interface CompleteMessage {
  type: "complete";
  transferId: string;
}

export type SignalMessage =
  | HelloMessage
  | OfferMessage
  | OfferResponseMessage
  | FileCommitMessage
  | FileAckMessage
  | CancelMessage
  | CompleteMessage;

export function parseSignalMessage(raw: string): SignalMessage | null {
  try {
    const parsed = JSON.parse(raw) as Partial<SignalMessage>;
    if (!parsed || typeof parsed.type !== "string") {
      return null;
    }
    return parsed as SignalMessage;
  } catch {
    return null;
  }
}
