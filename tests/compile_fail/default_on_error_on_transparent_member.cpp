#include <scrydantic/codec.hpp>

struct[[= scrydantic::transparent]] Port {
  [[= scrydantic::default_on_error]] int value = 8080;
};

static_assert(!scrydantic::schema_v<Port>.empty());
