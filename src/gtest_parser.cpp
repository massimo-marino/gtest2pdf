#include "gtest_parser.hpp"

#include <charconv>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>

namespace gtest2pdf {
namespace {

[[nodiscard]] std::string_view trim(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

[[nodiscard]] std::optional<long long> parse_long_long(std::string_view sv) {
    sv = trim(sv);
    if (sv.empty()) {
        return std::nullopt;
    }
    long long val = 0;
    const char* begin = sv.data();
    const char* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, val);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return val;
}

// Extracts "(<ms> ms)" or "(<ms> ms total)" from the end of a line, returning the remaining prefix.
struct ExtractedTime {
    long long ms = 0;
    std::string display;
    std::string_view prefix;
};

[[nodiscard]] std::optional<ExtractedTime> extract_trailing_ms(std::string_view line, bool expect_total = false) {
    line = trim(line);
    // Strip trailing "# TypeParam = ..." or ", where GetParam() = ..." if present after the parenthesized time
    // Actually in gtest, "(12 ms)" is at the end of result lines, or "(12 ms total)" on suite summary lines.
    const std::size_t close_paren = line.rfind(')');
    if (close_paren == std::string_view::npos) {
        return std::nullopt;
    }
    // Allow optional trailing whitespace or comment after ')'
    const std::string_view after_paren = trim(line.substr(close_paren + 1));
    if (!after_paren.empty() && after_paren.front() != '#') {
        return std::nullopt;
    }

    const std::size_t open_paren = line.rfind('(', close_paren);
    if (open_paren == std::string_view::npos) {
        return std::nullopt;
    }

    std::string_view inside = trim(line.substr(open_paren + 1, close_paren - open_paren - 1));
    if (expect_total) {
        constexpr std::string_view kTotalSuffix = " total";
        if (!inside.ends_with(kTotalSuffix)) {
            return std::nullopt;
        }
        inside.remove_suffix(kTotalSuffix.size());
        inside = trim(inside);
    }

    constexpr std::string_view kMsSuffix = " ms";
    if (!inside.ends_with(kMsSuffix)) {
        return std::nullopt;
    }
    std::string_view num_part = trim(inside.substr(0, inside.size() - kMsSuffix.size()));
    auto ms = parse_long_long(num_part);
    if (!ms.has_value()) {
        return std::nullopt;
    }

    ExtractedTime res;
    res.ms = *ms;
    res.display = std::to_string(*ms) + " ms";
    res.prefix = trim(line.substr(0, open_paren));
    return res;
}

[[nodiscard]] std::string clean_test_name(std::string_view raw) {
    raw = trim(raw);
    if (auto hash_pos = raw.find("  # "); hash_pos != std::string_view::npos) {
        raw = trim(raw.substr(0, hash_pos));
    }
    if (auto where_pos = raw.find(", where GetParam()"); where_pos != std::string_view::npos) {
        raw = trim(raw.substr(0, where_pos));
    }
    return std::string(raw);
}

enum class GTestTag {
    None,
    Run,
    Ok,
    Failed,
    Skipped,
    Banner,
    PassedSummary,
};

struct TaggedLine {
    GTestTag tag = GTestTag::None;
    std::string_view rest;
};

[[nodiscard]] TaggedLine parse_gtest_tag(std::string_view line) {
    line = trim(line);
    if (line.size() < 12 || line.front() != '[') {
        return {};
    }
    const std::size_t close_bracket = line.find(']');
    if (close_bracket == std::string_view::npos) {
        return {};
    }
    const std::string_view inside = trim(line.substr(1, close_bracket - 1));
    const std::string_view rest = trim(line.substr(close_bracket + 1));

    if (inside == "RUN") {
        return {GTestTag::Run, rest};
    }
    if (inside == "OK") {
        return {GTestTag::Ok, rest};
    }
    if (inside == "FAILED") {
        return {GTestTag::Failed, rest};
    }
    if (inside == "SKIPPED") {
        return {GTestTag::Skipped, rest};
    }
    if (inside == "==========") {
        return {GTestTag::Banner, rest};
    }
    if (inside == "PASSED") {
        return {GTestTag::PassedSummary, rest};
    }
    return {};
}

[[nodiscard]] bool is_summary_count_line(std::string_view rest) {
    // Matches lines like "1 test, listed below:" or "2 tests, listed below:" or "0 tests."
    if (rest.find(" listed below:") != std::string_view::npos) {
        return true;
    }
    const std::size_t space = rest.find(' ');
    if (space != std::string_view::npos && parse_long_long(rest.substr(0, space)).has_value()) {
        std::string_view after = trim(rest.substr(space + 1));
        if (after.starts_with("test") || after.starts_with("tests")) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::string strip_ansi_escapes(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        unsigned char ch = static_cast<unsigned char>(input[i]);
        if (ch == 0x1B && i + 1 < input.size()) {
            if (input[i + 1] == '[') {
                // CSI sequence: ESC [ ... final byte 0x40..0x7E
                i += 2;
                while (i < input.size()) {
                    unsigned char c = static_cast<unsigned char>(input[i]);
                    if (c >= 0x40 && c <= 0x7E) {
                        break;
                    }
                    ++i;
                }
                continue;
            }
            if (input[i + 1] == ']') {
                // OSC sequence: ESC ] ... BEL or ST
                i += 2;
                while (i < input.size()) {
                    if (input[i] == '\a') {
                        break;
                    }
                    if (input[i] == 0x1B && i + 1 < input.size() && input[i + 1] == '\\') {
                        ++i;
                        break;
                    }
                    ++i;
                }
                continue;
            }
        }
        if (ch != '\r') {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

TestSuiteReport parse_gtest_log(std::istream& input) {
    TestSuiteReport report;
    std::optional<std::string> active_test;
    bool in_post_run_summary = false;
    std::unordered_set<std::string> recorded_names;
    long long summed_test_ms = 0;

    auto record_result = [&](std::string name, TestStatus status, long long ms, std::string time_disp) {
        if (name.empty()) {
            return;
        }
        TestCaseResult item;
        item.name = std::move(name);
        item.status = status;
        item.duration_ms = ms;
        item.time_display = std::move(time_disp);
        recorded_names.insert(item.name);
        report.tests.push_back(std::move(item));

        summed_test_ms += ms;
        switch (status) {
            case TestStatus::Ok:
                ++report.ok_count;
                break;
            case TestStatus::Failed:
                ++report.failed_count;
                break;
            case TestStatus::Skipped:
                ++report.skipped_count;
                break;
        }
    };

    std::string raw_line;
    while (std::getline(input, raw_line)) {
        const std::string line = strip_ansi_escapes(raw_line);
        const TaggedLine tagged = parse_gtest_tag(line);
        if (tagged.tag == GTestTag::None) {
            continue;
        }

        if (tagged.tag == GTestTag::Banner) {
            if (tagged.rest.starts_with("Running ")) {
                in_post_run_summary = false;
                if (active_test.has_value()) {
                    record_result(*active_test, TestStatus::Failed, 0, "0 ms");
                    active_test.reset();
                }
            } else if (tagged.rest.find(" ran.") != std::string_view::npos) {
                if (active_test.has_value()) {
                    record_result(*active_test, TestStatus::Failed, 0, "0 ms");
                    active_test.reset();
                }
                if (auto total_time = extract_trailing_ms(tagged.rest, true)) {
                    report.total_suite_time_ms += total_time->ms;
                    report.has_suite_total_time = true;
                }
                in_post_run_summary = true;
            }
            continue;
        }

        if (tagged.tag == GTestTag::Run) {
            in_post_run_summary = false;
            if (active_test.has_value()) {
                record_result(*active_test, TestStatus::Failed, 0, "0 ms");
            }
            active_test = clean_test_name(tagged.rest);
            continue;
        }

        if (tagged.tag == GTestTag::Ok || tagged.tag == GTestTag::Failed || tagged.tag == GTestTag::Skipped) {
            if (is_summary_count_line(tagged.rest)) {
                continue;
            }

            TestStatus status = TestStatus::Ok;
            if (tagged.tag == GTestTag::Failed) {
                status = TestStatus::Failed;
            } else if (tagged.tag == GTestTag::Skipped) {
                status = TestStatus::Skipped;
            }

            if (auto timed = extract_trailing_ms(tagged.rest, false)) {
                std::string name = clean_test_name(timed->prefix);
                if (active_test.has_value() && *active_test == name) {
                    active_test.reset();
                }
                record_result(std::move(name), status, timed->ms, std::move(timed->display));
            } else {
                // Summary listing line like "[  FAILED  ] Suite.Test" (no time)
                std::string name = clean_test_name(tagged.rest);
                if (in_post_run_summary && recorded_names.contains(name)) {
                    continue;
                }
                if (active_test.has_value() && *active_test == name) {
                    active_test.reset();
                    record_result(std::move(name), status, 0, "0 ms");
                } else if (!in_post_run_summary && !recorded_names.contains(name)) {
                    record_result(std::move(name), status, 0, "0 ms");
                }
            }
            continue;
        }
    }

    if (active_test.has_value()) {
        record_result(*active_test, TestStatus::Failed, 0, "0 ms");
        active_test.reset();
    }

    if (!report.has_suite_total_time) {
        report.total_suite_time_ms = summed_test_ms;
    }

    return report;
}

TestSuiteReport parse_gtest_log_string(std::string_view text) {
    std::istringstream iss{std::string(text)};
    return parse_gtest_log(iss);
}

}  // namespace gtest2pdf
