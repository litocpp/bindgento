export module bindgento:schema;
import std;
import :input;
import :selection;
import bindgento.serde.protocol;

export namespace bindgento::js
{
using Key = std::pair<std::string, std::string>;
struct Property {
    std::string              name;
    Type                     type;
    bool                     defaulted {};
    std::vector<std::string> aliases;
    auto                     operator==(const Property&) const -> bool = default;
};
enum class Representation
{
    Native,
    SerdeInput,
    SerdeOutput
};

struct Shape {
    Type                     type;
    Representation           representation { Representation::Native };
    bool                     ignore_unknown {};
    std::vector<Property>    fields;
    std::vector<std::string> variants;
    bool                     tagged {};
    auto                     operator==(const Shape&) const -> bool = default;
};
struct Signature {
    std::vector<Type> parameters;
    Type              result;
};
struct Descriptions {
    std::map<Key, Signature> signatures;
    std::map<Key, Shape>     shapes;
};
auto load_descriptions(const std::filesystem::path& dir, std::string_view target)
    -> Result<Descriptions>;
} // namespace bindgento::js

namespace bindgento::js
{
class Decoder {
    std::string_view      data_;
    std::span<const Key>  models_;
    std::vector<Type>     references_;
    std::map<Key, Shape>& shapes_;
    bool                  input_ {};

