import { formatBytes } from "../../shared/format";
import { TransferHistoryItem } from "../../shared/types";

interface HistoryDrawerProps {
  open: boolean;
  history: TransferHistoryItem[];
  onClose: () => void;
  onClear: () => void;
  onOpenFolder: (dir?: string) => void;
}

export default function HistoryDrawer({
  open,
  history,
  onClose,
  onClear,
  onOpenFolder
}: HistoryDrawerProps) {
  if (!open) {
    return null;
  }

  return (
    <div className="drawer-backdrop" onClick={onClose}>
      <div className="drawer-panel" onClick={(e) => e.stopPropagation()}>
        <div className="drawer-header">
          <div style={{ fontWeight: 700, fontSize: 15 }}>Transfer History</div>
          <div style={{ display: "flex", gap: 8 }}>
            {history.length > 0 && (
              <button className="btn" onClick={onClear}>
                Clear
              </button>
            )}
            <button className="btn" onClick={onClose}>
              Close
            </button>
          </div>
        </div>

        <div className="drawer-body">
          {history.length === 0 ? (
            <div style={{ color: "var(--text-muted)", fontSize: 13, textAlign: "center", marginTop: 32 }}>
              No transfers yet.
            </div>
          ) : (
            history.map((item) => (
              <div key={item.id} className="list-item">
                <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center" }}>
                  <strong
                    style={{
                      fontSize: 13,
                      overflow: "hidden",
                      textOverflow: "ellipsis",
                      whiteSpace: "nowrap",
                      maxWidth: 210
                    }}
                  >
                    {item.fileName}
                  </strong>
                  <span className={`badge badge-${item.status}`}>{item.status}</span>
                </div>
                <div style={{ fontSize: 12, color: "var(--text-muted)" }}>
                  {item.direction === "send" ? "To" : "From"} {item.peerName} ·{" "}
                  {formatBytes(item.totalBytes)}
                </div>
                <div
                  style={{
                    display: "flex",
                    justifyContent: "space-between",
                    alignItems: "center",
                    fontSize: 11,
                    color: "var(--text-muted)",
                    marginTop: 2
                  }}
                >
                  <span>{new Date(item.timestamp).toLocaleString()}</span>
                  {item.direction === "receive" && item.status === "completed" && (
                    <button
                      className="btn"
                      style={{ padding: "3px 8px", fontSize: 11 }}
                      onClick={() => onOpenFolder(item.savedDir)}
                    >
                      Open folder
                    </button>
                  )}
                </div>
              </div>
            ))
          )}
        </div>
      </div>
    </div>
  );
}
