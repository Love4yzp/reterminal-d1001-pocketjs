import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.input-test",
    title: "D1001 Input Test",
    version: "0.1.0",
    entry: "main.tsx",
    output: "input-test",
    framework: "solid",
    tickHz: 30,
    features: ["input.touch", "input.buttons", "text.glyphs.baked"],
    viewport: {
      fixed: {
        logical: [400, 640],
        presentation: "native",
      },
    },
  },
});
