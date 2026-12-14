#pragma once
#include <cstddef>
#include <stdexcept>

namespace pp::input {

// Only fixed diagnostic messages belong in a run folder. SDL, filesystem
// and other external exception text stays on stderr.
struct TrialError : std::runtime_error {
    template<std::size_t N>
    explicit TrialError(const char (&reason)[N]) : std::runtime_error(reason) {}
};

} // namespace pp::input
