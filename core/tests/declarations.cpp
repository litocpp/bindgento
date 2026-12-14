import std;
import bindgento;

using namespace bindgento;

namespace
{
void check(bool condition, std::string_view message) {
    if (! condition) {
        std::println(std::cerr, "failed: {}", message);
        std::exit(1);
    }
}

auto parse(std::string bytes) -> Result<Unit> {
    std::istringstream in(std::move(bytes));
    return read_unit(in);
}

auto counter() -> Unit {
    Declaration decl { .name       = "app::format_count",
                       .identity   = "count",
                       .source     = "a counter.cppm",
                       .line       = 3,
                       .result     = { Kind::String, "String" },
                       .parameters = { { "count", { Kind::I32, "i32" } } } };
    return { "app.counter", "x86_64", { std::move(decl) } };
}

void codec() {
    Unit unit                           = counter();
    unit.declarations.front().extension = "custom\nrecord";
    std::ostringstream out;
    check(write_unit(out, unit), "write");
    auto bytes   = out.str();
    auto decoded = parse(bytes);
    check(decoded && decoded->module == unit.module && decoded->target == unit.target &&
              decoded->declarations.size() == 1,
          "read");
    auto& decl = decoded->declarations.front();
    check(decl.parameters.front().type.kind == Kind::I32 && decl.source == "a counter.cppm" &&
              decl.extension == "custom\nrecord" && decl.line == 3,
          "preserve fields");
    check(! parse("bindgento 2\n"), "unknown version");
    check(! parse("bindgento 3\n999999999: "), "unbounded length");
    check(! parse("bindgento 3\n1:a 1:b 999999999\n"), "unbounded count");
    check(! parse(bytes.substr(0, bytes.size() / 2)), "truncation");
    check(! parse(bytes + "junk"), "trailing bytes");
}

void definitions() {
    Type node { Kind::Record, "model::Node", "models", "node" };
    Type mode { Kind::Enum, "model::Mode", "models", "mode" };
    Type items { Kind::Sequence, "Vec", {}, {}, { node } };
    Type children { Kind::Optional, "Option", {}, {}, { items } };
    Unit model { "models",
                 "x86_64",
                 {},
                 { { node,
                     { { "mode", mode }, { "children", children }, { "id", { Kind::U32, "u32" } } },
                     {},
                     "m.cppm",
                     7 },
                   { mode, {}, { "Off", "On" }, "m.cppm", 2 } } };
    std::ostringstream out;
    check(write_unit(out, model), "write definitions");
    auto decoded = parse(out.str());
    check(decoded && decoded->definitions.size() == 2 &&
              decoded->definitions[0].fields == model.definitions[0].fields &&
              decoded->definitions[1].variants == model.definitions[1].variants,
          "nested and recursive references round trip");
    auto consumer                        = counter();
    consumer.declarations.front().result = node;
    auto duplicate                       = model;
    duplicate.definitions.front().source = "a.cppm";
    const Export request[]               = { { "app::format_count", "formatCount" } };
    for (auto units : { std::vector<Unit> { consumer, *decoded, duplicate },
                        std::vector<Unit> { duplicate, *decoded, consumer } }) {
        auto pool = Declarations::merge(std::move(units));
        check(pool.has_value(), "cross-unit definitions");
        auto selected = pool->select(request);
        check(selected && selected->front().owner == &*pool, "borrowed declaration owner");
        auto* found = pool->lookup(selected->front().declaration.result);
        check(found && found->source == "a.cppm" && pool->lookup(found->fields.front().type) &&
                  pool->lookup(found->fields[1].type.arguments[0].arguments[0]) == found,
              "definition lookup");
#if defined(LITO_FEAT_JS)
        auto api = js::resolve("app/model", *selected);
        check(api && api->shapes.size() == 2, "one definition per recursive type");
        auto types = js::declarations(*api, {}, { "Node" });
        check(types.contains("type Node2 =") && types.contains("Array<Node2> | null") &&
                  types.contains("type Mode = \"Off\" | \"On\""),
              "recursive names avoid framework imports");
#endif
        auto foreign   = node;
        foreign.module = "elsewhere";
        check(! pool->lookup(foreign), "module is part of type identity");
    }
    auto unresolved = Declarations::merge({ consumer });
    check(unresolved && ! unresolved->lookup(node), "selection can defer missing definitions");
#if defined(LITO_FEAT_JS)
    check(! js::resolve("app/model", *unresolved->select(request)), "no implicit aggregate layout");
#endif
    auto conflict = duplicate;
    std::swap(conflict.definitions[0].fields[0], conflict.definitions[0].fields[1]);
    auto rejected = Declarations::merge({ model, conflict });
    check(! rejected && rejected.error().contains("m.cppm:7") &&
              rejected.error().contains("a.cppm:7"),
          "record field order conflict with locations");
    std::ranges::reverse(duplicate.definitions[1].variants);
    check(! Declarations::merge({ model, duplicate }), "enum variant order conflict");
    model.definitions[0].fields.push_back({ "id", { Kind::Bool, "bool" } });
    check(! Declarations::merge({ model }), "duplicate field");
    std::istringstream missing("6 4:Node 6:models 0: ");
    Type               invalid;
    check(! read_type(missing, invalid), "missing type identity");
    std::string nested;
    for (std::size_t i = 0; i <= max_type_depth; ++i) nested += "8 6:Option ";
    std::istringstream too_deep(nested + "2 4:bool ");
    check(! read_type(too_deep, invalid), "excessive nesting");
    check(! write_type(out, { Kind::Sequence, "Vec" }), "missing element type");
    check(! parse(out.str().substr(0, out.str().size() - 5)), "truncated definition");
}

void selection() {
    const Export request[]       = { { "app::format_count", "formatCount" } };
    auto         other           = counter();
    auto&        decl            = other.declarations.front();
    decl.source                  = "b.cppm";
    decl.parameters.front().name = "n";
    auto merged                  = Declarations::merge({ other, counter(), { "", "x86_64", {} } });
    check(merged && merged->select(request)->front().declaration.source == "a counter.cppm",
          "duplicate declaration, deterministic source");
    const Export duplicate[] = { request[0], request[0] };
    const Export missing[]   = { { "app::missing", "missing" } };
    check(! merged->select(duplicate), "duplicate alias");
    check(! merged->select(missing), "missing declaration");
    decl.parameters.front().type = { Kind::Bool, "bool" };
    auto conflict                = Declarations::merge({ counter(), other });
    check(! conflict && conflict.error().contains("b.cppm") &&
              conflict.error().contains("a counter.cppm"),
          "same identity with incompatible signatures");
    decl.identity  = "overload";
    auto overloads = Declarations::merge({ counter(), other });
    check(overloads && ! overloads->select(request), "ambiguous overload");
    other.target = "wasm32";
    check(! Declarations::merge({ counter(), other }), "mixed targets");
}

#if defined(LITO_FEAT_JS)
void conversion() {
    const Type id { Kind::Record, "models::Id", "models", "id" };
    const Type group { Kind::Record, "models::Group", "models", "group" };
    const Type other { Kind::Record, "other::Id", "other", "id" };
    const Type number { Kind::U32, "u32" };
    const Type text { Kind::String, "String" };
    const Type value { Kind::Optional, "Option", {}, {}, { id } };
    const Type fallible { Kind::Result, "Result", {}, {}, { id, text } };
    const Type ref { Kind::ConstRef, "const&", {}, {}, { id } };
    auto       function = [](std::string name, Type argument, Type result) {
        return Declaration { .name       = "sample::" + name,
                             .identity   = name,
                             .source     = "sample.cppm",
                             .line       = 1,
                             .result     = result,
                             .parameters = { { "request", argument } } };
    };
    Unit unit { "sample",
                "native",
                { function("project", group, group),
                  function("decode", number, fallible),
                  function("encode", ref, number),
                  function("decode_text", text, id),
                  function("encode_text", id, text),
                  function("loop", group, id),
                  function("wrong", number, { Kind::Result, "Result", {}, {}, { id, number } }),
                  function("direct", ref, number),
                  function("unsupported", value, group) },
                { { group, { { "owner", value }, { "foreign", other } }, {} },
                  { id, { { "value", number } }, {} },
                  { other, { { "label", text } }, {} } } };
    std::ostringstream bytes;
    check(write_unit(bytes, unit), "write two-argument type");
    auto decoded = parse(bytes.str());
    check(decoded && decoded->declarations[1].result == fallible, "read two-argument type");
    auto         pool = Declarations::merge({ std::move(*decoded) });
    const Export exports[] { { "sample::project", "first" }, { "sample::project", "second" } };
    auto         picked = pool->select(exports);
    auto         build  = [&](std::initializer_list<ConverterSpec> specs) {
        return converters(*pool, specs, exports);
    };
    auto rules = build({ { "*", "sample::decode", "sample::encode" },
                         { "second", "sample::decode_text", "sample::encode_text" } });
    check(rules && rules->identity("first") != rules->identity("second"), "per-export override");
    auto api = js::resolve("app/sample", *picked, {}, {}, *rules);
    check(api && api->representations.size() == 2,
          "different projections keep separate public types");
    auto types = js::declarations(*api);
    check(types.contains(" = number") && types.contains(" = string") &&
              types.find("\"label\": string") == types.rfind("\"label\": string") &&
              types.contains("\"label\": string"),
          "share unaffected fields and retain distinct source owners");
    auto native = js::vecjs(*api, "app.sample", "sample");
    auto web    = js::wasmto(*api, "app.sample", "./app.mjs");
    check(native && web && native->contains("NativeConversion<") &&
              web->cpp.contains("NativeConversion<") && native->contains("&::sample::decode") &&
              web->cpp.contains("&::sample::encode_text"),
          "emit typed adapters on both backends");
    check(! build({ { "typo", "sample::decode", "-" } }), "unknown mapping scope");
    check(! build({ { "first", "sample::wrong", "-" } }), "wrong conversion error type");
    check(! build({ { "first", "sample::decode", "sample::encode_text" } }),
          "incompatible converter pair");
    check(! build({ { "first", "sample::decode", "-" }, { "first", "sample::decode_text", "-" } }),
          "conflicting registration");
    check(! build({ { "first", "-", "-" } }), "missing both directions");
    check(! build({ { "first", "sample::missing", "-" } }), "missing converter symbol");
    for (auto direction : { ConverterSpec { "first", "sample::decode", "-" },
                            ConverterSpec { "first", "-", "sample::encode" } }) {
        auto partial  = build({ direction });
        auto rejected = js::resolve("app/sample", *picked, {}, {}, *partial);
        check(! rejected && rejected.error().contains(".owner?") &&
                  rejected.error().contains(direction.decode == "-" ? "missing decoder"
                                                                    : "missing encoder"),
              "nested direction validation");
    }
    auto recursive = build({ { "first", "sample::loop", "-" } });
    auto cycle     = js::resolve("app/sample", *picked, {}, {}, *recursive);
    check(! cycle && cycle.error().contains("converter cycle"), "reject conversion cycle");
    const Export indirect[] { { "sample::direct", "direct" } };
    check(! js::resolve("app/sample", *pool->select(indirect)),
          "no borrowed argument support for ordinary functions");
    js::Api     fields { "app/props" };
    const Field selected[] { { "data", group } };
    auto        input = build({ { "first", "sample::decode", "-" } });
    auto        props = js::resolve_inputs(fields, *pool, selected, "first", *input);
    check(props && props->size() == 1 && ! props->front().policy.empty(),
          "component input-only conversion");
    js::Api readers { "app/props" };
    check(js::resolve_inputs(readers, *pool, selected, "first", *rules) &&
              ! js::native_types(readers, "host::").contains("&::sample::encode"),
          "an input policy only references the selected decoder");
    check(! js::resolve_inputs(fields, *pool, {}, "first", *input),
          "reject unused component conversion");
    check(! js::resolve("app/sample", *picked, { "second" }, {}, *rules),
          "serde owns the entire export");
}

void javascript() {
    auto unit = counter();
    unit.declarations.push_back(
        { .name = "app::opaque", .identity = "opaque", .result = { Kind::Unknown, "int *" } });
    unit.declarations.push_back(
        { .name = "app::widget", .identity = "widget", .extension = "widgets" });
    auto all     = Declarations::merge({ std::move(unit) });
    auto resolve = [&](std::string name, std::string alias) {
        const Export items[]  = { { std::move(name), std::move(alias) } };
        auto         selected = all->select(items);
        return js::resolve("app/counter", *selected);
    };
    check(! resolve("app::opaque", "opaque"), "unsupported selected type");
    check(! resolve("app::widget", "widget"), "missing extension");
    check(! resolve("app::format_count", "class"), "reserved identifier");
    auto api = resolve("app::format_count", "formatCount");
    check(api && api->functions.size() == 1, "ignore unsupported hidden function");
    auto ts = js::declarations(*api);
    check(ts.contains("formatCount(arg0: number): string") && ! ts.contains("opaque"),
          "public TS declarations");
    auto native = js::vecjs(*api, "counter.native", "counter");
    auto web    = js::wasmto(*api, "counter.web", "./counter.raw.mjs");
    check(native && web && native->contains("&::app::format_count") &&
              web->cpp.contains("&::app::format_count"),
          "shared selected function");
    check(web->js.contains("Number.isInteger") && web->js.contains("as formatCount"),
          "strict JS call boundary");
    const Export                names[]  = { { "app::format_count", "raw" },
                                             { "app::format_count", "mapped" },
                                             { "app::format_count", "other" } };
    auto                        selected = all->select(names);
    const std::set<std::string> mapped { "mapped", "other" };
    auto requests = js::serde_requests(*selected, mapped, "app.values:requests");
    check(requests && requests->contains("bindgento_request_1") &&
              ! requests->contains("bindgento_request_2"),
          "one request per function even with aliases");
    check(! js::resolve("app/counter", *selected, mapped), "no implicit serde fallback");
    js::Descriptions descriptions;
    auto&            wrong = descriptions.signatures[{ "app.foreign", "count" }];
    wrong.parameters.push_back({ Kind::U32, "u32" });
    wrong.result = { Kind::Bool, "bool" };
    check(! js::resolve("app/counter", *selected, mapped, descriptions),
          "serde requires matching owner");
    auto& description = descriptions.signatures[{ "app.counter", "count" }];
    check(! js::resolve("app/counter", *selected, mapped, descriptions),
          "serde requires matching arity");
    description = wrong;
    auto mixed  = js::resolve("app/counter", *selected, mapped, descriptions);
    check(mixed && js::declarations(*mixed).contains("mapped(arg0: number): boolean") &&
              js::declarations(*mixed).contains("raw(arg0: number): string"),
          "only selected names use the described representation");
    check(! js::vecjs(*api, "x;\n", "app") && ! js::wasmto(*api, "counter.web", "a\nb"),
          "reject invalid output names");
}
#endif
} // namespace

int main() {
    codec();
    selection();
    definitions();
#if defined(LITO_FEAT_JS)
    javascript();
    conversion();
#endif
    std::println("bindgento checks passed");
}
