export const SERVICE_TYPE = "droplink";
export const PROTOCOL_VERSION = "1";
export const CHUNK_SIZE_BYTES = 64 * 1024;
export const DISCOVERY_POLL_MS = 3000;
export const TRANSFER_PART_SUFFIX = ".droplink-part";

export const IPC_CHANNELS = {
  GET_STATE: "droplink:get-state",
  UPDATE_SETTINGS: "droplink:update-settings",
  REFRESH_DISCOVERY: "droplink:refresh-discovery",
  PICK_FILES: "droplink:pick-files",
  PICK_FOLDER: "droplink:pick-folder",
  PICK_DOWNLOAD_DIR: "droplink:pick-download-dir",
  OPEN_FOLDER: "droplink:open-folder",
  SEND_FILES: "droplink:send-files",
  RESPOND_OFFER: "droplink:respond-offer",
  CANCEL_TRANSFER: "droplink:cancel-transfer",
  REMOVE_CONTACT: "droplink:remove-contact",
  TRUST_CONTACT: "droplink:trust-contact",
  CLEAR_HISTORY: "droplink:clear-history",
  STATE_UPDATED: "droplink:state-updated",
  INCOMING_OFFER: "droplink:incoming-offer",
  TRANSFER_PROGRESS: "droplink:transfer-progress",
  TRANSFER_FINISHED: "droplink:transfer-finished",
  FIREWALL_WARNING: "droplink:firewall-warning"
} as const;
