import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import test from "node:test";
import { loadOrCreateCertificate } from "../src/main/cert";
import { DropLinkServer } from "../src/main/server";
import { SettingsStore } from "../src/main/settings";
import { TransferClient } from "../src/main/transferClient";
import { TransferServer } from "../src/main/transferServer";
import { sanitizeRelativePath } from "../src/shared/format";
import { IncomingOfferPrompt, PeerDevice } from "../src/shared/types";

function sha256File(filePath: string): Promise<string> {
  return new Promise((resolve, reject) => {
    const hash = crypto.createHash("sha256");
    const stream = fs.createReadStream(filePath);
    stream.on("data", (chunk) => hash.update(chunk));
    stream.on("end", () => resolve(hash.digest("hex")));
    stream.on("error", reject);
  });
}

async function createPeerEnv(name: string, rootDir: string) {
  const userDir = path.join(rootDir, `${name}-user`);
  const dlDir = path.join(rootDir, `${name}-downloads`);
  const store = new SettingsStore(userDir, dlDir);
  store.updateSettings({
    deviceName: name,
    receivingMode: "everyone",
    downloadDir: dlDir
  });
  const cert = loadOrCreateCertificate(userDir);
  const server = new DropLinkServer(cert, 0);
  const transferServer = new TransferServer(server, store);
  const transferClient = new TransferClient(store, cert);
  const port = await server.start();

  const peer: PeerDevice = {
    id: store.getSettings().deviceId,
    name,
    host: "127.0.0.1",
    ip: "127.0.0.1",
    port,
    fingerprint: cert.fingerprint,
    receivingMode: "everyone",
    platform: process.platform,
    lastSeen: Date.now()
  };

  return {
    store,
    cert,
    server,
    transferServer,
    transferClient,
    peer,
    dlDir,
    cleanup: () => {
      server.stop();
    }
  };
}

test("sanitizeRelativePath rejects traversal and normalizes slashes", () => {
  assert.equal(sanitizeRelativePath("docs\\report.pdf"), "docs/report.pdf");
  assert.equal(sanitizeRelativePath("../secret.txt"), null);
  assert.equal(sanitizeRelativePath("C:\\Windows\\system.ini"), null);
});

test("end-to-end TLS transfer of folder & files verifies SHA-256", async () => {
  const tmpRoot = fs.mkdtempSync(path.join(os.tmpdir(), "droplink-e2e-"));
  const sender = await createPeerEnv("Sender", tmpRoot);
  const receiver = await createPeerEnv("Receiver", tmpRoot);

  try {
    const srcFolder = path.join(tmpRoot, "bundle");
    const subFolder = path.join(srcFolder, "nested");
    fs.mkdirSync(subFolder, { recursive: true });
    const fileA = path.join(srcFolder, "alpha.txt");
    const fileB = path.join(subFolder, "binary.dat");
    fs.writeFileSync(fileA, "hello droplink e2e", "utf8");
    fs.writeFileSync(fileB, crypto.randomBytes(512 * 1024));

    receiver.transferServer.on("incoming-offer", (offer: IncomingOfferPrompt) => {
      assert.equal(offer.files.length, 2);
      receiver.transferServer.respondToOffer(offer.transferId, true, true);
    });

    const finishedPromise = new Promise<string>((resolve) => {
      receiver.transferServer.on("transfer-finished", (s: { status: string }) => {
        resolve(s.status);
      });
    });

    await sender.transferClient.sendFiles(receiver.peer, [srcFolder]);
    const recvStatus = await finishedPromise;
    assert.equal(recvStatus, "completed");

    const outA = path.join(receiver.dlDir, "bundle", "alpha.txt");
    const outB = path.join(receiver.dlDir, "bundle", "nested", "binary.dat");
    assert.equal(fs.readFileSync(outA, "utf8"), "hello droplink e2e");
    assert.equal(await sha256File(outB), await sha256File(fileB));
    assert.equal(receiver.store.getContacts().length, 1);
  } finally {
    sender.cleanup();
    receiver.cleanup();
    fs.rmSync(tmpRoot, { recursive: true, force: true });
  }
});

test("declining transfer and contacts-only mode work cleanly", async () => {
  const tmpRoot = fs.mkdtempSync(path.join(os.tmpdir(), "droplink-decline-"));
  const sender = await createPeerEnv("Sender", tmpRoot);
  const receiver = await createPeerEnv("Receiver", tmpRoot);

  try {
    const srcFile = path.join(tmpRoot, "sample.bin");
    fs.writeFileSync(srcFile, crypto.randomBytes(64 * 1024));

    receiver.transferServer.once("incoming-offer", (offer: IncomingOfferPrompt) => {
      receiver.transferServer.respondToOffer(offer.transferId, false, false);
    });

    await sender.transferClient.sendFiles(receiver.peer, [srcFile]);
    assert.equal(fs.existsSync(path.join(receiver.dlDir, "sample.bin")), false);
    assert.equal(sender.store.getHistory()[0]?.status, "declined");
    assert.equal(receiver.store.getHistory()[0]?.status, "declined");

    receiver.store.updateSettings({ receivingMode: "contacts" });
    await sender.transferClient.sendFiles(receiver.peer, [srcFile]);
    assert.equal(sender.store.getHistory()[0]?.status, "declined");
  } finally {
    sender.cleanup();
    receiver.cleanup();
    fs.rmSync(tmpRoot, { recursive: true, force: true });
  }
});

test("cancelling active transfer cleans up .part files", async () => {
  const tmpRoot = fs.mkdtempSync(path.join(os.tmpdir(), "droplink-cancel-"));
  const sender = await createPeerEnv("Sender", tmpRoot);
  const receiver = await createPeerEnv("Receiver", tmpRoot);

  try {
    const bigFile = path.join(tmpRoot, "large.bin");
    fs.writeFileSync(bigFile, crypto.randomBytes(24 * 1024 * 1024));

    let activeId = "";
    let offerSeen = false;
    receiver.transferServer.once("incoming-offer", (offer: IncomingOfferPrompt) => {
      offerSeen = true;
      activeId = offer.transferId;
      receiver.transferServer.respondToOffer(offer.transferId, true, false);
    });

    let cancelled = false;
    receiver.transferServer.on("transfer-progress", (p) => {
      if (!cancelled && p.bytesTransferred > 0) {
        cancelled = true;
        receiver.transferServer.cancelTransfer(activeId);
      }
    });

    await sender.transferClient.sendFiles(receiver.peer, [bigFile]).catch(() => undefined);
    await new Promise((r) => setTimeout(r, 150));

    assert.equal(offerSeen, true);
    assert.equal(cancelled, true);
    const remaining = fs.existsSync(receiver.dlDir) ? fs.readdirSync(receiver.dlDir) : [];
    assert.equal(remaining.length, 0);
  } finally {
    sender.cleanup();
    receiver.cleanup();
    fs.rmSync(tmpRoot, { recursive: true, force: true });
  }
});
