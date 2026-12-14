export module app.counter:format;
import rstd;
using namespace rstd::prelude;

export namespace app
{
template<typename T>
auto format_count(T) -> String = delete;
auto format_count(i32 count) -> String {
    return rstd::format("Clicks {}", count);
}
auto hidden_count(i32 count) -> i32 {
    return count;
}
auto internal_pointer(int* value) -> int* {
    return value;
}
} // namespace app
