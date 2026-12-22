import { afterEach, describe, expect, test } from "bun:test";

import {
  canSwitchNetwork,
  formatBatteryPercent,
  formatBatteryVoltage,
  formatRssi,
  NOT_CONNECTED_TEXT,
  powerDetailLabel,
  powerLogLine,
  powerLogSignature,
  powerShortLabel,
  powerStatusLabel,
  powerVoltageLabel,
  readFirmwareVersion,
  readHaConfig,
  readLandscape,
  readNetwork,
  readPower,
  readRtcSeconds,
  readUtcOffsetMinutes,
  requestLandscape,
  requestNextPreset,
  savePanelState,
  setNativeRgb,
  syncNativeClock,
  takePanelState,
  UNKNOWN_TEXT,
} from "./native";

const globalWithNative = globalThis as typeof globalThis & {
  d1001?: {
    firmwareVersion(): string;
    landscape?(): boolean;
    setLandscape?(landscape: boolean): boolean;
    savePanelState?(json: string): boolean;
    takePanelState?(): string;
    readPower?(): string;
  };
};
const originalNative = globalWithNative.d1001;
const globalWithWifi = globalThis as typeof globalThis & {
  wifi?: {
    status(): string;
    setEnabled(): boolean;
    connect(): boolean;
    nextPreset?(): boolean;
  };
};
const originalWifi = globalWithWifi.wifi;

afterEach(() => {
  if (originalNative === undefined)
    delete globalWithNative.d1001;
  else
    globalWithNative.d1001 = originalNative;
  if (originalWifi === undefined)
    delete globalWithWifi.wifi;
  else
    globalWithWifi.wifi = originalWifi;
});

function installWifi(status: Record<string, unknown>, nextPreset?: () => boolean) {
  globalWithWifi.wifi = {
    status: () => JSON.stringify(status),
    setEnabled: () => true,
    connect: () => false,
    ...(nextPreset ? { nextPreset } : {}),
  };
}

describe("firmware version", () => {
  test("returns the version reported by the firmware binding", () => {
    globalWithNative.d1001 = { firmwareVersion: () => "1.2.3-device" };
    expect(readFirmwareVersion()).toBe("1.2.3-device");
  });

  test("keeps empty, missing and failing bindings visibly unknown", () => {
    delete globalWithNative.d1001;
    expect(readFirmwareVersion()).toBe(UNKNOWN_TEXT);
    expect(readFirmwareVersion("en")).toBe("Unknown");
    globalWithNative.d1001 = { firmwareVersion: () => "" };
    expect(readFirmwareVersion()).toBe(UNKNOWN_TEXT);
    globalWithNative.d1001 = { firmwareVersion: () => { throw new Error("unavailable"); } };
    expect(readFirmwareVersion()).toBe(UNKNOWN_TEXT);
  });
});

describe("orientation binding", () => {
  test("reads the native orientation and requests a return to portrait", () => {
    const requested: boolean[] = [];
    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      landscape: () => true,
      setLandscape: value => { requested.push(value); return true; },
    };
    expect(readLandscape()).toBe(true);
    expect(requestLandscape(false)).toBe(true);
    expect(requested).toEqual([false]);
  });

  test("falls back to portrait and rejection without a binding", () => {
    delete globalWithNative.d1001;
    expect(readLandscape()).toBe(false);
    expect(requestLandscape(true)).toBe(false);
  });

  test("round-trips the UI session snapshot and treats a missing slot as empty", () => {
    let saved = "";
    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      savePanelState: json => { saved = json; return true; },
      takePanelState: () => { const value = saved; saved = ""; return value; },
    };
    expect(savePanelState('{"version":1}')).toBe(true);
    expect(takePanelState()).toBe('{"version":1}');
    expect(takePanelState()).toBe("");
    delete globalWithNative.d1001;
    expect(savePanelState("{}")).toBe(false);
    expect(takePanelState()).toBe("");
  });
});

