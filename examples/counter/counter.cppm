export module app.counter;
export import :format;
import rstd;
using namespace rstd::prelude;

namespace
{
i32 stored {};
}

export namespace app
{
auto echo(String value) -> String {
    return value;
}
auto invert(bool value) -> bool {
    return ! value;
}
void store(i32 value) {
    stored = value;
}
auto read() -> i32 {
    return stored;
}
enum class Mode
{
    On,
    Off
};
struct Entry {
    String      label;
    Mode        mode;
    Option<i32> score;
};
struct List {
    Vec<Entry> entries;
    u32        revision;
};
auto update(List value, Mode mode) -> List {
    for (auto& entry : value.entries) entry.mode = mode;
    return value;
}
auto mode(Mode value) -> Mode {
    return value;
}
auto scores(Vec<Option<i32>> values) -> Vec<Option<i32>> {
    return values;
}
auto unsigned_count(u32 value) -> u32 {
    return value;
}

struct UserId {
    u32 value;
};
struct Query {
    Option<UserId> owner;
    Vec<UserId>    related;
};
auto lookup(UserId id) -> UserId {
    return id;
}
auto query(Query request) -> Query {
    stored = stored.wrapping_add(i32(1));
    return request;
}
auto unpack(UserId id) -> u32 {
    return id.value;
}
auto pack(u32 value) -> UserId {
    return { value };
}

struct Metrics {
    i8             delta;
    u8             alpha;
    i16            offset;
    u16            size;
    f32            scale;
    f64            ratio;
    i64            ticks;
    u64            bytes;
    signed char    channel;
    unsigned char  mask;
    short          position;
    unsigned short count;
    int            x;
    unsigned       y;
    float          weight;
    double         time;
};
auto metrics(Metrics data) -> Metrics {
    return data;
}
auto unsafe_id() -> u64 {
    return u64(rstd::uint64_t(9007199254740992ULL));
}
auto scale(double input) -> double {
    return input * 2;
}
} // namespace app
