import assert from "node:assert/strict";
import { copyFile, readFile } from "node:fs/promises";
import { registerHooks } from "node:module";
import { join } from "node:path";
import { pathToFileURL } from "node:url";

const [report, app] = process.argv.slice(2);
const outputs = JSON.parse(await readFile(report, "utf8"));
assert.equal(outputs.format, "lito-build-outputs");
assert.equal(outputs.version, 1);
assert.match(outputs.target, /^wasm32-unknown-unknown/);
const artifact = outputs.artifacts.find(item => item.kind === "bin" && item.package === "counter-web");
assert.ok(artifact, "Missing counter-web artifact");
function file(role) {
  const files = artifact.files.filter(item => item.role === role && item.publish);
  assert.equal(files.length, 1, "Expected one published " + role);
  return files[0].path;
}

const runtime = join(app, "counter.raw.mjs");
await copyFile(file("javascript-module"), runtime);
await copyFile(file("typescript-declaration"), join(app, "counter.raw.d.ts"));
await copyFile(file("runtime"), join(app, "counter.wasm"));
const raw = await import(pathToFileURL(runtime));
await raw.init(await readFile(join(app, "counter.wasm")));

const url = pathToFileURL(join(app, "counter.mjs")).href;
registerHooks({
  resolve(specifier, context, next) {
    return specifier === "app/counter" ? { url, shortCircuit: true } : next(specifier, context);
  },
});
await import("../check.js");
console.log("WebAssembly counter bindings passed");
