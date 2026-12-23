import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.showroom-ha-panel",
    title: "D1001 Showroom Home Assistant Panel",
    version: "0.1.0",
    entry: "main.tsx",
    output: "showroom-ha-panel",
    framework: "solid",
    tickHz: 30,
    features: [
      "data.fs",
      "input.touch",
      "runtime.worker",
      "net.http",
      "text.glyphs.baked",
      "system.device",
      "system.wifi",
      "audio.pcm",
    ],
    viewport: {
      fixed: {
        logical: [[400, 640], [640, 400]],
        presentation: "native",
      },
    },
    worker: {
      entry: "worker.ts",
      nodes: [{ name: "http", kind: "http" }],
      channels: [
        { name: "ha-config", kind: "snapshot", direction: "ui-to-worker", recordBytes: 1024, capacity: 1 },
        { name: "ha-entity-map", kind: "snapshot", direction: "ui-to-worker", recordBytes: 1024, capacity: 1 },
        { name: "ha-commands", kind: "ring", direction: "ui-to-worker", recordBytes: 1024, capacity: 8 },
        { name: "ha-events", kind: "ring", direction: "worker-to-ui", recordBytes: 512, capacity: 8 },
      ],
    },
  },
});
