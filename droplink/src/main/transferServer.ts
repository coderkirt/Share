import crypto from "crypto";
import { EventEmitter } from "events";
import fs from "fs";
import { IncomingMessage, ServerResponse } from "http";
import { Transform } from "stream";
import { pipeline } from "stream/promises";
import { WebSocket } from "ws";
import { CHUNK_SIZE_BYTES } from "../shared/constants";
import {
  FileAckMessage,
  FileCommitMessage,
  OfferMessage,
  SignalMessage
} from "../shared/protocol";
import {
  FileManifestItem,
  IncomingOfferPrompt,
  TransferHistoryItem,
  TransferProgress
} from "../shared/types";
import { DestinationPaths, resolveUniqueDestination } from "./files";
import { DropLinkServer, SignalConnectionContext } from "./server";
import { SettingsStore } from "./settings";

interface FileReceiveState {
  manifest: FileManifestItem;
  destinations: DestinationPaths | null;
  uploadDonePromise: Promise<string> | null;
  verified: boolean;
}

interface IncomingTransferSession {
  transferId: string;
  senderId: string;
  senderName: string;
  senderIp: string;
  senderFingerprint: string;
  totalBytes: number;
  bytesCompletedPreviousFiles: number;
  bytesInCurrentFile: number;
  currentFileIndex: number;
  uploadToken: string;
  accepted: boolean;
  finished: boolean;
  cancelled: boolean;
  socket: WebSocket;
  files: Map<number, FileReceiveState>;
  activeUploadReq: IncomingMessage | null;
  activeWriteStream: fs.WriteStream | null;
  startedAt: number;
  lastProgressEmitAt: number;
}

export class TransferServer extends EventEmitter {
  private readonly server: DropLinkServer;
  private readonly store: SettingsStore;
  private readonly sessions = new Map<string, IncomingTransferSession>();
  private readonly socketToTransfer = new Map<WebSocket, string>();
  private pendingOfferId: string | null = null;

  constructor(server: DropLinkServer, store: SettingsStore) {
    super();
    this.server = server;
    this.store = store;

    this.server.setUploadHandler((req, res) => {
      void this.handleUploadRequest(req, res);
    });

    this.server.on("signal-message", (ctx: SignalConnectionContext, msg: SignalMessage) => {
      void this.handleSignalMessage(ctx, msg);
    });

    this.server.on("signal-close", (ctx: SignalConnectionContext) => {
      this.handleSocketClosed(ctx.socket);
    });
  }

  getPendingOffer(): IncomingOfferPrompt | null {
    if (!this.pendingOfferId) {
      return null;
    }
    const session = this.sessions.get(this.pendingOfferId);
    if (!session || session.accepted || session.finished) {
      return null;
    }
    return this.toPrompt(session);
  }

  getActiveTransfer(): TransferProgress | null {
    for (const session of this.sessions.values()) {
      if (session.accepted && !session.finished && !session.cancelled) {
        return this.buildProgress(session, "transferring");
      }
    }
    return null;
  }

  respondToOffer(transferId: string, accepted: boolean, trustSender = false): void {
    const session = this.sessions.get(transferId);
    if (!session || session.finished) {
      return;
    }

    if (this.pendingOfferId === transferId) {
      this.pendingOfferId = null;
    }

    if (!accepted) {
      session.finished = true;
      this.server.sendSignal(session.socket, {
        type: "offer-response",
        transferId,
        accepted: false,
        reason: "Declined by receiver"
      });
      this.recordHistory(session, "declined", false, "Declined by receiver");
      this.cleanupSession(session);
      this.emit("state-changed");
      return;
    }

    if (trustSender && session.senderFingerprint) {
      this.store.addOrUpdateContact({
        id: session.senderId,
        name: session.senderName,
        fingerprint: session.senderFingerprint
      });
    }

    session.accepted = true;
    session.startedAt = Date.now();
    this.server.sendSignal(session.socket, {
      type: "offer-response",
      transferId,
      accepted: true,
      uploadToken: session.uploadToken
    });
    this.emit("transfer-progress", this.buildProgress(session, "transferring"));
    this.emit("state-changed");
  }

  cancelTransfer(transferId: string): void {
    const session = this.sessions.get(transferId);
    if (!session || session.finished) {
      return;
    }

    session.cancelled = true;
    session.finished = true;
    if (this.pendingOfferId === transferId) {
      this.pendingOfferId = null;
    }

    this.server.sendSignal(session.socket, {
      type: "cancel",
      transferId,
      reason: "Cancelled by receiver"
    });

    this.abortActiveStream(session);
    void this.removePartFiles(session);
    this.recordHistory(session, "cancelled", false, "Cancelled by receiver");
    this.cleanupSession(session);
    this.emit("transfer-finished", { transferId, status: "cancelled" });
    this.emit("state-changed");
  }

