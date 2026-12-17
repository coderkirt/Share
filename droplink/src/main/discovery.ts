import Bonjour, { Browser, Service } from "bonjour-service";
import { EventEmitter } from "events";
import os from "os";
import { DISCOVERY_POLL_MS, PROTOCOL_VERSION, SERVICE_TYPE } from "../shared/constants";
import { PeerDevice, ReceivingMode } from "../shared/types";

export interface DiscoveryMeta {
  deviceId: string;
  deviceName: string;
  receivingMode: ReceivingMode;
  fingerprint: string;
  port: number;
}

export class DiscoveryManager extends EventEmitter {
  private bonjour: Bonjour | null = null;
  private publishedService: Service | null = null;
  private browser: Browser | null = null;
  private pollTimer: NodeJS.Timeout | null = null;
  private peers = new Map<string, PeerDevice>();
  private meta: DiscoveryMeta;

  constructor(initialMeta: DiscoveryMeta) {
    super();
    this.meta = { ...initialMeta };
  }

  start(): void {
    this.stop();

    this.bonjour = new Bonjour({}, (err: unknown) => {
      const msg = err instanceof Error ? err.message : String(err);
      this.emit("error", msg);
    });

    this.publishCurrent();

    this.browser = this.bonjour.find({ type: SERVICE_TYPE });
    this.browser.on("up", (service: Service) => this.handleServiceUp(service));
    this.browser.on("down", (service: Service) => this.handleServiceDown(service));
    this.browser.on("txt-update", (service: Service) => this.handleServiceUp(service));
    this.browser.on("srv-update", (service: Service) => this.handleServiceUp(service));

    this.pollTimer = setInterval(() => {
      this.refresh();
    }, DISCOVERY_POLL_MS);
  }

  updateMeta(patch: Partial<DiscoveryMeta>): void {
    const prevMode = this.meta.receivingMode;
    const prevName = this.meta.deviceName;
    const prevPort = this.meta.port;
    this.meta = { ...this.meta, ...patch };

    if (!this.bonjour) {
      return;
    }

    if (
      prevMode !== this.meta.receivingMode ||
      prevName !== this.meta.deviceName ||
      prevPort !== this.meta.port
    ) {
      this.republish();
    }
  }

  refresh(): void {
    if (this.browser) {
      this.browser.update();
    }
    this.pruneStalePeers();
  }

  getPeers(): PeerDevice[] {
    return Array.from(this.peers.values()).sort((a, b) => a.name.localeCompare(b.name));
  }

  stop(): void {
    if (this.pollTimer) {
      clearInterval(this.pollTimer);
      this.pollTimer = null;
    }

    if (this.browser) {
      this.browser.stop();
      this.browser = null;
    }

    if (this.publishedService) {
      try {
        this.publishedService.stop();
      } catch {
      }
      this.publishedService = null;
    }

    if (this.bonjour) {
      const instance = this.bonjour;
      this.bonjour = null;
      try {
        instance.unpublishAll(() => {
          instance.destroy();
        });
      } catch {
        instance.destroy();
      }
    }

    this.peers.clear();
  }

  private republish(): void {
    if (!this.bonjour) {
      return;
    }
    this.bonjour.unpublishAll(() => {
      this.publishedService = null;
      this.publishCurrent();
    });
  }

  private publishCurrent(): void {
    if (!this.bonjour || this.meta.receivingMode === "off" || this.meta.port <= 0) {
      return;
    }

    const serviceName = `droplink-${this.meta.deviceId.slice(0, 8)}`;
    this.publishedService = this.bonjour.publish({
      name: serviceName,
      type: SERVICE_TYPE,
      protocol: "tcp",
      port: this.meta.port,
      probe: false,
      disableIPv6: true,
      txt: {
        id: this.meta.deviceId,
        name: this.meta.deviceName,
        mode: this.meta.receivingMode,
        fp: this.meta.fingerprint,
        platform: process.platform,
        ver: PROTOCOL_VERSION
      }
    });
  }

  private handleServiceUp(service: Service): void {
    const txt = (service.txt || {}) as Record<string, unknown>;
    const id = typeof txt.id === "string" ? txt.id : "";
    if (!id || id === this.meta.deviceId) {
      return;
    }

    const modeRaw = typeof txt.mode === "string" ? txt.mode : "everyone";
    if (modeRaw === "off") {
      if (this.peers.delete(id)) {
        this.emit("peers-changed", this.getPeers());
      }
      return;
    }

    const ip = this.pickIpv4Address(service);
    if (!ip) {
      return;
    }

    const mode: ReceivingMode =
      modeRaw === "contacts" || modeRaw === "everyone" ? modeRaw : "everyone";

    const peer: PeerDevice = {
      id,
      name: typeof txt.name === "string" && txt.name.length > 0 ? txt.name : service.name,
      host: service.host || ip,
      ip,
      port: service.port,
      fingerprint: typeof txt.fp === "string" ? txt.fp : "",
      receivingMode: mode,
      platform: typeof txt.platform === "string" ? txt.platform : "unknown",
      lastSeen: Date.now()
    };

    this.peers.set(id, peer);
    this.emit("peers-changed", this.getPeers());
  }

  private handleServiceDown(service: Service): void {
    const txt = (service.txt || {}) as Record<string, unknown>;
    const id = typeof txt.id === "string" ? txt.id : "";
    if (id && this.peers.delete(id)) {
      this.emit("peers-changed", this.getPeers());
      return;
    }

    for (const [peerId, peer] of this.peers.entries()) {
      if (peer.host === service.host && peer.port === service.port) {
        this.peers.delete(peerId);
        this.emit("peers-changed", this.getPeers());
        break;
      }
    }
  }

  private pruneStalePeers(): void {
    const now = Date.now();
    let changed = false;
    for (const [id, peer] of this.peers.entries()) {
      if (now - peer.lastSeen > 60000 && this.browser) {
        const stillListed = this.browser.services.some((s) => {
          const txt = (s.txt || {}) as Record<string, unknown>;
          return txt.id === id;
        });
        if (!stillListed) {
          this.peers.delete(id);
          changed = true;
        } else {
          peer.lastSeen = now;
        }
      }
    }
    if (changed) {
      this.emit("peers-changed", this.getPeers());
    }
  }

  private pickIpv4Address(service: Service): string | null {
    const ipv4Regex = /^\d{1,3}(\.\d{1,3}){3}$/;
    if (service.referer?.address && ipv4Regex.test(service.referer.address)) {
      return service.referer.address;
    }
    if (Array.isArray(service.addresses)) {
      for (const addr of service.addresses) {
        if (ipv4Regex.test(addr) && !addr.startsWith("169.254.")) {
          return addr;
        }
      }
    }
    return null;
  }
}

export function getPrimaryLocalIpv4(): string {
  const interfaces = os.networkInterfaces();
  for (const name of Object.keys(interfaces)) {
    const entries = interfaces[name];
    if (!entries) {
      continue;
    }
    for (const entry of entries) {
      if (entry.family === "IPv4" && !entry.internal && !entry.address.startsWith("169.254.")) {
        return entry.address;
      }
    }
  }
  return "127.0.0.1";
}
