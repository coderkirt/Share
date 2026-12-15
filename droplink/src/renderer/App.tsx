import { useEffect, useState } from "react";
import {
  AppStateSnapshot,
  FirewallStatus,
  IncomingOfferPrompt,
  PeerDevice,
  ReceivingMode,
  TransferFinishedSummary,
  TransferProgress
} from "../shared/types";
import FirewallModal from "./components/FirewallModal";
import HistoryDrawer from "./components/HistoryDrawer";
import RadarView from "./components/RadarView";
import ReceiveModal from "./components/ReceiveModal";
import SettingsModal from "./components/SettingsModal";
import TransferCard from "./components/TransferCard";

export default function App() {
  const [state, setState] = useState<AppStateSnapshot | null>(null);
  const [queuedPaths, setQueuedPaths] = useState<string[]>([]);
  const [activeTransfer, setActiveTransfer] = useState<TransferProgress | null>(null);
  const [finishedSummary, setFinishedSummary] = useState<TransferFinishedSummary | null>(null);
  const [pendingOffer, setPendingOffer] = useState<IncomingOfferPrompt | null>(null);
  const [firewallWarning, setFirewallWarning] = useState<FirewallStatus | null>(null);
  const [historyOpen, setHistoryOpen] = useState(false);
  const [settingsOpen, setSettingsOpen] = useState(false);
  const [firewallModalOpen, setFirewallModalOpen] = useState(false);
  const [errorBanner, setErrorBanner] = useState<string | null>(null);

  useEffect(() => {
    let mounted = true;
    void window.droplink.getState().then((initial) => {
      if (!mounted) {
        return;
      }
      setState(initial);
      setActiveTransfer(initial.activeTransfer);
      setPendingOffer(initial.pendingOffer);
      if (initial.firewall.hasIssue) {
        setFirewallWarning(initial.firewall);
      }
    });

    const unsubState = window.droplink.onStateUpdated((next) => {
      setState(next);
      setPendingOffer(next.pendingOffer);
      if (!next.activeTransfer) {
        setActiveTransfer(null);
      }
      setFirewallWarning(next.firewall.hasIssue ? next.firewall : null);
    });

    const unsubOffer = window.droplink.onIncomingOffer((offer) => {
      setPendingOffer(offer);
    });

    const unsubProgress = window.droplink.onTransferProgress((progress) => {
      setActiveTransfer(progress);
      if (progress.status === "transferring" || progress.status === "pending") {
        setFinishedSummary(null);
      }
    });

    const unsubFinished = window.droplink.onTransferFinished((summary) => {
      setFinishedSummary(summary);
      if (summary.status !== "completed") {
        setActiveTransfer(null);
      }
    });

    const unsubFirewall = window.droplink.onFirewallWarning((warning) => {
      setFirewallWarning(warning.hasIssue ? warning : null);
    });

    return () => {
      mounted = false;
      unsubState();
      unsubOffer();
      unsubProgress();
      unsubFinished();
      unsubFirewall();
    };
  }, []);

  if (!state) {
    return (
      <div className="app-shell" style={{ alignItems: "center", justifyContent: "center" }}>
        Loading DropLink...
      </div>
    );
  }

  const queueUniquePaths = (incoming: string[]) => {
    setQueuedPaths((prev) => {
      const merged = new Set(prev);
      for (const p of incoming) {
        merged.add(p);
      }
      return Array.from(merged);
    });
  };

  const handleChooseFiles = async () => {
    const picked = await window.droplink.pickFiles();
    if (picked.length > 0) {
      queueUniquePaths(picked);
    }
  };

  const handleChooseFolder = async () => {
    const picked = await window.droplink.pickFolder();
    if (picked.length > 0) {
      queueUniquePaths(picked);
    }
  };

  const handleSendToPeer = async (peer: PeerDevice, overridePaths?: string[]) => {
    setErrorBanner(null);
    let pathsToSend = overridePaths && overridePaths.length > 0 ? overridePaths : queuedPaths;

    if (pathsToSend.length === 0) {
      const picked = await window.droplink.pickFiles();
      if (picked.length === 0) {
        return;
      }
      pathsToSend = picked;
    }

    if (!overridePaths) {
      setQueuedPaths([]);
    }

    try {
      setFinishedSummary(null);
      await window.droplink.sendFiles({ peerId: peer.id, filePaths: pathsToSend });
    } catch (err) {
      setErrorBanner(err instanceof Error ? err.message : String(err));
    }
  };

  const cycleReceivingMode = async () => {
    const order: ReceivingMode[] = ["everyone", "contacts", "off"];
    const nextIdx = (order.indexOf(state.settings.receivingMode) + 1) % order.length;
    await window.droplink.updateSettings({ receivingMode: order[nextIdx] });
  };

  const modeDotClass =
    state.settings.receivingMode === "off"
      ? "dot dot-off"
      : state.settings.receivingMode === "contacts"
        ? "dot dot-contacts"
        : "dot";

  const modeLabel =
    state.settings.receivingMode === "off"
      ? "Receiving: Off"
      : state.settings.receivingMode === "contacts"
        ? "Contacts Only"
        : "Everyone";

  return (
    <div className="app-shell">
      <header className="topbar">
        <div className="brand">
          <div className="brand-mark">D</div>
          <div>
            <div className="brand-title">DropLink</div>
            <div className="brand-sub">
              {state.settings.deviceName} · {state.localIp}:{state.localPort}
            </div>
          </div>
        </div>

        <div className="topbar-actions">
          <button
            className="mode-pill"
            onClick={() => void cycleReceivingMode()}
            title="Click to cycle receiving mode"
          >
            <span className={modeDotClass} />
            {modeLabel}
          </button>
          <button className="btn" onClick={() => void window.droplink.refreshDiscovery()}>
            Scan
          </button>
          <button className="btn" onClick={() => setHistoryOpen(true)}>
            History ({state.history.length})
          </button>
          <button className="btn" onClick={() => setSettingsOpen(true)}>
            Settings
          </button>
        </div>
      </header>

      {firewallWarning && firewallWarning.hasIssue && (
        <div className="banner-warning">
          <span>{firewallWarning.message}</span>
          <button className="btn" onClick={() => setFirewallModalOpen(true)}>
            Windows Firewall Help
          </button>
        </div>
      )}

      {errorBanner && (
        <div className="banner-warning" style={{ background: "var(--danger-soft)" }}>
          <span>{errorBanner}</span>
          <button className="btn" onClick={() => setErrorBanner(null)}>
            Dismiss
          </button>
        </div>
      )}

      <main className="main-stage">
        <RadarView
          peers={state.peers}
          queuedPaths={queuedPaths}
          receivingOff={state.settings.receivingMode === "off"}
          onChooseFiles={() => void handleChooseFiles()}
          onChooseFolder={() => void handleChooseFolder()}
          onClearQueue={() => setQueuedPaths([])}
          onQueuePaths={queueUniquePaths}
          onSendToPeer={(peer, paths) => void handleSendToPeer(peer, paths)}
        />
      </main>

      <TransferCard
        transfer={activeTransfer}
        finished={finishedSummary}
        downloadDir={state.settings.downloadDir}
        onCancel={(id) => void window.droplink.cancelTransfer(id)}
        onOpenFolder={(dir) => void window.droplink.openFolder(dir)}
        onDismiss={() => {
          setFinishedSummary(null);
          setActiveTransfer(null);
        }}
      />

      {pendingOffer && (
        <ReceiveModal
          offer={pendingOffer}
          onRespond={(transferId, accepted, trustSender) => {
            setPendingOffer(null);
            void window.droplink.respondOffer({ transferId, accepted, trustSender });
          }}
        />
      )}

      <HistoryDrawer
        open={historyOpen}
        history={state.history}
        onClose={() => setHistoryOpen(false)}
        onClear={() => void window.droplink.clearHistory()}
        onOpenFolder={(dir) => void window.droplink.openFolder(dir)}
      />

      <SettingsModal
        open={settingsOpen}
        state={state}
        onClose={() => setSettingsOpen(false)}
        onSaveName={async (name) => {
          await window.droplink.updateSettings({ deviceName: name });
        }}
        onChangeMode={async (mode) => {
          await window.droplink.updateSettings({ receivingMode: mode });
        }}
        onPickDownloadDir={async () => {
          await window.droplink.pickDownloadDir();
        }}
        onOpenFolder={async () => {
          await window.droplink.openFolder();
        }}
        onRemoveContact={async (id) => {
          await window.droplink.removeContact(id);
        }}
        onOpenFirewallHelp={() => {
          setSettingsOpen(false);
          setFirewallModalOpen(true);
        }}
      />

      <FirewallModal
        open={firewallModalOpen}
        port={state.localPort}
        message={firewallWarning?.message || ""}
        onClose={() => setFirewallModalOpen(false)}
      />
    </div>
  );
}
