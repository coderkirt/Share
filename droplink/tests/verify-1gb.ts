import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { loadOrCreateCertificate } from "../src/main/cert";
import { DiscoveryManager } from "../src/main/discovery";
import { DropLinkServer } from "../src/main/server";
import { SettingsStore } from "../src/main/settings";
import { TransferClient } from "../src/main/transferClient";
import { TransferServer } from "../src/main/transferServer";
import { IncomingOfferPrompt, PeerDevice } from "../src/shared/types";

const ONE_GIB = 1024 * 1024 * 1024;

function sha256File(filePath: string): Promise<string> {
  return new Promise((resolve, reject) => {
    const hash = crypto.createHash("sha256");
    const stream = fs.createReadStream(filePath, { highWaterMark: 256 * 1024 });
    stream.on("data", (chunk) => hash.update(chunk));
    stream.on("end", () => resolve(hash.digest("hex")));
    stream.on("error", reject);
  });
}

async function createTemp1GbFile(filePath: string): Promise<void> {
  const chunk = crypto.randomBytes(1024 * 1024);
  const out = fs.createWriteStream(filePath);
  for (let mb = 0; mb < 1024; mb++) {
    if (!out.write(chunk)) {
      await new Promise<void>((resolve) => out.once("drain", resolve));
    }
  }
  await new Promise<void>((resolve, reject) => {
    out.on("finish", resolve);
    out.on("error", reject);
    out.end();
  });
}

async function runReceiverChild(): Promise<void> {
  const port = Number(process.env.VERIFY_PORT);
  const userDir = process.env.VERIFY_USER_DIR || "";
  const dlDir = process.env.VERIFY_DL_DIR || "";
  const name = process.env.VERIFY_NAME || "ReceiverPC";

  const store = new SettingsStore(userDir, dlDir);
  store.updateSettings({ deviceName: name, receivingMode: "everyone", downloadDir: dlDir });
  const cert = loadOrCreateCertificate(userDir);
  const server = new DropLinkServer(cert, port);
  const transferServer = new TransferServer(server, store);
  await server.start();

  const settings = store.getSettings();
  const discovery = new DiscoveryManager({
    deviceId: settings.deviceId,
    deviceName: settings.deviceName,
    receivingMode: settings.receivingMode,
    fingerprint: cert.fingerprint,
    port
  });
  discovery.start();

  transferServer.on("incoming-offer", (offer: IncomingOfferPrompt) => {
    transferServer.respondToOffer(offer.transferId, true, false);
  });

  transferServer.on("transfer-finished", (summary: { status: string }) => {
    process.stdout.write(`RECV_DONE:${summary.status}\n`);
    setTimeout(() => {
      discovery.stop();
      server.stop();
      process.exit(summary.status === "completed" ? 0 : 1);
    }, 200);
  });

  process.stdout.write(`RECV_READY:${port}:${settings.deviceId}\n`);
}

