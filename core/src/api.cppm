export module bindgento:api;
import :conversion;
import std;
import :input;
import :selection;
import :schema;

export namespace bindgento::js
{
using ::bindgento::ConverterSpec;
using ::bindgento::Converters;
using ::bindgento::converters;

auto key_of(const Type& t) -> Key {
    return { t.module, t.identity };
}

struct NativeConversion {
    Type                              representation;
    std::optional<ConversionFunction> decode, encode;
};

struct NativePolicy {
    std::string                     name;
    std::vector<std::string>        paths;
    std::map<Key, Type>             sources;
    std::map<Key, NativeConversion> conversions;
};

struct ValueUse {
    Type        exposed;
    std::string policy;
};

struct Function {
    std::string module, name, alias;
    Signature   source;
    Signature   exposed;
    bool        serde {};
    std::string policy;
    auto        structured() const -> bool { return ! policy.empty(); }
};

struct Api {
    std::string                                     module;
    std::vector<Function>                           functions;
    std::map<Key, Shape>                            shapes;
    std::set<std::string>                           imports;
    std::vector<NativePolicy>                       policies;
    std::map<Key, Type>                             representations;
    std::map<std::vector<std::string>, std::size_t> projections;
};

auto typescript(Kind kind) -> std::string_view {
    if (numeric(kind)) return "number";
    switch (kind) {
    case Kind::Bool: return "boolean";

    case Kind::String: return "string";
    case Kind::Void: return "void";
    case Kind::Unit: return "null";
    default: return {};
    }
}

auto export_name(std::string_view alias) -> bool {
    constexpr std::string_view reserved[] {
        "arguments", "await",      "break",   "case",    "catch",      "class",     "const",
        "continue",  "debugger",   "default", "delete",  "do",         "else",      "enum",
        "eval",      "export",     "extends", "false",   "finally",    "for",       "function",
        "if",        "implements", "import",  "in",      "instanceof", "interface", "let",
        "new",       "null",       "package", "private", "protected",  "public",    "return",
        "static",    "super",      "switch",  "this",    "throw",      "true",      "try",
        "typeof",    "var",        "void",    "while",   "with",       "yield"
    };
    return identifier(alias) && std::ranges::find(reserved, alias) == std::end(reserved);
}

auto cpp_type(const Type& type) -> std::string {
    switch (type.kind) {
    case Kind::Void: return "void";
    case Kind::Bool: return "bool";
    case Kind::I64: return "::rstd::prelude::i64";
    case Kind::U64: return "::rstd::prelude::u64";
    case Kind::I8: return "::rstd::prelude::i8";
    case Kind::U8: return "::rstd::prelude::u8";
    case Kind::I16: return "::rstd::prelude::i16";
    case Kind::U16: return "::rstd::prelude::u16";
    case Kind::F32: return "::rstd::prelude::f32";
    case Kind::F64: return "::rstd::prelude::f64";
    case Kind::SignedChar: return "signed char";
    case Kind::UnsignedChar: return "unsigned char";
    case Kind::Short: return "short";
    case Kind::UShort: return "unsigned short";
    case Kind::Int: return "int";
    case Kind::UInt: return "unsigned int";
    case Kind::Float: return "float";
    case Kind::Double: return "double";
    case Kind::Unit: return "::rstd::empty";
    case Kind::I32: return "::rstd::prelude::i32";
    case Kind::U32: return "::rstd::prelude::u32";
    case Kind::String: return "::rstd::prelude::String";
    case Kind::Record:
    case Kind::Enum:
        if (qualified(type.spelling, "::")) return "::" + type.spelling;
        return {};
    case Kind::Unknown: return {};
    default: break;
    }
    if (! arity(type.kind) || type.arguments.size() != arity(type.kind)) return {};
    auto inner = cpp_type(type.arguments.front());
    if (inner.empty()) return {};
    switch (type.kind) {
    case Kind::Optional: return "::rstd::prelude::Option<" + inner + ">";
    case Kind::Sequence: return "::alloc::vec::Vec<" + inner + ">";
    case Kind::TaggedOption: return "::rstd::serde::TaggedOption<" + inner + ">";
    case Kind::Map: return "::alloc::collections::BTreeMap<::rstd::prelude::String, " + inner + ">";
    case Kind::ConstRef: return "const " + inner + "&";
    case Kind::Result: {
        auto error = cpp_type(type.arguments[1]);
        if (error.empty()) return {};
        return "::rstd::prelude::Result<" + inner + ", " + error + ">";
    }
    default: return {};
    }
    return {};
}

auto cpp_pointer(const Function& fn) -> std::string {
    std::ostringstream out;
    out << "static_cast<" << cpp_type(fn.source.result) << " (*)(";
    for (std::size_t i = 0; i < fn.source.parameters.size(); ++i) {
        if (i) out << ", ";
        out << cpp_type(fn.source.parameters[i]);
    }
    out << ")>(&::" << fn.name << ')';
    return out.str();
}
} // namespace bindgento::js

