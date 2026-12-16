#pragma once

#include <optional>
#include <string>

namespace gtest2pdf {

enum class Orientation {
    Portrait,
    Landscape,
};

struct CliOptions {
    bool show_help = false;
    bool show_version = false;
    std::optional<std::string> input_file;
    bool read_from_stdin = false;
    bool explicit_stdin = false;
    std::optional<std::string> output_file;
    Orientation orientation = Orientation::Portrait;
    std::optional<std::string> comment;
};

struct CliParseResult {
    bool ok = false;
    CliOptions options;
    std::string error_message;
};

[[nodiscard]] CliParseResult parse_cli(int argc, char* argv[]);
[[nodiscard]] std::string resolve_output_path(const CliOptions& options);
[[nodiscard]] std::string build_help_text();
[[nodiscard]] std::string build_version_text();

}  // namespace gtest2pdf
