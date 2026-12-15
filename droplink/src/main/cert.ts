import { app } from "electron";
import crypto from "crypto";
import fs from "fs";
import path from "path";
import selfsigned from "selfsigned";

export interface DeviceCertificate {
  key: string;
  cert: string;
  fingerprint: string;
}

export function loadOrCreateCertificate(customUserDataDir?: string): DeviceCertificate {
  const electronUserData =
    app && typeof app.getPath === "function" ? app.getPath("userData") : ".";
  const baseDir = customUserDataDir || electronUserData;
  fs.mkdirSync(baseDir, { recursive: true });
  const certPath = path.join(baseDir, "droplink-cert.json");

  try {
    if (fs.existsSync(certPath)) {
      const raw = fs.readFileSync(certPath, "utf8");
      const parsed = JSON.parse(raw) as Partial<DeviceCertificate>;
      if (parsed.key && parsed.cert && parsed.fingerprint) {
        const x509 = new crypto.X509Certificate(parsed.cert);
        if (x509.validToDate.getTime() > Date.now() + 86400000) {
          return {
            key: parsed.key,
            cert: parsed.cert,
            fingerprint: x509.fingerprint256
          };
        }
      }
    }
  } catch {
  }

  const generated = selfsigned.generate(
    [{ name: "commonName", value: "DropLink Peer" }],
    {
      keySize: 2048,
      days: 365,
      algorithm: "sha256"
    }
  );

  const x509 = new crypto.X509Certificate(generated.cert);
  const result: DeviceCertificate = {
    key: generated.private,
    cert: generated.cert,
    fingerprint: x509.fingerprint256
  };

  fs.writeFileSync(certPath, JSON.stringify(result, null, 2), "utf8");
  return result;
}