  private async handleSignalMessage(ctx: SignalConnectionContext, msg: SignalMessage): Promise<void> {
    if (msg.type === "offer") {
      this.handleOffer(ctx, msg);
      return;
    }

    if (msg.type === "file-commit") {
      await this.handleFileCommit(msg);
      return;
    }

    if (msg.type === "cancel") {
      const session = this.sessions.get(msg.transferId);
      if (session && !session.finished) {
        session.cancelled = true;
        session.finished = true;
        if (this.pendingOfferId === msg.transferId) {
          this.pendingOfferId = null;
        }
        this.abortActiveStream(session);
        await this.removePartFiles(session);
        this.recordHistory(session, "cancelled", false, msg.reason || "Cancelled by sender");
        this.cleanupSession(session);
        this.emit("transfer-finished", { transferId: msg.transferId, status: "cancelled" });
        this.emit("state-changed");
      }
      return;
    }

    if (msg.type === "complete") {
      await this.handleComplete(msg.transferId);
    }
  }

  private handleOffer(ctx: SignalConnectionContext, offer: OfferMessage): void {
    const settings = this.store.getSettings();

    if (settings.receivingMode === "off") {
      this.server.sendSignal(ctx.socket, {
        type: "offer-response",
        transferId: offer.transferId,
        accepted: false,
        reason: "Receiver is turned off"
      });
      return;
    }

    const isTrusted = this.store.isTrustedContact(offer.senderId, offer.senderFingerprint);
    if (settings.receivingMode === "contacts" && !isTrusted) {
      this.server.sendSignal(ctx.socket, {
        type: "offer-response",
        transferId: offer.transferId,
        accepted: false,
        reason: "Contacts only mode: sender is not trusted"
      });
      return;
    }

    if (this.pendingOfferId || this.getActiveTransfer()) {
      this.server.sendSignal(ctx.socket, {
        type: "offer-response",
        transferId: offer.transferId,
        accepted: false,
        reason: "Receiver is busy with another transfer"
      });
      return;
    }

    if (!Array.isArray(offer.files) || offer.files.length === 0) {
      this.server.sendSignal(ctx.socket, {
        type: "offer-response",
        transferId: offer.transferId,
        accepted: false,
        reason: "Empty file manifest"
      });
      return;
    }

    const filesMap = new Map<number, FileReceiveState>();
    for (const item of offer.files) {
      filesMap.set(item.index, {
        manifest: item,
        destinations: null,
        uploadDonePromise: null,
        verified: false
      });
    }

    const session: IncomingTransferSession = {
      transferId: offer.transferId,
      senderId: offer.senderId,
      senderName: offer.senderName || "Unknown PC",
      senderIp: ctx.remoteIp,
      senderFingerprint: offer.senderFingerprint || "",
      totalBytes: offer.totalBytes,
      bytesCompletedPreviousFiles: 0,
      bytesInCurrentFile: 0,
      currentFileIndex: 0,
      uploadToken: crypto.randomBytes(24).toString("hex"),
      accepted: false,
      finished: false,
      cancelled: false,
      socket: ctx.socket,
      files: filesMap,
      activeUploadReq: null,
      activeWriteStream: null,
      startedAt: Date.now(),
      lastProgressEmitAt: 0
    };

    this.sessions.set(offer.transferId, session);
    this.socketToTransfer.set(ctx.socket, offer.transferId);
    this.pendingOfferId = offer.transferId;

    this.server.clearFirewallWarning();
    const prompt = this.toPrompt(session);
    this.emit("incoming-offer", prompt);
    this.emit("state-changed");
  }

