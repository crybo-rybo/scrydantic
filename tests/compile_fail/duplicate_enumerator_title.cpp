#include <scrydantic/codec.hpp>

// An enumerator has at most one title in its schema entry.
enum class Level {
  low,
  high[[= scrydantic::title{"High"}]][[= scrydantic::title{"Critical"}]],
};

struct Gauge {
  Level level{};
};

std::string_view gauge_schema() { return scrydantic::schema_v<Gauge>; }
