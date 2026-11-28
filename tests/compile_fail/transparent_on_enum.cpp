#include <scrydantic/codec.hpp>

// transparent makes a class its one member's value, and an enum has no member,
// so the annotation would do nothing here; an enum takes only the annotations
// that name its enumerators or describe its schema.
enum class[[= scrydantic::transparent]] Unit {
  celsius,
  fahrenheit,
};

struct Reading {
  Unit unit{};
};

std::string_view reading_schema() { return scrydantic::schema_v<Reading>; }
