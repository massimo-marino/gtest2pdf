// report.hpp - lays a parsed GoogleTest log out as a multi-page PDF report.
#pragma once

#include <ctime>
#include <optional>
#include <string>

#include "gtest_parser.hpp"

namespace gtest2pdf {

enum class Orientation { Portrait, Landscape };

struct ReportOptions {
    Orientation orientation{Orientation::Portrait};
    std::optional<std::string> comment;  // printed as the very last line when set
    std::string source_name;             // shown under the title (the input file name)
    std::string producer;                // e.g. "gtest2pdf 2.0.0"
};

// Returns the bytes of a PDF-1.4 document. `now` is the report generation time.
[[nodiscard]] std::string build_report_pdf(const ParsedLog& log, const ReportOptions& options, std::time_t now);

}  // namespace gtest2pdf
