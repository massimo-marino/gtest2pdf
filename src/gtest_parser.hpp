#pragma once

#include <cstddef>
#include <istream>
#include <string>
#include <string_view>
#include <vector>

namespace gtest2pdf {

enum class TestStatus {
    Ok,
    Failed,
    Skipped,
};

struct TestCaseResult {
    std::string name;
    TestStatus status = TestStatus::Ok;
    long long duration_ms = 0;
    std::string time_display;
};

struct TestSuiteReport {
    std::vector<TestCaseResult> tests;
    std::size_t ok_count = 0;
    std::size_t failed_count = 0;
    std::size_t skipped_count = 0;
    long long total_suite_time_ms = 0;
    bool has_suite_total_time = false;
};

[[nodiscard]] std::string strip_ansi_escapes(std::string_view input);
[[nodiscard]] TestSuiteReport parse_gtest_log(std::istream& input);
[[nodiscard]] TestSuiteReport parse_gtest_log_string(std::string_view text);

}  // namespace gtest2pdf
