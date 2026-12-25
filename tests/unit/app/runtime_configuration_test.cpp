#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/app/display_resolution.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "test_support.hpp"

namespace {

class TemporaryTree {
public:
    TemporaryTree() {
        static std::atomic_uint64_t sequence{};
        const auto stamp = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        root_ = std::filesystem::temp_directory_path() /
            ("openlegend-config-test-" + std::to_string(stamp) + "-" +
             std::to_string(sequence.fetch_add(1U)));
        executable_directory_ = root_ / "bin";
        launch_directory_ = root_ / "launch";
        configured_directory_ = root_ / path_from_literal(u8"配置数据");
        command_directory_ = root_ / path_from_literal(u8"命令行数据");
        save_directory_ = root_ / path_from_literal(u8"独立存档");
        std::filesystem::create_directories(executable_directory_);
        std::filesystem::create_directories(launch_directory_);
        std::filesystem::create_directories(configured_directory_);
        std::filesystem::create_directories(command_directory_);
        std::filesystem::create_directories(save_directory_);
    }

    ~TemporaryTree() {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    TemporaryTree(const TemporaryTree&) = delete;

    TemporaryTree& operator=(const TemporaryTree&) = delete;

    NODISCARD const std::filesystem::path& executable_directory() const noexcept {
        return executable_directory_;
    }

    NODISCARD const std::filesystem::path& launch_directory() const noexcept {
        return launch_directory_;
    }

    NODISCARD const std::filesystem::path& configured_directory() const noexcept {
        return configured_directory_;
    }

    NODISCARD const std::filesystem::path& command_directory() const noexcept {
        return command_directory_;
    }

    NODISCARD const std::filesystem::path& save_directory() const noexcept {
        return save_directory_;
    }

    NODISCARD std::filesystem::path configuration_path() const {
        return executable_directory_ / openlegend::app::kConfigurationFilename;
    }

    void write_configuration(const std::string_view text) const {
        std::ofstream output{configuration_path(), std::ios::binary | std::ios::trunc};
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    NODISCARD std::filesystem::path program_configuration_path() const {
        return executable_directory_ / openlegend::app::kDefaultConfigurationFilename;
    }

    void write_program_configuration(const std::string_view text) const {
        std::ofstream output{program_configuration_path(), std::ios::binary | std::ios::trunc};
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    NODISCARD std::filesystem::path mod_path(
        const std::string_view name = "original.toml") const {
        return executable_directory_ / "mods" / openlegend::app::path_from_utf8(name);
    }

    void write_mod_configuration(const std::string_view text,
        const std::string_view name = "original.toml") const {
        const auto path = mod_path(name);
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output{path, std::ios::binary | std::ios::trunc};
        output << "format = 1\nname = 'test'\n" << text;
    }

private:
    NODISCARD static std::filesystem::path path_from_literal(const std::u8string_view text) {
        return std::filesystem::path{std::u8string{text}};
    }

    std::filesystem::path root_;
    std::filesystem::path executable_directory_;
    std::filesystem::path launch_directory_;
    std::filesystem::path configured_directory_;
    std::filesystem::path command_directory_;
    std::filesystem::path save_directory_;
};

NODISCARD std::string utf8_bytes(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string{
        reinterpret_cast<const char*>(text.data()),
        reinterpret_cast<const char*>(text.data() + text.size())};
}

NODISCARD std::string file_text(const std::filesystem::path& path) {
    std::ifstream input{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

NODISCARD openlegend::app::RuntimeConfiguration load_configuration(const TemporaryTree& tree) {
    using namespace openlegend::app;
    return load_runtime_configuration({}, tree.configuration_path(), tree.executable_directory(),
        tree.launch_directory(), RuntimeConfigurationDefaults{
            tree.executable_directory() / "logs" / "openlegend.log",
            openlegend::diagnostics::LogLevel::info, WindowSize{960, 600},
            std::chrono::milliseconds{500}, std::chrono::milliseconds{500},
            std::chrono::milliseconds{55}, std::chrono::milliseconds{14},
            GameResolution{320, 200}});
}

void test_missing_configuration_uses_launch_directory() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    const auto resolution = resolve_data_directory(
        {}, tree.executable_directory(), tree.launch_directory());
    OL_CHECK(resolution.status == DataDirectoryStatus::ready);
    OL_CHECK(resolution.source == DataDirectorySource::launch_directory);
    OL_CHECK(resolution.directory == std::filesystem::absolute(tree.launch_directory()));

    constexpr WindowSize fallback{960, 600};
    const auto window = load_window_configuration(tree.configuration_path(), fallback);
    OL_CHECK(window.status == WindowConfigurationStatus::ready);
    OL_CHECK(window.size == fallback);
    OL_CHECK(!window.maximized);
    OL_CHECK(!window.loaded_from_file);
}

void test_configuration_paths_and_window() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    const auto relative_data = std::filesystem::relative(
        tree.configured_directory(), tree.executable_directory());
    tree.write_configuration(
        "[paths]\n"
        "data_dir = '" + utf8_bytes(relative_data) + "'\n"
        "\n[window]\n"
        "width = 1280\n"
        "height = 800\n"
        "maximized = true\n");

    const std::array<std::string_view, 1> arguments{"--smoke-test"};
    const auto resolution = resolve_data_directory(
        arguments, tree.executable_directory(), tree.launch_directory());
    OL_CHECK(resolution.status == DataDirectoryStatus::ready);
    OL_CHECK(resolution.source == DataDirectorySource::configuration_file);
    OL_CHECK(resolution.directory == std::filesystem::absolute(tree.configured_directory()));

    const auto window = load_window_configuration(tree.configuration_path(), {960, 600});
    OL_CHECK(window.status == WindowConfigurationStatus::ready);
    OL_CHECK((window.size == WindowSize{1280, 800}));
    OL_CHECK(window.maximized);
    OL_CHECK(window.loaded_from_file);
}

void test_runtime_configuration_root() {
    using namespace openlegend::app;
    using openlegend::diagnostics::LogLevel;
    const TemporaryTree tree;
    const auto relative_data = std::filesystem::relative(
        tree.configured_directory(), tree.executable_directory());
    const auto relative_save = std::filesystem::relative(
        tree.save_directory(), tree.executable_directory());
    tree.write_mod_configuration(
        "[paths]\n"
        "data_dir = '" + utf8_bytes(relative_data) + "'\n"
        "save_dir = '" + utf8_bytes(relative_save) + "'\n");
    tree.write_configuration(
        "[paths]\nmod = 'mods/original.toml'\n"
        "\n[logging]\n"
        "path = 'diagnostics/runtime.log'\n"
        "level = 'debug'\n"
        "\n[input]\n"
        "name_entry = 'modern'\n"
        "smooth_movement = false\n"
        "movement_repeat_delay_ms = 25\n"
        "menu_repeat_delay_ms = 30\n"
        "menu_repeat_interval_ms = 35\n"
        "\n[timing]\n"
        "fade_frame_delay_ms = 5.5\n"
        "\n[window]\n"
        "width = 1280\n"
        "height = 720\n"
        "maximized = true\n"
        "\n[display]\n"
        "scale = 1.5\n"
        "width = 640\n"
        "height = 360\n");

    const auto configuration = load_runtime_configuration(
        {},
        tree.configuration_path(),
        tree.executable_directory(),
        tree.launch_directory(),
        RuntimeConfigurationDefaults{
            tree.executable_directory() / "logs" / "openlegend.log",
            LogLevel::info,
            WindowSize{960, 600},
            std::chrono::milliseconds{500},
            std::chrono::milliseconds{500},
            std::chrono::milliseconds{55},
            std::chrono::milliseconds{14},
            GameResolution{320, 200}});

    OL_CHECK(configuration.paths.data_directory.status == DataDirectoryStatus::ready);
    OL_CHECK(configuration.paths.data_directory.source ==
        DataDirectorySource::mod_configuration);
    OL_CHECK(configuration.paths.data_directory.directory ==
        std::filesystem::absolute(tree.configured_directory()));
    OL_CHECK(configuration.paths.save_directory.status ==
        SaveDirectoryConfigurationStatus::ready);
    OL_CHECK(configuration.paths.save_directory.configured);
    OL_CHECK(configuration.paths.save_directory.directory ==
        std::filesystem::absolute(tree.save_directory()));
    OL_CHECK(configuration.logging.status == LoggingConfigurationStatus::ready);
    OL_CHECK(configuration.logging.path ==
        (tree.executable_directory() / "diagnostics" / "runtime.log").lexically_normal());
    OL_CHECK(configuration.logging.minimum_level == LogLevel::debug);
    OL_CHECK(configuration.input.status == InputConfigurationStatus::ready);
    OL_CHECK(configuration.input.name_input_method ==
        openlegend::input::NameInputMethod::modern);
    OL_CHECK(!configuration.input.smooth_movement);
    OL_CHECK(configuration.input.movement_repeat_delay == std::chrono::milliseconds{25});
    OL_CHECK(configuration.input.menu_repeat_delay == std::chrono::milliseconds{30});
    OL_CHECK(configuration.input.menu_repeat_interval == std::chrono::milliseconds{35});
    OL_CHECK(configuration.timing.status == TimingConfigurationStatus::ready);
    OL_CHECK(configuration.timing.fade_frame_delay == std::chrono::microseconds{5500});
    OL_CHECK(configuration.window.status == WindowConfigurationStatus::ready);
    OL_CHECK((configuration.window.size == WindowSize{1280, 720}));
    OL_CHECK(configuration.window.maximized);
    OL_CHECK(configuration.display.status == DisplayConfigurationStatus::ready);
    OL_CHECK(configuration.display.scale == 1.5);
    OL_CHECK(configuration.display.width == 640);
    OL_CHECK(configuration.display.height == 360);
    const auto display_resolution = resolve_display_game_resolution(
        configuration.display, GameResolution{320, 200});
    OL_CHECK(display_resolution.status == DisplayConfigurationStatus::ready);
    OL_CHECK((display_resolution.resolution == GameResolution{480, 300}));
    OL_CHECK(configuration.display.loaded_from_file);
}

void test_display_configuration() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    constexpr GameResolution fallback{320, 200};
    const auto load = [&tree]() {
        return load_display_configuration(tree.configuration_path());
    };
    const auto resolve = [fallback](
        const DisplayConfigurationLoadResult& configuration) {
        return resolve_display_game_resolution(configuration, fallback);
    };

    const auto missing = load();
    OL_CHECK(missing.status == DisplayConfigurationStatus::ready);
    OL_CHECK(!missing.scale.has_value());
    OL_CHECK(!missing.width.has_value());
    OL_CHECK(!missing.height.has_value());
    OL_CHECK(resolve(missing).status == DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(missing).resolution == fallback));
    OL_CHECK(!missing.loaded_from_file);

    tree.write_configuration("[window]\nwidth = 960\nheight = 600\n");
    const auto absent = load();
    OL_CHECK(absent.status == DisplayConfigurationStatus::ready);
    OL_CHECK(!absent.scale.has_value());
    OL_CHECK(!absent.width.has_value());
    OL_CHECK(!absent.height.has_value());
    OL_CHECK(resolve(absent).status == DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(absent).resolution == fallback));
    OL_CHECK(!absent.loaded_from_file);

