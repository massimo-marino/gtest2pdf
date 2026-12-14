// report.cpp - table layout and pagination.
//
// Page model (A4, units are PDF points, origin bottom-left):
//
//   +--------------------------------------+
//   | title / source (first page only)     |
//   | +-----------+-------------+--------+ |
//   | | Test Name | Test Result |  Time  | |  <- header, repeated on every page
//   | +-----------+-------------+--------+ |
//   | | ...rows, wrapped, v-centred ...  | |
//   | +----------------------------------+ |
//   | summary (bold) / generated / comment|
//   |            Page i of N               |
//   +--------------------------------------+
#include "report.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <string_view>
#include <utility>
#include <vector>

#include "pdf.hpp"

namespace gtest2pdf {

namespace {

using pdf::Color;
using pdf::Font;

// A4 in points.
constexpr double kA4Short = 595.276;
constexpr double kA4Long = 841.890;

constexpr double kMargin = 40.0;
constexpr double kFontSize = 10.0;
constexpr double kLineHeight = 12.0;  // line box of table text
constexpr double kPadX = 6.0;         // horizontal cell padding
constexpr double kPadY = 5.0;         // vertical cell padding (above/below the text block)
constexpr double kResultColWidth = 80.0;
constexpr double kTimeColWidth = 80.0;
constexpr double kSummaryFontSize = 10.0;
constexpr double kSummaryLineHeight = 14.0;
constexpr double kFooterBaseline = 20.0;

// Helvetica cap-height / descender, used to centre text optically inside its line box.
constexpr double kAscent = 0.718;
constexpr double kDescent = 0.207;

constexpr Color kBlack{0.0, 0.0, 0.0};
constexpr Color kGreen{0.0, 0.6, 0.0};
constexpr Color kRed{0.8, 0.0, 0.0};
constexpr Color kBlue{0.0, 0.0, 0.8};
constexpr Color kGrid{0.45, 0.45, 0.45};
constexpr Color kHeaderFill{0.86, 0.88, 0.91};
constexpr Color kMuted{0.4, 0.4, 0.4};

struct Row {
    std::string name;    // WinAnsi encoded
    std::string result;  // "OK" / "Failed" / "Skipped"
    Color result_color;
    std::string time;
};

// Greedy wrap of WinAnsi text into lines no wider than `max_width`. Breaks at spaces and after
// the punctuation common in test names (. / _ : , - )), and falls back to a hard break
// when a single token is wider than the column.
std::vector<std::string> wrap_text(const std::string& s, Font font, double size, double max_width) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < s.size()) {
        while (!lines.empty() && start < s.size() && s[start] == ' ') ++start;  // no leading blanks
        if (start >= s.size()) break;

        double w = 0.0;
        std::size_t i = start;
        std::size_t last_break = std::string::npos;
        for (; i < s.size(); ++i) {
            const double cw = pdf::glyph_width(static_cast<unsigned char>(s[i]), font) * size / 1000.0;
            if (w + cw > max_width && i > start) break;  // always take at least one glyph
            w += cw;
            if (s[i] == ' ' || std::strchr("._/:,-)", s[i]) != nullptr) last_break = i + 1;
        }
        if (i >= s.size()) {
            lines.push_back(s.substr(start));
            break;
        }
        const std::size_t cut = (last_break != std::string::npos && last_break > start) ? last_break : i;
        std::string piece = s.substr(start, cut - start);
        while (!piece.empty() && piece.back() == ' ') piece.pop_back();
        lines.push_back(std::move(piece));
        start = cut;
    }
    if (lines.empty()) lines.emplace_back();
    return lines;
}

std::string format_summary(const ParsedLog& log) {
    std::size_t ok = 0, failed = 0, skipped = 0;
    for (const auto& t : log.tests) {
        switch (t.result) {
            case Result::Ok: ++ok; break;
            case Result::Failed: ++failed; break;
            case Result::Skipped: ++skipped; break;
        }
    }
    // Suite time: the log's own "ran. (N ms total)" figure, else the sum of the test times.
    const unsigned long long ms = log.reported_total_ms.value_or(log.sum_of_test_times_ms());
    return std::format("Total tests: {} ({} OK, {} Failed, {} Skipped) | Total test suite time: {} ms ({}.{:03} s)",
                       log.tests.size(), ok, failed, skipped, ms, ms / 1000, ms % 1000);
}

