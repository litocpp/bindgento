local target = lito.target({ kind = "bin", name = "counter-web" })
local units = lito.plugin_outputs(target, "counter", "bindgento-plugin", "declarations")
local adapters = lito.plugin_outputs(target, "identifiers", "bindgento-plugin", "declarations")
local api = lito.external_source(target, "counter-api")
local output = lito.run({
  tool = lito.host_tool(target, "bindgento", "bindgento-js"),
  cwd = ".",
  inputs = { units, api.file("exports.txt"), adapters },
  outputs = { "bindings.cppm", "public/counter.mjs", "public/counter.d.ts" },
  args = {
    "--backend", "wasmto", "--input", "@INPUT:1@", "--exports", "@INPUT:2@", "--input", "@INPUT:3@",
    "--cpp-module", "app.web:generated", "--module", "app/counter",
    "--runtime", "./counter.raw.mjs",
    "--cpp", "@OUTPUT:1@", "--js", "@OUTPUT:2@", "--types", "@OUTPUT:3@",
  },
})
lito.target_add_generated_source(target, output.outputs[1])
lito.target_add_metadata(target, output.outputs[2])
lito.target_add_metadata(target, output.outputs[3])
