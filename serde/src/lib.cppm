export module bindgento.serde;
export import bindgento.serde.protocol;
import rstd.serde;

namespace bindgento::schema
{
using rstd::size_t;
namespace serde = rstd::serde;

struct Sink {
    unsigned char bytes[max_bytes] {};
    unsigned      size {}, depth {}, count {};
    Owner         models[max_definitions] {};
    unsigned      model_count {};
    Owner         current {};
    Owner         visited[max_definitions] {};
    bool          input {};

    constexpr void byte(unsigned n) {
        if (size == max_bytes || n > 255) __builtin_abort();
        bytes[size++] = static_cast<unsigned char>(n);
    }
    constexpr void tag(Tag value) { byte(static_cast<unsigned>(value)); }
    constexpr void word(size_t n) {
        if (n > 65535) __builtin_abort();
        byte(n & 255);
        byte(n >> 8);
    }
    template<class Text>
    constexpr void text(Text name) {
        word(name.size());
        for (size_t i = 0; i < name.size(); ++i) byte(static_cast<unsigned char>(name.data()[i]));
    }
    template<class T>
    constexpr void type() {
        if (++depth > max_depth) __builtin_abort();
        if (input ? ! serde::Deserializable<T> : ! serde::Serializable<T>) __builtin_abort();
        auto parent = current;
        current     = &model<T>;
        serde::describe<T>(*this);
        current = parent;
        --depth;
    }
    template<class T, bool Input>
    constexpr void root() {
        static_assert(Input ? serde::Deserializable<T> : serde::Serializable<T>,
                      "bindgento: unsupported serde conversion direction");
        input = Input;
        count = 0;
        type<T>();
    }
    constexpr void boolean() { tag(Tag::Bool); }
    constexpr void string() { tag(Tag::String); }
    constexpr void unsigned_integer(size_t bits) {
        if (bits == 8)
            tag(Tag::U8);
        else if (bits == 16)
            tag(Tag::U16);
        else if (bits == 32)
            tag(Tag::U32);
        else if (bits == 64)
            tag(Tag::U64);
        else
            __builtin_abort();
    }
    constexpr void signed_integer(size_t bits) {
        if (bits == 8)
            tag(Tag::I8);
        else if (bits == 16)
            tag(Tag::I16);
        else if (bits == 32)
            tag(Tag::I32);
        else if (bits == 64)
            tag(Tag::I64);
        else
            __builtin_abort();
    }
    constexpr void floating(size_t bits) {
        if (bits == 32)
            tag(Tag::F32);
        else if (bits == 64)
            tag(Tag::F64);
        else
            __builtin_abort();
    }
    constexpr void unit() { tag(Tag::Unit); }
    template<class T, class E>
    constexpr void result() {
        tag(Tag::Result);
        type<T>();
        type<E>();
    }
    template<class T>
    constexpr void tagged_option() {
        tag(Tag::TaggedOption);
        type<T>();
    }
    template<class K, class V>
    constexpr void map() {
        static_assert(__is_same(K, ::alloc::string::String),
                      "bindgento: serde map keys must be String");
        tag(Tag::Map);
        type<V>();
    }
    template<class T>
    constexpr void optional() {
        tag(Tag::Optional);
        type<T>();
    }
    template<class T>
    constexpr void sequence() {
        tag(Tag::Sequence);
        type<T>();
    }
    template<class D>
    constexpr bool begin(Tag kind) {
        for (unsigned i = 0; i < count; ++i) {
            if (visited[i] == current) {
                tag(Tag::Reference);
                word(i);
                return false;
            }
        }
        if (count == max_definitions) __builtin_abort();
        visited[count++] = current;
        unsigned index {};
        while (index < model_count && models[index] != current) ++index;
        if (index == max_definitions) __builtin_abort();
        if (index == model_count) models[model_count++] = current;
        tag(kind);
        word(index);
        text(D::name);
        return true;
    }
    template<class D>
    constexpr void enumeration() {
        if (! begin<D>(Tag::Enum)) return;
        unsigned n {};
        D::variants([&]<class V>() {
            ++n;
        });
        word(n);
        D::variants([&]<class V>() {
            text(V::name);
        });
    }
    template<class D>
    constexpr void variants() {
        if (! begin<D>(Tag::Variant)) return;
        unsigned n {};
        D::variants([&]<class>() {
            ++n;
        });
        word(n);
        D::variants([&]<class V>() {
            text(serde::Text(V::name));
            if constexpr (__is_void(typename V::payload_type)) {
                byte(0);
            } else {
                byte(1);
                type<typename V::payload_type>();
            }
        });
    }
    template<class D>
    constexpr void record() {
        if (! begin<D>(Tag::Record)) return;
        byte(input && D::unknown_fields == serde::UnknownFieldPolicy::Ignore);
        unsigned n {};
        D::fields([&]<class F>() {
            if constexpr (F::policy != serde::FieldPolicy::Skip) ++n;
        });
        word(n);
        D::fields([&]<class F>() {
            if constexpr (F::policy != serde::FieldPolicy::Skip) {
                text(F::name);
                byte(input && F::policy == serde::FieldPolicy::Defaulted);
                unsigned aliases {};
                if (input)
                    F::aliases([&](auto) {
                        ++aliases;
                    });
                word(aliases);
                if (input)
                    F::aliases([&](auto alias) {
                        text(alias);
                    });
                type<typename F::type>();
            }
        });
    }
};

template<class R, class... A>
consteval auto describe(R (*)(A...)) {
    static_assert(! __is_void(R), "bindgento: serde requires a value result");
    Sink sink;
    sink.word(sizeof...(A));
    (sink.root<A, true>(), ...);
    sink.root<R, false>();
    return sink;
}
} // namespace bindgento::schema

export namespace bindgento::schema
{
template<auto Function>
consteval auto request() {
    constexpr auto data = describe(Function);
    // The model types survive constant evaluation as template arguments, never as wire addresses.
    return [&]<size_t... I>(rstd::mtp::index_sequence<I...>) {
        Description<Function, data.size, data.models[I]...> result {};
        for (unsigned i = 0; i < data.size; ++i) result.bytes[i] = data.bytes[i];
        return result;
    }(rstd::mtp::make_index_sequence<data.model_count> {});
}
} // namespace bindgento::schema
