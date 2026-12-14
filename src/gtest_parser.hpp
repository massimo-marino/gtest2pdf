// gtest_parser.hpp - extracts per-test results from a GoogleTest console log.
#pragma once

#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace gtest2pdf {

enum class Result { Ok, Failed, Skipped };

struct TestEntry {
    std::string name;                           // e.g. "Suite.Case" or "Inst/Suite.Case/3"
    Result result{Result::Failed};
    std::optional<unsigned long long> time_ms;  // empty when the log has no timing for it
};

struct ParsedLog {
    std::vector<TestEntry> tests;                       // in the order they ran
    std::optional<unsigned long long> reported_total_ms;  // from the "[==========] ... ran." line(s)

    // Sum of the individual test times (used when the log has no summary line).
    [[nodiscard]] unsigned long long sum_of_test_times_ms() const;
};

// Scans a GoogleTest console log (colored or plain) line by line.
[[nodiscard]] ParsedLog parse_log(std::istream& in);

}  // namespace gtest2pdf
