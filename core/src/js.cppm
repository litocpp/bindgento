export module bindgento:js;
import std;
import :input;
import :selection;
import :schema;
export import :api;

namespace bindgento::js
{
class PublicTypes {
    const Api&                      api_;
    std::map<Key, Key>              origins_;
    std::map<Key, std::vector<Key>> groups_;

    auto equal(const Type& a, const Type& b, std::set<std::pair<Key, Key>>& seen) const -> bool {
        if (a == b) return true;
        if (a.kind != b.kind) return false;
        if (! a.named()) {
            return std::ranges::equal(a.arguments, b.arguments, [&](const Type& x, const Type& y) {
                return equal(x, y, seen);
            });
        }
        auto x = key_of(a), y = key_of(b);
        if (origins_.at(x) != origins_.at(y)) return false;
        if (! seen.emplace(x, y).second) return true;
        auto& mapped = api_.representations;
        auto  left = mapped.find(x), right = mapped.find(y);
        if (left != mapped.end() || right != mapped.end())
            return left != mapped.end() && right != mapped.end() &&
                   equal(left->second, right->second, seen);
        return std::ranges::equal(api_.shapes.at(x).fields,
                                  api_.shapes.at(y).fields,
                                  [&](const Property& l, const Property& r) {
                                      return equal(l.type, r.type, seen);
                                  });
    }

public:
    explicit PublicTypes(const Api& api): api_(api) {
        for (const auto& policy : api.policies)
            for (const auto& [key, source] : policy.sources)
                origins_.try_emplace(key, key_of(source));
    }
    auto equivalent(const Key& key) -> std::optional<Key> {
        auto source = origins_.find(key);
        if (source == origins_.end()) return {};
        auto& group = groups_[source->second];
        for (const auto& other : group) {
            std::set<std::pair<Key, Key>> seen;
            if (equal(api_.shapes.at(key).type, api_.shapes.at(other).type, seen)) return other;
        }
        group.push_back(key);
        return {};
    }
};
} // namespace bindgento::js

export namespace bindgento::js
{
auto literal(std::string_view text) -> std::string {
    std::string result = "\"";
    for (unsigned char ch : text) {
        if (ch < 32)
            result += std::format("\\u{:04x}", ch);
        else {
            if (ch == '"' || ch == '\\') result += '\\';
            result += static_cast<char>(ch);
        }
    }
    return result + '"';
}

struct TypeNames {
    std::map<Key, std::string> names;
    std::map<Key, Type>        representations;
    std::set<Key>              duplicates;
    TypeNames(const Api& api, std::set<std::string> taken = {})
        : representations(api.representations) {
        taken.insert({ "Array",
                       "any",
                       "bigint",
                       "boolean",
                       "never",
                       "number",
                       "object",
                       "string",
                       "symbol",
                       "undefined",
                       "unknown" });
        for (auto& fn : api.functions) taken.insert(fn.alias);
        PublicTypes types(api);
        for (auto& [key, shape] : api.shapes) {
            if (auto other = types.equivalent(key)) {
                names.emplace(key, names.at(*other));
                duplicates.insert(key);
                continue;
            }
            auto base = shape.type.spelling;
            if (auto pos = base.rfind("::"); pos != base.npos) base.erase(0, pos + 2);
            if (! identifier(base)) base = "Value";
            if (! export_name(base)) base += "_";
            if (shape.representation == Representation::SerdeInput) base += "Input";
            if (shape.representation == Representation::SerdeOutput) base += "Output";
            auto name = base;
            for (unsigned n = 2; ! taken.insert(name).second; ++n) name = base + std::to_string(n);
            names.emplace(key, std::move(name));
        }
    }
    auto ts(const Type& type) const -> std::string {
        if (type.named()) return names.at(key_of(type));
        if (type.kind == Kind::Optional) return ts(type.arguments.front()) + " | null";
        if (type.kind == Kind::Sequence) return "Array<" + ts(type.arguments.front()) + ">";
        if (type.kind == Kind::Map) return "{ [key: string]: " + ts(type.arguments.front()) + " }";
        if (type.kind == Kind::Result)
            return "{ tag: \"Ok\"; value: " + ts(type.arguments[0]) +
                   " } | { tag: \"Err\"; value: " + ts(type.arguments[1]) + " }";
        if (type.kind == Kind::TaggedOption)
            return "\"None\" | { tag: \"Some\"; value: " + ts(type.arguments.front()) + " }";
        return std::string(typescript(type.kind));
    }
    void declare(std::ostream& out, const Shape& shape) const {
        if (duplicates.contains(key_of(shape.type))) return;
        out << "  export type " << ts(shape.type) << " = ";
        if (auto it = representations.find(key_of(shape.type)); it != representations.end()) {
            out << ts(it->second) << "\n";
            return;
        }
        if (shape.tagged) {
            bool first = true;
            for (const auto& branch : shape.fields) {
                if (! first) out << " | ";
                first = false;
                if (branch.type.kind == Kind::Void)
                    out << literal(branch.name);
                else
                    out << "{ tag: " << literal(branch.name) << "; value: " << ts(branch.type)
                        << " }";
            }
            out << "\n";
            return;
        }
        if (shape.type.kind == Kind::Enum) {
            bool first = true;
            for (const auto& value : shape.variants) {
                if (! first) out << " | ";
                first = false;
                out << literal(value);
            }
            out << "\n";
            return;
        }
        out << "{\n";
        if (shape.ignore_unknown) out << "    [key: string]: unknown\n";
        for (const auto& field : shape.fields)
            if (field.aliases.empty())
                out << "    " << literal(field.name) << (field.defaulted ? "?: " : ": ")
                    << ts(field.type) << "\n";
        out << "  }";
        for (const auto& field : shape.fields) {
            if (field.aliases.empty()) continue;
            std::vector<std::string> keys { field.name };
            keys.insert(keys.end(), field.aliases.begin(), field.aliases.end());
            out << " & (";
            for (std::size_t i = 0; i < keys.size(); ++i) {
                if (i) out << " | ";
                out << "{ ";
                for (std::size_t j = 0; j < keys.size(); ++j) {
                    out << literal(keys[j]);
                    if (i == j)
                        out << (field.defaulted ? "?: " : ": ") << ts(field.type);
                    else
                        out << "?: never";
                    out << "; ";
                }
                out << "}";
            }
            out << ")";
        }
        out << "\n";
    }
};
} // namespace bindgento::js

