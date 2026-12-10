#include <scrydantic/codec.hpp>

struct Config {
  [[ = scrydantic::default_on_error, = scrydantic::default_on_error ]] int port = 8080;
};

auto result = scrydantic::decode<Config>("{}");
