#include <scrydantic/tools.hpp>

// A private member function cannot be called on the object from outside the
// class, which apply() says before its call fails.
class Lamp {
  int level{};
  int dim(int by) { return level -= by; }
};

auto dim_lamp(Lamp& lamp) {
  return scrydantic::apply<^^Lamp::dim>(lamp,
                                        scrydantic::arguments_t<^^Lamp::dim>{.by = 1});
}
