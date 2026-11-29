#include <scrydantic/scrydantic.hpp>

struct[[= scrydantic::transparent]] Port {
  int value{};
};

constexpr auto order = scrydantic::declaration_order_v<Port>;
