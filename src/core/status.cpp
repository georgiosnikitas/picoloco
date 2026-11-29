#include "core/status.hpp"

#include <cstddef>

namespace picoloco::core {
namespace {

constexpr bool vocabulary_is_complete_and_unique() {
  for (std::size_t i = 0; i < kStatusCount; ++i) {
    const std::string_view name = to_string(static_cast<Status>(i));
    if (name.empty()) {
      return false;
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (to_string(static_cast<Status>(j)) == name) {
        return false;
      }
    }
  }
  return to_string(static_cast<Status>(kStatusCount)).empty();
}

static_assert(vocabulary_is_complete_and_unique(),
              "Status and kStatusCount must cover every AD-5 status exactly once");

}  // namespace
}  // namespace picoloco::core
