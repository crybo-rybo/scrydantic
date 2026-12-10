#include <scrydantic/tools.hpp>

namespace search_tools {

[[= scrydantic::tool{"Search"}]] inline int
    find([[= scrydantic::default_on_error]] int limit = 10) {
  return limit;
}

} // namespace search_tools

auto bound = scrydantic::bind<^^search_tools>();
