#include <scrydantic/codec.hpp>

struct Config {
  [[= scrydantic::default_on_error]] int port;
};

auto result = scrydantic::decode<Config>("{}");
