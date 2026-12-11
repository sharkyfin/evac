#include "graphs/core/Result.hpp"

std::unexpected<Error> Fail(ErrorCode code, const char* message) {
    return std::unexpected(Error{code, message});
}