describe("power telemetry binding", () => {
  test("parses battery percentage, USB presence and honest charge states", () => {
    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => JSON.stringify({
        available: true,
        batteryMv: 3960,
        batteryPercent: 84,
        usbMv: 5012,
        usbPresent: true,
        chargePinLow: true,
        chargeState: "charging",
      }),
    };
    const charging = readPower();
    expect(charging).toEqual({
      available: true,
      batteryMv: 3960,
      batteryPercent: 84,
      usbMv: 5012,
      usbPresent: true,
      charging: true,
      chargeState: "charging",
    });
    expect(formatBatteryPercent(charging)).toBe("84%");
    expect(formatBatteryVoltage(charging)).toBe("3.96V");
    expect(powerShortLabel(charging, "zh")).toBe("USB 充电");
    expect(powerDetailLabel(charging, "en")).toBe("84% · USB Charging");
    expect(powerVoltageLabel(charging, "zh")).toBe("电池 3.96V · USB 5.01V");
    expect(powerVoltageLabel(charging, "en")).toBe("Battery 3.96V · USB 5.01V");
    expect(powerLogLine(charging)).toBe(
      "available=true battery=84% batteryMv=3960 usb=present usbMv=5012 charge=charging",
    );
    expect(powerLogSignature(charging)).toBe("84|true|charging");

    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => JSON.stringify({
        available: true,
        batteryMv: 4120,
        batteryPercent: 100,
        usbMv: 4990,
        usbPresent: true,
        chargePinLow: false,
        chargeState: "usb_idle",
      }),
    };
    const idle = readPower();
    expect(idle.charging).toBe(false);
    expect(idle.usbPresent).toBe(true);
    expect(powerStatusLabel(idle, "zh")).toBe("USB 已接入（未在充电）");
    expect(powerStatusLabel(idle, "en")).toBe("USB Connected (Idle)");
    expect(powerVoltageLabel(idle, "zh")).toBe("电池 4.12V · USB 4.99V");
    expect(powerLogSignature(idle)).toBe("100|true|usb_idle");

    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => JSON.stringify({
        available: true,
        batteryMv: 3840,
        batteryPercent: 62,
        usbMv: 0,
        usbPresent: false,
        chargePinLow: false,
        chargeState: "usb_absent",
      }),
    };
    const battery = readPower();
    expect(powerVoltageLabel(battery, "zh")).toBe("电池 3.84V · USB 未接入");
    expect(powerLogLine(battery)).toBe(
      "available=true battery=62% batteryMv=3840 usb=absent usbMv=0 charge=usb_absent",
    );
  });

  test("falls back safely when the binding is missing, throws or fails", () => {
    delete globalWithNative.d1001;
    expect(readPower().available).toBe(false);
    expect(formatBatteryPercent(readPower())).toBe("--%");
    expect(formatBatteryVoltage(readPower())).toBe("--");
    expect(powerDetailLabel(readPower(), "zh")).toBe("不可用");
    expect(powerVoltageLabel(readPower(), "zh")).toBe("固件未提供电量数据");
    expect(powerVoltageLabel(readPower(), "en")).toBe("Firmware exposes no battery data");
    expect(powerLogLine(readPower())).toBe("available=false");
    expect(powerLogSignature(readPower())).toBe("unavailable");

    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => '{"available":false}',
    };
    expect(readPower().available).toBe(false);

    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => "{bad json",
    };
    expect(readPower().available).toBe(false);

    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      readPower: () => { throw new Error("adc fault"); },
    };
    expect(readPower().available).toBe(false);
  });
});

describe("station network status", () => {
  test("reads the current SSID, address and RSSI", () => {
    installWifi({ state: "connected", ssid: "Seeed-Demo", strength: 3, rssi: -52, address: "10.0.0.5" });
    expect(readNetwork()).toEqual({
      connected: true,
      ssid: "Seeed-Demo",
      address: "10.0.0.5",
      strength: 3,
      rssi: -52,
    });
    expect(formatRssi(-52)).toBe("-52 dBm");
  });

  test("keeps a missing RSSI visible as unknown", () => {
    installWifi({ state: "connected", ssid: "SEEED-COM", strength: 2, address: "10.0.0.6" });
    expect(readNetwork().rssi).toBeNull();
    expect(formatRssi(null)).toBe(UNKNOWN_TEXT);
    expect(formatRssi(null, "en")).toBe("Unknown");
    installWifi({ state: "idle", ssid: "", strength: 0, address: "" });
    expect(readNetwork()).toMatchObject({
      connected: false,
      ssid: NOT_CONNECTED_TEXT,
      address: NOT_CONNECTED_TEXT,
      rssi: null,
    });
    expect(readNetwork("en")).toMatchObject({
      connected: false,
      ssid: "Not connected",
      address: "Not connected",
      rssi: null,
    });
  });

  test("requests the next preset only when the firmware binds it", () => {
    let requested = 0;
    installWifi({ state: "connected", ssid: "Seeed-Demo", strength: 3, address: "10.0.0.5" }, () => {
      requested += 1;
      return true;
    });
    expect(canSwitchNetwork()).toBe(true);
    expect(requestNextPreset()).toBe(true);
    expect(requested).toBe(1);

    installWifi({ state: "connected", ssid: "Seeed-Demo", strength: 3, address: "10.0.0.5" });
    expect(canSwitchNetwork()).toBe(false);
    expect(requestNextPreset()).toBe(false);

    installWifi({ state: "connected", ssid: "Seeed-Demo", strength: 3, address: "10.0.0.5" }, () => {
      throw new Error("radio unavailable");
    });
    expect(requestNextPreset()).toBe(false);
  });
});

describe("HA configuration source", () => {
  test("does not fall back to firmware Kconfig when data.fs is unavailable", () => {
    globalWithNative.d1001 = { firmwareVersion: () => "test" };
    const config = readHaConfig();
    expect(config.baseUrl).toBe("");
    expect(config.token).toBe("");
    expect(config.entityMap).toBeUndefined();
  });
});

describe("native capability isolation", () => {
  test("degrades safely when d1001 or wifi bindings are partial or throw", () => {
    globalWithNative.d1001 = {
      firmwareVersion: () => "test",
      landscape: () => { throw new Error("boom"); },
      setLandscape: () => { throw new Error("boom"); },
      savePanelState: () => { throw new Error("boom"); },
      takePanelState: () => { throw new Error("boom"); },
    };
    globalWithWifi.wifi = {
      status: () => { throw new Error("wifi fault"); },
      setEnabled: () => true,
      connect: () => false,
    };
    expect(readLandscape()).toBe(false);
    expect(requestLandscape(true)).toBe(false);
    expect(savePanelState("{}")).toBe(false);
    expect(takePanelState()).toBe("");
    expect(readRtcSeconds()).toBeNull();
    expect(readUtcOffsetMinutes()).toBe(0);
    expect(syncNativeClock()).toBe("offline");
    expect(setNativeRgb([1, 2, 3])).toBe(false);
    expect(readNetwork().connected).toBe(false);
  });
});