    tree.write_configuration("[display]\n");
    const auto empty = load();
    OL_CHECK(empty.status == DisplayConfigurationStatus::ready);
    OL_CHECK(!empty.scale.has_value());
    OL_CHECK(!empty.width.has_value());
    OL_CHECK(!empty.height.has_value());
    OL_CHECK(!empty.loaded_from_file);
    tree.write_configuration(
        "[display]\n"
        "# width = 1280\n"
        "# height = 720\n");
    const auto commented = load();
    OL_CHECK(commented.status == DisplayConfigurationStatus::ready);
    OL_CHECK(!commented.scale.has_value());
    OL_CHECK(!commented.width.has_value());
    OL_CHECK(!commented.height.has_value());
    OL_CHECK(!commented.loaded_from_file);

    tree.write_configuration("[display]\nwidth = 320\nheight = 200\n");
    OL_CHECK(resolve(load()).status == DisplayConfigurationStatus::ready);
    tree.write_configuration("[display]\nwidth = 1280\nheight = 800\n");
    OL_CHECK(resolve(load()).status == DisplayConfigurationStatus::ready);
    tree.write_configuration("[display]\nwidth = 640\nheight = 360\n");
    const auto configured = load();
    OL_CHECK(configured.status == DisplayConfigurationStatus::ready);
    OL_CHECK(!configured.scale.has_value());
    OL_CHECK(configured.width == 640);
    OL_CHECK(configured.height == 360);
    OL_CHECK(resolve(configured).status == DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(configured).resolution == GameResolution{640, 360}));
    OL_CHECK(configured.loaded_from_file);

