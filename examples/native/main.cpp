import vecjs;
import vecjs.host;
import app.native.bindings;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vecjs;

int main() {
    auto path = ref<rstd::path::Path>("../check.js"_str);
    auto file = host::FileModuleLoader::canonical_path(path);
    if (! file) {
        rstd::io::eprintln("Cannot open ../check.js");
        return 1;
    }
    Runtime                runtime;
    host::FileModuleLoader loader(host::FileModuleLoader::parent_directory(*file));
    auto                   installed = app::counter::vecjs_module().install(runtime, loader);
    if (installed.is_err()) {
        rstd::io::eprintln("{}", installed.unwrap_err().message);
        return 1;
    }
    auto entry = loader.load_entry(path);
    if (entry.is_err()) {
        rstd::io::eprintln("{}", entry.unwrap_err().diagnostic.message);
        return 1;
    }
    auto graph = runtime.link_module_graph(loader.graph(), entry.unwrap());
    if (graph.is_err()) {
        rstd::io::eprintln("{}", graph.unwrap_err().message);
        return 1;
    }
    auto linked = graph.unwrap();
    auto result = runtime.evaluate_module_graph(linked);
    if (result.is_err()) {
        rstd::io::eprintln("{}", result.unwrap_err().message);
        return 1;
    }
    auto execution = result.unwrap();
    if (execution.completion().abrupt()) {
        rstd::io::eprintln("Counter binding assertion failed");
        return 1;
    }
    rstd::io::println("vecjs counter bindings passed");
    return 0;
}
