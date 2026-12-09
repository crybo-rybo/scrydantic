#include <scrydantic/tools.hpp>

namespace search_tools {

[[ = scrydantic::tool{"Search"},
   = scrydantic::default_on_error ]] inline int find(int limit) {
  return limit;
}

} // namespace search_tools

auto bound = scrydantic::bind<^^search_tools>();
