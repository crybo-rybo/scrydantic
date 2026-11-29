#include <scrydantic/tools.hpp>

// A const object calls only const member functions.
struct Lamp {
  int level{};
  int dim(int by) { return level -= by; }
};

auto dim_lamp(const Lamp& lamp) {
  return scrydantic::apply<^^Lamp::dim>(lamp,
                                        scrydantic::arguments_t<^^Lamp::dim>{.by = 1});
}
