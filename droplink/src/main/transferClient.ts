import crypto from "crypto";
import { EventEmitter } from "events";
import fs from "fs";
import https from "https";
import { Transform } from "stream";
import { pipeline } from "stream/promises";
import tls from "tls";
import WebSocket, { RawData } from "ws";
import { CHUNK_SIZE_BYTES } from "../shared/constants";
import {
  FileAckMessage,
  OfferResponseMessage,
  parseSignalMessage,
  SignalMessage
} from "../shared/protocol";
import {
  PeerDevice,
  TransferHistoryItem,
  TransferProgress
} from "../shared/types";
import { DeviceCertificate } from "./cert";
import { buildFileManifest, LocalFileEntry } from "./files";
import { SettingsStore } from "./settings";

interface ActiveClientTransfer {
  transferId: string;
  peer: PeerDevice;
  files: LocalFileEntry[];
  totalBytes: number;
  bytesSentPreviousFiles: number;
  bytesInCurrentFile: number;
  currentFileIndex: number;
  startedAt: number;
  cancelled: boolean;
  socket: WebSocket | null;
  abortController: AbortController;
}

export class TransferClient extends EventEmitter {
  private readonly store: SettingsStore;
  private readonly cert: DeviceCertificate;
  private activeTransfer: ActiveClientTransfer | null = null;

  constructor(store: SettingsStore, cert: DeviceCertificate) {
    super();
    this.store = store;
    this.cert = cert;
  }

  getActiveTransfer(): TransferProgress | null {
    if (!this.activeTransfer) {
      return null;
    }
    return this.buildProgress(this.activeTransfer, "transferring");
  }

  cancelTransfer(transferId: string): void {
    const active = this.activeTransfer;
    if (!active || active.transferId !== transferId) {
      return;
    }

    active.cancelled = true;
    active.abortController.abort();

    if (active.socket && active.socket.readyState === WebSocket.OPEN) {
      active.socket.send(
        JSON.stringify({
          type: "cancel",
          transferId,
          reason: "Cancelled by sender"
        } satisfies SignalMessage)
      );
      active.socket.close();
    }
  }

  async sendFiles(peer: PeerDevice, rawPaths: string[]): Promise<void> {
    if (this.activeTransfer) {
      throw new Error("Another transfer is already in progress");
    }

    const { files, totalBytes } = await buildFileManifest(rawPaths);
    if (files.length === 0) {
      throw new Error("No readable files found to send");
    }

    const settings = this.store.getSettings();
    const transferId = crypto.randomUUID();
    const active: ActiveClientTransfer = {
      transferId,
      peer,
      files,
      totalBytes,
      bytesSentPreviousFiles: 0,
      bytesInCurrentFile: 0,
      currentFileIndex: 0,
      startedAt: Date.now(),
      cancelled: false,
      socket: null,
      abortController: new AbortController()
    };

    this.activeTransfer = active;
    this.emit("transfer-progress", this.buildProgress(active, "pending"));
    this.emit("state-changed");

    let ws: WebSocket | null = null;

    try {
      ws = await this.connectWebSocket(peer);
      active.socket = ws;

      ws.send(
        JSON.stringify({
          type: "hello",
          deviceId: settings.deviceId,
          deviceName: settings.deviceName,
          fingerprint: this.cert.fingerprint
        } satisfies SignalMessage)
      );

      ws.send(
        JSON.stringify({
          type: "offer",
          transferId,
          senderId: settings.deviceId,
          senderName: settings.deviceName,
          senderFingerprint: this.cert.fingerprint,
          totalBytes,
          files: files.map((f) => ({
            index: f.index,
            relativePath: f.relativePath,
            size: f.size
          }))
        } satisfies SignalMessage)
      );

      const response = await this.waitForMessage<OfferResponseMessage>(
        ws,
        (m): m is OfferResponseMessage =>
          m.type === "offer-response" && m.transferId === transferId,
        active.abortController.signal,
        65000
      );

      if (!response.accepted || !response.uploadToken) {
        const reason = response.reason || "Transfer declined";
        const status = active.cancelled ? "cancelled" : "declined";
        this.recordHistory(active, status, false, reason);
        this.emit("transfer-progress", this.buildProgress(active, status, reason));
        this.emit("transfer-finished", { transferId, status, error: reason });
        return;
      }

      active.startedAt = Date.now();
      this.emit("transfer-progress", this.buildProgress(active, "transferring"));

      for (const file of files) {
        if (active.cancelled) {
          throw new Error("Transfer cancelled");
        }

        active.currentFileIndex = file.index;
        active.bytesInCurrentFile = 0;

        const sha256 = await this.streamFileUpload(active, file, response.uploadToken);

        ws.send(
          JSON.stringify({
            type: "file-commit",
            transferId,
            index: file.index,
            sha256
          } satisfies SignalMessage)
        );

        const ack = await this.waitForMessage<FileAckMessage>(
          ws,
          (m): m is FileAckMessage =>
            m.type === "file-ack" &&
            m.transferId === transferId &&
            m.index === file.index,
          active.abortController.signal,
          30000
        );

        if (!ack.verified) {
          throw new Error(ack.error || `Checksum verification failed for ${file.relativePath}`);
        }

        active.bytesSentPreviousFiles += file.size;
        active.bytesInCurrentFile = 0;
        this.emit("transfer-progress", this.buildProgress(active, "transferring"));
      }

      ws.send(
        JSON.stringify({
          type: "complete",
          transferId
        } satisfies SignalMessage)
      );

      this.recordHistory(active, "completed", true);
      this.emit("transfer-progress", this.buildProgress(active, "completed"));
      this.emit("transfer-finished", { transferId, status: "completed" });
    } catch (err) {
      const reason = err instanceof Error ? err.message : String(err);
      const status = active.cancelled ? "cancelled" : "failed";
      this.recordHistory(active, status, false, reason);
      this.emit("transfer-progress", this.buildProgress(active, status, reason));
      this.emit("transfer-finished", { transferId, status, error: reason });
      if (!active.cancelled) {
        throw err;
      }
    } finally {
      if (ws && ws.readyState === WebSocket.OPEN) {
        ws.close();
      }
      this.activeTransfer = null;
      this.emit("state-changed");
    }
  }