    auto byte() -> unsigned {
        if (data_.empty()) return 256;
        unsigned value = static_cast<unsigned char>(data_.front());
        data_.remove_prefix(1);
        return value;
    }
    auto word() -> unsigned {
        auto lo = byte();
        auto hi = byte();
        return lo > 255 || hi > 255 ? 65536 : lo + (hi << 8);
    }
    auto text(std::string& out) -> bool {
        auto length = word();
        if (! length || length > data_.size() || length > 65535) return false;
        out.assign(data_.substr(0, length));
        data_.remove_prefix(length);
        return std::ranges::none_of(out, [](unsigned char c) {
            return c < 32;
        });
    }
    auto named(Type& type, unsigned depth, bool tagged = false) -> bool {
        auto owner = word();
        if (owner >= models_.size() || references_.size() >= schema::max_definitions ||
            ! text(type.spelling))
            return false;
        type.module   = (input_ ? "serde-in:" : "serde-out:") + models_[owner].first;
        type.identity = models_[owner].second;
        if (std::ranges::find(references_, type) != references_.end()) return false;
        references_.push_back(type);
        Shape definition { type,
                           input_ ? Representation::SerdeInput : Representation::SerdeOutput };
        definition.tagged = tagged;
        if (type.kind == Kind::Record) {
            auto flag = byte();
            if (flag > 1 || (! input_ && flag)) return false;
            definition.ignore_unknown = flag;
        }
        std::set<std::string> names;
        auto                  count = word();
        if (count > data_.size() || (! count && type.kind == Kind::Enum)) return false;
        for (unsigned i = 0; i < count; ++i) {
            std::string name;
            if (! text(name) || ! names.insert(name).second) return false;
            if (tagged) {
                auto& branch = definition.fields.emplace_back();
                branch.name  = std::move(name);
                auto payload = byte();
                if (payload == 0)
                    branch.type.kind = Kind::Void;
                else if (payload != 1 || ! decode(branch.type, depth + 1))
                    return false;
                continue;
            }
            if (type.kind == Kind::Enum) {
                definition.variants.push_back(std::move(name));
                continue;
            }
            auto& field  = definition.fields.emplace_back();
            field.name   = std::move(name);
            auto flag    = byte();
            auto aliases = word();
            if (flag > 1 || aliases > data_.size() || (! input_ && (flag || aliases))) return false;
            field.defaulted = flag;
            for (unsigned a = 0; a < aliases; ++a) {
                std::string alias;
                if (! text(alias) || ! names.insert(alias).second) return false;
                field.aliases.push_back(std::move(alias));
            }
            if (! decode(field.type, depth + 1)) return false;
        }
        auto [it, added] =
            shapes_.try_emplace(Key { type.module, type.identity }, std::move(definition));
        return added || it->second == definition;
    }
    auto decode(Type& type, unsigned depth) -> bool {
        if (depth > schema::max_depth || data_.empty()) return false;
        switch (schema::Tag(byte())) {
        case schema::Tag::I8: type.kind = Kind::I8; return true;
        case schema::Tag::U8: type.kind = Kind::U8; return true;
        case schema::Tag::I16: type.kind = Kind::I16; return true;
        case schema::Tag::U16: type.kind = Kind::U16; return true;
        case schema::Tag::I32: type.kind = Kind::I32; return true;
        case schema::Tag::U32: type.kind = Kind::U32; return true;
        case schema::Tag::I64: type.kind = Kind::I64; return true;
        case schema::Tag::U64: type.kind = Kind::U64; return true;
        case schema::Tag::F32: type.kind = Kind::F32; return true;
        case schema::Tag::F64: type.kind = Kind::F64; return true;
        case schema::Tag::Unit: type.kind = Kind::Unit; return true;
        case schema::Tag::Bool: type.kind = Kind::Bool; return true;
        case schema::Tag::String: type.kind = Kind::String; return true;
        case schema::Tag::Record: type.kind = Kind::Record; return named(type, depth);
        case schema::Tag::Variant: type.kind = Kind::Enum; return named(type, depth, true);
        case schema::Tag::Enum: type.kind = Kind::Enum; return named(type, depth);
        case schema::Tag::Reference: {
            auto index = word();
            if (index >= references_.size()) return false;
            type = references_[index];
            return true;
        }
        case schema::Tag::Optional:
            type.kind = Kind::Optional;
            return decode(type.arguments.emplace_back(), depth + 1) &&
                   type.arguments.front().kind != Kind::Optional &&
                   type.arguments.front().kind != Kind::Unit;
        case schema::Tag::Map:
            type.kind = Kind::Map;
            return decode(type.arguments.emplace_back(), depth + 1);
        case schema::Tag::TaggedOption:
            type.kind = Kind::TaggedOption;
            return decode(type.arguments.emplace_back(), depth + 1);
        case schema::Tag::Result:
            type.kind = Kind::Result;
            return decode(type.arguments.emplace_back(), depth + 1) &&
                   decode(type.arguments.emplace_back(), depth + 1);
        case schema::Tag::Sequence:
            type.kind = Kind::Sequence;
            return decode(type.arguments.emplace_back(), depth + 1);
        }
        return false;
    }

public:
    Decoder(std::string_view bytes, std::span<const Key> models, std::map<Key, Shape>& shapes)
        : data_(bytes), models_(models), shapes_(shapes) {}
    auto read(Signature& fn) -> bool {
        auto count = word();
        if (count > 1024) return false;
        input_ = true;
        for (unsigned i = 0; i < count; ++i) {
            references_.clear();
            if (! decode(fn.parameters.emplace_back(), 1)) return false;
        }
        input_ = false;
        references_.clear();
        return decode(fn.result, 1) && data_.empty();
    }
};

struct SchemaEntry {
    Key              key;
    std::vector<Key> models;
    std::string      data;
};
struct SchemaUnit {
    std::string              target;
    std::vector<SchemaEntry> entries;
};

auto read_identity(std::istream& in, Key& key) -> bool {
    return (in >> key.first >> std::quoted(key.second)) && qualified(key.first, ".") &&
           ! key.second.empty() && key.second.size() <= schema::max_bytes;
}
auto read_schema(std::istream& in, const std::filesystem::path&) -> Result<SchemaUnit> {
    SchemaUnit  unit;
    std::string header;
    unsigned    version;
    if (! (in >> header >> version >> unit.target) || header != "bindgento-serde" ||
        version != schema::version)
        return std::unexpected("unsupported bindgento serde format");
    while (! (in >> std::ws).eof()) {
        auto&    entry = unit.entries.emplace_back();
        unsigned count, size;
        if (! read_identity(in, entry.key) || ! (in >> count) || count > schema::max_definitions)
            return std::unexpected("invalid serde declaration identity");
        std::set<Key> seen;
        for (unsigned i = 0; i < count; ++i) {
            auto& owner = entry.models.emplace_back();
            if (! read_identity(in, owner) || ! seen.insert(owner).second)
                return std::unexpected("invalid or duplicate serde model identity");
        }
        if (! (in >> size) || ! size || size > schema::max_bytes || in.get() != ':')
            return std::unexpected("invalid serde description header");
        entry.data.resize(size);
        if (! in.read(entry.data.data(), size) || in.get() != '\n')
            return std::unexpected("truncated serde description");
    }
    if (in.bad()) return std::unexpected("cannot read serde description");
    return unit;
}
auto load_descriptions(const std::filesystem::path& dir, std::string_view target)
    -> Result<Descriptions> {
    auto units = load<SchemaUnit>(dir, read_schema);
    if (! units) return std::unexpected(units.error());
    Descriptions result;
    for (auto& unit : *units) {
        if (unit.target != target)
            return std::unexpected("mixed serde and declaration targets: " + unit.target + " and " +
                                   std::string(target));
        for (auto& [key, models, data] : unit.entries) {
            auto [entry, inserted] = result.signatures.try_emplace(key);
            if (! inserted || ! Decoder(data, models, result.shapes).read(entry->second))
                return std::unexpected("invalid, duplicate or conflicting serde description: " +
                                       key.first + " " + key.second);
        }
    }
    return result;
}
} // namespace bindgento::js
