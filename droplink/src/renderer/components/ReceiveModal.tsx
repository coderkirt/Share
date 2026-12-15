import { useState } from "react";
import { formatBytes } from "../../shared/format";
import { IncomingOfferPrompt } from "../../shared/types";

interface ReceiveModalProps {
  offer: IncomingOfferPrompt;
  onRespond: (transferId: string, accepted: boolean, trustSender: boolean) => void;
}

export default function ReceiveModal({ offer, onRespond }: ReceiveModalProps) {
  const [trustSender, setTrustSender] = useState(offer.isTrustedContact);
  const fileLabel = offer.files.length === 1 ? "1 file" : `${offer.files.length} files`;

  return (
    <div className="modal-backdrop">
      <div className="modal-card">
        <h2 style={{ margin: "0 0 6px", fontSize: 18 }}>Incoming DropLink</h2>
        <p style={{ margin: 0, fontSize: 14, color: "var(--text-muted)" }}>
          <strong>{offer.senderName}</strong> wants to send{" "}
          <strong>
            {fileLabel}, {formatBytes(offer.totalBytes)}
          </strong>
        </p>

        <div
          style={{
            marginTop: 14,
            maxHeight: 170,
            overflowY: "auto",
            display: "flex",
            flexDirection: "column",
            gap: 6
          }}
        >
          {offer.files.slice(0, 20).map((file) => (
            <div
              key={file.index}
              style={{
                display: "flex",
                justifyContent: "space-between",
                fontSize: 12,
                padding: "7px 10px",
                borderRadius: 8,
                background: "var(--bg)",
                border: "1px solid var(--border)"
              }}
            >
              <span
                style={{
                  overflow: "hidden",
                  textOverflow: "ellipsis",
                  whiteSpace: "nowrap",
                  maxWidth: 280
                }}
              >
                {file.relativePath}
              </span>
              <span style={{ color: "var(--text-muted)" }}>{formatBytes(file.size)}</span>
            </div>
          ))}
          {offer.files.length > 20 && (
            <div style={{ fontSize: 12, color: "var(--text-muted)", textAlign: "center" }}>
              +{offer.files.length - 20} more files
            </div>
          )}
        </div>

        {!offer.isTrustedContact && offer.senderFingerprint && (
          <label
            style={{
              display: "flex",
              alignItems: "center",
              gap: 8,
              marginTop: 14,
              fontSize: 13,
              cursor: "pointer"
            }}
          >
            <input
              type="checkbox"
              checked={trustSender}
              onChange={(e) => setTrustSender(e.target.checked)}
            />
            Add {offer.senderName} to trusted contacts
          </label>
        )}

        <div style={{ display: "flex", justifyContent: "flex-end", gap: 10, marginTop: 18 }}>
          <button
            className="btn"
            onClick={() => onRespond(offer.transferId, false, false)}
          >
            Decline
          </button>
          <button
            className="btn btn-primary"
            onClick={() => onRespond(offer.transferId, true, trustSender)}
          >
            Accept
          </button>
        </div>
      </div>
    </div>
  );
}
