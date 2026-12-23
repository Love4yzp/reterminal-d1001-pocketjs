import { pick, type Language } from "./i18n";
import type { ScreenOffNative } from "./settings";

interface D1001Native extends ScreenOffNative {
  readRtc(): number;
  utcOffsetMinutes(): number;
  syncClock(): string;
  setRgb(red: number, green: number, blue: number): boolean;
  firmwareVersion(): string;
  landscape(): boolean;
  setLandscape(landscape: boolean): boolean;
  savePanelState(json: string): boolean;
  takePanelState(): string;
}

export type ClockSyncState = "offline" | "pending" | "synchronized" | "error";

function native(): D1001Native | undefined {
  return (globalThis as typeof globalThis & { d1001?: D1001Native }).d1001;
}

export function screenOffNative(): ScreenOffNative | undefined {
  return native();
}

export function readLandscape(): boolean {
  return native()?.landscape() === true;
}

export function requestLandscape(landscape: boolean): boolean {
  return native()?.setLandscape(landscape) === true;
}

export function savePanelState(json: string): boolean {
  return native()?.savePanelState(json) === true;
}

export function takePanelState(): string {
  const value = native()?.takePanelState();
  return typeof value === "string" ? value : "";
}

export function readRtcSeconds(): number | null {
  const value = native()?.readRtc() ?? -1;
  return Number.isSafeInteger(value) && value > 0 ? value : null;
}

export function readUtcOffsetMinutes(): number {
  const value = native()?.utcOffsetMinutes() ?? 0;
  return Number.isSafeInteger(value) && Math.abs(value) <= 24 * 60 ? value : 0;
}

export function syncNativeClock(): ClockSyncState {
  const value = native()?.syncClock() ?? "offline";
  return value === "pending" || value === "synchronized" || value === "offline" ? value : "error";
}

export function setNativeRgb(color: readonly [number, number, number]): boolean {
  try {
    return native()?.setRgb(...color) ?? false;
  } catch {
    return false;
  }
}

export function readFirmwareVersion(language: Language = "zh"): string {
  try {
    const version = native()?.firmwareVersion();
    return typeof version === "string" && version.length > 0 ? version : pick(language, "未知", "Unknown");
  } catch {
    return pick(language, "未知", "Unknown");
  }
}

export interface NetworkInfo {
  connected: boolean;
  ssid: string;
  address: string;
  strength: number;
  rssi: number | null;
}

interface DeviceOps {
  status(): string;
  setBrightness(percent: number): boolean;
}

interface DeviceStatus {
  display?: { brightness?: number };
}

interface WifiOps {
  status(): string;
  setEnabled(on: boolean): boolean;
  connect(slot: number): boolean;
  nextPreset?(): boolean;
}

interface WifiStatus {
  state?: string;
  ssid?: string;
  address?: string;
  strength?: number;
  rssi?: number;
}

function deviceOps(): DeviceOps | null {
  const ns = (globalThis as { device?: unknown }).device;
  if (!ns || typeof ns !== "object") return null;
  const ops = ns as Partial<DeviceOps>;
  return typeof ops.status === "function" && typeof ops.setBrightness === "function"
    ? (ops as DeviceOps)
    : null;
}

function deviceStatus(): DeviceStatus | null {
  const ops = deviceOps();
  if (!ops) return null;
  try {
    return JSON.parse(ops.status()) as DeviceStatus;
  } catch {
    return null;
  }
}

function setBrightness(value: number): boolean {
  const clamped = Math.max(0, Math.min(100, Math.round(value)));
  return deviceOps()?.setBrightness(clamped) ?? false;
}

function wifiOps(): WifiOps | undefined {
  const ns = (globalThis as { wifi?: unknown }).wifi;
  return ns && typeof ns === "object" ? (ns as WifiOps) : undefined;
}

function wifiStatus(): WifiStatus | null {
  const ops = wifiOps();
  if (
    !ops ||
    typeof ops.status !== "function" ||
    typeof ops.setEnabled !== "function" ||
    typeof ops.connect !== "function"
  )
    return null;
  try {
    return JSON.parse(ops.status()) as WifiStatus;
  } catch {
    return null;
  }
}

export function readNetwork(language: Language = "zh"): NetworkInfo {
  const status = wifiStatus();
  const connected = status?.state === "connected" && typeof status.ssid === "string" && status.ssid.length > 0;
  const fallback = pick(language, "未连接", "Offline");
  return {
    connected,
    ssid: connected ? status!.ssid! : fallback,
    address: connected && status!.address ? status!.address : fallback,
    strength: connected && typeof status!.strength === "number"
      ? Math.max(0, Math.min(3, Math.round(status!.strength)))
      : 0,
    rssi: connected && typeof status!.rssi === "number" && Number.isFinite(status!.rssi)
      ? Math.round(status!.rssi)
      : null,
  };
}

export function formatRssi(rssi: number | null, language: Language = "zh"): string {
  return rssi === null ? pick(language, "未知", "Unknown") : `${rssi} dBm`;
}

export function canSwitchNetwork(): boolean {
  return typeof wifiOps()?.nextPreset === "function";
}

export function requestNextPreset(): boolean {
  try {
    return wifiOps()?.nextPreset?.() === true;
  } catch {
    return false;
  }
}

export function readBacklight(): number | null {
  const brightness = deviceStatus()?.display?.brightness;
  return typeof brightness === "number" && Number.isFinite(brightness) ? brightness : null;
}

export function writeBacklight(percent: number): boolean {
  return setBrightness(percent);
}
