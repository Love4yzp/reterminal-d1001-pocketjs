import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.field-ops-panel",
    title: "D1001 Field Ops Console",
    version: "0.1.0",
    entry: "main.tsx",
    output: "field-ops-panel",
    framework: "solid",
    tickHz: 30,
    features: [
      "data.fs",
      "input.buttons",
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
        { name: "ops-config", kind: "snapshot", direction: "ui-to-worker", recordBytes: 512, capacity: 1 },
        { name: "ops-commands", kind: "ring", direction: "ui-to-worker", recordBytes: 512, capacity: 8 },
        { name: "ops-events", kind: "ring", direction: "worker-to-ui", recordBytes: 1024, capacity: 8 },
      ],
    },
  },
});
