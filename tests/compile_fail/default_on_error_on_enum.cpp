#include <scrydantic/codec.hpp>

enum class[[= scrydantic::default_on_error]] Color { red, blue };

struct Paint {
  Color color = Color::red;
};

static_assert(!scrydantic::schema_v<Paint>.empty());
