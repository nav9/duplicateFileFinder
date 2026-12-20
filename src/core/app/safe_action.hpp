#pragma once

#include <functional>

#include "core/logging/rotating_file_logger.hpp"

namespace dupli {

// Runs a GUI or application action and converts any exception into one error
// log entry. This keeps event callbacks from terminating the application.
// Never throws.
void runSafely(const char* action, RotatingFileLogger& logger,
               const std::function<void()>& operation) noexcept;

} // namespace dupli
