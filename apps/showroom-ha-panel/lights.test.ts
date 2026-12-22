import { describe, expect, test } from "bun:test";

import { lightColor, lightInfo, lightStatusText, lightTone } from "./lights";
import { createInitialPanelState, reducePanel } from "./model";

describe("light presentation", () => {
  test("status text shows percent when on, 关 when off and nothing (loading dots) when unavailable", () => {
    const state = reducePanel(createInitialPanelState(), { type: "set-brightness", lightId: "desk", brightness: 204 });
    expect(lightStatusText(state, "desk")).toBe("开 80%");
    expect(lightStatusText(state, "shelf")).toBe("关");
    expect(lightStatusText(state, "remote")).toBe("");
    expect(lightStatusText(state, "desk", "en")).toBe("On 80%");
    expect(lightStatusText(state, "shelf", "en")).toBe("Off");
    expect(lightInfo(state, "remote", "en").name).toBe("Main Light");
    expect(lightInfo(state, "remote").name).toBe("展厅主灯");
  });

  test("stops showing loading dots when HA is connected and the light is offline, unavailable or errored", () => {
    const base = createInitialPanelState();
    const unconfigured = reducePanel(base, {
      type: "ha", haConfigured: true, haConnected: true, haLightConfigured: false,
    });
    expect(lightStatusText(unconfigured, "remote")).toBe("不可用");
    expect(lightStatusText(unconfigured, "remote", "en")).toBe("Unavailable");

    const pending = reducePanel(base, {
      type: "ha", haConfigured: true, haConnected: true, haLightConfigured: true,
    });
    expect(lightStatusText(pending, "remote")).toBe("");

    const unavailable = reducePanel(pending, {
      type: "entity-error", domain: "light", key: "remote", availability: "unavailable", error: "unavailable",
    });
    expect(lightStatusText(unavailable, "remote")).toBe("不可用");

    const errored = reducePanel(pending, {
      type: "entity-error", domain: "light", key: "remote", availability: "offline", error: "HTTP 503",
    });
    expect(lightStatusText(errored, "remote")).toBe("更新失败");
    expect(lightStatusText(errored, "remote", "en")).toBe("Update failed");
  });

  test("light color carries hue and saturation in ABGR", () => {
    expect(lightColor({ on: true, brightness: 255, hue: 0, saturation: 100 })).toBe(0xff0000ff);
    expect(lightColor({ on: true, brightness: 255, hue: 0, saturation: 0 })).toBe(0xffffffff);
  });

  test("tone is amber for warm light, blue for cool light, grey when off or offline", () => {
    let state = reducePanel(createInitialPanelState(), { type: "set-color", lightId: "desk", hue: 36, saturation: 70 });
    expect(lightTone(state, "desk")).toBe("on");
    state = reducePanel(state, { type: "set-color", lightId: "desk", hue: 199, saturation: 68 });
    expect(lightTone(state, "desk")).toBe("cool");
    state = reducePanel(state, { type: "set-color", lightId: "desk", hue: 199, saturation: 10 });
    expect(lightTone(state, "desk")).toBe("on");
    expect(lightTone(state, "shelf")).toBe("off");
    expect(lightTone(state, "remote")).toBe("unavailable");
  });
});
