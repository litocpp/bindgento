module;
#include <rstd/macro.hpp>

export module bindgento.wasmto;

import rstd;
export import wasmto;
export import bindgento.values;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace bindgento::web
{
using bindgento::values::NativeScalar;
using bindgento::values::NativeName;
using bindgento::values::NativeMember;
using bindgento::values::NativeRecord;
using bindgento::values::NativeCase;
using bindgento::values::NativeEnum;
using bindgento::values::NativeConversion;
} // namespace bindgento::web

namespace bindgento::web
{
using ::wasmto::JsValue;
using values::Converted;

struct NativeValues {
    using Value = JsValue;
    static auto object_value(const Value& value) -> bool { return value.is_object(); }
    static auto same(const Value& a, const Value& b) -> bool { return a.same_value(b); }
    static auto is_null(const Value& value) -> bool { return value.is_null(); }
    static auto null() -> Value { return Value::null(); }
    static auto text(ref<str> name) -> Value { return Value::string(name); }
    template<NativeScalar T>
    static auto scalar(const JsValue& input) -> Converted<T> {
        if constexpr (rstd::mtp::same_as<T, String>) {
            if (input.is_well_formed_string()) {
                auto text = input.as_string();
                if (text) return Ok(rstd::move(*text));
            }
            return Err("expected a well-formed string"_str);
        } else if constexpr (rstd::mtp::same_as<T, bool>) {
            auto flag = input.as_bool();
            if (! flag) return Err("expected a boolean"_str);
            return Ok(*flag);
        } else {
            auto number = input.as_number();
            if (! number) return Err("expected a number"_str);
            return values::decode_number<T>(number->to_primitive());
        }
    }
    template<NativeScalar T>
    static auto put_scalar(const T& value) -> Converted<Value> {
        if constexpr (rstd::mtp::same_as<T, String>)
            return Ok(Value::string(value.as_str()));
        else if constexpr (rstd::mtp::same_as<T, bool>)
            return Ok(Value::boolean(value));
        else
            return Ok(Value::number(f64(rstd_try(values::encode_number(value)))));
    }
};
class NativeCall : public NativeValues, public values::Traversal<NativeValues> {
    Option<JsValue> exception_;

public:
    auto checked(Result<JsValue, ::wasmto::JsError> value) -> Converted<JsValue> {
        if (value.is_err()) {
            exception_ = Some(value.unwrap_err().into_value());
            return Err("JavaScript operation failed"_str);
        }
        return Ok(value.unwrap());
    }
    auto is_array(const JsValue& input) -> Converted<bool> {
        auto flag = rstd_try(checked(input.try_is_array()));
        return Ok(flag.as_bool().unwrap());
    }
    auto length(const JsValue& input) -> Converted<usize> {
        if (! rstd_try(is_array(input))) return Err("expected an array"_str);
        auto length = rstd_try(checked(input.try_length()));
        auto count  = rstd_try(scalar<u32>(length)).to_primitive();
        return checked_length(count);
    }
    auto record(const Value& input) -> Converted<empty> {
        if (! input.is_object() || rstd_try(is_array(input))) return Err("expected an object"_str);
        return Ok(empty {});
    }
    auto property(const Value& input, ref<str> key) -> Converted<Value> {
        return checked(input.try_property(key));
    }
    auto at(const Value& input, usize index) -> Converted<Value> {
        return checked(input.try_at(index));
    }
    auto object() -> Converted<Value> { return Ok(Value::record()); }
    auto array() -> Converted<Value> { return Ok(Value::array()); }
    auto append(const Value& target, usize, const Value& item) -> Converted<empty> {
        target.push(item);
        return Ok(empty {});
    }
    auto set(const Value& target, ref<str> key, const Value& item) -> Converted<empty> {
        rstd_try(checked(target.try_set(key, item)));
        return Ok(empty {});
    }
    auto finish(Converted<JsValue> result) -> JsValue {
        auto response = JsValue::array();
        if (exception_) {
            response.push(JsValue::number(2.0_f64));
            response.push(*exception_);
        } else if (result.is_err()) {
            response.push(JsValue::number(1.0_f64));
            response.push(JsValue::string(result.unwrap_err()));
        } else {
            response.push(JsValue::number(0.0_f64));
            response.push(*result);
        }
        return response;
    }
};

template<auto Fn, class Types, class R, class... A>
auto invoke_with(R (*)(A...), const auto&... args) -> ::wasmto::JsValue {
    static_assert(sizeof...(A) == sizeof...(args));
    static_assert(Fn != nullptr && (! __is_reference(A) && ...) && ! __is_reference(R),
                  "native functions require by-value parameters and results");
    NativeCall                       state;
    values::Codec<Types, NativeCall> codec(state);
    const JsValue*                   parameters[] = { &args..., nullptr };
    auto                             parameter    = [&](unsigned i) -> const JsValue& {
        return *parameters[i];
    };
    return state.finish(values::invoke<Fn, JsValue>(codec, Fn, parameter));
}

} // namespace bindgento::web
export namespace bindgento::web
{
template<auto Fn, class Types>
auto invoke(const auto&... args) -> ::wasmto::JsValue {
    return invoke_with<Fn, Types>(Fn, args...);
}
} // namespace bindgento::web