  private connectWebSocket(peer: PeerDevice): Promise<WebSocket> {
    return new Promise((resolve, reject) => {
      const ws = new WebSocket(`wss://${peer.ip}:${peer.port}/ws`, {
        rejectUnauthorized: false
      });

      const timeout = setTimeout(() => {
        ws.terminate();
        reject(new Error(`Connection to ${peer.name} timed out`));
      }, 10000);

      ws.once("open", () => {
        clearTimeout(timeout);
        if (peer.fingerprint && !this.verifyPeerTlsSocket(ws, peer.fingerprint)) {
          ws.terminate();
          reject(new Error("TLS certificate fingerprint mismatch"));
          return;
        }
        resolve(ws);
      });

      ws.once("error", (err) => {
        clearTimeout(timeout);
        reject(err);
      });
    });
  }

  private verifyPeerTlsSocket(ws: WebSocket, expectedFingerprint: string): boolean {
    const underlying = (ws as unknown as { _socket?: tls.TLSSocket })._socket;
    if (!underlying || typeof underlying.getPeerCertificate !== "function") {
      return true;
    }
    const peerCert = underlying.getPeerCertificate();
    if (!peerCert || !peerCert.fingerprint256) {
      return false;
    }
    return peerCert.fingerprint256.toLowerCase() === expectedFingerprint.toLowerCase();
  }

  private streamFileUpload(
    active: ActiveClientTransfer,
    file: LocalFileEntry,
    uploadToken: string
  ): Promise<string> {
    return new Promise((resolve, reject) => {
      const hash = crypto.createHash("sha256");
      let settled = false;

      const finishReject = (err: Error) => {
        if (!settled) {
          settled = true;
          clearInterval(progressTimer);
          reject(err);
        }
      };

      const progressTimer = setInterval(() => {
        if (!active.cancelled) {
          this.emit("transfer-progress", this.buildProgress(active, "transferring"));
        }
      }, 100);

      const req = https.request(
        {
          hostname: active.peer.ip,
          port: active.peer.port,
          path: "/upload",
          method: "PUT",
          rejectUnauthorized: false,
          signal: active.abortController.signal,
          headers: {
            "x-droplink-transfer": active.transferId,
            "x-droplink-index": String(file.index),
            "x-droplink-token": uploadToken,
            "content-length": String(file.size),
            "content-type": "application/octet-stream"
          }
        },
        (res) => {
          const chunks: Buffer[] = [];
          res.on("data", (d: Buffer) => chunks.push(d));
          res.on("end", () => {
            clearInterval(progressTimer);
            if (res.statusCode !== 200) {
              const body = Buffer.concat(chunks).toString("utf8");
              finishReject(new Error(body || `Upload failed with status ${res.statusCode}`));
              return;
            }
            if (!settled) {
              settled = true;
              resolve(hash.digest("hex"));
            }
          });
        }
      );

      req.on("socket", (sock) => {
        sock.on("secureConnect", () => {
          if (active.peer.fingerprint && sock instanceof tls.TLSSocket) {
            const peerCert = sock.getPeerCertificate();
            if (
              !peerCert?.fingerprint256 ||
              peerCert.fingerprint256.toLowerCase() !== active.peer.fingerprint.toLowerCase()
            ) {
              req.destroy(new Error("TLS certificate fingerprint mismatch during upload"));
            }
          }
        });
      });

      req.on("error", (err) => {
        finishReject(err);
      });

      const readStream = fs.createReadStream(file.fullPath, {
        highWaterMark: CHUNK_SIZE_BYTES
      });

      const hashTransform = new Transform({
        transform(chunk: Buffer, _encoding, callback) {
          hash.update(chunk);
          active.bytesInCurrentFile += chunk.length;
          callback(null, chunk);
        }
      });

      void pipeline(readStream, hashTransform, req).catch((err) => {
        finishReject(err instanceof Error ? err : new Error(String(err)));
      });
    });
  }