namespace bindgento::js
{
auto signature(const Selected& item) -> Result<Function> {
    const auto& decl = item.declaration;
    if (! export_name(item.alias)) return std::unexpected("invalid JS export: " + item.alias);
    if (! decl.extension.empty())
        return std::unexpected(location(decl) + " requires extension " + decl.extension);
    Function fn { std::string(item.module), decl.name, item.alias };
    if (decl.result.kind == Kind::ConstRef || cpp_type(decl.result).empty())
        return std::unexpected(location(decl) + ": unsupported result: " + decl.result.spelling);
    fn.source.result = decl.result;
    for (const auto& arg : decl.parameters) {
        if (arg.type.kind == Kind::Void || arg.type.kind == Kind::ConstRef ||
            cpp_type(arg.type).empty())
            return std::unexpected(location(decl) + ": unsupported argument " + arg.name + ": " +
                                   arg.type.spelling);
        fn.source.parameters.push_back(arg.type);
    }
    return fn;
}

auto direct_scalar(Kind kind) -> bool {
    return kind == Kind::Void || kind == Kind::Bool || kind == Kind::I32 || kind == Kind::U32 ||
           kind == Kind::String;
}

auto collect_serde(Api&                api,
                   const Type&         type,
                   const Descriptions& descriptions,
                   const std::string&  path,
                   unsigned            depth = 0) -> Result<void> {
    if (depth > max_type_depth || type.arguments.size() != arity(type.kind) ||
        type.kind == Kind::Unknown || type.kind == Kind::ConstRef)
        return std::unexpected(path + ": invalid serde type");
    if (type.kind == Kind::Optional && type.arguments.front().kind == Kind::Optional)
        return std::unexpected(path + ": nested Option requires a tagged representation");
    for (const auto& arg : type.arguments) {
        auto status = collect_serde(api, arg, descriptions, path + "[]", depth + 1);
        if (! status) return status;
    }
    if (! type.named()) return {};
    auto key = key_of(type);
    if (api.shapes.contains(key)) return {};
    auto it = descriptions.shapes.find(key);
    if (it == descriptions.shapes.end() || it->second.type != type ||
        it->second.representation == Representation::Native)
        return std::unexpected(path + ": missing serde definition " + type.spelling);
    const auto& shape = api.shapes.emplace(key, it->second).first->second;
    for (const auto& field : shape.fields) {
        auto status =
            collect_serde(api, field.type, descriptions, path + "." + field.name, depth + 1);
        if (! status) return status;
    }
    return {};
}

enum class Direction
{
    Input,
    Output
};

class Projection {
    Api&                api_;
    const Declarations* pool_;
    const Converters&   rules_;
    std::string         alias_, domain_;
    NativePolicy        policy_;
    struct Visit {
        unsigned sequences, converters;
    };
    std::map<Key, Visit>                active_;
    std::set<std::pair<Key, Direction>> visited_;
    std::set<Key>                       used_;

