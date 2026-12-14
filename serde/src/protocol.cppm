export module bindgento.serde.protocol;

export namespace bindgento::schema
{
inline constexpr unsigned max_bytes       = 65536;
inline constexpr unsigned max_depth       = 64;
inline constexpr unsigned max_definitions = 512;
inline constexpr unsigned version         = 2;

enum class Tag : unsigned char
{
    Bool,
    I32,
    U32,
    String,
    Optional,
    Sequence,
    Record,
    Enum,
    Reference,
    I8,
    U8,
    I16,
    U16,
    F32,
    F64,
    Unit,
    Result,
    TaggedOption,
    Map,
    Variant,
    I64,
    U64
};

using Owner = void (*)();
template<class T>
constexpr void model() {
}

template<auto Function, unsigned N, Owner... Models>
struct Description {
    unsigned char bytes[N];
};
} // namespace bindgento::schema
