import { describe, expect, test } from "bun:test";
import { mkdirSync } from "node:fs";
import { resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const main = resolve(root, "programs/reterminal-d1001/main");
const fsComponent = resolve(root, "platforms/esp-idf/pocket_fs_esp");
const hostTests = resolve(root, ".pocket-build/host-tests");

describe("D1001 slot derivation and PKBD v1 bundle helpers", () => {
  test("derives matching slot id, patches landscape PKBD hashes, and rejects legacy PKJS", () => {
    mkdirSync(hostTests, { recursive: true });
    const output = resolve(hostTests, "pkbd-test");
    const compile = Bun.spawnSync([
      "cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
      "-I", main,
      "-I", resolve(fsComponent, "include"),
      resolve(fsComponent, "src/d1001_slot.c"),
      resolve(main, "tests/pkbd_test.c"),
      "-o", output,
    ], { cwd: root, stdout: "pipe", stderr: "pipe" });
    expect(compile.stderr.toString()).toBe("");
    expect(compile.exitCode).toBe(0);
    const run = Bun.spawnSync([output], { cwd: root, stdout: "pipe", stderr: "pipe" });
    expect(run.stderr.toString()).toBe("");
    expect(run.stdout.toString()).toBe("d1001_pkbd: all checks passed\n");
    expect(run.exitCode).toBe(0);
  });
});
