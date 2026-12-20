#include "core/app/safe_action.hpp"

#include <exception>
#include <string>

namespace dupli {

void runSafely(const char* action, RotatingFileLogger& logger,
               const std::function<void()>& operation) noexcept {
    const std::string actionName = action != nullptr ? action : "unknown action";

    if (!operation) {
        logger.error("Action failed (" + actionName + "): no operation was provided");
        return;
    }

    try {
        operation();
    } catch (const std::exception& exception) {
        logger.error("Action failed (" + actionName + "): " + exception.what());
    } catch (...) {
        logger.error("Action failed (" + actionName + "): unknown error");
    }
}

} // namespace dupli