  private waitForMessage<T extends SignalMessage>(
    ws: WebSocket,
    predicate: (msg: SignalMessage) => msg is T,
    signal: AbortSignal,
    timeoutMs: number
  ): Promise<T> {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        cleanup();
        reject(new Error("Timed out waiting for peer response"));
      }, timeoutMs);

      const onAbort = () => {
        cleanup();
        reject(new Error("Transfer cancelled"));
      };

      const onMessage = (raw: RawData) => {
        const text = typeof raw === "string" ? raw : raw.toString("utf8");
        const parsed = parseSignalMessage(text);
        if (!parsed) {
          return;
        }
        if (parsed.type === "cancel") {
          cleanup();
          reject(new Error(parsed.reason || "Transfer cancelled by receiver"));
          return;
        }
        if (predicate(parsed)) {
          cleanup();
          resolve(parsed);
        }
      };

      const onClose = () => {
        cleanup();
        reject(new Error("Connection closed by peer"));
      };

      const onError = (err: Error) => {
        cleanup();
        reject(err);
      };

      const cleanup = () => {
        clearTimeout(timer);
        signal.removeEventListener("abort", onAbort);
        ws.off("message", onMessage);
        ws.off("close", onClose);
        ws.off("error", onError);
      };

      if (signal.aborted) {
        onAbort();
        return;
      }

      signal.addEventListener("abort", onAbort, { once: true });
      ws.on("message", onMessage);
      ws.once("close", onClose);
      ws.once("error", onError);
    });
  }

  private recordHistory(
    active: ActiveClientTransfer,
    status: TransferHistoryItem["status"],
    verified: boolean,
    error?: string
  ): void {
    const firstFile = active.files[0]?.relativePath || "Files";
    const item: TransferHistoryItem = {
      id: active.transferId,
      direction: "send",
      peerName: active.peer.name,
      peerId: active.peer.id,
      fileName:
        active.files.length > 1 ? `${firstFile} (+${active.files.length - 1} more)` : firstFile,
      fileCount: active.files.length,
      totalBytes: active.totalBytes,
      status,
      verified,
      timestamp: Date.now(),
      error
    };
    this.store.addHistoryItem(item);
  }

  private buildProgress(
    active: ActiveClientTransfer,
    status: TransferProgress["status"],
    error?: string
  ): TransferProgress {
    const totalDone = Math.min(
      active.totalBytes,
      active.bytesSentPreviousFiles + active.bytesInCurrentFile
    );
    const elapsedSec = Math.max(0.05, (Date.now() - active.startedAt) / 1000);
    const speed = totalDone / elapsedSec;
    const remaining = Math.max(0, active.totalBytes - totalDone);
    const eta = speed > 0 ? remaining / speed : 0;
    const currentFile = active.files[active.currentFileIndex]?.relativePath || "";

    return {
      transferId: active.transferId,
      direction: "send",
      peerId: active.peer.id,
      peerName: active.peer.name,
      fileName: currentFile,
      fileIndex: active.currentFileIndex,
      fileCount: active.files.length,
      bytesTransferred: status === "completed" ? active.totalBytes : totalDone,
      totalBytes: active.totalBytes,
      speedBytesPerSec: speed,
      etaSeconds: eta,
      status,
      error
    };
  }
}
