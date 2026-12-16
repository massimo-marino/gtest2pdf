#include "cli.hpp"
#include "version.hpp"

#include <filesystem>
#include <string_view>

namespace gtest2pdf {
namespace {

[[nodiscard]] bool parse_orientation(std::string_view value, Orientation& out) {
    if (value == "portrait") {
        out = Orientation::Portrait;
        return true;
    }
    if (value == "landscape") {
        out = Orientation::Landscape;
        return true;
    }
    return false;
}

[[nodiscard]] std::string strip_matching_quotes(std::string_view value) {
    if (value.size() >= 2) {
        char first = value.front();
        char last = value.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
            return std::string(value.substr(1, value.size() - 2));
        }
    }
    return std::string(value);
}

}  // namespace

CliParseResult parse_cli(int argc, char* argv[]) {
    CliParseResult result;
    CliOptions& opts = result.options;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            opts.show_help = true;
            result.ok = true;
            return result;
        }
        if (arg == "--version" || arg == "-v") {
            opts.show_version = true;
            result.ok = true;
            return result;
        }

        if (arg == "--out") {
            if (i + 1 >= argc) {
                result.error_message = "Missing value for --out";
                return result;
            }
            opts.output_file = argv[++i];
            if (opts.output_file->empty()) {
                result.error_message = "Output file path cannot be empty";
                return result;
            }
            continue;
        }
        if (arg.starts_with("--out=")) {
            std::string_view val = arg.substr(6);
            if (val.empty()) {
                result.error_message = "Output file path cannot be empty";
                return result;
            }
            opts.output_file = std::string(val);
            continue;
        }

        if (arg == "--orientation") {
            if (i + 1 >= argc) {
                result.error_message = "Missing value for --orientation (expected 'portrait' or 'landscape')";
                return result;
            }
            std::string_view val = argv[++i];
            if (!parse_orientation(val, opts.orientation)) {
                result.error_message = "Invalid orientation '" + std::string(val) +
                                       "' (expected 'portrait' or 'landscape')";
                return result;
            }
            continue;
        }
        if (arg.starts_with("--orientation=")) {
            std::string_view val = arg.substr(14);
            if (!parse_orientation(val, opts.orientation)) {
                result.error_message = "Invalid orientation '" + std::string(val) +
                                       "' (expected 'portrait' or 'landscape')";
                return result;
            }
            continue;
        }

        if (arg == "--comment") {
            if (i + 1 >= argc) {
                result.error_message = "Missing value for --comment";
                return result;
            }
            opts.comment = strip_matching_quotes(argv[++i]);
            continue;
        }
        if (arg.starts_with("--comment=")) {
            opts.comment = strip_matching_quotes(arg.substr(10));
            continue;
        }

        if (arg == "-") {
            if (opts.input_file.has_value() || opts.read_from_stdin) {
                result.error_message = "Multiple input sources specified";
                return result;
            }
            opts.read_from_stdin = true;
            opts.explicit_stdin = true;
            continue;
        }

        if (arg.starts_with("-")) {
            result.error_message = "Unknown option: " + std::string(arg);
            return result;
        }

        if (opts.input_file.has_value() || opts.read_from_stdin) {
            result.error_message = "Unexpected positional argument: " + std::string(arg);
            return result;
        }
        opts.input_file = std::string(arg);
    }

    if (!opts.input_file.has_value()) {
        opts.read_from_stdin = true;
    }

    result.ok = true;
    return result;
}

std::string resolve_output_path(const CliOptions& options) {
    if (options.output_file.has_value()) {
        return *options.output_file;
    }

    std::filesystem::path base_path;
    if (options.input_file.has_value() && !options.read_from_stdin) {
        base_path = std::filesystem::path(*options.input_file);
        base_path.replace_extension(".pdf");
    } else {
        base_path = std::filesystem::path("gtest_report.pdf");
    }

    std::error_code ec;
    if (!std::filesystem::exists(base_path, ec)) {
        return base_path.string();
    }

    const std::filesystem::path parent = base_path.parent_path();
    const std::string stem = base_path.stem().string();
    for (std::size_t index = 1;; ++index) {
        std::filesystem::path candidate = parent / (stem + "_" + std::to_string(index) + ".pdf");
        if (!std::filesystem::exists(candidate, ec)) {
            return candidate.string();
        }
    }
}

std::string build_help_text() {
    return
        "Usage:\n"
        "  gtest2pdf [--help] [--version] [input-log-file | -] [--out output-pdf-file]\n"
        "            [--orientation {portrait | landscape}] [--comment comment]\n"
        "\n"
        "Description:\n"
        "  Reads GoogleTest console output from a file or standard input and generates\n"
        "  a PDF 1.4 summary report.\n"
        "\n"
        "Arguments & Options:\n"
        "  input-log-file                Path to the GoogleTest log file to parse.\n"
        "  -                             Read GoogleTest output from standard input.\n"
        "                                (Default when input-log-file is omitted; ignored\n"
        "                                 if input-log-file is provided.)\n"
        "  --out output-pdf-file         Destination PDF file path. If omitted, derived\n"
        "                                from input-log-file with a .pdf extension, or\n"
        "                                gtest_report.pdf for stdin, adding an increasing\n"
        "                                numeric suffix if the file already exists.\n"
        "  --orientation {portrait|landscape}\n"
        "                                PDF page orientation (default: portrait).\n"
        "  --comment comment             Optional quoted comment printed on the last line.\n"
        "  --help                        Display this help message and exit.\n"
        "  --version                     Display version information and exit.\n";
}

std::string build_version_text() {
    return std::string(kProgramName) + " version " + std::string(kVersion) + "\n";
}

}  // namespace gtest2pdf
