import { abgr, hsvToRgb } from "./color";
import { pick, type Language } from "./i18n";
import { isLightAvailable, type LightId, type LightState, type PanelState } from "./model";
import { percentFromBrightness } from "./dimmer";

export interface LightInfo {
  /** Full name: tiles, list rows, dimmer title. */
  name: string;
  /** Short name for the dimmer chips. */
  chip: string;
  /** Source tag in the dimmer header. */
  tag: string;
}

/** Not-ready states render as LoadingDots, so they carry no text. */
const UNAVAILABLE_TEXT = "";
const PENDING_TEXT = "";

export function lightInfo(state: PanelState, lightId: LightId, language: Language = "zh"): LightInfo {
  const info = state.lightInfo[lightId];
  if (!info) return { name: lightId, chip: lightId, tag: "Home Assistant" };
  return language === "en"
    ? { name: info.nameEn, chip: info.chipEn, tag: info.tagEn }
    : { name: info.name, chip: info.chip, tag: info.tag };
}

export function lightStatusText(state: PanelState, lightId: LightId, language: Language = "zh"): string {
  const availability = state.lightAvailability[lightId];
  if (state.lightPending[lightId]) return pick(language, "更新中", "Updating");
  if (availability === "pending") return PENDING_TEXT;
  if (availability === "stale") return pick(language, "过期", "Stale");
  if (availability === "unavailable") return pick(language, "不可用", "Unavailable");
  if (state.lightErrors[lightId]) return pick(language, "更新失败", "Update failed");
  if (availability === "offline" && state.haConnected) return pick(language, "不可用", "Unavailable");
  if (!isLightAvailable(state, lightId) && availability !== "read-only") return UNAVAILABLE_TEXT;
  const light = state.lights[lightId];
  const value = light.on
    ? pick(language, `开 ${percentFromBrightness(light.brightness)}%`, `On ${percentFromBrightness(light.brightness)}%`)
    : pick(language, "关", "Off");
  return availability === "read-only" ? `${value} · ${pick(language, "只读", "Read-only")}` : value;
}

/** The light's own color at full value, as a PocketJS ABGR color. */
export function lightColor(light: LightState): number {
  return abgr(hsvToRgb(light.hue, light.saturation / 100));
}

/** Bulb icon and chip coloring for a light: amber when lit warm, blue when lit cool. */
export type LightTone = "on" | "cool" | "off" | "unavailable";

export function lightTone(state: PanelState, lightId: LightId): LightTone {
  const availability = state.lightAvailability[lightId];
  if (availability === "pending" || availability === "offline" || availability === "unavailable") return "unavailable";
  const light = state.lights[lightId];
  if (!light.on) return "off";
  return light.hue >= 150 && light.hue <= 270 && light.saturation >= 30 ? "cool" : "on";
}
