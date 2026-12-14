// gtest2pdf - turns the console output of a GoogleTest run into a PDF 1.4 report.
//
//   gtest2pdf [--help] [--version] <input_log_file> [output_pdf_file]
//             [--orientation = {portrait | landscape}] [comment]
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gtest_parser.hpp"
#include "report.hpp"

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kProgramName = "gtest2pdf";
constexpr std::string_view kVersion = "2.0.0";

constexpr int kExitOk = 0;
constexpr int kExitRuntimeError = 1;
constexpr int kExitUsageError = 2;

constexpr std::string_view kUsage =
    "gtest2pdf [--help] [--version] <input_log_file> [output_pdf_file]\n"
    "          [--orientation = {portrait | landscape}] [comment]\n";

void print_help(std::ostream& os) {
    os << "gtest2pdf - turn the console output of a GoogleTest run into a PDF report\n"
          "\n"
          "Usage:\n"
          "  "
       << kUsage
       << "\n"
          "Arguments:\n"
          "  input_log_file     Text file with the console output of a GoogleTest run (required).\n"
          "  output_pdf_file    PDF file to create. If omitted, it is the input path with its\n"
          "                     extension replaced by .pdf (or .pdf appended if it has none).\n"
          "  comment            Optional free text printed as the last line of the report as\n"
          "                     \"Comment: ...\". It is the one extra argument that does not\n"
          "                     end in .pdf; quote it:\n"
          "                     \"nightly build #42\" or 'nightly build #42'.\n"
          "\n"
          "Options:\n"
          "  --orientation = {portrait | landscape}\n"
          "                     Page orientation (default: portrait). Also accepted:\n"
          "                     --orientation=landscape and --orientation landscape.\n"
          "  --help             Print this help text and exit.\n"
          "  --version          Print the version and exit.\n"
          "\n"
          "Examples:\n"
          "  gtest2pdf gtest.log\n"
          "  gtest2pdf gtest.log report.pdf --orientation=landscape\n"
          "  gtest2pdf gtest.log \"Release build, commit 3f2a9c1\"\n"
          "  gtest2pdf gtest.log report.pdf --orientation landscape 'Release build'\n";
}

struct Options {
    fs::path input;
    fs::path output;
    gtest2pdf::Orientation orientation{gtest2pdf::Orientation::Portrait};
    std::optional<std::string> comment;
};

