import std;
import bindgento;

namespace
{
using namespace bindgento;

auto read_exports(const std::string&          file,
                  std::vector<Export>&        items,
                  std::set<std::string>&      serde,
                  std::vector<ConverterSpec>& specs) -> Result<void> {
    std::ifstream input(file);
    if (! input) return std::unexpected("cannot open exports: " + file);
    std::string line;
    unsigned    number = 0;
    while (std::getline(input, line)) {
        ++number;
        std::istringstream row(line);
        Export             item;
        if ((row >> std::ws).eof()) continue;
        std::string provider;
        row >> item.name;
        if (item.name == "@converter") {
            auto& spec = specs.emplace_back();
            if (! (row >> spec.scope >> spec.decode >> spec.encode) || ! (row >> std::ws).eof())
                return std::unexpected(
                    std::format("{}:{}: expected @converter EXPORT DECODE ENCODE", file, number));
            continue;
        }
        if (! (row >> item.alias) ||
            (row >> provider && (provider != "serde" || ! (row >> std::ws).eof())))
            return std::unexpected(
                std::format("{}:{}: expected CXX_NAME JS_NAME [serde]", file, number));
        if (provider == "serde") serde.insert(item.alias);
        items.push_back(std::move(item));
    }
    if (input.bad()) return std::unexpected("cannot read exports: " + file);
    return {};
}

auto write(const std::string& file, std::string_view text) -> Result<void> {
    std::ofstream out(file, std::ios::binary);
    out << text;
    out.close();
    if (! out) return std::unexpected("cannot write " + file);
    return {};
}

auto run(std::span<char*> args) -> Result<void> {
    std::vector<Export>                items;
    std::vector<ConverterSpec>         specs;
    std::vector<std::string>           inputs;
    std::set<std::string>              serde;
    std::map<std::string, std::string> options;
    constexpr std::string_view         flags[] { "--serde-input", "--backend", "--module",
                                                 "--cpp",         "--types",   "--cpp-module",
                                                 "--namespace",   "--js",      "--runtime" };
    while (! args.empty()) {
        std::string option = args.front();
        std::size_t count  = option == "--converter"                                    ? 4
                             : (option == "--function" || option == "--serde-function") ? 3
                                                                                        : 2;
        if (args.size() < count) return std::unexpected("missing argument for " + option);
        if (option == "--converter") {
            specs.push_back({ args[1], args[2], args[3] });
        } else if (option == "--input") {
            if (! *args[1]) return std::unexpected("empty --input");
            inputs.emplace_back(args[1]);
        } else if (option == "--function" || option == "--serde-function") {
            items.push_back({ args[1], args[2] });
            if (option == "--serde-function") serde.emplace(args[2]);
        } else if (option == "--exports") {
            if (auto status = read_exports(args[1], items, serde, specs); ! status) return status;
        } else if (std::ranges::find(flags, option) == std::end(flags) ||
                   ! options.emplace(option, args[1]).second)
            return std::unexpected("unknown or duplicate option " + option);
        args = args.subspan(count);
    }
    if (inputs.empty()) return std::unexpected("missing --input");
    for (const char* key : { "--backend", "--cpp", "--cpp-module" })
        if (options[key].empty()) return std::unexpected(std::string("missing ") + key);
    auto& backend = options["--backend"];
    if (backend != "vecjs" && backend != "wasmto" && backend != "serde")
        return std::unexpected("expected --backend vecjs, wasmto or serde");
    if (backend != "serde" && (options["--module"].empty() || options["--types"].empty()))
        return std::unexpected("expected --module and --types");
    if (backend == "serde" &&
        (options.contains("--serde-input") || options.contains("--namespace") ||
         options.contains("--js") || options.contains("--runtime") || options.contains("--types") ||
         options.contains("--module")))
        return std::unexpected(
            "serde request generation takes only inputs, selection, --cpp and --cpp-module");
    if (items.empty())
        return std::unexpected("expected --function CXX_NAME JS_NAME or --exports FILE");
    if (backend == "wasmto" && (options["--js"].empty() || options["--runtime"].empty() ||
                                options.contains("--namespace")))
        return std::unexpected("wasmto requires --js and --runtime without --namespace");
    if (backend == "vecjs" && (options["--namespace"].empty() || options.contains("--runtime") ||
                               options.contains("--js")))
        return std::unexpected("vecjs requires --namespace without --js or --runtime");

    auto declarations = Declarations::load(inputs);
    if (! declarations) return std::unexpected(declarations.error());
    const auto target = declarations->target();
    if (backend != "serde" && ! target.empty() &&
        target.starts_with("wasm") != (backend == "wasmto"))
        return std::unexpected(std::format("target {} does not match backend {}", target, backend));
    auto selected = declarations->select(items);
    if (! selected) return std::unexpected(selected.error());
    if (backend == "serde") {
        auto cpp = js::serde_requests(*selected, serde, options["--cpp-module"]);
        if (! cpp) return std::unexpected(cpp.error());
        return write(options["--cpp"], *cpp);
    }
    js::Descriptions descriptions;
    if (options.contains("--serde-input")) {
        auto data = js::load_descriptions(options["--serde-input"], target);
        if (! data) return std::unexpected(data.error());
        descriptions = std::move(*data);
    }
    auto rules = converters(*declarations, specs, items);
    if (! rules) return std::unexpected(rules.error());
    auto api = js::resolve(options["--module"], *selected, serde, descriptions, *rules);
    if (! api) return std::unexpected(api.error());

    std::string cpp;
    if (backend == "wasmto") {
        auto output = js::wasmto(*api, options["--cpp-module"], options["--runtime"]);
        if (! output) return std::unexpected(output.error());
        cpp = std::move(output->cpp);
        if (auto status = write(options["--js"], output->js); ! status) return status;
    } else {
        auto output = js::vecjs(*api, options["--cpp-module"], options["--namespace"]);
        if (! output) return std::unexpected(output.error());
        cpp = std::move(*output);
    }
    if (auto status = write(options["--cpp"], cpp); ! status) return status;
    return write(options["--types"], js::declarations(*api));
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::println(
            "bindgento-js --input DIR [--input DIR]... --module JS --cpp-module MODULE --cpp FILE "
            "--types FILE\n"
            "  (--backend vecjs --namespace NS | --backend wasmto --js FILE --runtime SPECIFIER)\n"
            "  [--converter EXPORT DECODE ENCODE]...\n"
            "  [--serde-input DIR] (--exports FILE | --function CXX_NAME JS_NAME | "
            "--serde-function CXX_NAME JS_NAME)...\n"
            "bindgento-js --backend serde --input DIR --cpp-module MODULE --cpp FILE --exports "
            "FILE");
        return 0;
    }
    auto status = run(std::span(argv, std::size_t(argc)).subspan(1));
    if (! status) {
        std::println(std::cerr, "bindgento-js: {}", status.error());
        return 1;
    }
}
