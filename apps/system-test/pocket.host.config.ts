import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.system-test",
    title: "D1001 System Test",
    version: "0.1.0",
    entry: "main.tsx",
    output: "system-test",
    framework: "solid",
    tickHz: 30,
    features: ["text.glyphs.baked", "data.fs", "system.device", "system.wifi"],
    viewport: {
      fixed: {
        logical: [400, 640],
        presentation: "native",
      },
    },
  },
});
