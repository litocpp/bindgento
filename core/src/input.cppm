export module bindgento:input;
import std;

export namespace bindgento
{
enum class Kind
{
    Unknown  = 0,
    Void     = 1,
    Bool     = 2,
    I32      = 3,
    String   = 4,
    U32      = 5,
    Record   = 6,
    Enum     = 7,
    Optional = 8,
    Sequence = 9,
    I8,
    U8,
    I16,
    U16,
    F32,
    F64,
    I64,
    U64,
    SignedChar,
    UnsignedChar,
    Short,
    UShort,
    Int,
    UInt,
    Float,
    Double,
    Unit,
    Map,
    Result,
    TaggedOption,
    ConstRef
};

inline constexpr std::size_t max_type_depth = 64;

constexpr auto numeric(Kind kind) -> bool {
    switch (kind) {
    case Kind::I64:
    case Kind::U64:
    case Kind::I8:
    case Kind::U8:
    case Kind::I16:
    case Kind::U16:
    case Kind::F32:
    case Kind::F64:
    case Kind::SignedChar:
    case Kind::UnsignedChar:
    case Kind::Short:
    case Kind::UShort:
    case Kind::Int:
    case Kind::UInt:
    case Kind::Float:
    case Kind::Double:
    case Kind::I32:
    case Kind::U32: return true;
    default: return false;
    }
}

constexpr auto arity(Kind kind) -> unsigned {
    switch (kind) {
    case Kind::Optional:
    case Kind::Sequence:
    case Kind::Map:
    case Kind::TaggedOption:
    case Kind::ConstRef: return 1;
    case Kind::Result: return 2;
    default: return 0;
    }
}

struct Type {
    Kind              kind { Kind::Unknown };
    std::string       spelling;
    std::string       module, identity;
    std::vector<Type> arguments;
    auto              named() const -> bool { return kind == Kind::Record || kind == Kind::Enum; }
    auto              container() const -> bool { return arity(kind) != 0; }
    auto              valid(std::size_t depth = 0) const -> bool {
        if (depth > max_type_depth || unsigned(kind) > unsigned(Kind::ConstRef)) return false;
        if (named()) {
            if (module.empty() || identity.empty() || spelling.empty()) return false;
        } else if (! module.empty() || ! identity.empty())
            return false;
        if (arguments.size() != arity(kind)) return false;
        for (const auto& arg : arguments)
            if (! arg.valid(depth + 1)) return false;
        return true;
    }
    auto operator==(const Type&) const -> bool = default;
};

struct Field {
    std::string name;
    Type        type;
    auto        operator==(const Field&) const -> bool = default;
};

using Parameter = Field;

struct Definition {
    Type                     type;
    std::vector<Field>       fields;
    std::vector<std::string> variants;
    std::string              source;
    unsigned                 line {};
};

struct Declaration {
    std::string            name, identity, source;
    unsigned               line {};
    Type                   result;
    std::vector<Parameter> parameters;
    std::string            extension;
};

struct Unit {
    std::string              module, target;
    std::vector<Declaration> declarations;
    std::vector<Definition>  definitions;
};

template<class T>
using Result = std::expected<T, std::string>;

auto write_type(std::ostream& out, const Type& type) -> bool;
auto read_type(std::istream& in, Type& type) -> bool;
auto write_unit(std::ostream& out, const Unit& unit) -> bool;
auto read_record(std::istream& in) -> Result<Unit>;
auto read_unit(std::istream& in) -> Result<Unit>;
} // namespace bindgento

