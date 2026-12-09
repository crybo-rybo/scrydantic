#include <scrydantic/codec.hpp>

struct Page {
  int limit = 25;
};

struct Results {
  [[ = scrydantic::flatten, = scrydantic::default_on_error ]] Page page{};
};

static_assert(!scrydantic::schema_v<Results>.empty());
