import { defineHostConfig } from "@pocketjs/framework/host-config";

export default defineHostConfig({
  host: "../../programs/reterminal-d1001/pocket.host.json",
  app: {
    id: "dev.pocket-nexus.d1001.worker-http",
    title: "D1001 Worker HTTP",
    version: "0.1.0",
    entry: "main.tsx",
    output: "worker-http",
    framework: "solid",
    tickHz: 30,
    features: ["runtime.worker", "net.http", "text.glyphs.baked"],
    viewport: {
      fixed: {
        logical: [400, 640],
        presentation: "native",
      },
    },
    worker: {
      entry: "worker.ts",
      nodes: [{ name: "http", kind: "http" }],
      channels: [
        { name: "progress", kind: "snapshot", direction: "worker-to-ui", recordBytes: 256, capacity: 1 },
      ],
    },
  },
});
