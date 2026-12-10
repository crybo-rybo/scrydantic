#include <cstdint>
#include <scrydantic/codec.hpp>

// "const" is written by Scrydantic inside titled enum entries, so custom
// keywords cannot claim it on any schema.
struct Reading {
  [[= scrydantic::keyword{"const", R"("fixed")"}]] std::int32_t level;
};

static_assert(!scrydantic::schema_v<Reading>.empty());
