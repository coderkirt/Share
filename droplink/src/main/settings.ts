import { app } from "electron";
import crypto from "crypto";
import fs from "fs";
import os from "os";
import path from "path";
import {
  AppSettings,
  ReceivingMode,
  TransferHistoryItem,
  TrustedContact
} from "../shared/types";

interface PersistedStore {
  settings: AppSettings;
  contacts: TrustedContact[];
  history: TransferHistoryItem[];
}

const MAX_HISTORY_ITEMS = 100;

export class SettingsStore {
  private readonly storePath: string;
  private readonly defaultDownloadDir?: string;
  private data: PersistedStore;

  constructor(customUserDataDir?: string, defaultDownloadDir?: string) {
    const electronUserData =
      app && typeof app.getPath === "function" ? app.getPath("userData") : os.tmpdir();
    const baseDir = customUserDataDir || electronUserData;
    this.defaultDownloadDir = defaultDownloadDir;
    fs.mkdirSync(baseDir, { recursive: true });
    this.storePath = path.join(baseDir, "droplink-store.json");
    this.data = this.load();
  }

  private defaultSettings(): AppSettings {
    let downloadsBase = os.homedir();
    try {
      if (app && typeof app.getPath === "function") {
        downloadsBase = app.getPath("downloads");
      } else {
        downloadsBase = path.join(os.homedir(), "Downloads");
      }
    } catch {
      downloadsBase = path.join(os.homedir(), "Downloads");
    }

    const defaultDir = this.defaultDownloadDir || path.join(downloadsBase, "DropLink");
    try {
      fs.mkdirSync(defaultDir, { recursive: true });
    } catch {
    }

    return {
      deviceId: crypto.randomUUID(),
      deviceName: os.hostname() || "DropLink PC",
      receivingMode: "everyone",
      downloadDir: defaultDir
    };
  }

  private load(): PersistedStore {
    const defaults = this.defaultSettings();
    try {
      if (!fs.existsSync(this.storePath)) {
        const fresh: PersistedStore = {
          settings: defaults,
          contacts: [],
          history: []
        };
        this.writeFile(fresh);
        return fresh;
      }

      const raw = fs.readFileSync(this.storePath, "utf8");
      const parsed = JSON.parse(raw) as Partial<PersistedStore>;
      const settings: AppSettings = {
        deviceId: parsed.settings?.deviceId || defaults.deviceId,
        deviceName: parsed.settings?.deviceName || defaults.deviceName,
        receivingMode: this.normalizeMode(parsed.settings?.receivingMode),
        downloadDir: parsed.settings?.downloadDir || defaults.downloadDir
      };
      try {
        fs.mkdirSync(settings.downloadDir, { recursive: true });
      } catch {
      }

      return {
        settings,
        contacts: Array.isArray(parsed.contacts) ? parsed.contacts : [],
        history: Array.isArray(parsed.history) ? parsed.history : []
      };
    } catch {
      return {
        settings: defaults,
        contacts: [],
        history: []
      };
    }
  }

  private normalizeMode(mode: unknown): ReceivingMode {
    if (mode === "off" || mode === "contacts" || mode === "everyone") {
      return mode;
    }
    return "everyone";
  }

  private writeFile(store: PersistedStore): void {
    fs.writeFileSync(this.storePath, JSON.stringify(store, null, 2), "utf8");
  }

  private save(): void {
    this.writeFile(this.data);
  }

  getSettings(): AppSettings {
    return { ...this.data.settings };
  }

  updateSettings(patch: Partial<AppSettings>): AppSettings {
    const next: AppSettings = {
      ...this.data.settings,
      ...patch,
      receivingMode: patch.receivingMode
        ? this.normalizeMode(patch.receivingMode)
        : this.data.settings.receivingMode
    };
    if (next.deviceName.trim().length === 0) {
      next.deviceName = this.data.settings.deviceName;
    } else {
      next.deviceName = next.deviceName.trim().slice(0, 48);
    }
    if (next.downloadDir.trim().length === 0) {
      next.downloadDir = this.data.settings.downloadDir;
    }
    fs.mkdirSync(next.downloadDir, { recursive: true });
    this.data.settings = next;
    this.save();
    return this.getSettings();
  }

  getContacts(): TrustedContact[] {
    return [...this.data.contacts];
  }

  isTrustedContact(id: string, fingerprint: string): boolean {
    return this.data.contacts.some(
      (c) => c.id === id && c.fingerprint.toLowerCase() === fingerprint.toLowerCase()
    );
  }

  addOrUpdateContact(contact: Omit<TrustedContact, "addedAt">): TrustedContact[] {
    const existingIdx = this.data.contacts.findIndex((c) => c.id === contact.id);
    const entry: TrustedContact = {
      ...contact,
      addedAt: Date.now()
    };
    if (existingIdx >= 0) {
      this.data.contacts[existingIdx] = entry;
    } else {
      this.data.contacts.unshift(entry);
    }
    this.save();
    return this.getContacts();
  }

  removeContact(id: string): TrustedContact[] {
    this.data.contacts = this.data.contacts.filter((c) => c.id !== id);
    this.save();
    return this.getContacts();
  }

  getHistory(): TransferHistoryItem[] {
    return [...this.data.history];
  }

  addHistoryItem(item: TransferHistoryItem): TransferHistoryItem[] {
    this.data.history.unshift(item);
    if (this.data.history.length > MAX_HISTORY_ITEMS) {
      this.data.history = this.data.history.slice(0, MAX_HISTORY_ITEMS);
    }
    this.save();
    return this.getHistory();
  }

  clearHistory(): TransferHistoryItem[] {
    this.data.history = [];
    this.save();
    return [];
  }
}
