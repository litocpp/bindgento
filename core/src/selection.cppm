export module bindgento:selection;
import :input;
import std;

export namespace bindgento
{
auto identifier(std::string_view name) -> bool {
    auto letter = [](char c) {
        return ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || c == '_';
    };
    return ! name.empty() && letter(name.front()) && std::ranges::all_of(name, [&](char c) {
        return letter(c) || ('0' <= c && c <= '9');
    });
}

auto qualified(std::string_view name, std::string_view separator) -> bool {
    if (separator.empty()) return false;
    for (;;) {
        auto split = name.find(separator);
        if (! identifier(name.substr(0, split))) return false;
        if (split == name.npos) return true;
        name.remove_prefix(split + separator.size());
    }
}

auto cpp_module(std::string_view name) -> bool {
    auto split = name.find(':');
    return qualified(name.substr(0, split), ".") &&
           (split == name.npos || qualified(name.substr(split + 1), "."));
}

auto location(const Declaration& decl) -> std::string {
    return std::format("{} at {}:{}", decl.name, decl.source, decl.line);
}

struct Export {
    std::string name, alias;
};

class Declarations;

struct Selected {
    std::string_view    module;
    const Declaration&  declaration;
    std::string         alias;
    const Declarations* owner {};
};

class Declarations {
    struct Entry {
        std::string module;
        Declaration declaration;
    };
    std::string                                     target_;
    std::vector<Entry>                              entries_;
    std::map<std::string, std::vector<std::size_t>> names_;

    using Key = std::pair<std::string, std::string>;
    std::map<Key, Definition> definitions_;

    static auto valid(const Definition& def) -> bool {
        const auto& type = def.type;
        if (! type.named() || ! type.valid() || ! qualified(type.module, ".") ||
            ! qualified(type.spelling, "::"))
            return false;
        std::set<std::string_view> names;
        if (type.kind == Kind::Record) {
            if (! def.variants.empty()) return false;
            for (const auto& field : def.fields)
                if (! identifier(field.name) || ! names.insert(field.name).second ||
                    ! field.type.valid())
                    return false;
        } else {
            if (! def.fields.empty()) return false;
            for (const auto& name : def.variants)
                if (! identifier(name) || ! names.insert(name).second) return false;
        }
        return true;
    }

    auto add_definition(Definition def) -> Result<void> {
        const auto& type = def.type;
        if (! valid(def))
            return std::unexpected(std::format(
                "invalid definition of {} at {}:{}", type.spelling, def.source, def.line));
        auto [it, inserted] =
            definitions_.try_emplace(Key { type.module, type.identity }, std::move(def));
        if (inserted) return {};
        auto& previous = it->second;
        if (previous.type != type || previous.fields != def.fields ||
            previous.variants != def.variants)
            return std::unexpected(
                std::format("conflicting definitions of {} in {} at {}:{} and {}:{}",
                            type.spelling,
                            type.module,
                            previous.source,
                            previous.line,
                            def.source,
                            def.line));
        if (std::tie(def.source, def.line) < std::tie(previous.source, previous.line))
            previous = std::move(def);
        return {};
    }

    static auto equivalent(const Declaration& a, const Declaration& b) -> bool {
        return a.name == b.name && a.result == b.result && a.extension == b.extension &&
               std::ranges::equal(
                   a.parameters, b.parameters, {}, &Parameter::type, &Parameter::type);
    }

public:
    static auto merge(std::vector<Unit> units) -> Result<Declarations> {
        Declarations                                               result;
        std::map<std::pair<std::string, std::string>, std::size_t> identities;
        for (auto& unit : units) {
            if (unit.target.empty()) return std::unexpected("missing compilation target");
            if (result.target_.empty()) result.target_ = unit.target;
            if (result.target_ != unit.target)
                return std::unexpected("mixed compilation targets: " + result.target_ + " and " +
                                       unit.target);
            if (unit.declarations.empty() && unit.definitions.empty()) continue;
            if (! qualified(unit.module, "."))
                return std::unexpected("invalid C++ module: " + unit.module);
            for (auto& def : unit.definitions)
                if (auto added = result.add_definition(std::move(def)); ! added)
                    return std::unexpected(added.error());
            for (auto& decl : unit.declarations) {
                if (! decl.result.valid() ||
                    ! std::ranges::all_of(decl.parameters, [](const auto& p) {
                        return p.type.valid();
                    }))
                    return std::unexpected("malformed type in " + location(decl));
                if (decl.identity.empty())
                    return std::unexpected("missing declaration identity: " + location(decl));
                auto [it, inserted] =
                    identities.try_emplace({ unit.module, decl.identity }, result.entries_.size());
                if (! inserted) {
                    auto& previous = result.entries_[it->second].declaration;
                    if (! equivalent(previous, decl))
                        return std::unexpected("conflicting declarations: " + location(previous) +
                                               " and " + location(decl));
                    if (std::tie(decl.source, decl.line) < std::tie(previous.source, previous.line))
                        previous = std::move(decl);
                    continue;
                }
                result.names_[decl.name].push_back(it->second);
                result.entries_.push_back({ unit.module, std::move(decl) });
            }
        }
        return result;
    }

    static auto load(std::span<const std::string> directories, std::vector<Unit> units = {})
        -> Result<Declarations> {
        for (const auto& directory : directories) {
            auto chunk = bindgento::load(directory);
            if (! chunk) return std::unexpected(chunk.error());
            units.insert(units.end(),
                         std::make_move_iterator(chunk->begin()),
                         std::make_move_iterator(chunk->end()));
        }
        return merge(std::move(units));
    }

    auto target() const -> std::string_view { return target_; }

    auto lookup(const Type& type) const& -> const Definition* {
        if (! type.named()) return nullptr;
        auto it = definitions_.find({ type.module, type.identity });
        if (it == definitions_.end() || it->second.type != type) return nullptr;
        return &it->second;
    }
    auto lookup(const Type&) const&& -> const Definition* = delete;

    auto select(std::span<const Export> exports) const& -> Result<std::vector<Selected>> {
        std::map<std::string, std::size_t> aliases;
        std::vector<Selected>              selected;
        for (const auto& item : exports) {
            if (! qualified(item.name, "::") || ! identifier(item.alias))
                return std::unexpected("invalid export: " + item.name + " as " + item.alias);
            auto it = names_.find(item.name);
            if (it == names_.end())
                return std::unexpected("missing exported declaration: " + item.name);
            auto&       matches = it->second;
            const auto& entry   = entries_[matches.front()];
            if (matches.size() != 1)
                return std::unexpected("ambiguous export: " + location(entry.declaration) +
                                       " and " + location(entries_[matches[1]].declaration));
            auto [other, inserted] = aliases.emplace(item.alias, matches.front());
            if (! inserted)
                return std::unexpected("duplicate export " + item.alias + ": " +
                                       location(entries_[other->second].declaration) + " and " +
                                       location(entry.declaration));
            selected.push_back({ entry.module, entry.declaration, item.alias, this });
        }
        return selected;
    }

    auto select(std::span<const Export>) const&& -> Result<std::vector<Selected>> = delete;
};
} // namespace bindgento
