#include <optional>
#include <scrydantic/codec.hpp>

struct[[= scrydantic::skip_null]] Config {
  [[ = scrydantic::emit_null, = scrydantic::default_on_error ]] std::optional<int> port;
};

auto result = scrydantic::decode<Config>("{}");
