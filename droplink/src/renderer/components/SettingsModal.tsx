import { useEffect, useState } from "react";
import { AppStateSnapshot, ReceivingMode } from "../../shared/types";

interface SettingsModalProps {
  open: boolean;
  state: AppStateSnapshot;
  onClose: () => void;
  onSaveName: (name: string) => Promise<void>;
  onChangeMode: (mode: ReceivingMode) => Promise<void>;
  onPickDownloadDir: () => Promise<void>;
  onOpenFolder: () => Promise<void>;
  onRemoveContact: (id: string) => Promise<void>;
  onOpenFirewallHelp: () => void;
}

export default function SettingsModal({
  open,
  state,
  onClose,
  onSaveName,
  onChangeMode,
  onPickDownloadDir,
  onOpenFolder,
  onRemoveContact,
  onOpenFirewallHelp
}: SettingsModalProps) {
  const [nameInput, setNameInput] = useState(state.settings.deviceName);
  const [savedNotice, setSavedNotice] = useState(false);

  useEffect(() => {
    if (open) {
      setNameInput(state.settings.deviceName);
      setSavedNotice(false);
    }
  }, [open, state.settings.deviceName]);

  if (!open) {
    return null;
  }

  const handleSaveName = async () => {
    await onSaveName(nameInput);
    setSavedNotice(true);
    setTimeout(() => setSavedNotice(false), 1500);
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-card" onClick={(e) => e.stopPropagation()}>
        <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center" }}>
          <h2 style={{ margin: 0, fontSize: 18 }}>Settings</h2>
          <button className="btn" onClick={onClose}>
            Done
          </button>
        </div>

        <div className="field-group">
          <div className="field-label">Device Name</div>
          <div style={{ display: "flex", gap: 8 }}>
            <input
              className="text-input"
              style={{ flex: 1 }}
              value={nameInput}
              onChange={(e) => setNameInput(e.target.value)}
            />
            <button className="btn btn-primary" onClick={() => void handleSaveName()}>
              {savedNotice ? "Saved" : "Save"}
            </button>
          </div>
        </div>

        <div className="field-group">
          <div className="field-label">Receiving Mode</div>
          <div className="segmented">
            {(["off", "contacts", "everyone"] as ReceivingMode[]).map((mode) => (
              <button
                key={mode}
                className={state.settings.receivingMode === mode ? "active" : ""}
                onClick={() => void onChangeMode(mode)}
              >
                {mode === "off" ? "Off" : mode === "contacts" ? "Contacts only" : "Everyone"}
              </button>
            ))}
          </div>
        </div>

        <div className="field-group">
          <div className="field-label">Save Received Files To</div>
          <div className="code-box">{state.settings.downloadDir}</div>
          <div style={{ display: "flex", gap: 8 }}>
            <button className="btn" onClick={() => void onPickDownloadDir()}>
              Change folder
            </button>
            <button className="btn" onClick={() => void onOpenFolder()}>
              Open folder
            </button>
          </div>
        </div>

        <div className="field-group">
          <div className="field-label">Trusted Contacts ({state.contacts.length})</div>
          {state.contacts.length === 0 ? (
            <div style={{ fontSize: 12, color: "var(--text-muted)" }}>
              No trusted contacts yet. Check &ldquo;Add to trusted contacts&rdquo; when accepting a transfer.
            </div>
          ) : (
            state.contacts.map((contact) => (
              <div
                key={contact.id}
                style={{
                  display: "flex",
                  justifyContent: "space-between",
                  alignItems: "center",
                  padding: "8px 10px",
                  borderRadius: 10,
                  border: "1px solid var(--border)",
                  background: "var(--bg)"
                }}
              >
                <div>
                  <div style={{ fontSize: 13, fontWeight: 600 }}>{contact.name}</div>
                  <div style={{ fontSize: 11, color: "var(--text-muted)" }}>
                    {contact.fingerprint.slice(0, 23)}...
                  </div>
                </div>
                <button
                  className="btn btn-danger"
                  style={{ padding: "4px 9px", fontSize: 12 }}
                  onClick={() => void onRemoveContact(contact.id)}
                >
                  Remove
                </button>
              </div>
            ))
          )}
        </div>

        <div className="field-group">
          <div className="field-label">Network &amp; Firewall</div>
          <div className="code-box">
            {state.localIp}:{state.localPort} · SHA-256 {state.localFingerprint.slice(0, 23)}...
          </div>
          <div>
            <button className="btn" onClick={onOpenFirewallHelp}>
              Windows Firewall Guide
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
