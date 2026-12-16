#pragma once

#include "cli.hpp"
#include "gtest_parser.hpp"

#include <optional>
#include <string>

namespace gtest2pdf {

struct PdfReportMetadata {
    std::string source_label;
    Orientation orientation = Orientation::Portrait;
    std::optional<std::string> comment;
    std::optional<std::string> generated_timestamp_override;  // Optional deterministic override for tests
};

struct PdfWriteResult {
    bool ok = false;
    std::string error_message;
    std::size_t page_count = 0;
};

[[nodiscard]] PdfWriteResult write_gtest_pdf_report(
    const std::string& output_path,
    const TestSuiteReport& report,
    const PdfReportMetadata& metadata);

}  // namespace gtest2pdf
