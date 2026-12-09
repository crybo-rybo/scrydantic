#include <cstdint>
#include <scrydantic/codec.hpp>

// "oneOf" is written by Scrydantic for titled enums, so custom keywords cannot
// claim it on any schema.
struct Reading {
  [[= scrydantic::keyword{"oneOf", R"([{"const":"a"}])"}]] std::int32_t level;
};

static_assert(!scrydantic::schema_v<Reading>.empty());
