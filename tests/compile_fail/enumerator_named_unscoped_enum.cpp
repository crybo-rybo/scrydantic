#include <scrydantic/codec.hpp>

// enumerator_named() checks an enum as encode() does, so an unscoped enum that
// the codec does not read or write cannot be looked up by name.
enum Color { red, green };

static_assert(scrydantic::enumerator_named<Color>("red") == red);
