import { EventEmitter } from "events";
import https from "https";
import { IncomingMessage, ServerResponse } from "http";
import { WebSocket, WebSocketServer } from "ws";
import { DeviceCertificate } from "./cert";
import { parseSignalMessage, SignalMessage } from "../shared/protocol";
import { FirewallStatus } from "../shared/types";

export interface HttpUploadHandler {
  (req: IncomingMessage, res: ServerResponse): void;
}

export interface SignalConnectionContext {
  socket: WebSocket;
  remoteIp: string;
}

export class DropLinkServer extends EventEmitter {
  private readonly cert: DeviceCertificate;
  private readonly preferredPort: number;
  private httpServer: https.Server | null = null;
  private wss: WebSocketServer | null = null;
  private boundPort = 0;
  private uploadHandler: HttpUploadHandler | null = null;
  private firewallStatus: FirewallStatus = {
    hasIssue: false,
    message: "",
    port: 0
  };

  constructor(cert: DeviceCertificate, preferredPort = 0) {
    super();
    this.cert = cert;
    this.preferredPort = preferredPort;
  }

  setUploadHandler(handler: HttpUploadHandler): void {
    this.uploadHandler = handler;
  }

  getPort(): number {
    return this.boundPort;
  }

  getFirewallStatus(): FirewallStatus {
    return { ...this.firewallStatus };
  }

  async start(): Promise<number> {
    if (this.httpServer) {
      return this.boundPort;
    }

    this.httpServer = https.createServer(
      {
        key: this.cert.key,
        cert: this.cert.cert
      },
      (req, res) => this.handleHttpRequest(req, res)
    );

    this.wss = new WebSocketServer({ noServer: true });

    this.httpServer.on("upgrade", (request, socket, head) => {
      if (request.url !== "/ws") {
        socket.destroy();
        return;
      }
      this.wss?.handleUpgrade(request, socket, head, (ws) => {
        const remoteIp = this.extractIp(request);
        const ctx: SignalConnectionContext = { socket: ws, remoteIp };
        this.emit("signal-connection", ctx);

        ws.on("message", (data) => {
          const text = typeof data === "string" ? data : data.toString("utf8");
          const parsed = parseSignalMessage(text);
          if (parsed) {
            this.emit("signal-message", ctx, parsed);
          }
        });

        ws.on("close", () => {
          this.emit("signal-close", ctx);
        });

        ws.on("error", (err) => {
          this.emit("signal-error", ctx, err);
        });
      });
    });

    return new Promise((resolve, reject) => {
      if (!this.httpServer) {
        reject(new Error("Server not initialized"));
        return;
      }

      this.httpServer.once("error", (err: NodeJS.ErrnoException) => {
        this.firewallStatus = {
          hasIssue: true,
          port: this.preferredPort,
          message: this.buildBindErrorMessage(err)
        };
        this.emit("firewall-warning", this.getFirewallStatus());
        reject(err);
      });

      this.httpServer.listen(this.preferredPort, "0.0.0.0", () => {
        const addr = this.httpServer?.address();
        if (addr && typeof addr === "object") {
          this.boundPort = addr.port;
        }
        this.firewallStatus = {
          hasIssue: false,
          port: this.boundPort,
          message: ""
        };
        resolve(this.boundPort);
      });
    });
  }

  reportReceiveFailure(reason: string): void {
    this.firewallStatus = {
      hasIssue: true,
      port: this.boundPort,
      message: reason
    };
    this.emit("firewall-warning", this.getFirewallStatus());
  }

  clearFirewallWarning(): void {
    if (!this.firewallStatus.hasIssue) {
      return;
    }
    this.firewallStatus = {
      hasIssue: false,
      port: this.boundPort,
      message: ""
    };
    this.emit("firewall-warning", this.getFirewallStatus());
  }

  sendSignal(socket: WebSocket, message: SignalMessage): void {
    if (socket.readyState === WebSocket.OPEN) {
      socket.send(JSON.stringify(message));
    }
  }

  stop(): void {
    if (this.wss) {
      for (const client of this.wss.clients) {
        client.terminate();
      }
      this.wss.close();
      this.wss = null;
    }

    if (this.httpServer) {
      this.httpServer.close();
      this.httpServer = null;
    }
    this.boundPort = 0;
  }

  private handleHttpRequest(req: IncomingMessage, res: ServerResponse): void {
    if (req.method === "GET" && req.url === "/health") {
      res.writeHead(200, { "content-type": "application/json" });
      res.end(JSON.stringify({ ok: true, port: this.boundPort }));
      return;
    }

    if (req.method === "PUT" && req.url === "/upload" && this.uploadHandler) {
      this.uploadHandler(req, res);
      return;
    }

    res.writeHead(404);
    res.end("Not found");
  }

  private extractIp(req: IncomingMessage): string {
    const raw = req.socket.remoteAddress || "127.0.0.1";
    return raw.startsWith("::ffff:") ? raw.slice(7) : raw;
  }

  private buildBindErrorMessage(err: NodeJS.ErrnoException): string {
    if (err.code === "EACCES" || err.code === "EADDRINUSE") {
      return `Unable to listen on port ${this.preferredPort} (${err.code}). Allow DropLink in Windows Firewall or pick another port.`;
    }
    return `Network listener error: ${err.message}`;
  }
}
