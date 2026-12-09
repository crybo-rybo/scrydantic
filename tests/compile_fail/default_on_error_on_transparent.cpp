#include <scrydantic/codec.hpp>

struct[[ = scrydantic::transparent, = scrydantic::default_on_error ]] Port {
  int value = 8080;
};

static_assert(!scrydantic::schema_v<Port>.empty());
