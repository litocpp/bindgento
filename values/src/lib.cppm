module;
#include <rstd/macro.hpp>

export module bindgento.values;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace bindgento::values
{
template<rstd::size_t N>
struct NativeName {
    char bytes[N];
    constexpr NativeName(const char (&name)[N]) {
        for (rstd::size_t i = 0; i < N; ++i) bytes[i] = name[i];
    }
    auto text() const -> ref<str> {
        return ref<str>::from_raw_parts_unchecked(reinterpret_cast<const rstd::byte*>(bytes),
                                                  usize(N - 1));
    }
};

template<auto Pointer, NativeName Name>
struct NativeMember;
template<class O, class T, T O::* Pointer, NativeName Name>
struct NativeMember<Pointer, Name> {
    using Type                    = T;
    static constexpr auto pointer = Pointer;
    static constexpr auto name    = Name;
};

template<class... Fields>
struct NativeRecord {};
template<auto Variant, NativeName Name>
struct NativeCase {
    static constexpr auto value = Variant;
    static constexpr auto name  = Name;
};
template<class... Cases>
struct NativeEnum {};
template<class Representation, auto Decode, auto Encode>
struct NativeConversion {};

template<class T>
using Converted = Result<T, ref<str>>;
template<class T, class... Types>
concept OneOf = (rstd::mtp::same_as<T, Types> || ...);

template<class T>
concept NativeNumber = OneOf<T,
                             i8,
                             u8,
                             i16,
                             u16,
                             i32,
                             u32,
                             i64,
                             u64,
                             f32,
                             f64,
                             signed char,
                             unsigned char,
                             short,
                             unsigned short,
                             int,
                             unsigned int,
                             float,
                             double>;
template<class T>
concept NativeScalar = NativeNumber<T> || OneOf<T, bool, String>;

template<NativeNumber T>
constexpr auto raw(T value) {
    if constexpr (requires { value.to_primitive(); })
        return value.to_primitive();
    else
        return value;
}
inline constexpr long long max_safe_integer = (1LL << 53) - 1;

template<NativeNumber T>
auto decode_number(double input) -> Converted<T> {
    using P = decltype(raw(T {}));
    if constexpr (OneOf<P, float, double>) {
        if (! __builtin_isfinite(input)) return Err("expected a finite number"_str);
        if constexpr (OneOf<P, float>) {
            if (input < -__FLT_MAX__ || input > __FLT_MAX__)
                return Err("number exceeds float range"_str);
        }
    } else if constexpr (OneOf<T, i64, u64>) {
        constexpr double minimum = OneOf<T, u64> ? 0. : -double(max_safe_integer);
        if (! (input >= minimum && input <= max_safe_integer && __builtin_trunc(input) == input))
            return Err("expected a safe JavaScript integer"_str);
    } else {
        static_assert(sizeof(P) <= 4);
        constexpr bool   negative = P(-1) < P(0);
        constexpr double limit    = double(1ULL << (sizeof(P) * 8 - negative));
        if (! (input >= (negative ? -limit : 0.) && input < limit &&
               __builtin_trunc(input) == input))
            return Err("expected an integer in range"_str);
    }
    return Ok(T(static_cast<P>(input)));
}

template<NativeNumber T>
auto encode_number(T value) -> Converted<double> {
    if constexpr (OneOf<T, i64, u64>) {
        if (raw(value) > max_safe_integer) return Err("expected a safe JavaScript integer"_str);
        if constexpr (OneOf<T, i64>) {
            if (raw(value) < -max_safe_integer)
                return Err("expected a safe JavaScript integer"_str);
        }
    }
    auto n = double(raw(value));
    if (! __builtin_isfinite(n)) return Err("cannot encode non-finite number"_str);
    return Ok(n);
}

template<class Traits>
class Traversal {
    using Value                            = typename Traits::Value;
    static constexpr unsigned node_limit_  = 100000;
    static constexpr unsigned depth_limit_ = 32;
    unsigned                  depth_ {};
    unsigned                  remaining_ { node_limit_ };
    const Value*              ancestors_[depth_limit_];

public:
    struct Limits {
        unsigned depth;
        bool     per_value;
    };
    class Frame {
        Traversal& call_;
        ref<str>   error_;