    auto project(const Type&        source,
                 Direction          direction,
                 const std::string& path,
                 Visit              via,
                 unsigned           depth) -> Result<Type> {
        if (depth > max_type_depth) return std::unexpected(path + ": nested type limit exceeded");
        if (source.kind == Kind::Optional || source.kind == Kind::Sequence) {
            if (source.arguments.size() != 1)
                return std::unexpected(path + ": invalid container type");
            bool optional = source.kind == Kind::Optional;
            if (! optional) ++via.sequences;
            auto inner = project(source.arguments.front(),
                                 direction,
                                 path + (optional ? "?" : "[]"),
                                 via,
                                 depth + 1);
            if (! inner) return std::unexpected(inner.error());
            if (optional) {
                const Type* value = &*inner;
                while (value->named()) {
                    auto found = api_.representations.find(key_of(*value));
                    if (found == api_.representations.end()) break;
                    value = &found->second;
                }
                if (value->kind == Kind::Optional)
                    return std::unexpected(path +
                                           ": nested Option requires a tagged representation");
            }
            return Type { source.kind, source.spelling, {}, {}, { std::move(*inner) } };
        }
        if (! source.named()) {
            if (source.kind == Kind::Void && ! depth && direction == Direction::Output)
                return source;
            if (source.kind == Kind::Bool || source.kind == Kind::String || numeric(source.kind))
                return source;
            return std::unexpected(path + ": unsupported native type: " + source.spelling);
        }
        if (cpp_type(source).empty() || ! qualified(source.module, "."))
            return std::unexpected(path + ": invalid named type " + source.spelling);
        const auto key        = key_of(source);
        auto       exposed    = source;
        exposed.module        = domain_ + source.module;
        const auto public_key = key_of(exposed);
        if (auto back = active_.find(key); back != active_.end()) {
            if (back->second.converters != via.converters)
                return std::unexpected(path + ": converter cycle at " + source.spelling);
            if (back->second.sequences == via.sequences)
                return std::unexpected(path + ": recursive value without a sequence at " +
                                       source.spelling);
            return exposed;
        }
        if (! visited_.emplace(key, direction).second) return exposed;
        active_.emplace(key, via);
        policy_.sources.emplace(public_key, source);
        auto [it, first] = api_.shapes.try_emplace(public_key, Shape { exposed });
        auto& shape      = it->second;
        if (shape.type != exposed) return std::unexpected(path + ": conflicting type references");
        if (auto* converter = rules_.lookup(alias_, source)) {
            if (converter->source != source)
                return std::unexpected(path + ": converter source mismatch");
            bool        input  = direction == Direction::Input;
            const auto& method = input ? converter->decode : converter->encode;
            if (! method)
                return std::unexpected(path + ": missing " + (input ? "decoder" : "encoder") +
                                       " for " + source.spelling);
            ++via.converters;
            auto representation = project(converter->representation,
                                          direction,
                                          path + " -> " + source.spelling,
                                          via,
                                          depth + 1);
            if (! representation) return std::unexpected(representation.error());
            used_.insert(key);
            api_.representations.try_emplace(public_key, std::move(*representation));
            auto& mapped                            = policy_.conversions[public_key];
            mapped.representation                   = converter->representation;
            (input ? mapped.decode : mapped.encode) = method;
            api_.imports.insert(method->module);
        } else {
            const auto* def = pool_ ? pool_->lookup(source) : nullptr;
            if (! def || (source.kind == Kind::Enum && def->variants.empty()))
                return std::unexpected(path + ": no public aggregate or enum definition for " +
                                       source.spelling + " in " + source.module);
            if (first) shape.variants = def->variants;
            for (const auto& field : def->fields) {
                auto member =
                    project(field.type, direction, path + "." + field.name, via, depth + 1);
                if (! member) return std::unexpected(member.error());
                if (first) shape.fields.push_back({ field.name, std::move(*member) });
            }
        }
        active_.erase(key);
        return exposed;
    }

public:
    Projection(Api&                api,
               const Declarations* pool,
               const Converters&   converters,
               std::string_view    alias)
        : api_(api), pool_(pool), rules_(converters), alias_(alias) {
        auto profile = rules_.identity(alias);
        if (! profile.empty()) {
            auto id = api.projections.try_emplace(std::move(profile), api.projections.size())
                          .first->second;
            domain_ = "mapped" + std::to_string(id) + ":";
        }
    }
    auto
    use(const Type& type, Direction direction, const std::string& label, const std::string& where)
        -> Result<Type> {
        auto path = api_.module + "." + alias_ + "(" + label + ")";
        policy_.paths.push_back(path);
        return project(type, direction, where.empty() ? path : where + " " + path, {}, 0);
    }
    void include_used(std::set<Key>& used) const { used.insert(used_.begin(), used_.end()); }
    auto finish(bool required, bool check) -> Result<std::string> {
        if (check) {
            auto status = rules_.check_scope(alias_, used_);
            if (! status) return std::unexpected(status.error());
        }
        if (! required) return std::string {};
        policy_.name = "NativeTypes" + std::to_string(api_.policies.size());
        api_.policies.push_back(std::move(policy_));
        return api_.policies.back().name;
    }
};
} // namespace bindgento::js

