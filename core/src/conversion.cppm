export module bindgento:conversion;
import std;
import :input;
import :selection;

export namespace bindgento
{
struct ConverterSpec {
    std::string scope, decode, encode;
};

struct ConversionFunction {
    std::string module;
    Declaration declaration;
};

struct Converter {
    Type                              source, representation;
    std::optional<ConversionFunction> decode, encode;
    std::string                       scope;
};

class Converters {
    using Key   = std::pair<std::string, std::string>;
    using Rules = std::map<Key, Converter>;
    std::map<std::string, Rules, std::less<>> scopes_;

    static auto
    select(const Declarations& pool, const std::string& name, bool decode, Converter& converter)
        -> Result<void> {
        if (name == "-") return {};
        const Export request[] { { name, "convert" } };
        auto         selected = pool.select(request);
        if (! selected) return std::unexpected(selected.error());
        const auto& entry = selected->front();
        const auto& decl  = entry.declaration;
        auto        fail  = [&](std::string_view reason) -> Result<void> {
            return std::unexpected(location(decl) + ": " + std::string(reason));
        };
        if (! decl.extension.empty() || decl.parameters.size() != 1)
            return fail("expected a unary conversion function");
        const auto& parameter = decl.parameters.front().type;
        const auto& result    = decl.result;
        if (result.kind == Kind::Result && result.arguments[1].kind != Kind::String)
            return fail("a fallible converter must return Result<T, String>");
        const auto& value = result.kind == Kind::Result ? result.arguments.front() : result;
        const auto& source =
            decode ? value
                   : (parameter.kind == Kind::ConstRef ? parameter.arguments.front() : parameter);
        const auto& representation = decode ? parameter : value;
        if (! source.named()) return fail("the source of a converter must be a named type");
        if (representation.kind == Kind::Unknown || representation.kind == Kind::Void ||
            representation.kind == Kind::ConstRef)
            return fail("a converter requires a by-value representation");
        if (converter.decode &&
            (converter.source != source || converter.representation != representation))
            return fail("incompatible converter signatures");
        converter.source         = source;
        converter.representation = representation;
        (decode ? converter.decode : converter.encode) =
            ConversionFunction { std::string(entry.module), decl };
        return {};
    }

public:
    auto add(const Declarations& pool, const ConverterSpec& spec) -> Result<void> {
        if (spec.decode == "-" && spec.encode == "-")
            return std::unexpected("converter has no directions");
        Converter converter;
        converter.scope = spec.scope;
        if (auto status = select(pool, spec.decode, true, converter); ! status) return status;
        if (auto status = select(pool, spec.encode, false, converter); ! status) return status;
        const auto& type = converter.source;
        Key         key { type.module, type.identity };
        auto [it, added] = scopes_[spec.scope].try_emplace(std::move(key), std::move(converter));
        if (! added) {
            auto where = [](const Converter& item) {
                return location((item.decode ? item.decode : item.encode)->declaration);
            };
            return std::unexpected("conflicting converters for " + type.spelling + " in " +
                                   spec.scope + ": " + where(it->second) + " and " +
                                   where(converter));
        }
        return {};
    }

    auto lookup(std::string_view scope, const Type& type) const& -> const Converter* {
        for (auto label : { scope, std::string_view("*") }) {
            auto group = scopes_.find(label);
            if (group == scopes_.end()) continue;
            const auto& entries = group->second;
            auto        it      = entries.find({ type.module, type.identity });
            if (it != entries.end()) return &it->second;
        }
        return nullptr;
    }
    auto identity(std::string_view scope) const -> std::vector<std::string> {
        std::vector<std::string> entries;
        for (auto label : { scope, std::string_view("*") }) {
            auto group = scopes_.find(label);
            if (group == scopes_.end()) continue;
            for (const auto& [key, rule] : group->second) {
                if (lookup(scope, rule.source) != &rule) continue;
                auto name = [](const auto& method) {
                    return method ? method->module + ":" + method->declaration.identity
                                  : std::string {};
                };
                entries.push_back(name(rule.decode) + "\n" + name(rule.encode));
            }
        }
        std::ranges::sort(entries);
        return entries;
    }
    auto check_scope(std::string_view                                     scope,
                     const std::set<std::pair<std::string, std::string>>& used) const
        -> Result<void> {
        auto group = scopes_.find(scope);
        if (group != scopes_.end())
            for (auto& [key, rule] : group->second)
                if (! used.contains(key))
                    return std::unexpected("unused converter for " + rule.source.spelling + " in " +
                                           std::string(scope));
        return {};
    }
};

auto converters(const Declarations&            pool,
                std::span<const ConverterSpec> specs,
                std::span<const Export>        exports) -> Result<Converters> {
    Converters result;
    for (const auto& spec : specs) {
        if (spec.scope != "*" &&
            std::ranges::find(exports, spec.scope, &Export::alias) == exports.end())
            return std::unexpected("unknown converter scope: " + spec.scope);
        if (auto status = result.add(pool, spec); ! status) return std::unexpected(status.error());
    }
    return result;
}
} // namespace bindgento
