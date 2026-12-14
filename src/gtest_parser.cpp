// gtest_parser.cpp - line-oriented GoogleTest log scanner.
//
// The parser is deliberately hand-written (no std::regex): logs can contain very
// long lines of test output, and libstdc++'s regex recurses on input length.
#include "gtest_parser.hpp"

#include <array>
#include <charconv>
#include <istream>
#include <string_view>
#include <utility>

namespace gtest2pdf {

namespace {

constexpr std::string_view kRunMarker = "[ RUN      ] ";
constexpr std::string_view kSummaryMarker = "[==========] ";

struct ResultMarker {
    std::string_view text;
    Result result;
};
constexpr std::array<ResultMarker, 3> kResultMarkers{{
    {"[       OK ] ", Result::Ok},
    {"[  FAILED  ] ", Result::Failed},
    {"[  SKIPPED ] ", Result::Skipped},
}};

// Removes ANSI SGR sequences (ESC [ ... letter) emitted with --gtest_color=yes.
std::string strip_ansi(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size();) {
        if (in[i] == '\x1b' && i + 1 < in.size() && in[i + 1] == '[') {
            std::size_t j = i + 2;
            while (j < in.size() && ((in[j] >= '0' && in[j] <= '9') || in[j] == ';' || in[j] == '?')) ++j;
            i = (j < in.size()) ? j + 1 : in.size();  // skip the final byte too
            continue;
        }
        out.push_back(in[i++]);
    }
    return out;
}

std::string_view trim(std::string_view s) {
    constexpr std::string_view ws = " \t\r\n";
    const auto b = s.find_first_not_of(ws);
    if (b == std::string_view::npos) return {};
    const auto e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

// "Name (12 ms)"  ->  {"Name", 12}.  Also accepts the value-parameterised form
// "Name/0, where GetParam() = 3 (12 ms)" and returns just "Name/0".
// Returns nullopt for lines without a trailing "(N ms)" such as the
// "[  FAILED  ] Name" lines of the final summary list.
std::optional<std::pair<std::string, unsigned long long>> parse_name_and_time(std::string_view rest) {
    constexpr std::string_view suffix = " ms)";
    rest = trim(rest);
    if (!rest.ends_with(suffix)) return std::nullopt;
    rest.remove_suffix(suffix.size());

    std::size_t digits = rest.size();
    while (digits > 0 && rest[digits - 1] >= '0' && rest[digits - 1] <= '9') --digits;
    if (digits == rest.size() || digits < 2 || rest.substr(digits - 2, 2) != " (") return std::nullopt;

    unsigned long long ms = 0;
    const auto [ptr, ec] = std::from_chars(rest.data() + digits, rest.data() + rest.size(), ms);
    if (ec != std::errc{} || ptr != rest.data() + rest.size()) return std::nullopt;

    std::string_view name = trim(rest.substr(0, digits - 2));
    if (const auto w = name.find(", where "); w != std::string_view::npos) name = trim(name.substr(0, w));
    if (name.empty()) return std::nullopt;
    return std::pair{std::string{name}, ms};
}

// "[==========] 25 tests from 1 test suite ran. (37508 ms total)" -> 37508
std::optional<unsigned long long> parse_summary_total(std::string_view line) {
    if (!line.starts_with(kSummaryMarker)) return std::nullopt;
    constexpr std::string_view tail = " ms total)";
    line = trim(line);
    if (!line.ends_with(tail) || line.find(" ran. (") == std::string_view::npos) return std::nullopt;
    line.remove_suffix(tail.size());
    std::size_t digits = line.size();
    while (digits > 0 && line[digits - 1] >= '0' && line[digits - 1] <= '9') --digits;
    if (digits == line.size()) return std::nullopt;
    unsigned long long ms = 0;
    const auto [ptr, ec] = std::from_chars(line.data() + digits, line.data() + line.size(), ms);
    if (ec != std::errc{}) return std::nullopt;
    return ms;
}

}  // namespace

unsigned long long ParsedLog::sum_of_test_times_ms() const {
    unsigned long long sum = 0;
    for (const auto& t : tests) sum += t.time_ms.value_or(0);
    return sum;
}

ParsedLog parse_log(std::istream& in) {
    ParsedLog log;
    std::optional<std::string> pending;  // name of the test whose "[ RUN ]" we saw but not yet its result

    // A test that started but never reported a result (crash, timeout, truncated log)
    // is reported as failed, without a time.
    const auto flush_pending = [&] {
        if (pending) {
            log.tests.push_back({std::move(*pending), Result::Failed, std::nullopt});
            pending.reset();
        }
    };

    std::string raw;
    while (std::getline(in, raw)) {
        const std::string line = strip_ansi(raw);

        if (const auto total = parse_summary_total(line)) {
            log.reported_total_ms = log.reported_total_ms.value_or(0) + *total;  // sums --gtest_repeat runs
            continue;
        }

        if (const auto pos = line.find(kRunMarker); pos != std::string::npos) {
            const auto name = trim(std::string_view{line}.substr(pos + kRunMarker.size()));
            if (!name.empty()) {
                flush_pending();
                pending = std::string{name};
                continue;
            }
        }

        for (const auto& marker : kResultMarkers) {
            const auto pos = line.find(marker.text);
            if (pos == std::string::npos) continue;
            const auto parsed = parse_name_and_time(std::string_view{line}.substr(pos + marker.text.size()));
            if (!parsed) break;  // summary-list line without a time: not a result
            const auto& [name, ms] = *parsed;
            // Accept the result of the test that is running. Without a running test (e.g. a
            // log filtered of its RUN lines) only accept lines that start at column 0, so
            // output merely quoting a result line is not mistaken for one.
            const bool matches_running = pending && *pending == name;
            if (matches_running || (!pending && pos == 0)) {
                pending.reset();
                log.tests.push_back({name, marker.result, ms});
            }
            break;
        }
    }
    flush_pending();
    return log;
}

}  // namespace gtest2pdf