  private async handleUploadRequest(req: IncomingMessage, res: ServerResponse): Promise<void> {
    const transferId = this.headerString(req, "x-droplink-transfer");
    const indexStr = this.headerString(req, "x-droplink-index");
    const token = this.headerString(req, "x-droplink-token");
    const fileIndex = Number(indexStr);

    const session = this.sessions.get(transferId);
    if (
      !session ||
      !session.accepted ||
      session.finished ||
      session.cancelled ||
      token !== session.uploadToken ||
      !Number.isInteger(fileIndex)
    ) {
      res.writeHead(403);
      res.end("Forbidden");
      return;
    }

    const fileState = session.files.get(fileIndex);
    if (!fileState) {
      res.writeHead(404);
      res.end("Unknown file index");
      return;
    }

    const dest = await resolveUniqueDestination(
      this.store.getSettings().downloadDir,
      fileState.manifest.relativePath
    );
    if (!dest) {
      res.writeHead(400);
      res.end("Invalid file path");
      return;
    }

    fileState.destinations = dest;
    session.currentFileIndex = fileIndex;
    session.bytesInCurrentFile = 0;

    const hash = crypto.createHash("sha256");
    const writeStream = fs.createWriteStream(dest.partPath, {
      highWaterMark: CHUNK_SIZE_BYTES
    });

    session.activeUploadReq = req;
    session.activeWriteStream = writeStream;

    const hashTransform = new Transform({
      transform(chunk: Buffer, _encoding, callback) {
        hash.update(chunk);
        session.bytesInCurrentFile += chunk.length;
        callback(null, chunk);
      }
    });

    const progressTimer = setInterval(() => {
      if (!session.finished && !session.cancelled) {
        this.emit("transfer-progress", this.buildProgress(session, "transferring"));
      }
    }, 100);

    const uploadPromise = (async (): Promise<string> => {
      try {
        await pipeline(req, hashTransform, writeStream);
        return hash.digest("hex");
      } finally {
        clearInterval(progressTimer);
        session.activeUploadReq = null;
        session.activeWriteStream = null;
      }
    })();

    fileState.uploadDonePromise = uploadPromise;

    try {
      await uploadPromise;
      if (session.cancelled || session.finished) {
        await fs.promises.unlink(dest.partPath).catch(() => undefined);
        res.writeHead(499);
        res.end("Cancelled");
        return;
      }
      session.bytesCompletedPreviousFiles += fileState.manifest.size;
      session.bytesInCurrentFile = 0;
      this.emit("transfer-progress", this.buildProgress(session, "transferring"));
      res.writeHead(200);
      res.end("Uploaded");
    } catch (err) {
      await fs.promises.unlink(dest.partPath).catch(() => undefined);
      if (!res.headersSent) {
        res.writeHead(500);
        res.end(err instanceof Error ? err.message : "Upload failed");
      }
    }
  }

  private async handleFileCommit(msg: FileCommitMessage): Promise<void> {
    const session = this.sessions.get(msg.transferId);
    if (!session || session.finished || session.cancelled) {
      return;
    }

    const fileState = session.files.get(msg.index);
    if (!fileState || !fileState.uploadDonePromise || !fileState.destinations) {
      const ack: FileAckMessage = {
        type: "file-ack",
        transferId: msg.transferId,
        index: msg.index,
        verified: false,
        error: "File upload missing"
      };
      this.server.sendSignal(session.socket, ack);
      return;
    }

    try {
      const computedSha = await fileState.uploadDonePromise;
      if (computedSha.toLowerCase() !== msg.sha256.toLowerCase()) {
        await fs.promises.unlink(fileState.destinations.partPath).catch(() => undefined);
        this.server.sendSignal(session.socket, {
          type: "file-ack",
          transferId: msg.transferId,
          index: msg.index,
          verified: false,
          error: "Checksum mismatch"
        });
        session.finished = true;
        this.recordHistory(session, "failed", false, "Checksum mismatch");
        this.cleanupSession(session);
        this.emit("transfer-finished", { transferId: session.transferId, status: "failed" });
        this.emit("state-changed");
        return;
      }

      await fs.promises.rename(
        fileState.destinations.partPath,
        fileState.destinations.finalPath
      );
      fileState.verified = true;

      this.server.sendSignal(session.socket, {
        type: "file-ack",
        transferId: msg.transferId,
        index: msg.index,
        verified: true
      });
    } catch (err) {
      await fs.promises.unlink(fileState.destinations.partPath).catch(() => undefined);
      const errMsg = err instanceof Error ? err.message : "Verification error";
      this.server.sendSignal(session.socket, {
        type: "file-ack",
        transferId: msg.transferId,
        index: msg.index,
        verified: false,
        error: errMsg
      });
    }
  }

  private async handleComplete(transferId: string): Promise<void> {
    const session = this.sessions.get(transferId);
    if (!session || session.finished || session.cancelled) {
      return;
    }

    const allVerified = Array.from(session.files.values()).every((f) => f.verified);
    session.finished = true;

    if (allVerified) {
      this.emit("transfer-progress", this.buildProgress(session, "completed"));
      this.recordHistory(session, "completed", true);
      this.emit("transfer-finished", { transferId, status: "completed" });
    } else {
      await this.removePartFiles(session);
      this.recordHistory(session, "failed", false, "Incomplete transfer");
      this.emit("transfer-finished", { transferId, status: "failed" });
    }

    this.cleanupSession(session);
    this.emit("state-changed");
  }