std::string format_timestamp(std::time_t t) {
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    return std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S %Z", &tm) ? buf : "";
}

Row make_row(const TestEntry& t) {
    Row r;
    r.name = pdf::encode(t.name);
    switch (t.result) {
        case Result::Ok: r.result = "OK", r.result_color = kGreen; break;
        case Result::Failed: r.result = "Failed", r.result_color = kRed; break;
        case Result::Skipped: r.result = "Skipped", r.result_color = kBlue; break;
    }
    r.time = t.time_ms ? std::format("{} ms", *t.time_ms) : "N/A";
    return r;
}

// Baseline offset (distance below the top of a line box) that centres Helvetica glyphs optically.
constexpr double baseline_in_line(double size, double line_height) {
    return (line_height - (kAscent + kDescent) * size) / 2.0 + kAscent * size;
}

class ReportBuilder {
public:
    ReportBuilder(const ParsedLog& log, const ReportOptions& opt, std::time_t now)
        : log_(log), opt_(opt), now_(now) {
        const bool landscape = opt.orientation == Orientation::Landscape;
        page_w_ = landscape ? kA4Long : kA4Short;
        page_h_ = landscape ? kA4Short : kA4Long;
        table_w_ = page_w_ - 2 * kMargin;
        name_w_ = table_w_ - kResultColWidth - kTimeColWidth;
    }

    std::string build() {
        doc_.set_title("Googletest Report");
        doc_.set_producer(opt_.producer);
        doc_.set_creation_time(now_);

        new_page(/*with_table_header=*/true);
        for (const auto& t : log_.tests) draw_row(make_row(t));
        draw_summary();
        draw_page_numbers();
        return doc_.serialize();
    }

private:
    const ParsedLog& log_;
    const ReportOptions& opt_;
    std::time_t now_;

    pdf::Document doc_;
    pdf::Page* page_{nullptr};
    double page_w_{}, page_h_{}, table_w_{}, name_w_{};
    double y_{};  // top edge of the next thing to draw

    [[nodiscard]] double bottom_limit() const { return kMargin; }

    void new_page(bool with_table_header) {
        page_ = &doc_.add_page(page_w_, page_h_);
        y_ = page_h_ - kMargin;
        if (doc_.page_count() == 1) {
            const auto title = pdf::encode("Googletest Report");
            page_->text(kMargin, y_ - 16.0, Font::Bold, 16.0, kBlack, title);
            if (!opt_.source_name.empty()) {
                page_->text(kMargin, y_ - 32.0, Font::Regular, 9.0, kMuted,
                            pdf::encode("Source: " + opt_.source_name));
            }
            y_ -= 44.0;
        }
        if (with_table_header) draw_header();
    }

