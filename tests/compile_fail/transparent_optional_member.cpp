#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>

struct[[= scrydantic::transparent]] Nickname {
  std::optional<std::string> value;
};

constexpr auto schema = scrydantic::schema_v<Nickname>;