async function runCoordinator(): Promise<void> {
  const tmpRoot = fs.mkdtempSync(path.join(os.tmpdir(), "droplink-1gb-"));
  const recvUserDir = path.join(tmpRoot, "recv-user");
  const recvDlDir = path.join(tmpRoot, "recv-dl");
  const sendUserDir = path.join(tmpRoot, "send-user");
  const sendDlDir = path.join(tmpRoot, "send-dl");
  const srcFile = path.join(tmpRoot, "one-gigabyte.bin");

  console.log("1. Creating 1 GB test file...");
  await createTemp1GbFile(srcFile);
  assert.equal(fs.statSync(srcFile).size, ONE_GIB);
  const expectedSha = await sha256File(srcFile);
  console.log(`   Created 1 GB file (SHA-256: ${expectedSha.slice(0, 16)}...)`);

  const recvPort = 45212;
  const sendPort = 45211;

  console.log(`2. Launching receiver child process on port ${recvPort}...`);
  const child = spawn(process.execPath, [__filename], {
    env: {
      ...process.env,
      VERIFY_ROLE: "receiver",
      VERIFY_PORT: String(recvPort),
      VERIFY_USER_DIR: recvUserDir,
      VERIFY_DL_DIR: recvDlDir,
      VERIFY_NAME: "Receiver-B"
    },
    stdio: ["ignore", "pipe", "pipe"]
  });

  let receiverId = "";
  let recvDoneResolve: (status: string) => void;
  const recvDonePromise = new Promise<string>((r) => {
    recvDoneResolve = r;
  });

  await new Promise<void>((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error("Receiver failed to start")), 10000);
    child.stdout.on("data", (buf: Buffer) => {
      const text = buf.toString("utf8");
      for (const line of text.split(/\r?\n/)) {
        if (line.startsWith("RECV_READY:")) {
          const parts = line.split(":");
          receiverId = parts[2] || "";
          clearTimeout(timer);
          resolve();
        } else if (line.startsWith("RECV_DONE:")) {
          recvDoneResolve(line.slice("RECV_DONE:".length));
        }
      }
    });
    child.stderr.on("data", (buf: Buffer) => {
      process.stderr.write(buf);
    });
  });

  const sendStore = new SettingsStore(sendUserDir, sendDlDir);
  sendStore.updateSettings({ deviceName: "Sender-A", receivingMode: "everyone" });
  const sendCert = loadOrCreateCertificate(sendUserDir);
  const sendServer = new DropLinkServer(sendCert, sendPort);
  await sendServer.start();
  const transferClient = new TransferClient(sendStore, sendCert);

  const discovery = new DiscoveryManager({
    deviceId: sendStore.getSettings().deviceId,
    deviceName: "Sender-A",
    receivingMode: "everyone",
    fingerprint: sendCert.fingerprint,
    port: sendPort
  });

  try {
    console.log("3. Waiting for mDNS discovery within 5 seconds...");
    const discStart = Date.now();
    const discoveredPeer = await new Promise<PeerDevice>((resolve, reject) => {
      const timeout = setTimeout(
        () => reject(new Error("Did not discover receiver via mDNS within 5 seconds")),
        5000
      );
      discovery.on("peers-changed", (peers: PeerDevice[]) => {
        const match = peers.find((p) => p.id === receiverId || p.name === "Receiver-B");
        if (match) {
          clearTimeout(timeout);
          resolve(match);
        }
      });
      discovery.start();
    });
    const discMs = Date.now() - discStart;
    console.log(
      `   Discovered "${discoveredPeer.name}" at ${discoveredPeer.ip}:${discoveredPeer.port} in ${discMs} ms`
    );

    const peerTarget: PeerDevice = {
      ...discoveredPeer,
      ip: "127.0.0.1"
    };

    console.log("4. Streaming 1 GB file over TLS + monitoring RAM and event loop...");
    let maxRssBytes = 0;
    let maxLagMs = 0;
    let lastTick = Date.now();
    const monitor = setInterval(() => {
      const now = Date.now();
      const lag = now - lastTick - 100;
      if (lag > maxLagMs) {
        maxLagMs = lag;
      }
      lastTick = now;
      const rss = process.memoryUsage().rss;
      if (rss > maxRssBytes) {
        maxRssBytes = rss;
      }
    }, 100);

    const xferStart = Date.now();
    await transferClient.sendFiles(peerTarget, [srcFile]);
    const recvStatus = await recvDonePromise;
    clearInterval(monitor);

    const elapsedSec = (Date.now() - xferStart) / 1000;
    const speedMbPerSec = 1024 / elapsedSec;
    const peakRssMb = maxRssBytes / (1024 * 1024);

    assert.equal(recvStatus, "completed");

    const receivedFile = path.join(recvDlDir, "one-gigabyte.bin");
    assert.equal(fs.statSync(receivedFile).size, ONE_GIB);
    const actualSha = await sha256File(receivedFile);
    assert.equal(actualSha, expectedSha);

    console.log(`   1 GB transfer completed in ${elapsedSec.toFixed(2)} s (${speedMbPerSec.toFixed(1)} MB/s)`);
    console.log(`   Peak RSS: ${peakRssMb.toFixed(1)} MB, Max event-loop lag: ${maxLagMs} ms`);
    console.log(`   SHA-256 matched: ${actualSha}`);
  } finally {
    discovery.stop();
    sendServer.stop();
    child.kill();
    fs.rmSync(tmpRoot, { recursive: true, force: true });
  }
}

if (process.env.VERIFY_ROLE === "receiver") {
  void runReceiverChild();
} else {
  void runCoordinator().catch((err) => {
    console.error(err);
    process.exit(1);
  });
}
