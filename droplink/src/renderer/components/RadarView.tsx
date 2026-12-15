import React, { useState } from "react";
import { PeerDevice } from "../../shared/types";

interface RadarViewProps {
  peers: PeerDevice[];
  queuedPaths: string[];
  receivingOff: boolean;
  onChooseFiles: () => void;
  onChooseFolder: () => void;
  onClearQueue: () => void;
  onQueuePaths: (paths: string[]) => void;
  onSendToPeer: (peer: PeerDevice, overridePaths?: string[]) => void;
}

function getInitials(name: string): string {
  const parts = name.trim().split(/\s+/);
  if (parts.length >= 2) {
    return (parts[0][0] + parts[1][0]).toUpperCase();
  }
  return name.slice(0, 2).toUpperCase() || "PC";
}

function extractDroppedPaths(dataTransfer: DataTransfer): string[] {
  const paths: string[] = [];
  const files = Array.from(dataTransfer.files);
  for (const file of files) {
    const resolved = window.droplink.getPathForFile(file);
    if (resolved) {
      paths.push(resolved);
    }
  }
  return paths;
}

export default function RadarView({
  peers,
  queuedPaths,
  receivingOff,
  onChooseFiles,
  onChooseFolder,
  onClearQueue,
  onQueuePaths,
  onSendToPeer
}: RadarViewProps) {
  const [centerDragOver, setCenterDragOver] = useState(false);
  const [dragPeerId, setDragPeerId] = useState<string | null>(null);

  const handleCenterDrop = (e: React.DragEvent<HTMLDivElement>) => {
    e.preventDefault();
    setCenterDragOver(false);
    const paths = extractDroppedPaths(e.dataTransfer);
    if (paths.length > 0) {
      onQueuePaths(paths);
    }
  };

  const handlePeerDrop = (e: React.DragEvent<HTMLDivElement>, peer: PeerDevice) => {
    e.preventDefault();
    e.stopPropagation();
    setDragPeerId(null);
    const paths = extractDroppedPaths(e.dataTransfer);
    if (paths.length > 0) {
      onSendToPeer(peer, paths);
    } else if (queuedPaths.length > 0) {
      onSendToPeer(peer);
    }
  };

  return (
    <div className="radar-stage">
      <div className="radar-ring radar-ring-1" />
      <div className="radar-ring radar-ring-2" />
      <div className="radar-ring radar-ring-3" />
      {!receivingOff && (
        <>
          <div className="radar-pulse" />
          <div className="radar-pulse radar-pulse-delay" />
        </>
      )}

      <div
        className={`drop-center ${centerDragOver ? "drop-active" : ""}`}
        onDragOver={(e) => {
          e.preventDefault();
          setCenterDragOver(true);
        }}
        onDragLeave={() => setCenterDragOver(false)}
        onDrop={handleCenterDrop}
      >
        {queuedPaths.length > 0 ? (
          <>
            <div className="drop-title">{queuedPaths.length} item(s) ready</div>
            <div className="drop-hint">Click any nearby device around the radar to send</div>
            <div className="drop-actions">
              <button className="btn" onClick={onChooseFiles}>
                + Files
              </button>
              <button className="btn btn-danger" onClick={onClearQueue}>
                Clear
              </button>
            </div>
          </>
        ) : (
          <>
            <div className="drop-title">Drop files or folders</div>
            <div className="drop-hint">
              {peers.length > 0
                ? "Drop onto a device or choose items below"
                : "Scanning Wi-Fi/LAN for DropLink PCs..."}
            </div>
            <div className="drop-actions">
              <button className="btn btn-primary" onClick={onChooseFiles}>
                Choose files
              </button>
              <button className="btn" onClick={onChooseFolder}>
                Folder
              </button>
            </div>
          </>
        )}
      </div>

      {peers.map((peer, idx) => {
        const angle = (idx / Math.max(1, peers.length)) * Math.PI * 2 - Math.PI / 2;
        const rx = 192;
        const ry = 158;
        const leftPct = 50 + (Math.cos(angle) * rx * 100) / 520;
        const topPct = 50 + (Math.sin(angle) * ry * 100) / 430;

        return (
          <div
            key={peer.id}
            className={`peer-node ${dragPeerId === peer.id ? "peer-drag-over" : ""}`}
            style={{ left: `${leftPct}%`, top: `${topPct}%` }}
            onClick={() => onSendToPeer(peer)}
            onDragOver={(e) => {
              e.preventDefault();
              e.stopPropagation();
              setDragPeerId(peer.id);
            }}
            onDragLeave={() => setDragPeerId(null)}
            onDrop={(e) => handlePeerDrop(e, peer)}
            title={`Send to ${peer.name} (${peer.ip}:${peer.port})`}
          >
            <div className="peer-avatar">{getInitials(peer.name)}</div>
            <div className="peer-label">{peer.name}</div>
            <div className="peer-sub">
              {peer.receivingMode === "contacts" ? "Contacts" : peer.ip}
            </div>
          </div>
        );
      })}
    </div>
  );
}