bool looks_like_pdf_path(std::string_view s) {
    if (s.size() <= 4) return false;
    const auto ext = s.substr(s.size() - 4);
    return std::ranges::equal(ext, std::string_view{".pdf"},
                              [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

// The shell removes the quotes of a quoted comment; if they still arrive (e.g. the tool is
// started without a shell) remove one matching pair so they do not show up in the report.
std::string strip_matching_quotes(std::string s) {
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

std::optional<gtest2pdf::Orientation> parse_orientation(std::string value) {
    std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value == "portrait") return gtest2pdf::Orientation::Portrait;
    if (value == "landscape") return gtest2pdf::Orientation::Landscape;
    return std::nullopt;
}

fs::path derive_output_path(const fs::path& input) {
    fs::path out = input;
    out.replace_extension(".pdf");  // replaces the extension, or appends one if there is none
    return out;
}

std::expected<Options, std::string> parse_command_line(const std::vector<std::string>& args) {
    std::optional<gtest2pdf::Orientation> orientation;
    std::vector<std::string> positional;
    bool options_done = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];

        if (options_done || a.size() < 2 || a[0] != '-') {
            positional.push_back(a);
            continue;
        }
        if (a == "--") {
            options_done = true;  // everything after is positional (lets a comment start with '-')
            continue;
        }

        constexpr std::string_view opt = "--orientation";
        if (a.starts_with(opt) && (a.size() == opt.size() || a[opt.size()] == '=')) {
            // Accepted spellings: --orientation=X   --orientation X   --orientation = X
            //                     --orientation= X  --orientation =X
            std::string value = a.substr(opt.size());
            bool saw_equals = false;
            if (!value.empty()) {
                value.erase(0, 1);  // the '='
                saw_equals = true;
            }
            if (value.empty() && i + 1 < args.size()) {
                value = args[++i];
                if (!saw_equals && value.starts_with("=")) {  // "--orientation" "=" ["X"]  /  "--orientation" "=X"
                    value.erase(0, 1);
                    if (value.empty() && i + 1 < args.size()) value = args[++i];
                }
            }
            if (value.empty()) return std::unexpected("option --orientation needs a value: portrait or landscape");
            const auto parsed = parse_orientation(value);
            if (!parsed) {
                return std::unexpected("invalid value '" + value + "' for --orientation (use portrait or landscape)");
            }
            orientation = parsed;
            continue;
        }
        return std::unexpected("unknown option '" + a + "' (use -- before a comment that starts with '-')");
    }

    if (positional.empty()) return std::unexpected("missing required argument <input_log_file>");
    if (positional.size() > 3) {
        return std::unexpected("too many arguments: expected <input_log_file> [output_pdf_file] [comment]; "
                               "the comment must be a single quoted string");
    }

    Options o;
    o.input = positional[0];
    o.orientation = orientation.value_or(gtest2pdf::Orientation::Portrait);

    std::optional<std::string> out_arg;
    std::optional<std::string> comment_arg;
    if (positional.size() == 2) {
        // One extra argument: an output file if it looks like a .pdf path, otherwise the comment.
        (looks_like_pdf_path(positional[1]) ? out_arg : comment_arg) = positional[1];
    } else if (positional.size() == 3) {
        out_arg = positional[1];
        comment_arg = positional[2];
        // Be lenient about the order: "comment out.pdf" is unambiguous.
        if (looks_like_pdf_path(positional[2]) && !looks_like_pdf_path(positional[1])) std::swap(out_arg, comment_arg);
    }

    o.output = out_arg ? fs::path{*out_arg} : derive_output_path(o.input);
    if (comment_arg) {
        auto c = strip_matching_quotes(*comment_arg);
        if (!c.empty()) o.comment = std::move(c);
    }
    return o;
}

int run(const Options& o) {
    std::error_code ec;
    if (!fs::exists(o.input, ec)) {
        std::cerr << kProgramName << ": cannot open '" << o.input.string() << "': no such file\n";
        return kExitRuntimeError;
    }
    if (fs::is_directory(o.input, ec)) {
        std::cerr << kProgramName << ": '" << o.input.string() << "' is a directory, not a log file\n";
        return kExitRuntimeError;
    }
    if (fs::exists(o.output, ec) && fs::equivalent(o.input, o.output, ec)) {
        std::cerr << kProgramName << ": the output file would overwrite the input file '" << o.input.string()
                  << "'\n";
        return kExitRuntimeError;
    }

    std::ifstream in(o.input, std::ios::binary);
    if (!in) {
        std::cerr << kProgramName << ": cannot read '" << o.input.string() << "'\n";
        return kExitRuntimeError;
    }
    const gtest2pdf::ParsedLog log = gtest2pdf::parse_log(in);
    if (log.tests.empty()) {
        std::cerr << kProgramName << ": no GoogleTest results found in '" << o.input.string()
                  << "' (expected lines such as \"[       OK ] Suite.Test (3 ms)\")\n";
        return kExitRuntimeError;
    }

    gtest2pdf::ReportOptions ro;
    ro.orientation = o.orientation;
    ro.comment = o.comment;
    ro.source_name = o.input.filename().string();
    ro.producer = std::string{kProgramName} + " " + std::string{kVersion};

    const std::string pdf = gtest2pdf::build_report_pdf(log, ro, std::time(nullptr));

    std::ofstream out(o.output, std::ios::binary | std::ios::trunc);
    if (out) out.write(pdf.data(), static_cast<std::streamsize>(pdf.size()));
    if (!out || !(out.flush(), out.good())) {
        std::cerr << kProgramName << ": cannot write '" << o.output.string() << "'\n";
        return kExitRuntimeError;
    }
    return kExitOk;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);

    // --help / --version win over everything else on the command line.
    for (const auto& a : args) {
        if (a == "--") break;
        if (a == "--help") {
            print_help(std::cout);
            return kExitOk;
        }
        if (a == "--version") {
            std::cout << kProgramName << ' ' << kVersion << '\n';
            return kExitOk;
        }
    }

    const auto options = parse_command_line(args);
    if (!options) {
        std::cerr << kProgramName << ": " << options.error() << "\nUsage: " << kUsage
                  << "Try '" << kProgramName << " --help' for more information.\n";
        return kExitUsageError;
    }
    return run(*options);
}