namespace bindgento
{
constexpr std::size_t max_string       = 64 * 1024;
constexpr std::size_t max_params       = 1024;
constexpr std::size_t max_declarations = 65536;

auto write_text(std::ostream& out, const std::string& value) -> bool {
    if (value.size() > max_string) return false;
    out << value.size() << ':' << value << ' ';
    return out.good();
}

auto read_text(std::istream& in, std::string& value) -> bool {
    std::size_t length;
    if (! (in >> length) || length > max_string || in.get() != ':') return false;
    value.resize(length);
    return in.read(value.data(), length) && in.get() == ' ';
}

auto write_type(std::ostream& out, const Type& type) -> bool {
    if (! type.valid()) return false;
    std::size_t count {};
    auto        write = [&](this auto&& write, const Type& part) -> bool {
        if (++count > max_declarations) return false;
        out << unsigned(part.kind) << ' ';
        if (! write_text(out, part.spelling)) return false;
        if (part.named()) return write_text(out, part.module) && write_text(out, part.identity);
        for (const auto& child : part.arguments)
            if (! write(child)) return false;
        return true;
    };
    return write(type);
}

auto read_type(std::istream& in, Type& type) -> bool {
    std::size_t count {};
    auto        read = [&](this auto&& read, Type& part, std::size_t depth) -> bool {
        if (depth > max_type_depth || ++count > max_declarations) return false;
        unsigned kind;
        if (! (in >> kind) || kind > unsigned(Kind::ConstRef) || ! read_text(in, part.spelling))
            return false;
        part.kind = Kind(kind);
        if (part.named())
            return read_text(in, part.module) && read_text(in, part.identity) && part.valid();
        for (unsigned i = 0; i < arity(part.kind); ++i)
            if (! read(part.arguments.emplace_back(), depth + 1)) return false;
        return true;
    };
    type = {};
    return read(type, 0);
}

auto write_definition(std::ostream& out, const Definition& def) -> bool {
    if (! def.type.named() || ! write_type(out, def.type) || ! write_text(out, def.source))
        return false;
    out << def.line << ' ';
    if (def.type.kind == Kind::Record) {
        if (! def.variants.empty() || def.fields.size() > max_declarations) return false;
        out << def.fields.size() << ' ';
        for (const auto& field : def.fields)
            if (! write_text(out, field.name) || ! write_type(out, field.type)) return false;
    } else {
        if (! def.fields.empty() || def.variants.size() > max_declarations) return false;
        out << def.variants.size() << ' ';
        for (const auto& name : def.variants)
            if (! write_text(out, name)) return false;
    }
    out << '\n';
    return out.good();
}

auto read_definition(std::istream& in, Definition& def) -> bool {
    std::size_t count;
    if (! read_type(in, def.type) || ! def.type.named() || ! read_text(in, def.source) ||
        ! (in >> def.line >> count) || count > max_declarations)
        return false;
    for (std::size_t i = 0; i < count; ++i) {
        if (def.type.kind == Kind::Record) {
            auto& field = def.fields.emplace_back();
            if (! read_text(in, field.name) || ! read_type(in, field.type)) return false;
        } else if (! read_text(in, def.variants.emplace_back()))
            return false;
    }
    return true;
}

auto write_unit(std::ostream& out, const Unit& unit) -> bool {
    if (unit.declarations.size() > max_declarations || unit.definitions.size() > max_declarations)
        return false;
    out << "bindgento 3\n";
    if (! write_text(out, unit.module) || ! write_text(out, unit.target)) return false;
    out << unit.declarations.size() << '\n';
    for (auto& decl : unit.declarations) {
        if (! write_text(out, decl.name) || ! write_text(out, decl.identity) ||
            ! write_text(out, decl.source) || ! write_text(out, decl.extension))
            return false;
        out << decl.line << ' ';
        if (! write_type(out, decl.result) || decl.parameters.size() > max_params) return false;
        out << decl.parameters.size() << ' ';
        for (auto& arg : decl.parameters)
            if (! write_text(out, arg.name) || ! write_type(out, arg.type)) return false;
        out << '\n';
    }
    out << unit.definitions.size() << '\n';
    for (const auto& def : unit.definitions)
        if (! write_definition(out, def)) return false;
    return out.good();
}

auto read_record(std::istream& in) -> Result<Unit> {
    std::string header;
    if (! std::getline(in, header) || header != "bindgento 3")
        return std::unexpected("unsupported bindgento declaration format; rebuild the producer");
    Unit        unit;
    std::size_t count;
    if (! read_text(in, unit.module) || ! read_text(in, unit.target) || ! (in >> count) ||
        count > max_declarations)
        return std::unexpected("invalid unit header");
    for (std::size_t i = 0; i < count; ++i) {
        Declaration decl;
        std::size_t size;
        if (! read_text(in, decl.name) || ! read_text(in, decl.identity) ||
            ! read_text(in, decl.source) || ! read_text(in, decl.extension) ||
            ! (in >> decl.line) || ! read_type(in, decl.result) || ! (in >> size) ||
            size > max_params)
            return std::unexpected("invalid declaration record");
        for (std::size_t j = 0; j < size; ++j) {
            auto& arg = decl.parameters.emplace_back();
            if (! read_text(in, arg.name) || ! read_type(in, arg.type))
                return std::unexpected("invalid argument in " + decl.name);
        }
        unit.declarations.push_back(std::move(decl));
    }
    if (! (in >> count) || count > max_declarations)
        return std::unexpected("invalid definition count");
    for (std::size_t i = 0; i < count; ++i)
        if (! read_definition(in, unit.definitions.emplace_back()))
            return std::unexpected("invalid type definition");
    return unit;
}

auto read_unit(std::istream& in) -> Result<Unit> {
    auto unit = read_record(in);
    if (unit && (! (in >> std::ws).eof() || in.bad()))
        return std::unexpected("trailing data after declaration unit");
    return unit;
}

} // namespace bindgento

export namespace bindgento
{
template<class Item = Unit, class Reader>
auto load(const std::filesystem::path& directory, Reader reader) -> Result<std::vector<Item>> {
    std::vector<std::filesystem::path>            files;
    std::error_code                               ec;
    std::filesystem::recursive_directory_iterator it(directory, ec), end;
    for (; ! ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) files.push_back(it->path());
        if (ec) break;
    }
    if (ec) return std::unexpected(directory.string() + ": " + ec.message());
    std::ranges::sort(files);
    std::vector<Item> units;
    units.reserve(files.size());
    for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        if (! input) return std::unexpected("cannot open " + file.string());
        auto unit = reader(input, file);
        if (! unit) return std::unexpected(file.string() + ": " + unit.error());
        units.push_back(std::move(*unit));
    }
    return units;
}

auto load(const std::filesystem::path& directory) -> Result<std::vector<Unit>> {
    return load(directory, [](std::istream& in, const std::filesystem::path&) {
        return read_unit(in);
    });
}
} // namespace bindgento