export namespace bindgento::js
{
auto declarations(const Api& api, const TypeNames& names, std::string_view additions)
    -> std::string {
    std::ostringstream out;
    out << "declare module \"" << api.module << "\" {\n" << additions;
    for (auto& [key, shape] : api.shapes) names.declare(out, shape);
    for (auto& fn : api.functions) {
        out << "  export function " << fn.alias << '(';
        for (std::size_t i = 0; i < fn.exposed.parameters.size(); ++i) {
            if (i) out << ", ";
            out << "arg" << i << ": " << names.ts(fn.exposed.parameters[i]);
        }
        out << "): " << names.ts(fn.exposed.result) << '\n';
    }
    out << "}\n";
    return out.str();
}

auto declarations(const Api&            api,
                  std::string_view      additions = {},
                  std::set<std::string> reserved  = {}) -> std::string {
    return declarations(api, TypeNames(api, std::move(reserved)), additions);
}

auto native_types(const Api& api, std::string_view ns) -> std::string {
    std::ostringstream out;
    auto               method = [](const std::optional<ConversionFunction>& entry) -> std::string {
        if (! entry) return "nullptr";
        const auto& decl = entry->declaration;
        Function    fn { entry->module, decl.name, {} };
        fn.source = { { decl.parameters.front().type }, decl.result };
        return cpp_pointer(fn);
    };
    for (const auto& policy : api.policies) {
        out << "struct " << policy.name
            << " {\n    static constexpr auto path(unsigned index) {\n"
               "        using namespace ::rstd::literals;\n"
               "        switch (index) {\n";
        for (std::size_t i = 0; i < policy.paths.size(); ++i) {
            if (i + 1 == policy.paths.size())
                out << "        default: ";
            else
                out << "        case " << i << ": ";
            out << "return " << literal(policy.paths[i]) << "_str;\n";
        }
        out << "        }\n    }\n";
        for (const auto& [key, source] : policy.sources) {
            const auto& shape = api.shapes.at(key);
            auto        type  = cpp_type(source);
            out << "    static constexpr auto describe(" << type << "*) {\n        return " << ns;
            if (auto found = policy.conversions.find(key); found != policy.conversions.end()) {
                const auto& converter = found->second;
                out << "NativeConversion<" << cpp_type(converter.representation) << ", "
                    << method(converter.decode) << ", " << method(converter.encode);
            } else if (shape.type.kind == Kind::Enum) {
                out << "NativeEnum<";
                for (std::size_t i = 0; i < shape.variants.size(); ++i) {
                    auto& name = shape.variants[i];
                    if (i) out << ", ";
                    out << ns << "NativeCase<" << type << "::" << name << ", " << literal(name)
                        << ">";
                }
            } else {
                out << "NativeRecord<";
                for (std::size_t i = 0; i < shape.fields.size(); ++i) {
                    auto& name = shape.fields[i].name;
                    if (i) out << ", ";
                    out << ns << "NativeMember<&" << type << "::" << name << ", " << literal(name)
                        << ">";
                }
            }
            out << ">{};\n    }\n";
        }
        out << "};\n";
    }
    return out.str();
}

auto vecjs_functions(const Api& api) -> std::string {
    std::ostringstream out;
    if (! api.functions.empty()) {
        out << "    static const NativeFunction functions[] {\n";
        for (const auto& fn : api.functions) {
            out << "        NativeFunction::typed<" << cpp_pointer(fn);
            if (fn.serde)
                out << ", ::vecjs::host::Serde";
            else if (fn.structured())
                out << ", " << fn.policy;
            out << ">(" << literal(fn.alias) << "_str),\n";
        }
        out << "    };\n";
    }
    return out.str();
}

auto vecjs(const Api& api, std::string_view module, std::string_view space) -> Result<std::string> {
    if (! cpp_module(module) || ! qualified(space, "::") || api.functions.empty())
        return std::unexpected("invalid vecjs module, namespace or empty exports");

    std::ostringstream out;
    out << "export module " << module << ";\nimport vecjs.host;\nimport vecjs;\n";
    for (const auto& source : api.imports) out << "import " << source << ";\n";
    out << "using namespace rstd::prelude;\nusing namespace rstd::literals;\nusing namespace "
           "vecjs::host;\n"
        << "namespace " << space << " {\n"
        << native_types(api, "::vecjs::host::") << "export auto vecjs_module() -> NativeModule {\n"
        << vecjs_functions(api) << "    return { .name = \"" << api.module
        << "\"_str, .functions = slice<NativeFunction>::from_array(functions) };\n"
        << "}\n}\n";
    return out.str();
}
} // namespace bindgento::js
