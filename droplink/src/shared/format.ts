export function formatBytes(bytes: number): string {
  if (bytes <= 0) {
    return "0 B";
  }
  const units = ["B", "KB", "MB", "GB", "TB"];
  let value = bytes;
  let idx = 0;
  while (value >= 1024 && idx < units.length - 1) {
    value /= 1024;
    idx += 1;
  }
  return idx === 0 ? `${Math.round(value)} B` : `${value.toFixed(1)} ${units[idx]}`;
}

export function formatDuration(seconds: number): string {
  if (!Number.isFinite(seconds) || seconds <= 0) {
    return "0s";
  }
  const rounded = Math.ceil(seconds);
  if (rounded < 60) {
    return `${rounded}s`;
  }
  const mins = Math.floor(rounded / 60);
  const secs = rounded % 60;
  if (mins < 60) {
    return `${mins}m ${secs}s`;
  }
  const hrs = Math.floor(mins / 60);
  const remMins = mins % 60;
  return `${hrs}h ${remMins}m`;
}

export function sanitizeRelativePath(rawPath: string): string | null {
  const parts = rawPath.split(/[\\/]+/).filter((segment) => segment.length > 0);
  if (parts.length === 0) {
    return null;
  }
  const cleaned: string[] = [];
  for (const part of parts) {
    if (part === "." || part === "..") {
      return null;
    }
    if (part.includes(":")) {
      return null;
    }
    const safe = part.replace(/[*?"<>|]/g, "_");
    cleaned.push(safe);
  }
  return cleaned.join("/");
}
