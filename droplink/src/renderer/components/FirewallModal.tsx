import { useState } from "react";

interface FirewallModalProps {
  open: boolean;
  port: number;
  message: string;
  onClose: () => void;
}

export default function FirewallModal({ open, port, message, onClose }: FirewallModalProps) {
  const [copied, setCopied] = useState(false);

  if (!open) {
    return null;
  }

  const effectivePort = port > 0 ? port : 45101;
  const psCommand =
    `New-NetFirewallRule -DisplayName "DropLink TCP" -Direction Inbound -Protocol TCP -LocalPort ${effectivePort} -Action Allow -Profile Private; ` +
    `New-NetFirewallRule -DisplayName "DropLink mDNS" -Direction Inbound -Protocol UDP -LocalPort 5353 -Action Allow -Profile Private`;

  const copyCommand = async () => {
    await navigator.clipboard.writeText(psCommand);
    setCopied(true);
    setTimeout(() => setCopied(false), 1800);
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-card" onClick={(e) => e.stopPropagation()}>
        <h2 style={{ margin: "0 0 8px", fontSize: 18 }}>Windows Firewall Help</h2>
        {message && (
          <p style={{ margin: "0 0 12px", fontSize: 13, color: "var(--warning)" }}>{message}</p>
        )}
        <ol style={{ margin: "0 0 14px", paddingLeft: 18, fontSize: 13, lineHeight: 1.55 }}>
          <li>
            Set your Wi-Fi network profile on both PCs to <strong>Private</strong> in Windows
            Settings.
          </li>
          <li>
            Open <strong>Windows Security &rarr; Firewall &amp; network protection &rarr; Allow an app</strong> and allow <strong>DropLink</strong> on Private networks.
          </li>
          <li>
            Or run this command in an <strong>Administrator PowerShell</strong>:
          </li>
        </ol>

        <div className="code-box">{psCommand}</div>

        <div style={{ display: "flex", justifyContent: "flex-end", gap: 8, marginTop: 16 }}>
          <button className="btn" onClick={() => void copyCommand()}>
            {copied ? "Copied!" : "Copy PowerShell Command"}
          </button>
          <button className="btn btn-primary" onClick={onClose}>
            Close
          </button>
        </div>
      </div>
    </div>
  );
}
