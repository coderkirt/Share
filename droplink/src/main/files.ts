import fs from "fs";
import path from "path";
import { TRANSFER_PART_SUFFIX } from "../shared/constants";
import { sanitizeRelativePath } from "../shared/format";
import { FileManifestItem } from "../shared/types";

export interface LocalFileEntry extends FileManifestItem {
  fullPath: string;
}

export interface DestinationPaths {
  finalPath: string;
  partPath: string;
}

async function walkDirectory(
  rootDir: string,
  relPrefix: string,
  out: LocalFileEntry[]
): Promise<void> {
  const entries = await fs.promises.readdir(rootDir, { withFileTypes: true });
  entries.sort((a, b) => a.name.localeCompare(b.name));

  for (const entry of entries) {
    if (entry.isSymbolicLink()) {
      continue;
    }
    const fullPath = path.join(rootDir, entry.name);
    const relPath = relPrefix ? `${relPrefix}/${entry.name}` : entry.name;

    if (entry.isDirectory()) {
      await walkDirectory(fullPath, relPath, out);
    } else if (entry.isFile()) {
      const stat = await fs.promises.stat(fullPath);
      out.push({
        index: out.length,
        relativePath: relPath,
        size: stat.size,
        fullPath
      });
    }
  }
}

export async function buildFileManifest(inputPaths: string[]): Promise<{
  files: LocalFileEntry[];
  totalBytes: number;
}> {
  const files: LocalFileEntry[] = [];
  const seen = new Set<string>();

  for (const rawPath of inputPaths) {
    const resolved = path.resolve(rawPath);
    if (seen.has(resolved)) {
      continue;
    }
    seen.add(resolved);

    const stat = await fs.promises.stat(resolved);
    const baseName = path.basename(resolved);

    if (stat.isDirectory()) {
      await walkDirectory(resolved, baseName, files);
    } else if (stat.isFile()) {
      files.push({
        index: files.length,
        relativePath: baseName,
        size: stat.size,
        fullPath: resolved
      });
    }
  }

  let totalBytes = 0;
  for (const file of files) {
    totalBytes += file.size;
  }

  return { files, totalBytes };
}

export async function resolveUniqueDestination(
  baseDir: string,
  rawRelativePath: string
): Promise<DestinationPaths | null> {
  const safeRel = sanitizeRelativePath(rawRelativePath);
  if (!safeRel) {
    return null;
  }

  const normalizedBase = path.resolve(baseDir);
  const initialTarget = path.resolve(normalizedBase, ...safeRel.split("/"));
  const baseWithSep = normalizedBase.endsWith(path.sep)
    ? normalizedBase
    : normalizedBase + path.sep;

  if (!initialTarget.startsWith(baseWithSep)) {
    return null;
  }

  const targetDir = path.dirname(initialTarget);
  await fs.promises.mkdir(targetDir, { recursive: true });

  const ext = path.extname(initialTarget);
  const stem = path.basename(initialTarget, ext);

  let candidate = initialTarget;
  let counter = 1;
  while (
    fs.existsSync(candidate) ||
    fs.existsSync(candidate + TRANSFER_PART_SUFFIX)
  ) {
    candidate = path.join(targetDir, `${stem} (${counter})${ext}`);
    counter += 1;
  }

  return {
    finalPath: candidate,
    partPath: candidate + TRANSFER_PART_SUFFIX
  };
}
