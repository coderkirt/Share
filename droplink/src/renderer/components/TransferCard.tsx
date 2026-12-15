import { formatBytes, formatDuration } from "../../shared/format";
import { TransferFinishedSummary, TransferProgress } from "../../shared/types";

interface TransferCardProps {
  transfer: TransferProgress | null;
  finished: TransferFinishedSummary | null;
  downloadDir: string;
  onCancel: (transferId: string) => void;
  onOpenFolder: (dir: string) => void;
  onDismiss: () => void;
}

export default function TransferCard({
  transfer,
  finished,
  downloadDir,
  onCancel,
  onOpenFolder,
  onDismiss
}: TransferCardProps) {
  if (!transfer && !finished) {
    return null;
  }

  if (finished && (!transfer || transfer.status === "completed")) {
    const isSuccess = finished.status === "completed";
    return (
      <div className="floating-card">
        <div style={{ display: "flex", alignItems: "center", gap: 12 }}>
          {isSuccess && (
            <div className="checkmark-wrap">
              <svg className="checkmark-svg" viewBox="0 0 24 24">
                <polyline points="5 13 10 18 19 7" />
              </svg>
            </div>
          )}
          <div style={{ flex: 1 }}>
            <div style={{ fontWeight: 700, fontSize: 14 }}>
              {isSuccess ? "Transfer Complete" : `Transfer ${finished.status}`}
            </div>
            <div style={{ fontSize: 12, color: "var(--text-muted)", marginTop: 2 }}>
              {isSuccess
                ? "Verified intact with SHA-256"
                : finished.error || "Transfer stopped"}
            </div>
          </div>
        </div>
        <div style={{ display: "flex", gap: 8, justifyContent: "flex-end", marginTop: 12 }}>
          {isSuccess && (
            <button className="btn btn-primary" onClick={() => onOpenFolder(downloadDir)}>
              Open folder
            </button>
          )}
          <button className="btn" onClick={onDismiss}>
            Dismiss
          </button>
        </div>
      </div>
    );
  }

  if (!transfer) {
    return null;
  }

  const pct =
    transfer.totalBytes > 0
      ? Math.min(100, Math.round((transfer.bytesTransferred / transfer.totalBytes) * 100))
      : 100;

  return (
    <div className="floating-card">
      <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center" }}>
        <div style={{ fontWeight: 700, fontSize: 14 }}>
          {transfer.direction === "send"
            ? `Sending to ${transfer.peerName}`
            : `Receiving from ${transfer.peerName}`}
        </div>
        <span style={{ fontSize: 12, fontWeight: 700, color: "var(--accent)" }}>{pct}%</span>
      </div>

      <div
        style={{
          fontSize: 12,
          color: "var(--text-muted)",
          marginTop: 4,
          whiteSpace: "nowrap",
          overflow: "hidden",
          textOverflow: "ellipsis"
        }}
      >
        {transfer.status === "pending"
          ? "Waiting for receiver to accept..."
          : `${transfer.fileName} (${transfer.fileIndex + 1}/${transfer.fileCount})`}
      </div>

      <div className="progress-track">
        <div className="progress-fill" style={{ width: `${pct}%` }} />
      </div>

      <div
        style={{
          display: "flex",
          justifyContent: "space-between",
          alignItems: "center",
          fontSize: 12,
          color: "var(--text-muted)"
        }}
      >
        <span>
          {formatBytes(transfer.bytesTransferred)} / {formatBytes(transfer.totalBytes)}
        </span>
        <span>
          {transfer.speedBytesPerSec > 0
            ? `${formatBytes(transfer.speedBytesPerSec)}/s · ${formatDuration(transfer.etaSeconds)} left`
            : "Connecting..."}
        </span>
      </div>

      <div style={{ display: "flex", justifyContent: "flex-end", marginTop: 12 }}>
        <button className="btn btn-danger" onClick={() => onCancel(transfer.transferId)}>
          Cancel
        </button>
      </div>
    </div>
  );
}
