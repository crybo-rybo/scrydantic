#include <scrydantic/codec.hpp>

// enumerator_name() checks an enum as encode() does, so an unscoped enum that
// the codec does not read or write has no JSON name.
enum Color { red, green };

static_assert(scrydantic::enumerator_name(red) == "red");
