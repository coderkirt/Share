import { DropLinkApi } from "../shared/types";

declare global {
  interface Window {
    droplink: DropLinkApi;
  }
}

export {};