    tree.write_configuration("[display]\nscale = 1.0\n");
    const auto minimum_scale = load();
    OL_CHECK(minimum_scale.status == DisplayConfigurationStatus::ready);
    OL_CHECK(minimum_scale.scale == 1.0);
    OL_CHECK(!minimum_scale.width.has_value());
    OL_CHECK(!minimum_scale.height.has_value());
    OL_CHECK(resolve(minimum_scale).status == DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(minimum_scale).resolution == GameResolution{320, 200}));
    OL_CHECK(minimum_scale.loaded_from_file);
    tree.write_configuration("[display]\nscale = 4\n");
    const auto maximum_scale = load();
    OL_CHECK(maximum_scale.scale == 4.0);
    OL_CHECK((resolve(maximum_scale).resolution == GameResolution{1280, 800}));
    tree.write_configuration("[display]\nscale = 1.333\n");
    const auto rounded_scale = load();
    OL_CHECK(rounded_scale.scale == 1.333);
    OL_CHECK((resolve(rounded_scale).resolution == GameResolution{427, 267}));
    tree.write_configuration(
        "[display]\n"
        "scale = 1.5\n"
        "width = 1280\n"
        "height = 800\n");
    const auto scale_priority = load();
    OL_CHECK(scale_priority.scale == 1.5);
    OL_CHECK(scale_priority.width == 1280);
    OL_CHECK(scale_priority.height == 800);
    OL_CHECK(resolve(scale_priority).status == DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(scale_priority).resolution == GameResolution{480, 300}));
    tree.write_configuration(
        "[display]\n"
        "scale = 1.5\n"
        "width = 'ignored'\n");
    const auto ignored_dimensions = load();
    OL_CHECK(ignored_dimensions.status == DisplayConfigurationStatus::ready);
    OL_CHECK(ignored_dimensions.resolution_status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    OL_CHECK(resolve(ignored_dimensions).status ==
        DisplayConfigurationStatus::ready);
    OL_CHECK((resolve(ignored_dimensions).resolution ==
        GameResolution{480, 300}));

    tree.write_configuration("[display\n");
    OL_CHECK(resolve(load()).status == DisplayConfigurationStatus::parse_failed);
    tree.write_configuration("display = 7\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_display_table);
    tree.write_configuration("[display]\nscale = 0.999\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution_scale);
    tree.write_configuration("[display]\nscale = 4.001\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution_scale);
    tree.write_configuration("[display]\nscale = '1.5'\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution_scale);
    tree.write_configuration(
        "[display]\n"
        "scale = 0.5\n"
        "width = 640\n"
        "height = 360\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution_scale);
    tree.write_configuration("[display]\nwidth = 640\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nheight = 360\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nwidth = 319\nheight = 200\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nwidth = 320\nheight = 199\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nwidth = 1281\nheight = 800\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nwidth = 1280\nheight = 801\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
    tree.write_configuration("[display]\nwidth = '640'\nheight = 360\n");
    OL_CHECK(resolve(load()).status ==
        DisplayConfigurationStatus::invalid_game_resolution);
}

void test_input_configuration() {
    using namespace openlegend::app;
    using namespace std::chrono_literals;
    const TemporaryTree tree;

    const auto load = [&tree]() {
        return load_input_configuration(
            tree.configuration_path(), 400ms, 450ms, 60ms);
    };

    const auto missing = load();
    OL_CHECK(missing.status == InputConfigurationStatus::ready);
    OL_CHECK(missing.name_input_method == openlegend::input::NameInputMethod::legacy);
    OL_CHECK(missing.smooth_movement);
    OL_CHECK(missing.movement_repeat_delay == 400ms);
    OL_CHECK(missing.menu_repeat_delay == 450ms);
    OL_CHECK(missing.menu_repeat_interval == 60ms);

    tree.write_configuration(
        "[input]\n"
        "name_entry = 'modern'\n"
        "smooth_movement = false\n"
        "movement_repeat_delay_ms = 25\n"
        "menu_repeat_delay_ms = 30\n"
        "menu_repeat_interval_ms = 35\n");
    const auto configured = load();
    OL_CHECK(configured.status == InputConfigurationStatus::ready);
    OL_CHECK(configured.loaded_from_file);
    OL_CHECK(configured.name_input_method == openlegend::input::NameInputMethod::modern);
    OL_CHECK(!configured.smooth_movement);
    OL_CHECK(configured.movement_repeat_delay == 25ms);
    OL_CHECK(configured.menu_repeat_delay == 30ms);
    OL_CHECK(configured.menu_repeat_interval == 35ms);

    tree.write_configuration("[input]\nname_entry = 'modern'\n");
    const auto method_only = load();
    OL_CHECK(method_only.status == InputConfigurationStatus::ready);
    OL_CHECK(method_only.loaded_from_file);
    OL_CHECK(method_only.name_input_method == openlegend::input::NameInputMethod::modern);
    OL_CHECK(method_only.smooth_movement);
    OL_CHECK(method_only.movement_repeat_delay == 400ms);
    OL_CHECK(method_only.menu_repeat_delay == 450ms);
    OL_CHECK(method_only.menu_repeat_interval == 60ms);

    tree.write_configuration(
        "[input]\n"
        "movement_repeat_delay_ms = 0\n"
        "menu_repeat_interval_ms = 1\n");
    const auto partial = load();
    OL_CHECK(partial.status == InputConfigurationStatus::ready);
    OL_CHECK(partial.loaded_from_file);
    OL_CHECK(partial.name_input_method == openlegend::input::NameInputMethod::legacy);
    OL_CHECK(partial.smooth_movement);
    OL_CHECK(partial.movement_repeat_delay == 0ms);
    OL_CHECK(partial.menu_repeat_delay == 450ms);
    OL_CHECK(partial.menu_repeat_interval == 1ms);

    tree.write_configuration("input = 7\n");
    OL_CHECK(load().status == InputConfigurationStatus::invalid_input_table);
    tree.write_configuration("[input]\nname_entry = 'automatic'\n");
    OL_CHECK(load().status == InputConfigurationStatus::invalid_name_input_method);
    tree.write_configuration("[input]\nname_entry = 7\n");
    OL_CHECK(load().status == InputConfigurationStatus::invalid_name_input_method);
    tree.write_configuration("[input]\nsmooth_movement = false\n");
    OL_CHECK(load().status == InputConfigurationStatus::ready);
    OL_CHECK(!load().smooth_movement);
    tree.write_configuration("[input]\nsmooth_movement = 'false'\n");
    OL_CHECK(load().status == InputConfigurationStatus::invalid_smooth_movement);
    tree.write_configuration("[input]\nmovement_repeat_delay_ms = -1\n");
    OL_CHECK(load().status ==
        InputConfigurationStatus::invalid_movement_repeat_delay);
    tree.write_configuration("[input]\nmenu_repeat_delay_ms = -1\n");
    OL_CHECK(load().status == InputConfigurationStatus::invalid_menu_repeat_delay);
    tree.write_configuration("[input]\nmenu_repeat_interval_ms = 0\n");
    OL_CHECK(load().status ==
        InputConfigurationStatus::invalid_menu_repeat_interval);
}

void test_save_directory_configuration() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    const auto missing = load_configuration(tree);
    OL_CHECK(missing.paths.save_directory.status == SaveDirectoryConfigurationStatus::ready);
    OL_CHECK(!missing.paths.save_directory.configured);
    OL_CHECK(missing.paths.save_directory.directory.empty());

    const auto relative_save = std::filesystem::relative(
        tree.save_directory(), tree.executable_directory());
    tree.write_configuration("[paths]\nmod = 'mods/original.toml'\n");
    tree.write_mod_configuration("[paths]\nsave_dir = '" + utf8_bytes(relative_save) + "'\n");
    const auto configured = load_configuration(tree);
    OL_CHECK(configured.paths.mod.error.empty());
    OL_CHECK(configured.paths.save_directory.status == SaveDirectoryConfigurationStatus::ready);
    OL_CHECK(configured.paths.save_directory.configured);
    OL_CHECK(configured.paths.save_directory.from_mod);
    OL_CHECK(configured.paths.save_directory.directory ==
        std::filesystem::absolute(tree.save_directory()));

    tree.write_mod_configuration("");
    OL_CHECK(load_configuration(tree).paths.save_directory.directory ==
        tree.executable_directory() / "save" / "original");
    tree.write_mod_configuration("[paths]\nsave_dir = 7\n");
    OL_CHECK(!load_configuration(tree).paths.mod.error.empty());
    tree.write_mod_configuration("[paths]\nsave_dir = ''\n");
    OL_CHECK(!load_configuration(tree).paths.mod.error.empty());
    tree.write_configuration("[paths]\nsave_dir = 'old-location'\n");
    OL_CHECK(!load_configuration(tree).paths.mod.error.empty());
    tree.write_configuration("paths = 7\n");
    OL_CHECK(!load_configuration(tree).paths.mod.error.empty());
}

void test_logging_configuration() {
    const openlegend::test::ScopedTimeZone time_zone{"PST8"};
    using namespace openlegend::app;
    using openlegend::diagnostics::LogLevel;
    const TemporaryTree tree;
    const auto fallback = tree.executable_directory() / "logs" / "openlegend.log";

    const auto missing = load_logging_configuration(
        tree.configuration_path(), tree.executable_directory(), fallback, LogLevel::info);
    OL_CHECK(missing.status == LoggingConfigurationStatus::ready);
    OL_CHECK(missing.path == fallback);
    OL_CHECK(missing.minimum_level == LogLevel::info);
    OL_CHECK(!missing.loaded_from_file);
    const auto first_session = make_session_log_path(
        missing.path, std::chrono::system_clock::time_point{}, 42U);
    const auto second_session = make_session_log_path(
        missing.path, std::chrono::system_clock::time_point{}, 43U);
    OL_CHECK(first_session ==
             tree.executable_directory() / "logs" /
                 "openlegend-1969-12-31_16-00-00-42.log");
    OL_CHECK(second_session != first_session);

    tree.write_configuration(
        "[logging]\n"
        "path = 'diagnostics/session.log'\n"
        "level = 'trace'\n");
    const auto loaded = load_logging_configuration(
        tree.configuration_path(), tree.executable_directory(), fallback, LogLevel::info);
    OL_CHECK(loaded.status == LoggingConfigurationStatus::ready);
    OL_CHECK(loaded.path ==
             (tree.executable_directory() / "diagnostics" / "session.log").lexically_normal());
    OL_CHECK(loaded.minimum_level == LogLevel::trace);
    OL_CHECK(loaded.loaded_from_file);
    OL_CHECK(make_session_log_path(
                 loaded.path, std::chrono::system_clock::time_point{}, 7U) ==
             tree.executable_directory() / "diagnostics" /
                 "session-1969-12-31_16-00-00-7.log");

    tree.write_configuration("logging = 7\n");
    OL_CHECK(load_logging_configuration(
                 tree.configuration_path(), tree.executable_directory(), fallback, LogLevel::info)
                 .status == LoggingConfigurationStatus::invalid_logging_table);

    tree.write_configuration("[logging]\npath = ''\n");
    OL_CHECK(load_logging_configuration(
                 tree.configuration_path(), tree.executable_directory(), fallback, LogLevel::info)
                 .status == LoggingConfigurationStatus::invalid_log_path);

    tree.write_configuration("[logging]\nlevel = 'verbose'\n");
    const auto invalid_level = load_logging_configuration(
        tree.configuration_path(), tree.executable_directory(), fallback, LogLevel::info);
    OL_CHECK(invalid_level.status == LoggingConfigurationStatus::invalid_log_level);
    OL_CHECK(invalid_level.detail == "verbose");
}

void test_command_line_overrides_configuration() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    tree.write_configuration("[paths]\ndata_dir = '../missing-configured-data'\n");
    const std::string command_path = utf8_bytes(tree.command_directory());
    const std::array<std::string_view, 3> arguments{
        "--smoke-test", "--data-dir", command_path};
    const auto resolution = resolve_data_directory(
        arguments, tree.executable_directory(), tree.launch_directory());
    OL_CHECK(resolution.status == DataDirectoryStatus::ready);
    OL_CHECK(resolution.source == DataDirectorySource::command_line);
    OL_CHECK(resolution.directory == std::filesystem::absolute(tree.command_directory()));

    const std::string equals_argument = "--data-dir=" + command_path;
    const std::array<std::string_view, 2> equals_arguments{"--smoke-test", equals_argument};
    const auto equals_resolution = resolve_data_directory(
        equals_arguments, tree.executable_directory(), tree.launch_directory());
    OL_CHECK(equals_resolution.status == DataDirectoryStatus::ready);
    OL_CHECK(equals_resolution.source == DataDirectorySource::command_line);
    OL_CHECK(equals_resolution.directory == std::filesystem::absolute(tree.command_directory()));
}

void test_configuration_errors() {
    using namespace openlegend::app;
    const TemporaryTree tree;

    tree.write_configuration("paths = 7\n");
    OL_CHECK(resolve_data_directory({}, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::configuration_paths_not_table);

    tree.write_configuration("[paths]\ndata_dir = 7\n");
    OL_CHECK(resolve_data_directory({}, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::configuration_value_not_string);

    tree.write_configuration("[paths]\ndata_dir = ''\n");
    OL_CHECK(resolve_data_directory({}, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::empty_configuration_value);

    tree.write_configuration("[paths\n");
    OL_CHECK(resolve_data_directory({}, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::configuration_parse_failed);

    const std::array<std::string_view, 1> missing_value{"--data-dir"};
    OL_CHECK(resolve_data_directory(
                 missing_value, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::missing_command_line_value);

    const std::array<std::string_view, 1> empty_value{"--data-dir="};
    OL_CHECK(resolve_data_directory(
                 empty_value, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::empty_command_line_value);

    tree.write_configuration("[paths]\ndata_dir = '../does-not-exist'\n");
    OL_CHECK(resolve_data_directory({}, tree.executable_directory(), tree.launch_directory()).status ==
        DataDirectoryStatus::directory_not_found_or_not_directory);
}

void test_data_directory_activation() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    std::error_code error;
    const auto original = std::filesystem::current_path(error);
    OL_CHECK(!error);
    OL_CHECK(activate_data_directory(tree.configured_directory(), error));
    OL_CHECK(!error);
    OL_CHECK(std::filesystem::current_path() == tree.configured_directory());
    std::filesystem::current_path(original, error);
    OL_CHECK(!error);
}

void test_window_errors_and_schema_writeback() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    constexpr WindowSize fallback{960, 600};

    tree.write_configuration("window = 7\n");
    OL_CHECK(load_window_configuration(tree.configuration_path(), fallback).status ==
        WindowConfigurationStatus::invalid_window_table);

    tree.write_configuration("[window]\nwidth = 0\nheight = 600\n");
    OL_CHECK(load_window_configuration(tree.configuration_path(), fallback).status ==
        WindowConfigurationStatus::invalid_window_size);

    tree.write_configuration(
        "[window]\nwidth = 960\nheight = 600\nmaximized = 'yes'\n");
    OL_CHECK(load_window_configuration(tree.configuration_path(), fallback).status ==
        WindowConfigurationStatus::invalid_window_state);

    const auto user_text = file_text(tree.configuration_path());
    tree.write_program_configuration(
        "[future]\nkept = 42\n"
        "[window]\ncustom = 'preserved'\n"
        "[display]\nscale = 1.5\nwidth = 640\nheight = 360\n");
    const auto program_path = tree.program_configuration_path();
    std::string detail;
    OL_CHECK(save_window_configuration(program_path, {1024, 640}, true, detail) ==
        WindowConfigurationStatus::ready);
    OL_CHECK(detail.empty());
    const auto window = load_window_configuration(program_path, fallback);
    OL_CHECK((window.size == WindowSize{1024, 640}));
    OL_CHECK(window.maximized);
    const auto display = load_display_configuration(program_path);
    OL_CHECK(display.scale == 1.5);
    OL_CHECK(display.width == 640);
    OL_CHECK(display.height == 360);
    const auto saved = file_text(program_path);
    OL_CHECK(saved.find("preserved") != std::string::npos);
    OL_CHECK(saved.find("kept = 42") != std::string::npos);
    OL_CHECK(file_text(tree.configuration_path()) == user_text);

    const auto stamp = std::filesystem::last_write_time(program_path) - std::chrono::hours{24};
    std::filesystem::last_write_time(program_path, stamp);
    const auto unchanged_stamp = std::filesystem::last_write_time(program_path);
    OL_CHECK(save_window_configuration(program_path, {1024, 640}, true, detail) ==
        WindowConfigurationStatus::ready);
    OL_CHECK(std::filesystem::last_write_time(program_path) == unchanged_stamp);
    OL_CHECK(save_window_configuration(program_path, {0, 600}, false, detail) ==
        WindowConfigurationStatus::invalid_window_size);

    tree.write_program_configuration("[window\n");
    const auto corrupt = file_text(program_path);
    OL_CHECK(save_window_configuration(program_path, {1024, 640}, true, detail) ==
        WindowConfigurationStatus::parse_failed);
    OL_CHECK(file_text(program_path) == corrupt);
}

void test_layered_configuration_and_user_preservation() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    const std::string user = "# user comments stay here\n[window]\nwidth = 800\n"
        "[input]\nname_entry = 'modern'\n";
    tree.write_configuration(user);
    tree.write_program_configuration("[window]\nwidth = 1024\nheight = 640\nmaximized = true\n"
        "[input]\nsmooth_movement = false\n[display]\nscale = 1.5\n");
    auto configuration = load_configuration(tree);
    OL_CHECK(configuration.program_configuration_path == tree.program_configuration_path());
    OL_CHECK((configuration.window.size == WindowSize{800, 640}));
    OL_CHECK(configuration.window.maximized);
    OL_CHECK(configuration.input.name_input_method == openlegend::input::NameInputMethod::modern);
    OL_CHECK(!configuration.input.smooth_movement);
    OL_CHECK(configuration.input.menu_repeat_delay == std::chrono::milliseconds{500});
    OL_CHECK(configuration.display.scale == 1.5);
    std::string detail;
    OL_CHECK(initialize_program_configuration(configuration, detail));
    OL_CHECK(save_window_configuration(configuration.program_configuration_path,
        {1100, 700}, false, detail) == WindowConfigurationStatus::ready);
    configuration = load_configuration(tree);
    OL_CHECK((configuration.window.size == WindowSize{800, 700}));
    OL_CHECK(!configuration.window.maximized);
    OL_CHECK(file_text(tree.configuration_path()) == user);

    tree.write_configuration("# accept remembered settings\n");
    configuration = load_configuration(tree);
    OL_CHECK((configuration.window.size == WindowSize{1100, 700}));
    tree.write_program_configuration("[window\n");
    configuration = load_configuration(tree);
    OL_CHECK(configuration.window.status == WindowConfigurationStatus::parse_failed);
    OL_CHECK(configuration.window.detail.find("openlegend.default.toml") != std::string::npos);
    OL_CHECK(!initialize_program_configuration(configuration, detail));
    OL_CHECK(file_text(tree.program_configuration_path()) == "[window\n");
}

void test_program_configuration_creation_and_mod_memory() {
    using namespace openlegend::app;
    const TemporaryTree tree;
    tree.write_configuration("# user file\n[paths]\nmod = 'mods/original.toml'\n");
    tree.write_mod_configuration("# old automatically saved slot\n[saves]\nlast_slot = 11\n");
    tree.write_mod_configuration("[saves]\nlast_slot = 3\n", "variant/original.toml");
    const auto original_mod = file_text(tree.mod_path());
    const auto variant_mod = file_text(tree.mod_path("variant/original.toml"));
    const auto user = file_text(tree.configuration_path());
    auto configuration = load_configuration(tree);
    OL_CHECK(configuration.saves.mod_key == "mods/original.toml");
    OL_CHECK(configuration.saves.last_slot == 11);
    OL_CHECK(!std::filesystem::exists(tree.program_configuration_path()));
    std::string detail;
    OL_CHECK(initialize_program_configuration(configuration, detail));
    OL_CHECK(std::filesystem::exists(tree.program_configuration_path()));
    OL_CHECK((load_window_configuration(tree.program_configuration_path(), {}).size ==
        WindowSize{960, 600}));
    OL_CHECK(save_last_save_slot(tree.program_configuration_path(),
        configuration.saves.mod_key, 27, detail));
    OL_CHECK(load_configuration(tree).saves.last_slot == 27);
    OL_CHECK(file_text(tree.configuration_path()) == user);

    tree.write_configuration("[paths]\nmod = 'mods/variant/original.toml'\n");
    configuration = load_configuration(tree);
    OL_CHECK(configuration.saves.mod_key == "mods/variant/original.toml");
    OL_CHECK(configuration.saves.last_slot == 3);
    OL_CHECK(initialize_program_configuration(configuration, detail));
    OL_CHECK(save_last_save_slot(tree.program_configuration_path(),
        configuration.saves.mod_key, 41, detail));
    OL_CHECK(save_window_configuration(tree.program_configuration_path(),
        {1280, 800}, true, detail) == WindowConfigurationStatus::ready);
    OL_CHECK(load_configuration(tree).saves.last_slot == 41);
    tree.write_configuration(user);
    OL_CHECK(load_configuration(tree).saves.last_slot == 27);
    OL_CHECK(file_text(tree.mod_path()) == original_mod);
    OL_CHECK(file_text(tree.mod_path("variant/original.toml")) == variant_mod);
    OL_CHECK(!save_last_save_slot(tree.program_configuration_path(), "", 1, detail));
    OL_CHECK(!save_last_save_slot(tree.program_configuration_path(), "mods/original.toml", 999, detail));

    tree.write_configuration(user + "[mods.'mods/original.toml']\nlast_slot = 8\n");
    OL_CHECK(load_configuration(tree).saves.last_slot == 8);
    OL_CHECK(save_last_save_slot(tree.program_configuration_path(), "mods/original.toml", 19, detail));
    OL_CHECK(load_configuration(tree).saves.last_slot == 8);
    tree.write_configuration(user);
    OL_CHECK(load_configuration(tree).saves.last_slot == 19);

    tree.write_program_configuration("invalid = [\n");
    OL_CHECK(!save_last_save_slot(tree.program_configuration_path(), "mods/original.toml", 5, detail));
    OL_CHECK(file_text(tree.program_configuration_path()) == "invalid = [\n");
}

void test_gamepad_configuration_and_locks() {
    using namespace openlegend::app;
    using openlegend::input::DpadMode;
    using openlegend::input::GamepadSettings;
    using openlegend::input::GamepadSettingsLocks;
    const TemporaryTree tree;
    tree.write_mod_configuration("");
    tree.write_configuration(
        "# user config\n"
        "[paths]\nmod = 'mods/original.toml'\n");
    const auto user_initial = file_text(tree.configuration_path());
    tree.write_program_configuration(
        "[window]\nwidth = 1024\nheight = 768\nmaximized = true\n"
        "[mods.'mods/original.toml']\nlast_slot = 5\n");

    // 1. Defaults when [gamepad] is missing.
    auto config = load_configuration(tree);
    OL_CHECK(config.gamepad.status == GamepadConfigurationStatus::ready);
    OL_CHECK(!config.gamepad.loaded_from_file);
    OL_CHECK((config.gamepad.values == GamepadSettings{true, DpadMode::legacy_4way, false, 3U}));
    OL_CHECK((config.gamepad.locks == GamepadSettingsLocks{false, false, false, false}));

    // 2. Save to openlegend.default.toml preserves window & save slot memory and leaves openlegend.toml untouched.
    std::string detail;
    const GamepadSettings updated{false, DpadMode::isometric_8way, true, 4U};
    OL_CHECK(save_gamepad_configuration(
        tree.program_configuration_path(), updated, {}, detail));
    OL_CHECK(detail.empty());
    OL_CHECK(file_text(tree.configuration_path()) == user_initial);
    config = load_configuration(tree);
    OL_CHECK(config.gamepad.status == GamepadConfigurationStatus::ready);
    OL_CHECK(config.gamepad.loaded_from_file);
    OL_CHECK(config.gamepad.values == updated);
    OL_CHECK((config.window.size == WindowSize{1024, 768}));
    OL_CHECK(config.window.maximized);
    OL_CHECK(config.saves.last_slot == 5);

    // 3. Keys present in openlegend.toml lock those fields and override openlegend.default.toml.
    const std::string locked_user =
        "[paths]\nmod = 'mods/original.toml'\n"
        "[gamepad]\nwall_slide = true\nspeed_multiplier = 2\n";
    tree.write_configuration(locked_user);
    config = load_configuration(tree);
    OL_CHECK(config.gamepad.status == GamepadConfigurationStatus::ready);
    OL_CHECK(config.gamepad.values.wall_slide_enabled);
    OL_CHECK(config.gamepad.values.dpad_mode == DpadMode::isometric_8way);
    OL_CHECK(config.gamepad.values.swap_ab);
    OL_CHECK(config.gamepad.values.speed_multiplier == 2U);
    OL_CHECK(config.gamepad.locks.wall_slide);
    OL_CHECK(!config.gamepad.locks.dpad_mode);
    OL_CHECK(!config.gamepad.locks.swap_ab);
    OL_CHECK(config.gamepad.locks.speed_multiplier);

    // Saving skips locked wall_slide and speed_multiplier while updating unlocked keys.
    const GamepadSettings attempt_locked{false, DpadMode::legacy_4way, false, 3U};
    OL_CHECK(save_gamepad_configuration(
        tree.program_configuration_path(), attempt_locked, config.gamepad.locks, detail));
    OL_CHECK(file_text(tree.configuration_path()) == locked_user);
    const auto default_only = load_gamepad_configuration(tree.program_configuration_path());
    OL_CHECK(!default_only.values.wall_slide_enabled);  // untouched from step 2
    OL_CHECK(default_only.values.dpad_mode == DpadMode::legacy_4way);
    OL_CHECK(!default_only.values.swap_ab);
    OL_CHECK(default_only.values.speed_multiplier == 4U);  // untouched from step 2
    config = load_configuration(tree);
    OL_CHECK(config.gamepad.values.wall_slide_enabled);  // still overridden by openlegend.toml
    OL_CHECK(config.gamepad.values.dpad_mode == DpadMode::legacy_4way);
    OL_CHECK(!config.gamepad.values.swap_ab);
    OL_CHECK(config.gamepad.values.speed_multiplier == 2U);

    // 4. Invalid types/values & write failure handling.
    tree.write_program_configuration("gamepad = 7\n");
    OL_CHECK(load_gamepad_configuration(tree.program_configuration_path()).status ==
        GamepadConfigurationStatus::invalid_gamepad_table);
    tree.write_program_configuration("[gamepad]\nwall_slide = 'yes'\n");
    OL_CHECK(load_gamepad_configuration(tree.program_configuration_path()).status ==
        GamepadConfigurationStatus::invalid_wall_slide);
    tree.write_program_configuration("[gamepad]\ndpad_mode = 'diagonal'\n");
    OL_CHECK(load_gamepad_configuration(tree.program_configuration_path()).status ==
        GamepadConfigurationStatus::invalid_dpad_mode);
    tree.write_program_configuration("[gamepad]\nswap_ab = 1\n");
    OL_CHECK(load_gamepad_configuration(tree.program_configuration_path()).status ==
        GamepadConfigurationStatus::invalid_swap_ab);
    for (const std::string_view bad_value : {"0", "1", "5", "-2", "2.5", "'3'", "true"}) {
        tree.write_program_configuration(
            std::string{"[gamepad]\nspeed_multiplier = "} + std::string{bad_value} + "\n");
        OL_CHECK(load_gamepad_configuration(tree.program_configuration_path()).status ==
            GamepadConfigurationStatus::invalid_speed_multiplier);
    }

    tree.write_program_configuration("[gamepad\n");
    OL_CHECK(!save_gamepad_configuration(
        tree.program_configuration_path(), updated, {}, detail));
    OL_CHECK(!detail.empty());
    OL_CHECK(file_text(tree.program_configuration_path()) == "[gamepad\n");

    OL_CHECK(!save_gamepad_configuration(
        tree.executable_directory(), updated, {}, detail));
    OL_CHECK(!detail.empty());
}

void test_display_selectable_resolution_and_persistence() {
    using namespace openlegend::app;
    TemporaryTree tree;
    tree.write_mod_configuration("");
    const auto load_all = [&tree]() {
        return load_runtime_configuration(
            {},
            tree.configuration_path(),
            tree.executable_directory(),
            tree.launch_directory(),
            RuntimeConfigurationDefaults{
                tree.executable_directory() / "logs" / "openlegend.log",
                openlegend::diagnostics::LogLevel::info,
                WindowSize{960, 600},
                std::chrono::milliseconds{500},
                std::chrono::milliseconds{500},
                std::chrono::milliseconds{55},
                std::chrono::milliseconds{14},
                kDefaultSelectableGameResolution});
    };

    // Empty / commented-out [display] in openlegend.toml must NOT lock display settings.
    tree.write_configuration(
        "[paths]\nmod = './mods/original.toml'\n[display]\n# width = 426\n# height = 320\n");
    tree.write_program_configuration(
        "[window]\nwidth = 1280\nheight = 960\nmaximized = false\n"
        "[mods.'mods/original.toml']\nlast_slot = 5\n"
        "[gamepad]\nwall_slide = false\n");
    {
        const auto cfg = load_all();
        OL_CHECK(!cfg.display.locked);
        bool fell_back = false;
        const auto res = resolve_selectable_display_resolution(cfg.display, &fell_back);
        OL_CHECK(res.status == DisplayConfigurationStatus::ready);
        OL_CHECK((res.resolution == GameResolution{426, 320}));
        OL_CHECK(!fell_back);
    }

    // Legacy 320x200 stored in openlegend.default.toml falls back to 426x320.
    tree.write_program_configuration("[display]\nwidth = 320\nheight = 200\n");
    {
        const auto cfg = load_all();
        bool fell_back = false;
        const auto res = resolve_selectable_display_resolution(cfg.display, &fell_back);
        OL_CHECK(res.status == DisplayConfigurationStatus::ready);
        OL_CHECK((res.resolution == GameResolution{426, 320}));
        OL_CHECK(fell_back);
    }

    // Unknown resolution (800x600) in openlegend.default.toml falls back to 426x320.
    tree.write_program_configuration("[display]\nwidth = 800\nheight = 600\n");
    {
        const auto cfg = load_all();
        bool fell_back = false;
        const auto res = resolve_selectable_display_resolution(cfg.display, &fell_back);
        OL_CHECK((res.resolution == GameResolution{426, 320}));
        OL_CHECK(fell_back);
    }

    // Saving width/height removes coexisting scale and preserves [window], [mods], [gamepad].
    tree.write_program_configuration(
        "[window]\nwidth = 1280\nheight = 960\nmaximized = false\n"
        "[mods.'mods/original.toml']\nlast_slot = 5\n"
        "[gamepad]\nwall_slide = false\n"
        "[display]\nscale = 1.5\nwidth = 640\nheight = 480\n");
    std::string detail;
    OL_CHECK(save_display_resolution_configuration(
        tree.program_configuration_path(), GameResolution{640, 360}, false, detail));
    const auto saved_text = file_text(tree.program_configuration_path());
    OL_CHECK(saved_text.find("scale") == std::string::npos);
    OL_CHECK(saved_text.find("last_slot = 5") != std::string::npos);
    OL_CHECK(saved_text.find("wall_slide = false") != std::string::npos);
    const auto reloaded = load_display_configuration(tree.program_configuration_path());
    OL_CHECK(!reloaded.scale.has_value());
    OL_CHECK(reloaded.width == 640);
    OL_CHECK(reloaded.height == 360);

    // Explicit key in openlegend.toml locks display resolution and blocks write.
    tree.write_configuration("[paths]\nmod = './mods/original.toml'\n[display]\nwidth = 640\nheight = 480\n");
    {
        const auto cfg = load_all();
        OL_CHECK(cfg.display.locked);
        const auto before = file_text(tree.program_configuration_path());
        OL_CHECK(save_display_resolution_configuration(
            tree.program_configuration_path(), GameResolution{426, 320}, true, detail));
        OL_CHECK(file_text(tree.program_configuration_path()) == before);
    }

    // Scale-only in openlegend.toml also locks display resolution.
    tree.write_configuration("[paths]\nmod = './mods/original.toml'\n[display]\nscale = 2.0\n");
    OL_CHECK(load_all().display.locked);

    // Write failure returns false with detail.
    OL_CHECK(!save_display_resolution_configuration(
        tree.executable_directory(), GameResolution{640, 480}, false, detail));
    OL_CHECK(!detail.empty());
}

}  // namespace

void run_runtime_configuration_tests() {
    test_missing_configuration_uses_launch_directory();
    test_configuration_paths_and_window();
    test_runtime_configuration_root();
    test_display_configuration();
    test_display_selectable_resolution_and_persistence();
    test_input_configuration();
    test_gamepad_configuration_and_locks();
    test_save_directory_configuration();
    test_logging_configuration();
    test_command_line_overrides_configuration();
    test_configuration_errors();
    test_data_directory_activation();
    test_window_errors_and_schema_writeback();
    test_layered_configuration_and_user_preservation();
    test_program_configuration_creation_and_mod_memory();
}