    public:
        explicit Frame(Traversal&   call,
                       const Value& input  = {},
                       Limits       limits = { depth_limit_, false })
            : call_(call) {
            if (limits.per_value && ! call.depth_) call.remaining_ = node_limit_;
            if (call.depth_ >= limits.depth || call.depth_ == depth_limit_ || ! call.remaining_) {
                error_ = "native conversion limit exceeded"_str;
                return;
            }
            const Value* ancestor = nullptr;
            if (Traits::object_value(input)) {
                for (unsigned i = 0; i < call.depth_; ++i) {
                    if (call.ancestors_[i] && Traits::same(input, *call.ancestors_[i])) {
                        error_ = "cyclic input to native function"_str;
                        return;
                    }
                }
                // The enclosing decode owns the value until this frame leaves.
                ancestor = &input;
            }
            --call.remaining_;
            call.ancestors_[call.depth_++] = ancestor;
        }
        Frame(const Frame&) = delete;
        ~Frame() {
            if (error_.is_empty()) --call_.depth_;
        }
        auto error() const -> ref<str> { return error_; }
    };
    auto checked_length(unsigned count) const -> Converted<usize> {
        if (count > remaining_) return Err("native array exceeds conversion limit"_str);
        return Ok(usize(count));
    }
};

struct Path {
    const Path* parent;
    ref<str>    name;
    usize       index {};
    void        append(String& text) const {
        if (! parent) {
            text.push_str(name);
            return;
        }
        parent->append(text);
        if (name.is_empty()) {
            text.push_str(rstd::format("[{}]", index).as_str());
        } else {
            if (! text.is_empty()) text.push_str("."_str);
            text.push_str(name);
        }
    }
};

template<class Policy, class Host>
class Codec {
    using Value = typename Host::Value;
    Host&    call_;
    String   error_;
    ref<str> root_;
    bool     reported_ {};
    template<class T>
    auto report(const Path& path, Converted<T> result) -> Converted<T> {
        if (result.is_ok() || reported_) return result;
        String message;
        path.append(message);
        if (! message.is_empty()) message.push_str(": "_str);
        message.push_str(result.unwrap_err());
        error_    = rstd::move(message);
        reported_ = true;
        return Err(error_.as_str());
    }
    template<class T>
    auto converted(auto result) -> Converted<T> {
        if constexpr (rstd::mtp::same_as<decltype(result), Result<T, String>>) {
            if (result.is_err()) {
                error_ = result.unwrap_err();
                return Err(error_.as_str());
            }
            return Ok(result.unwrap());
        } else {
            static_assert(rstd::mtp::same_as<decltype(result), T>);
            return Ok(rstd::move(result));
        }
    }
    template<class T>
    auto decode_at(const Value& input, const Path& path) -> Converted<T> {
        typename Host::Frame frame(call_, input);
        if (! frame.error().is_empty()) return report<T>(path, Err(frame.error()));
        return report(path, read(input, static_cast<T*>(nullptr), path));
    }
    template<class T>
    auto encode_at(T& value, const Path& path) -> Converted<Value> {
        typename Host::Frame frame(call_);
        if (! frame.error().is_empty()) return report<Value>(path, Err(frame.error()));
        return report(path, write(value, path));
    }
    template<class T>
    auto read(const Value& input, Option<T>*, const Path& path) -> Converted<Option<T>> {
        if (Host::is_null(input)) return Ok(None<T>());
        auto item = rstd_try(read(input, static_cast<T*>(nullptr), path));
        return Ok(Some(rstd::move(item)));
    }
    template<class T>
    auto read(const Value& input, Vec<T>*, const Path& path) -> Converted<Vec<T>> {
        auto length = rstd_try(call_.length(input));
        auto values = Vec<T>::with_capacity(length);
        for (usize i {}; i < length; ++i) {
            Path element { &path, {}, i };
            auto item = rstd_try(report(element, call_.at(input, i)));
            values.push(rstd_try(decode_at<T>(item, element)));
        }
        return Ok(rstd::move(values));
    }
    template<class T>
    auto read(const Value& input, T*, const Path& path) -> Converted<T> {
        if constexpr (NativeScalar<T>)
            return call_.template scalar<T>(input);
        else
            return from<T>(input, path, Policy::describe(static_cast<T*>(nullptr)));
    }
    template<class T, class... Fields>
    auto
    from(const Value& input, const Path& path, NativeRecord<Fields...> record, auto&&... values)
        -> Converted<T> {
        constexpr auto index = sizeof...(values);
        if constexpr (! index) rstd_try(call_.record(input));
        if constexpr (index == sizeof...(Fields))
            return Ok(T { rstd::move(values)... });
        else {
            using Field = rstd::mtp::pack_element_t<index, Fields...>;
            Path field { &path, Field::name.text() };
            auto property = rstd_try(report(field, call_.property(input, field.name)));
            auto value    = rstd_try(decode_at<typename Field::Type>(property, field));
            return from<T>(input, path, record, rstd::move(values)..., rstd::move(value));
        }
    }
    template<class T, class... Cases>
    auto from(const Value& input, const Path&, NativeEnum<Cases...>) -> Converted<T> {
        auto      name = rstd_try(call_.template scalar<String>(input));
        Option<T> result;
        auto      match = [&]<class Case>() {
            if (name.as_str() == Case::name.text()) result = Some(T(Case::value));
        };
        (match.template operator()<Cases>(), ...);
        if (! result) return Err("unknown native enum variant"_str);
        return Ok(result.unwrap());
    }
    template<class T, class Rep, auto Decode, auto Encode>
    auto from(const Value& input, const Path& path, NativeConversion<Rep, Decode, Encode>)
        -> Converted<T> {
        static_assert(Decode != nullptr, "native conversion requires a decoder");
        auto item = rstd_try(read(input, static_cast<Rep*>(nullptr), path));
        return converted<T>(Decode(rstd::move(item)));
    }
    template<class T>
    auto write(Option<T>& value, const Path& path) -> Converted<Value> {
        if (! value) return Ok(Host::null());
        return write(*value, path);
    }
    template<class T>
    auto write(Vec<T>& items, const Path& path) -> Converted<Value> {
        auto  result = rstd_try(call_.array());
        usize index {};
        for (auto& item : items) {
            Path element { &path, {}, index };
            auto value = rstd_try(encode_at(item, element));
            rstd_try(report(element, call_.append(result, index, rstd::move(value))));
            ++index;
        }
        return Ok(rstd::move(result));
    }
    template<class T>
    auto write(T& value, const Path& path) -> Converted<Value> {
        if constexpr (NativeScalar<T>)
            return call_.put_scalar(value);
        else
            return into(value, path, Policy::describe(static_cast<T*>(nullptr)));
    }
    template<class T, class... Fields>
    auto into(T& value, const Path& path, NativeRecord<Fields...>) -> Converted<Value> {
        auto result = rstd_try(call_.object());
        auto set    = [&]<class Field>() -> Converted<empty> {
            Path field { &path, Field::name.text() };
            auto child = rstd_try(encode_at(value.*Field::pointer, field));
            return report(field, call_.set(result, field.name, rstd::move(child)));
        };
        auto status = Converted<empty>(Ok(empty {}));
        if (! ((status = set.template operator()<Fields>()).is_ok() && ...))
            return Err(status.unwrap_err());
        return Ok(rstd::move(result));
    }
    template<class T, class... Cases>
    auto into(T& value, const Path&, NativeEnum<Cases...>) -> Converted<Value> {
        Option<Value> result;
        auto          match = [&]<class Case>() {
            if (value == Case::value) result = Some(Host::text(Case::name.text()));
        };
        (match.template operator()<Cases>(), ...);
        if (! result) return Err("unknown native enum variant"_str);
        return Ok(result.unwrap());
    }
    template<class T, class Rep, auto Decode, auto Encode>
    auto into(T& value, const Path& path, NativeConversion<Rep, Decode, Encode>)
        -> Converted<Value> {
        static_assert(Encode != nullptr, "native conversion requires an encoder");
        auto item = rstd_try(converted<Rep>(Encode(rstd::move(value))));
        return write(item, path);
    }

public:
    explicit Codec(Host& host, ref<str> root = {}): call_(host), root_(root) {}
    void position(unsigned index) {
        if constexpr (requires { Policy::path(index); }) root_ = Policy::path(index);
    }
    template<class T>
    auto decode(const Value& input) -> Converted<T> {
        return decode_at<T>(input, Path { nullptr, root_ });
    }
    template<class T>
    auto encode(T value) -> Converted<Value> {
        return encode_at(value, Path { nullptr, root_ });
    }
};

template<auto Fn, class Value, class R, class... A>
auto invoke(auto& codec, R (*)(A...), const auto& args, auto&&... values) -> Converted<Value> {
    constexpr auto index = sizeof...(values);
    if constexpr (requires { codec.position(index); }) codec.position(index);
    if constexpr (index < sizeof...(A)) {
        using T   = rstd::mtp::pack_element_t<index, A...>;
        auto next = rstd_try(codec.template decode<T>(args(index)));
        return invoke<Fn, Value>(codec, Fn, args, rstd::move(values)..., rstd::move(next));
    } else if constexpr (rstd::mtp::same_as<R, void>) {
        Fn(rstd::move(values)...);
        return Ok(Value {});
    } else
        return codec.encode(Fn(rstd::move(values)...));
}
} // namespace bindgento::values
