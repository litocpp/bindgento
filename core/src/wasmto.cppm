export module bindgento:wasmto;
import std;
import :js;
import :input;
import :selection;

namespace bindgento::js
{
auto symbol_part(std::string_view text) -> std::string {
    std::string hex;
    for (unsigned char c : text) hex += std::format("{:02x}", c);
    return hex;
}

auto invalid_argument(Kind kind, const std::string& arg) -> std::string {
    switch (kind) {
    case Kind::Bool: return "typeof " + arg + " !== 'boolean'";
    case Kind::I32:
        return "!Number.isInteger(" + arg + ") || " + arg + " < -2147483648 || " + arg +
               " > 2147483647";
    case Kind::U32:
        return "!Number.isInteger(" + arg + ") || " + arg + " < 0 || " + arg + " > 4294967295";
    case Kind::String:
        return "typeof " + arg + " !== 'string' || /[\\uD800-\\uDFFF]/u.test(" + arg + ")";
    default: return {};
    }
}
} // namespace bindgento::js

export namespace bindgento::js
{
struct WasmOutput {
    std::string cpp, js;
};

auto wasmto(const Api& api, std::string_view cpp_module, std::string_view runtime)
    -> Result<WasmOutput> {
    if (! bindgento::cpp_module(cpp_module) || api.functions.empty())
        return std::unexpected("invalid wasmto module or empty exports");
    if (runtime.empty() || std::ranges::any_of(runtime, [](unsigned char c) {
            return c < 32;
        }))
        return std::unexpected("invalid wasmto runtime module specifier");

    auto imports = api.imports;
    imports.insert({ "rstd", "wasmto" });
    for (const auto& function : api.functions) {
        imports.insert(function.module);
        if (function.serde)
            imports.insert("wasmto.serde");
        else if (function.structured())
            imports.insert("bindgento.wasmto");
    }

    std::ostringstream cpp, js_imports, js;
    cpp << "export module " << cpp_module << ";\n";
    for (const auto& module : imports) cpp << "import " << module << ";\n";
    cpp << "\nnamespace bindgento::generated {\n" << native_types(api, "::bindgento::web::");
    const auto prefix = "bindgento_" + symbol_part(api.module) + "_";
    js_imports << "import {\n";
    std::size_t index = 0;
    for (const auto& function : api.functions) {
        const auto symbol = prefix + symbol_part(function.alias);
        const auto id     = std::to_string(index++);
        js_imports << "  " << symbol << " as raw" << id << ",\n";
        const bool bridge = ! function.serde && function.structured();
        const auto result = bridge ? "::wasmto::JsValue" : cpp_type(function.source.result);
        if (result.empty())
            return std::unexpected("unsupported wasmto return type for " + function.name);
        std::string parameters, arguments, forwarded, checks;
        for (std::size_t i = 0; i < function.source.parameters.size(); ++i) {
            const auto& type    = function.source.parameters[i];
            const auto  kind    = type.kind;
            const auto  arg     = "arg" + std::to_string(i);
            const auto  invalid = invalid_argument(kind, arg);
            if (! bridge && ! function.serde && invalid.empty())
                return std::unexpected("unsupported wasmto argument for " + function.name);
            if (i) {
                parameters += ", ";
                arguments += ", ";
                forwarded += ", ";
            }
            parameters += (bridge ? "::wasmto::JsValue" : cpp_type(type)) + " " + arg;
            arguments += arg;
            forwarded += (bridge || kind == Kind::String || type.named() || type.container())
                             ? "::rstd::move(" + arg + ")"
                             : arg;
            if (bridge || function.serde) continue;
            checks += "  if (" + invalid + ") throw new TypeError('" + function.alias +
                      ": invalid " + arg + "');\n";
        }
        cpp << "[[wasmto::bindgen(" << (function.serde ? "serde, " : "") << "export_name("
            << literal(symbol) << "), js_name(" << literal(symbol) << "))]]\nauto " << symbol << "("
            << parameters << ") -> " << result << " {\n"
            << "    return ";
        if (bridge)
            cpp << "::bindgento::web::invoke<" << cpp_pointer(function) << ", " << function.policy
                << ">(";
        else
            cpp << "(" << cpp_pointer(function) << ")(";
        cpp << forwarded << ");\n}\n";
        js << "\nfunction call" << id << "(" << arguments << ") {\n"
           << "  if (arguments.length !== " << function.source.parameters.size()
           << ") throw new TypeError('" << function.alias << ": wrong argument count');\n"
           << checks;
        if (bridge)
            js << "  const [state, value] = raw" << id << "(" << arguments << ");\n"
               << "  if (state === 1) throw new TypeError(value);\n"
               << "  if (state === 2) throw value;\n"
               << "  return value;\n";
        else
            js << "  return raw" << id << "(" << arguments << ");\n";
        js << "}\nexport { call" << id << " as " << function.alias << " };\n";
    }
    cpp << "}\n";
    js_imports << "} from " << literal(runtime) << ";\n";
    return WasmOutput { std::move(cpp).str(), std::move(js_imports).str() + std::move(js).str() };
}
} // namespace bindgento::js
