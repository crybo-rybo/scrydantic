#include <scrydantic/codec.hpp>

struct[[ = scrydantic::default_on_error, = scrydantic::default_on_error ]] Config {
  int port = 8080;
};

auto result = scrydantic::decode<Config>("{}");
