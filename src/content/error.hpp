#pragma once
#include <stdexcept>

namespace content {
// Content the readers reject: malformed, over a limit, or an unsupported variant.
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
}