  private handleSocketClosed(socket: WebSocket): void {
    const transferId = this.socketToTransfer.get(socket);
    this.socketToTransfer.delete(socket);
    if (!transferId) {
      return;
    }

    const session = this.sessions.get(transferId);
    if (!session || session.finished) {
      return;
    }

    session.finished = true;
    if (this.pendingOfferId === transferId) {
      this.pendingOfferId = null;
    }

    this.abortActiveStream(session);
    void this.removePartFiles(session);

    const status = session.accepted ? "failed" : "cancelled";
    const reason = session.accepted ? "Sender disconnected" : "Offer withdrawn";
    this.recordHistory(session, status, false, reason);
    this.cleanupSession(session);
    this.emit("transfer-finished", { transferId, status });
    this.emit("state-changed");
  }

  private abortActiveStream(session: IncomingTransferSession): void {
    if (session.activeUploadReq) {
      session.activeUploadReq.destroy(new Error("Transfer aborted"));
      session.activeUploadReq = null;
    }
    if (session.activeWriteStream) {
      session.activeWriteStream.destroy();
      session.activeWriteStream = null;
    }
  }

  private async removePartFiles(session: IncomingTransferSession): Promise<void> {
    for (const fileState of session.files.values()) {
      if (fileState.destinations) {
        await fs.promises.unlink(fileState.destinations.partPath).catch(() => undefined);
      }
    }
  }

  private cleanupSession(session: IncomingTransferSession): void {
    this.sessions.delete(session.transferId);
    this.socketToTransfer.delete(session.socket);
  }

  private recordHistory(
    session: IncomingTransferSession,
    status: TransferHistoryItem["status"],
    verified: boolean,
    error?: string
  ): void {
    const firstFile = session.files.get(0)?.manifest.relativePath || "Files";
    const item: TransferHistoryItem = {
      id: session.transferId,
      direction: "receive",
      peerName: session.senderName,
      peerId: session.senderId,
      fileName:
        session.files.size > 1 ? `${firstFile} (+${session.files.size - 1} more)` : firstFile,
      fileCount: session.files.size,
      totalBytes: session.totalBytes,
      status,
      verified,
      timestamp: Date.now(),
      savedDir: this.store.getSettings().downloadDir,
      error
    };
    this.store.addHistoryItem(item);
  }

  private toPrompt(session: IncomingTransferSession): IncomingOfferPrompt {
    const files: FileManifestItem[] = [];
    for (const fileState of session.files.values()) {
      files.push(fileState.manifest);
    }
    files.sort((a, b) => a.index - b.index);

    return {
      transferId: session.transferId,
      senderId: session.senderId,
      senderName: session.senderName,
      senderIp: session.senderIp,
      senderFingerprint: session.senderFingerprint,
      totalBytes: session.totalBytes,
      files,
      isTrustedContact: this.store.isTrustedContact(
        session.senderId,
        session.senderFingerprint
      )
    };
  }

  private buildProgress(
    session: IncomingTransferSession,
    status: TransferProgress["status"]
  ): TransferProgress {
    const totalDone = Math.min(
      session.totalBytes,
      session.bytesCompletedPreviousFiles + session.bytesInCurrentFile
    );
    const elapsedSec = Math.max(0.05, (Date.now() - session.startedAt) / 1000);
    const speed = totalDone / elapsedSec;
    const remaining = Math.max(0, session.totalBytes - totalDone);
    const eta = speed > 0 ? remaining / speed : 0;
    const currentFile = session.files.get(session.currentFileIndex)?.manifest.relativePath || "";

    return {
      transferId: session.transferId,
      direction: "receive",
      peerId: session.senderId,
      peerName: session.senderName,
      fileName: currentFile,
      fileIndex: session.currentFileIndex,
      fileCount: session.files.size,
      bytesTransferred: status === "completed" ? session.totalBytes : totalDone,
      totalBytes: session.totalBytes,
      speedBytesPerSec: speed,
      etaSeconds: eta,
      status
    };
  }

  private headerString(req: IncomingMessage, key: string): string {
    const value = req.headers[key];
    if (typeof value === "string") {
      return value;
    }
    if (Array.isArray(value) && value.length > 0) {
      return value[0];
    }
    return "";
  }
}
