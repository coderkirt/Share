import { useEffect, useState } from "react";
import { AppStateSnapshot, ReceivingMode } from "../shared/types";

export default function App() {
  const [state, setState] = useState<AppStateSnapshot | null>(null);
  const [nameInput, setNameInput] = useState("");

  useEffect(() => {
    let mounted = true;
    void window.droplink.getState().then((initial) => {
      if (mounted) {
        setState(initial);
        setNameInput(initial.settings.deviceName);
      }
    });

    const unsub = window.droplink.onStateUpdated((next) => {
      setState(next);
    });

    return () => {
      mounted = false;
      unsub();
    };
  }, []);

  if (!state) {
    return <div style={{ padding: 24 }}>Starting DropLink...</div>;
  }

  const saveDeviceName = async () => {
    const updated = await window.droplink.updateSettings({ deviceName: nameInput });
    setNameInput(updated.deviceName);
  };

  const changeMode = async (mode: ReceivingMode) => {
    await window.droplink.updateSettings({ receivingMode: mode });
  };

  return (
    <div style={{ padding: 24, maxWidth: 880, margin: "0 auto" }}>
      <header style={{ display: "flex", justifyContent: "space-between", alignItems: "center" }}>
        <div>
          <h1 style={{ margin: 0, fontSize: 24 }}>DropLink</h1>
          <p style={{ margin: "4px 0 0", color: "var(--text-muted)", fontSize: 13 }}>
            {state.localIp}:{state.localPort} · ID {state.settings.deviceId.slice(0, 8)}
          </p>
        </div>
        <div style={{ display: "flex", gap: 8, alignItems: "center" }}>
          <select
            value={state.settings.receivingMode}
            onChange={(e) => void changeMode(e.target.value as ReceivingMode)}
            style={{
              padding: "6px 10px",
              borderRadius: 8,
              border: "1px solid var(--border)",
              background: "var(--surface)"
            }}
          >
            <option value="everyone">Receiving: Everyone</option>
            <option value="contacts">Receiving: Contacts only</option>
            <option value="off">Receiving: Off</option>
          </select>
          <button
            onClick={() => void window.droplink.refreshDiscovery()}
            style={{
              padding: "6px 12px",
              borderRadius: 8,
              border: "1px solid var(--border)",
              background: "var(--surface)",
              cursor: "pointer"
            }}
          >
            Refresh
          </button>
        </div>
      </header>

      <section
        style={{
          marginTop: 18,
          padding: 14,
          borderRadius: 12,
          background: "var(--surface)",
          border: "1px solid var(--border)",
          display: "flex",
          gap: 8,
          alignItems: "center"
        }}
      >
        <span style={{ fontSize: 14, color: "var(--text-muted)" }}>Device name:</span>
        <input
          value={nameInput}
          onChange={(e) => setNameInput(e.target.value)}
          style={{
            flex: 1,
            padding: "6px 10px",
            borderRadius: 8,
            border: "1px solid var(--border)",
            background: "var(--bg)"
          }}
        />
        <button
          onClick={() => void saveDeviceName()}
          style={{
            padding: "6px 14px",
            borderRadius: 8,
            border: "none",
            background: "var(--accent)",
            color: "#fff",
            cursor: "pointer"
          }}
        >
          Save
        </button>
      </section>

      <section style={{ marginTop: 20 }}>
        <h2 style={{ fontSize: 16, marginBottom: 10 }}>
          Nearby Devices ({state.peers.length})
        </h2>
        {state.peers.length === 0 ? (
          <div
            style={{
              padding: 24,
              borderRadius: 12,
              background: "var(--surface)",
              border: "1px dashed var(--border)",
              color: "var(--text-muted)",
              textAlign: "center"
            }}
          >
            Scanning local Wi-Fi/LAN for DropLink devices...
          </div>
        ) : (
          <div style={{ display: "flex", flexWrap: "wrap", gap: 12 }}>
            {state.peers.map((peer) => (
              <div
                key={peer.id}
                style={{
                  padding: 14,
                  minWidth: 190,
                  borderRadius: 12,
                  background: "var(--surface)",
                  border: "1px solid var(--border)"
                }}
              >
                <div style={{ fontWeight: 600 }}>{peer.name}</div>
                <div style={{ fontSize: 12, color: "var(--text-muted)", marginTop: 4 }}>
                  {peer.ip}:{peer.port} ({peer.receivingMode})
                </div>
              </div>
            ))}
          </div>
        )}
      </section>
    </div>
  );
}
