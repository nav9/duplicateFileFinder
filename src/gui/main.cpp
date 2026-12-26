#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <gtkmm.h>

#include "core/app/app_controller.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "core/settings/app_settings.hpp"
#include "core/workspace/workspace.hpp"
#include "gui/main_window.hpp"
#include "gui/theme.hpp"

namespace {

constexpr const char* kApplicationId = "org.duplifinder.DuplicateFileFinder";
constexpr const char* kApplicationName = "Duplicate File Finder";

struct CommandLineOptions final {
    bool showHelp{false};
    bool showVersion{false};
    bool smokeTest{false};
};

std::string_view environmentValue(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? std::string_view(value) : std::string_view{};
}

std::filesystem::path defaultLogDirectory() {
    const std::filesystem::path fallback = std::filesystem::temp_directory_path() / "dupli-finder" /
                                           "logs";
#if defined(_WIN32)
    const std::string_view localAppData = environmentValue("LOCALAPPDATA");
    if (!localAppData.empty()) {
        return std::filesystem::path(std::string(localAppData)) / "DupliFinder" / "logs";
    }
    return fallback;
#elif defined(__APPLE__)
    const std::string_view home = environmentValue("HOME");
    if (!home.empty()) {
        return std::filesystem::path(std::string(home)) / "Library" / "Logs" / "DupliFinder";
    }
    return fallback;
#else
    const std::string_view stateHome = environmentValue("XDG_STATE_HOME");
    if (!stateHome.empty() && std::filesystem::path(std::string(stateHome)).is_absolute()) {
        return std::filesystem::path(std::string(stateHome)) / "dupli-finder" / "logs";
    }
    const std::string_view home = environmentValue("HOME");
    if (!home.empty()) {
        return std::filesystem::path(std::string(home)) / ".local" / "state" / "dupli-finder" /
               "logs";
    }
    return fallback;
#endif
}

std::unique_ptr<dupli::RotatingFileLogger> createLogger() {
    dupli::LoggerOptions options;
    options.directory = defaultLogDirectory();

    try {
        auto logger = std::make_unique<dupli::RotatingFileLogger>(options);
        logger->info(std::string("Log file opened: ") + logger->activeFile().string());
        return logger;
    } catch (const std::exception& primaryError) {
        std::cerr << "Warning: cannot write logs to '" << options.directory.string() << "': "
                  << primaryError.what() << '\n';
        std::cerr << "Trying the temporary directory instead.\n";

        std::error_code error;
        const auto temporaryBase = std::filesystem::temp_directory_path(error);
        if (error) {
            throw std::runtime_error(std::string("Cannot find a writable log directory: ") +
                                     primaryError.what());
        }

        options.directory = temporaryBase / "dupli-finder" / "logs";
        try {
            auto logger = std::make_unique<dupli::RotatingFileLogger>(options);
            logger->warning(std::string("Primary log directory failed: ") + primaryError.what());
            logger->info(std::string("Log file opened: ") + logger->activeFile().string());
            return logger;
        } catch (const std::exception& fallbackError) {
            throw std::runtime_error(std::string("Cannot open a log file: ") + primaryError.what() +
                                     "; fallback also failed: " + fallbackError.what());
        }
    }
}

void printUsage(std::ostream& output) {
    output << "Usage: dupli-gui [options]\n\n"
           << "Options:\n"
           << "  -h, --help        Show this help and exit\n"
           << "  -V, --version     Show the application version and exit\n"
           << "      --smoke-test  Open the window, then close it automatically\n";
}

CommandLineOptions parseCommandLine(int argc, char* argv[]) {
    CommandLineOptions options;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "-h" || argument == "--help") {
            options.showHelp = true;
        } else if (argument == "-V" || argument == "--version") {
            options.showVersion = true;
        } else if (argument == "--smoke-test") {
            options.smokeTest = true;
        } else {
            throw std::invalid_argument("Unknown command line option: " + std::string(argument));
        }
    }
    return options;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        const CommandLineOptions options = parseCommandLine(argc, argv);
        if (options.showHelp) {
            printUsage(std::cout);
            return 0;
        }
        if (options.showVersion) {
            std::cout << "dupli-gui " << DFF_VERSION << '\n';
            return 0;
        }

        const auto logger = createLogger();
        logger->info(std::string("Starting ") + kApplicationName + " " + DFF_VERSION);

        dupli::AppController controller;
        dupli::WorkspaceStore workspaces(dupli::WorkspaceStore::defaultRoot());
        dupli::AppSettings settings(workspaces.root().parent_path() / "settings.conf");
        std::unique_ptr<dupli::MainWindow> window;

        // All dupli-gui options were consumed by parseCommandLine(). Pass only
        // argv[0] to GApplication; otherwise GLib rejects options such as
        // --smoke-test as unknown options of the GTK application.
        int appArgc = 1;
        char* appArgvStorage[] = {argv[0], nullptr};
        char** appArgv = appArgvStorage;

#if DUPLI_GTKMM_MAJOR >= 4
        auto application = Gtk::Application::create(kApplicationId);
#else
        auto application = Gtk::Application::create(appArgc, appArgv, kApplicationId);
#endif

        application->signal_activate().connect([&] {
            try {
                dupli::gui::applyTheme(settings.theme());
                window = std::make_unique<dupli::MainWindow>(controller, *logger, workspaces,
                                                             settings, !options.smokeTest);
                application->add_window(*window);
                window->showWindow();
                logger->info("Main window is ready");

                if (options.smokeTest) {
                    Glib::signal_timeout().connect_once(
                        [&window] {
                            if (window) {
                                window->close();
                            }
                        },
                        300U);
                }
            } catch (const std::exception& exception) {
                logger->error(std::string("Cannot start the GUI: ") + exception.what());
                std::cerr << "Cannot start the GUI: " << exception.what() << '\n';
                application->quit();
            } catch (...) {
                logger->error("Cannot start the GUI: unknown error");
                std::cerr << "Cannot start the GUI: unknown error\n";
                application->quit();
            }
        });

        const int status = application->run(appArgc, appArgv);
        window.reset();
        logger->info("Application stopped with status " + std::to_string(status));
        return status;
    } catch (const std::exception& exception) {
        std::cerr << "Fatal error: " << exception.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "Fatal error: unknown error\n";
        return 1;
    }
}
