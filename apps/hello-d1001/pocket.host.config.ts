import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.hello",
    title: "Hello D1001",
    version: "0.1.0",
    entry: "main.tsx",
    output: "hello-d1001",
    framework: "solid",
    tickHz: 30,
    features: ["text.glyphs.baked"],
    viewport: {
      fixed: {
        logical: [400, 640],
        presentation: "native",
      },
    },
  },
});