export namespace bindgento::js
{
auto resolve_inputs(Api&                   api,
                    const Declarations&    declarations,
                    std::span<const Field> fields,
                    std::string_view       alias,
                    const Converters&      rules = {}) -> Result<std::vector<ValueUse>> {
    std::set<Key>         used;
    std::vector<ValueUse> uses;
    for (const auto& field : fields) {
        Projection projection(api, &declarations, rules, alias);
        auto       exposed = projection.use(field.type, Direction::Input, field.name, {});
        if (! exposed) return std::unexpected(exposed.error());
        projection.include_used(used);
        auto policy = projection.finish(true, false);
        if (! policy) return std::unexpected(policy.error());
        uses.push_back({ std::move(*exposed), std::move(*policy) });
    }
    if (auto status = rules.check_scope(alias, used); ! status)
        return std::unexpected(status.error());
    return uses;
}

auto resolve(std::string_view             module,
             std::span<const Selected>    selected,
             const std::set<std::string>& use_serde    = {},
             const Descriptions&          descriptions = {},
             const Converters&            rules        = {}) -> Result<Api> {
    if (! qualified(module, "/"))
        return std::unexpected("invalid JS module: " + std::string(module));
    Api api { std::string(module) };
    for (const auto& item : selected) {
        auto fn = signature(item);
        if (! fn) return std::unexpected(fn.error());
        fn->serde  = use_serde.contains(item.alias);
        auto where = location(item.declaration);
        api.imports.insert(fn->module);
        if (fn->serde) {
            if (auto status = rules.check_scope(fn->alias, {}); ! status)
                return std::unexpected(where + ": cannot override a serde export with a converter");
            auto found = descriptions.signatures.find({ fn->module, item.declaration.identity });
            if (found == descriptions.signatures.end() ||
                found->second.parameters.size() != fn->source.parameters.size())
                return std::unexpected(where + ": missing or incompatible serde description");
            fn->exposed = found->second;
            auto status = collect_serde(api, fn->exposed.result, descriptions, where + " result");
            if (! status) return std::unexpected(status.error());
            for (std::size_t i = 0; i < fn->exposed.parameters.size(); ++i) {
                status = collect_serde(api,
                                       fn->exposed.parameters[i],
                                       descriptions,
                                       where + " argument " + std::to_string(i));
                if (! status) return std::unexpected(status.error());
            }
        } else {
            Projection projection(api, item.owner, rules, item.alias);
            bool       structured = ! direct_scalar(fn->source.result.kind);
            for (std::size_t i = 0; i < fn->source.parameters.size(); ++i) {
                const auto& source = fn->source.parameters[i];
                const auto& name   = item.declaration.parameters[i].name;
                auto type = projection.use(source,
                                           Direction::Input,
                                           identifier(name) ? name : "arg" + std::to_string(i),
                                           where);
                if (! type) return std::unexpected(type.error());
                structured |= ! direct_scalar(source.kind);
                fn->exposed.parameters.push_back(std::move(*type));
            }
            auto result = projection.use(fn->source.result, Direction::Output, "result", where);
            if (! result) return std::unexpected(result.error());
            fn->exposed.result = std::move(*result);
            auto policy        = projection.finish(structured, true);
            if (! policy) return std::unexpected(where + ": " + policy.error());
            fn->policy = std::move(*policy);
        }
        api.functions.push_back(std::move(*fn));
    }
    return api;
}
auto serde_requests(std::span<const Selected>    selected,
                    const std::set<std::string>& use_serde,
                    std::string_view             module) -> Result<std::string> {
    if (! cpp_module(module)) return std::unexpected("invalid serde request module");
    std::set<std::string> imports { "bindgento.serde", "rstd" };
    std::set<Key>         seen;
    std::ostringstream    body, out;
    for (const auto& item : selected) {
        if (! use_serde.contains(item.alias) ||
            ! seen.emplace(item.module, item.declaration.identity).second)
            continue;
        auto fn = signature(item);
        if (! fn) return std::unexpected(fn.error());
        if (fn->source.result.kind == Kind::Void)
            return std::unexpected(location(item.declaration) + ": serde requires a value result");
        imports.insert(fn->module);
        body << "constexpr auto bindgento_request_" << seen.size()
             << " = ::bindgento::schema::request<" << cpp_pointer(*fn) << ">();\n";
    }
    out << "export module " << module << ";\n";
    for (const auto& name : imports) out << "import " << name << ";\n";
    out << body.str();
    return out.str();
}

} // namespace bindgento::js
