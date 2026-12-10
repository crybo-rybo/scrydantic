#include <optional>
#include <scrydantic/codec.hpp>

struct Config {
  [[= scrydantic::default_on_error]] std::optional<int> port;
};

auto result = scrydantic::decode<Config>("{}");