    // Draws one table row whose cells' text blocks are vertically centred.
    void draw_cells(const std::vector<std::string>& name_lines, const std::string& result,
                    Color result_color, const std::string& time, Font font, bool shaded,
                    bool center_all = false) {
        const double text_h = static_cast<double>(name_lines.size()) * kLineHeight;
        const double row_h = text_h + 2 * kPadY;
        const double row_bottom = y_ - row_h;

        if (shaded) page_->fill_rect(kMargin, row_bottom, table_w_, row_h, kHeaderFill);

        const double x1 = kMargin;
        const double x2 = x1 + name_w_;
        const double x3 = x2 + kResultColWidth;

        // Name: left aligned (header: centred), block centred vertically.
        const double name_top = y_ - (row_h - text_h) / 2.0;
        for (std::size_t i = 0; i < name_lines.size(); ++i) {
            const double line_top = name_top - static_cast<double>(i) * kLineHeight;
            const double nx = center_all
                                  ? x1 + (name_w_ - pdf::text_width(name_lines[i], font, kFontSize)) / 2.0
                                  : x1 + kPadX;
            page_->text(nx, line_top - baseline_in_line(kFontSize, kLineHeight), font, kFontSize, kBlack,
                        name_lines[i]);
        }
        // Result (centred horizontally) and time (right aligned): one line, centred vertically.
        const double single_top = y_ - (row_h - kLineHeight) / 2.0;
        const double baseline = single_top - baseline_in_line(kFontSize, kLineHeight);
        const double rw = pdf::text_width(result, font, kFontSize);
        page_->text(x2 + (kResultColWidth - rw) / 2.0, baseline, font, kFontSize, result_color, result);
        const double tw = pdf::text_width(time, font, kFontSize);
        page_->text(center_all ? x3 + (kTimeColWidth - tw) / 2.0 : x3 + kTimeColWidth - kPadX - tw, baseline, font, kFontSize, kBlack, time);

        page_->stroke_rect(x1, row_bottom, name_w_, row_h, kGrid, 0.5);
        page_->stroke_rect(x2, row_bottom, kResultColWidth, row_h, kGrid, 0.5);
        page_->stroke_rect(x3, row_bottom, kTimeColWidth, row_h, kGrid, 0.5);
        y_ = row_bottom;
    }

    void draw_header() {
        const auto name = pdf::encode("Test Name");
        draw_cells({name}, pdf::encode("Test Result"), kBlack, pdf::encode("Test Time"), Font::Bold,
                   /*shaded=*/true, /*center_all=*/true);  // header text: centred both ways
    }

    void draw_row(const Row& row) {
        const auto lines = wrap_text(row.name, Font::Regular, kFontSize, name_w_ - 2 * kPadX);
        const double row_h = static_cast<double>(lines.size()) * kLineHeight + 2 * kPadY;
        if (y_ - row_h < bottom_limit()) new_page(/*with_table_header=*/true);  // header repeats
        draw_cells(lines, row.result, row.result_color, row.time, Font::Regular, /*shaded=*/false);
    }

    void draw_summary() {
        std::vector<std::string> lines;
        lines.push_back(format_summary(log_));
        lines.push_back("Googletest Report Generated on: " + format_timestamp(now_));
        if (opt_.comment && !opt_.comment->empty()) lines.push_back("Comment: " + *opt_.comment);

        // The summary line (the first one) is bold; wrap with the matching font metrics.
        std::vector<std::pair<std::string, Font>> wrapped;
        const double max_w = table_w_;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const Font f = i == 0 ? Font::Bold : Font::Regular;
            for (auto& w : wrap_text(pdf::encode(lines[i]), f, kSummaryFontSize, max_w)) wrapped.emplace_back(std::move(w), f);
        }

        const double gap = 14.0;
        const double needed = gap + static_cast<double>(wrapped.size()) * kSummaryLineHeight;
        if (y_ - needed < bottom_limit()) new_page(/*with_table_header=*/false);

        y_ -= gap;
        for (const auto& [l, f] : wrapped) {
            page_->text(kMargin, y_ - baseline_in_line(kSummaryFontSize, kSummaryLineHeight), f,
                        kSummaryFontSize, kBlack, l);
            y_ -= kSummaryLineHeight;
        }
    }

    void draw_page_numbers() {
        const std::size_t n = doc_.page_count();
        for (std::size_t i = 0; i < n; ++i) {
            auto& p = doc_.page(i);
            const auto label = pdf::encode(std::format("Page {} of {}", i + 1, n));
            const double w = pdf::text_width(label, Font::Regular, 8.0);
            p.text((p.width() - w) / 2.0, kFooterBaseline, Font::Regular, 8.0, kMuted, label);
        }
    }
};

}  // namespace

std::string build_report_pdf(const ParsedLog& log, const ReportOptions& options, std::time_t now) {
    return ReportBuilder(log, options, now).build();
}

}  // namespace gtest2pdf
