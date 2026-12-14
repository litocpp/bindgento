export module app.identifiers;
import app.counter;
import rstd;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace ids
{
auto decode(u32 value) -> Result<app::UserId, String> {
    if (value == u32 {}) return Err("empty user id"_Str);
    return Ok(app::UserId { value });
}
auto encode(const app::UserId& id) -> Result<u32, String> {
    if (id.value == u32(13)) return Err("reserved user id"_Str);
    return Ok(id.value);
}
} // namespace ids
