import { Menu, nativeImage, Tray } from "electron";
import { ReceivingMode } from "../shared/types";

export interface TrayActions {
  onToggleReceiving: () => void;
  onShowWindow: () => void;
  onOpenDownloads: () => void;
  onQuit: () => void;
}

export function createAppIcon(): Electron.NativeImage {
  const size = 32;
  const buf = Buffer.alloc(size * size * 4);
  const cx = (size - 1) / 2;
  const cy = (size - 1) / 2;

  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const dx = x - cx;
      const dy = y - cy;
      const dist = Math.sqrt(dx * dx + dy * dy);
      const offset = (y * size + x) * 4;

      if (dist <= 14.5) {
        let r = 37;
        let g = 99;
        let b = 235;
        let a = 255;

        const isRing = (dist >= 8.2 && dist <= 10.2) || (dist >= 4.2 && dist <= 6.0);
        const isCenter = dist <= 2.3;
        const isArrowShaft = Math.abs(dx) <= 1.2 && dy >= -8.0 && dy <= 1.5;

        if (isCenter || (isRing && dy < 3.5) || isArrowShaft) {
          r = 255;
          g = 255;
          b = 255;
        }

        if (dist > 13.5) {
          a = Math.max(0, Math.round((14.5 - dist) * 255));
        }

        buf[offset] = b;
        buf[offset + 1] = g;
        buf[offset + 2] = r;
        buf[offset + 3] = a;
      }
    }
  }

  return nativeImage.createFromBitmap(buf, { width: size, height: size });
}

export class DropLinkTray {
  private tray: Tray | null = null;
  private readonly actions: TrayActions;

  constructor(actions: TrayActions) {
    this.actions = actions;
  }

  init(): void {
    if (this.tray) {
      return;
    }
    try {
      this.tray = new Tray(createAppIcon());
      this.tray.setToolTip("DropLink");
      this.tray.on("click", () => this.actions.onShowWindow());
      this.tray.on("double-click", () => this.actions.onShowWindow());
    } catch {
      this.tray = null;
    }
  }

  update(deviceName: string, mode: ReceivingMode, port: number): void {
    if (!this.tray) {
      return;
    }
    const receivingOn = mode !== "off";
    this.tray.setToolTip(
      `DropLink — ${deviceName} (${receivingOn ? "Receiving On" : "Receiving Off"}, port ${port})`
    );

    const menu = Menu.buildFromTemplate([
      { label: `${deviceName} (Port ${port})`, enabled: false },
      { type: "separator" },
      {
        label: receivingOn ? "Receiving: On" : "Receiving: Off",
        type: "checkbox",
        checked: receivingOn,
        click: () => this.actions.onToggleReceiving()
      },
      {
        label: "Show DropLink",
        click: () => this.actions.onShowWindow()
      },
      {
        label: "Open Downloads Folder",
        click: () => this.actions.onOpenDownloads()
      },
      { type: "separator" },
      {
        label: "Quit DropLink",
        click: () => this.actions.onQuit()
      }
    ]);
    this.tray.setContextMenu(menu);
  }

  destroy(): void {
    if (this.tray) {
      this.tray.destroy();
      this.tray = null;
    }
  }
}
