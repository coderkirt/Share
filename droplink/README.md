# DropLink

Peer-to-peer AirDrop-style file and folder sharing for PCs on the same Wi-Fi/LAN. Built with Electron, TypeScript, React (Vite), `bonjour-service` (mDNS), WebSocket signaling, and TLS-encrypted HTTPS chunked streaming.

## Features

- **Zero-server LAN discovery**: Auto-discovers nearby DropLink PCs via mDNS/Bonjour (`_droplink._tcp`) in under 5 seconds and displays them on an animated radar view.
- **Drag & drop + folders**: Drag files or whole folders onto the drop zone or directly onto a device avatar, or use **Choose files** / **Folder**.
- **Accept / Decline popup**: Receiver sees `"<Device> wants to send N files, X MB"` with optional trusted-contact saving.
- **Streaming multi-GB transfers**: Streams in 64 KB chunks over TLS (`HTTPS PUT`) without loading files into RAM, showing live progress, speed (`MB/s`), time left, and cancel support.
- **Security & privacy**: Self-signed TLS encryption with SHA-256 certificate fingerprint pinning, per-file SHA-256 checksum verification, and receiving modes (`Off`, `Contacts only`, `Everyone`).
- **History, settings & tray**: Configurable download folder (`Downloads\DropLink`), **Open folder** shortcut, transfer history, dark/light system theme, and system tray toggle (`Receiving: On/Off`).
- **Windows Firewall guidance**: Detects bind/connection errors and provides one-click PowerShell firewall rules.

## Project Structure

- `src/main` — Electron main process, mDNS discovery, TLS cert manager, WebSocket signaling, HTTPS streaming server/client, and system tray
- `src/renderer` — Vite + React UI (`RadarView`, `TransferCard`, `ReceiveModal`, `HistoryDrawer`, `SettingsModal`, `FirewallModal`)
- `src/shared` — Shared TypeScript interfaces, IPC channels, protocol schemas, and formatting helpers
- `tests` — Automated E2E transfer tests and two-process 1 GB benchmark/verification

## Setup & Run (PowerShell)

```powershell
cd droplink
npm install
npm run dev
```

## Build & Package Windows Installer (`.exe`)

```powershell
npm run build
npm run dist
```

The NSIS Windows installer (`.exe`) is generated inside `release\`.

## Testing Two Instances on One Machine

Open two PowerShell terminals in `droplink\`:

Terminal 1:
```powershell
npm run build
npx electron . --port=45101 --name="Kirt PC A" --user-data-dir=./.tmp-a
```

Terminal 2:
```powershell
npx electron . --port=45102 --name="Kirt PC B" --user-data-dir=./.tmp-b
```

Verify both instances discover each other on the radar within 5 seconds, then drag a file or folder from A to B, click **Accept** on B, and verify the received file in B's download folder.

## Automated Tests & 1 GB Verification

Run the automated protocol & E2E test suite:
```powershell
npm test
```

Run the two-process mDNS discovery + **1 GB file transfer** + SHA-256 + memory/responsiveness check:
```powershell
npm run verify:1gb
```

## Windows Firewall

If PCs on the same Wi-Fi network cannot discover or connect to each other:

1. Ensure the Wi-Fi profile on both PCs is set to **Private** in Windows Settings.
2. Run PowerShell as **Administrator** and allow DropLink's TCP port and mDNS (`UDP 5353`):

```powershell
New-NetFirewallRule -DisplayName "DropLink TCP" -Direction Inbound -Protocol TCP -LocalPort 45101 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "DropLink mDNS" -Direction Inbound -Protocol UDP -LocalPort 5353 -Action Allow -Profile Private
```
