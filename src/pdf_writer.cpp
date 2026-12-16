#include "pdf_writer.hpp"
#include "version.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace gtest2pdf {
namespace {

enum class FontKind {
    Helvetica,
    HelveticaBold,
};

struct ColorRgb {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

constexpr ColorRgb kColorBlack{0.0, 0.0, 0.0};
constexpr ColorRgb kColorHeaderBg{0.84, 0.84, 0.84};
constexpr ColorRgb kColorAltRowBg{0.97, 0.98, 0.99};
constexpr ColorRgb kColorBorder{0.55, 0.55, 0.55};
constexpr ColorRgb kColorHeaderBorder{0.35, 0.35, 0.35};
constexpr ColorRgb kColorOkGreen{0.07, 0.52, 0.16};
constexpr ColorRgb kColorFailRed{0.78, 0.10, 0.10};
constexpr ColorRgb kColorSkipBlue{0.10, 0.32, 0.76};
constexpr ColorRgb kColorFooterGray{0.35, 0.35, 0.35};

// Adobe AFM character widths (in 1/1000 em) for ASCII 32..126.
constexpr std::array<int, 95> kHelveticaWidths = {
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556,
    1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778,
    667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556,
    333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556,
    556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584
};

constexpr std::array<int, 95> kHelveticaBoldWidths = {
    278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278,
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 333, 333, 584, 584, 584, 611,
    975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778,
    667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 333, 278, 333, 584, 556,
    333, 556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889, 611, 611,
    611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500, 389, 280, 389, 584
};

[[nodiscard]] std::string utf8_to_winansi(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(input[i]);
        if (c < 0x80) {
            if (c >= 0x20 && c != 0x7F) {
                out.push_back(static_cast<char>(c));
            } else if (c == '\t') {
                out.push_back(' ');
            }
            continue;
        }
        // Decode 2-byte UTF-8 Latin-1 supplement (U+00A0..U+00FF) into WinAnsi bytes
        if ((c & 0xE0) == 0xC0 && i + 1 < input.size()) {
            unsigned char c2 = static_cast<unsigned char>(input[i + 1]);
            if ((c2 & 0xC0) == 0x80) {
                unsigned int cp = ((c & 0x1Fu) << 6) | (c2 & 0x3Fu);
                ++i;
                if (cp >= 0xA0 && cp <= 0xFF) {
                    out.push_back(static_cast<char>(cp));
                } else {
                    out.push_back('?');
                }
                continue;
            }
        }
        // Skip extra UTF-8 continuation bytes and emit '?'
        if ((c & 0xF0) == 0xE0 && i + 2 < input.size()) {
            i += 2;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < input.size()) {
            i += 3;
        }
        out.push_back('?');
    }
    return out;
}

[[nodiscard]] double measure_text_width(std::string_view text, FontKind font, double font_size) {
    const std::string ansi = utf8_to_winansi(text);
    const auto& widths = (font == FontKind::HelveticaBold) ? kHelveticaBoldWidths : kHelveticaWidths;
    int sum = 0;
    for (unsigned char c : ansi) {
        if (c >= 32 && c <= 126) {
            sum += widths[c - 32];
        } else {
            sum += 556;
        }
    }
    return (static_cast<double>(sum) / 1000.0) * font_size;
}

[[nodiscard]] std::string escape_pdf_string(std::string_view utf8_text) {
    const std::string ansi = utf8_to_winansi(utf8_text);
    std::string out;
    out.reserve(ansi.size() + 8);
    for (unsigned char c : ansi) {
        if (c == '\\' || c == '(' || c == ')') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c >= 0x20 && c < 0x7F) {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\%03o", c);
            out.append(buf);
        }
    }
    return out;
}

[[nodiscard]] std::vector<std::string> wrap_text(
    std::string_view text,
    FontKind font,
    double font_size,
    double max_width) {
    std::vector<std::string> lines;
    if (text.empty()) {
        lines.emplace_back("");
        return lines;
    }

    std::string current;
    auto flush_current = [&]() {
        if (!current.empty()) {
            lines.push_back(std::move(current));
            current.clear();
        }
    };

    std::size_t i = 0;
    while (i < text.size()) {
        // Handle explicit newline
        if (text[i] == '\n') {
            lines.push_back(std::move(current));
            current.clear();
            ++i;
            continue;
        }

        // Extract next token (word or separator)
        std::size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\n') {
            ++j;
        }
        std::string word(text.substr(i, j - i));
        bool had_space = (j < text.size() && text[j] == ' ');
        i = had_space ? (j + 1) : j;

        std::string candidate = current.empty() ? word : (current + " " + word);
        if (measure_text_width(candidate, font, font_size) <= max_width) {
            current = std::move(candidate);
            continue;
        }

        if (!current.empty()) {
            flush_current();
        }

        // If a single word/identifier (e.g. long Suite.TestName) exceeds max_width, break it cleanly by char
        if (measure_text_width(word, font, font_size) > max_width) {
            std::string chunk;
            for (char ch : word) {
                std::string next_chunk = chunk + ch;
                if (!chunk.empty() && measure_text_width(next_chunk, font, font_size) > max_width) {
                    lines.push_back(std::move(chunk));
                    chunk.clear();
                }
                chunk.push_back(ch);
            }
            current = std::move(chunk);
        } else {
            current = std::move(word);
        }
    }

    if (!current.empty() || lines.empty()) {
        lines.push_back(std::move(current));
    }
    return lines;
}

class PageStreamBuilder {
public:
    void set_fill_rgb(ColorRgb c) {
        buf_ << std::fixed << std::setprecision(3) << c.r << ' ' << c.g << ' ' << c.b << " rg\n";
    }

    void set_stroke_rgb(ColorRgb c) {
        buf_ << std::fixed << std::setprecision(3) << c.r << ' ' << c.g << ' ' << c.b << " RG\n";
    }

    void set_line_width(double w) {
        buf_ << std::fixed << std::setprecision(2) << w << " w\n";
    }

    void draw_filled_stroked_rect(double x, double y, double w, double h, ColorRgb fill, ColorRgb stroke, double line_w) {
        set_fill_rgb(fill);
        set_stroke_rgb(stroke);
        set_line_width(line_w);
        buf_ << std::fixed << std::setprecision(2)
             << x << ' ' << y << ' ' << w << ' ' << h << " re B\n";
    }

    void draw_stroked_rect(double x, double y, double w, double h, ColorRgb stroke, double line_w) {
        set_stroke_rgb(stroke);
        set_line_width(line_w);
        buf_ << std::fixed << std::setprecision(2)
             << x << ' ' << y << ' ' << w << ' ' << h << " re S\n";
    }

    void draw_line(double x1, double y1, double x2, double y2, ColorRgb stroke, double line_w) {
        set_stroke_rgb(stroke);
        set_line_width(line_w);
        buf_ << std::fixed << std::setprecision(2)
             << x1 << ' ' << y1 << " m " << x2 << ' ' << y2 << " l S\n";
    }

    void draw_text(std::string_view text, double x, double y, FontKind font, double font_size, ColorRgb color) {
        set_fill_rgb(color);
        const char* font_name = (font == FontKind::HelveticaBold) ? "/F2" : "/F1";
        buf_ << "BT\n"
             << font_name << ' ' << std::fixed << std::setprecision(2) << font_size << " Tf\n"
             << "1 0 0 1 " << x << ' ' << y << " Tm\n"
             << '(' << escape_pdf_string(text) << ") Tj\n"
             << "ET\n";
    }

    [[nodiscard]] std::string str() const {
        return buf_.str();
    }

private:
    std::ostringstream buf_;
};

[[nodiscard]] std::string format_seconds_from_ms(long long ms) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << (static_cast<double>(ms) / 1000.0);
    return oss.str();
}

[[nodiscard]] std::string current_local_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_local{};
    localtime_r(&t, &tm_local);
    char buf[64];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_local) == 0) {
        return "1970-01-01 00:00:00";
    }
    return std::string(buf);
}

[[nodiscard]] std::string pdf_creation_date_string() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_local{};
    localtime_r(&t, &tm_local);
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "D:%Y%m%d%H%M%S", &tm_local) == 0) {
        return "D:19700101000000";
    }
    return std::string(buf);
}

struct LayoutConfig {
    double page_width = 595.28;
    double page_height = 841.89;
    double margin_left = 40.0;
    double margin_right = 40.0;
    double margin_top = 42.0;
    double margin_bottom = 44.0;
    double footer_y = 20.0;

    [[nodiscard]] double content_width() const {
        return page_width - margin_left - margin_right;
    }

    [[nodiscard]] double min_content_y() const {
        return margin_bottom;
    }
};

[[nodiscard]] LayoutConfig make_layout(Orientation orientation) {
    LayoutConfig cfg;
    if (orientation == Orientation::Landscape) {
        cfg.page_width = 841.89;
        cfg.page_height = 595.28;
    } else {
        cfg.page_width = 595.28;
        cfg.page_height = 841.89;
    }
    return cfg;
}

}  // namespace

PdfWriteResult write_gtest_pdf_report(
    const std::string& output_path,
    const TestSuiteReport& report,
    const PdfReportMetadata& metadata) {
    PdfWriteResult write_result;
    const LayoutConfig layout = make_layout(metadata.orientation);
    const double content_w = layout.content_width();

    // Table column proportions
    const double col1_w = content_w * 0.62;  // Test Name
    const double col2_w = content_w * 0.19;  // Test Result
    const double col3_w = content_w - col1_w - col2_w;  // Test Time

    const double col1_x = layout.margin_left;
    const double col2_x = col1_x + col1_w;
    const double col3_x = col2_x + col2_w;

    constexpr double kHeaderHeight = 24.0;
    constexpr double kHeaderFontSize = 10.0;
    constexpr double kCellFontSize = 9.0;
    constexpr double kCellLineHeight = 11.5;
    constexpr double kMinRowHeight = 20.0;
    constexpr double kCellPadX = 6.0;
    constexpr double kCapRatio = 0.718;

    std::vector<PageStreamBuilder> pages;
    pages.emplace_back();
    double cursor_y = layout.page_height - layout.margin_top;

    auto start_new_page = [&]() {
        pages.emplace_back();
        cursor_y = layout.page_height - layout.margin_top;
    };

    auto draw_table_header = [&]() {
        const double row_bottom = cursor_y - kHeaderHeight;
        const double text_y = row_bottom + (kHeaderHeight - kCapRatio * kHeaderFontSize) / 2.0;

        auto draw_header_cell = [&](double x, double w, std::string_view title) {
            pages.back().draw_filled_stroked_rect(
                x, row_bottom, w, kHeaderHeight, kColorHeaderBg, kColorHeaderBorder, 0.75);
            const double tw = measure_text_width(title, FontKind::HelveticaBold, kHeaderFontSize);
            const double tx = x + (w - tw) / 2.0;
            pages.back().draw_text(title, tx, text_y, FontKind::HelveticaBold, kHeaderFontSize, kColorBlack);
        };

        draw_header_cell(col1_x, col1_w, "Test Name");
        draw_header_cell(col2_x, col2_w, "Test Result");
        draw_header_cell(col3_x, col3_w, "Test Time");

        cursor_y = row_bottom;
    };

    // Page 1 title & source header
    {
        constexpr double kTitleSize = 16.0;
        constexpr double kSourceSize = 10.0;

        cursor_y -= kTitleSize * kCapRatio;
        pages.back().draw_text(
            "Googletest Report", layout.margin_left, cursor_y, FontKind::HelveticaBold, kTitleSize, kColorBlack);

        cursor_y -= 16.0;
        const std::string source_line = "Source: " + metadata.source_label;
        const auto source_wrapped = wrap_text(source_line, FontKind::Helvetica, kSourceSize, content_w);
        for (std::size_t idx = 0; idx < source_wrapped.size(); ++idx) {
            if (idx > 0) {
                cursor_y -= 13.0;
            }
            pages.back().draw_text(
                source_wrapped[idx], layout.margin_left, cursor_y, FontKind::Helvetica, kSourceSize, kColorBlack);
        }
        cursor_y -= 14.0;
    }

    // Draw initial table header on Page 1
    draw_table_header();

    // Draw all test rows
    for (std::size_t idx = 0; idx < report.tests.size(); ++idx) {
        const TestCaseResult& tc = report.tests[idx];
        const auto name_lines = wrap_text(tc.name, FontKind::Helvetica, kCellFontSize, col1_w - 2.0 * kCellPadX);
        const double text_block_h =
            (static_cast<double>(name_lines.size() - 1) * kCellLineHeight) + (kCapRatio * kCellFontSize);
        const double row_height = std::max(kMinRowHeight, text_block_h + 8.0);

        // If row won't fit above bottom margin, start a new page and repeat the table header
        if (cursor_y - row_height < layout.min_content_y()) {
            start_new_page();
            draw_table_header();
        }

        const double row_bottom = cursor_y - row_height;
        const bool is_alt = (idx % 2 == 1);

        auto draw_cell_box = [&](double x, double w) {
            if (is_alt) {
                pages.back().draw_filled_stroked_rect(
                    x, row_bottom, w, row_height, kColorAltRowBg, kColorBorder, 0.50);
            } else {
                pages.back().draw_stroked_rect(x, row_bottom, w, row_height, kColorBorder, 0.50);
            }
        };

        draw_cell_box(col1_x, col1_w);
        draw_cell_box(col2_x, col2_w);
        draw_cell_box(col3_x, col3_w);

        // Column 1: Test Name (left-aligned with padding, vertically centered)
        const double first_line_y =
            row_bottom + (row_height + static_cast<double>(name_lines.size() - 1) * kCellLineHeight -
                          kCapRatio * kCellFontSize) /
                             2.0;
        for (std::size_t line_i = 0; line_i < name_lines.size(); ++line_i) {
            const double ly = first_line_y - static_cast<double>(line_i) * kCellLineHeight;
            pages.back().draw_text(
                name_lines[line_i], col1_x + kCellPadX, ly, FontKind::Helvetica, kCellFontSize, kColorBlack);
        }

        // Column 2: Test Result (centered horizontally & vertically, color-coded)
        std::string_view status_text = "OK";
        ColorRgb status_color = kColorOkGreen;
        if (tc.status == TestStatus::Failed) {
            status_text = "Failed";
            status_color = kColorFailRed;
        } else if (tc.status == TestStatus::Skipped) {
            status_text = "Skipped";
            status_color = kColorSkipBlue;
        }
        const double single_center_y = row_bottom + (row_height - kCapRatio * kCellFontSize) / 2.0;
        const double status_w = measure_text_width(status_text, FontKind::HelveticaBold, kCellFontSize);
        pages.back().draw_text(
            status_text,
            col2_x + (col2_w - status_w) / 2.0,
            single_center_y,
            FontKind::HelveticaBold,
            kCellFontSize,
            status_color);

        // Column 3: Test Time (centered horizontally & vertically)
        const double time_w = measure_text_width(tc.time_display, FontKind::Helvetica, kCellFontSize);
        pages.back().draw_text(
            tc.time_display,
            col3_x + (col3_w - time_w) / 2.0,
            single_center_y,
            FontKind::Helvetica,
            kCellFontSize,
            kColorBlack);

        cursor_y = row_bottom;
    }

    // Prepare post-table summary lines
    constexpr double kSummaryFontSize = 9.5;
    constexpr double kSummaryLineStep = 13.5;

    const std::size_t total_tests = report.tests.size();
    const std::string summary_line =
        "Total tests: " + std::to_string(total_tests) + " (" +
        std::to_string(report.ok_count) + " OK, " +
        std::to_string(report.failed_count) + " Failed, " +
        std::to_string(report.skipped_count) + " Skipped) | Total test suite time: " +
        std::to_string(report.total_suite_time_ms) + " ms (" +
        format_seconds_from_ms(report.total_suite_time_ms) + " s)";

    const std::string timestamp = metadata.generated_timestamp_override.has_value()
                                      ? *metadata.generated_timestamp_override
                                      : current_local_timestamp();
    const std::string generated_line = "Googletest Report Generated on: " + timestamp;

    const auto summary_wrapped = wrap_text(summary_line, FontKind::HelveticaBold, kSummaryFontSize, content_w);
    const auto generated_wrapped = wrap_text(generated_line, FontKind::Helvetica, kSummaryFontSize, content_w);
    std::vector<std::string> comment_wrapped;
    if (metadata.comment.has_value()) {
        comment_wrapped = wrap_text("Comment: " + *metadata.comment, FontKind::Helvetica, kSummaryFontSize, content_w);
    }

    const std::size_t total_post_lines =
        summary_wrapped.size() + generated_wrapped.size() + comment_wrapped.size();
    const double post_block_height = 8.0 + static_cast<double>(total_post_lines) * kSummaryLineStep;

    if (cursor_y - post_block_height < layout.min_content_y()) {
        start_new_page();
    } else {
        cursor_y -= 8.0;
    }

    for (const auto& line : summary_wrapped) {
        cursor_y -= kSummaryLineStep;
        pages.back().draw_text(
            line, layout.margin_left, cursor_y, FontKind::HelveticaBold, kSummaryFontSize, kColorBlack);
    }
    for (const auto& line : generated_wrapped) {
        cursor_y -= kSummaryLineStep;
        pages.back().draw_text(
            line, layout.margin_left, cursor_y, FontKind::Helvetica, kSummaryFontSize, kColorBlack);
    }
    for (const auto& line : comment_wrapped) {
        cursor_y -= kSummaryLineStep;
        pages.back().draw_text(
            line, layout.margin_left, cursor_y, FontKind::Helvetica, kSummaryFontSize, kColorBlack);
    }

    // Add footer ("page n of total_pages") to every page
    const std::size_t total_pages = pages.size();
    constexpr double kFooterFontSize = 8.5;
    for (std::size_t p = 0; p < total_pages; ++p) {
        const std::string footer_text =
            "page " + std::to_string(p + 1) + " of " + std::to_string(total_pages);
        const double fw = measure_text_width(footer_text, FontKind::Helvetica, kFooterFontSize);
        const double fx = (layout.page_width - fw) / 2.0;
        pages[p].draw_line(
            layout.margin_left,
            layout.footer_y + 12.0,
            layout.page_width - layout.margin_right,
            layout.footer_y + 12.0,
            kColorBorder,
            0.40);
        pages[p].draw_text(
            footer_text, fx, layout.footer_y, FontKind::Helvetica, kFooterFontSize, kColorFooterGray);
    }

    // Serialize PDF 1.4 document with exact xref offsets
    std::string pdf;
    pdf.reserve(8192 + total_pages * 2048);

    // Header + binary comment
    pdf.append("%PDF-1.4\n");
    pdf.push_back('%');
    pdf.push_back(static_cast<char>(0xE2));
    pdf.push_back(static_cast<char>(0xE3));
    pdf.push_back(static_cast<char>(0xCF));
    pdf.push_back(static_cast<char>(0xD3));
    pdf.push_back('\n');

    // Object numbering:
    // 1: Catalog
    // 2: Pages
    // 3: Font /F1 Helvetica
    // 4: Font /F2 Helvetica-Bold
    // 5: Info dictionary
    // 6 + 2*p: Content stream for page p
    // 7 + 2*p: Page dictionary for page p
    const std::size_t total_objects = 5 + total_pages * 2;
    std::vector<std::size_t> offsets(total_objects + 1, 0);

    auto append_object = [&](std::size_t obj_id, std::string_view body) {
        offsets[obj_id] = pdf.size();
        pdf.append(std::to_string(obj_id));
        pdf.append(" 0 obj\n");
        pdf.append(body);
        if (!body.ends_with('\n')) {
            pdf.push_back('\n');
        }
        pdf.append("endobj\n");
    };

    append_object(1, "<< /Type /Catalog /Pages 2 0 R >>\n");

    {
        std::ostringstream pages_obj;
        pages_obj << "<< /Type /Pages /Count " << total_pages << " /Kids [";
        for (std::size_t p = 0; p < total_pages; ++p) {
            if (p > 0) {
                pages_obj << ' ';
            }
            pages_obj << (7 + 2 * p) << " 0 R";
        }
        pages_obj << "] >>\n";
        append_object(2, pages_obj.str());
    }

    append_object(3, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>\n");
    append_object(4, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>\n");

    {
        std::ostringstream info_obj;
        info_obj << "<< /Title (Googletest Report) /Producer ("
                 << escape_pdf_string(std::string(kProgramName) + " " + std::string(kVersion))
                 << ") /CreationDate (" << escape_pdf_string(pdf_creation_date_string()) << ") >>\n";
        append_object(5, info_obj.str());
    }

    for (std::size_t p = 0; p < total_pages; ++p) {
        const std::size_t stream_id = 6 + 2 * p;
        const std::size_t page_id = 7 + 2 * p;
        const std::string stream_data = pages[p].str();

        std::ostringstream stream_obj;
        stream_obj << "<< /Length " << stream_data.size() << " >>\nstream\n"
                   << stream_data << "endstream\n";
        append_object(stream_id, stream_obj.str());

        std::ostringstream page_obj;
        page_obj << std::fixed << std::setprecision(2)
                 << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                 << layout.page_width << ' ' << layout.page_height
                 << "] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents "
                 << stream_id << " 0 R >>\n";
        append_object(page_id, page_obj.str());
    }

    const std::size_t xref_offset = pdf.size();
    pdf.append("xref\n");
    pdf.append("0 " + std::to_string(total_objects + 1) + "\n");
    pdf.append("0000000000 65535 f \n");
    for (std::size_t id = 1; id <= total_objects; ++id) {
        char entry[32];
        std::snprintf(entry, sizeof(entry), "%010zu 00000 n \n", offsets[id]);
        pdf.append(entry);
    }

    pdf.append("trailer\n");
    pdf.append("<< /Size " + std::to_string(total_objects + 1) + " /Root 1 0 R /Info 5 0 R >>\n");
    pdf.append("startxref\n");
    pdf.append(std::to_string(xref_offset) + "\n");
    pdf.append("%%EOF\n");

    std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        write_result.ok = false;
        write_result.error_message = std::strerror(errno);
        return write_result;
    }

    out.write(pdf.data(), static_cast<std::streamsize>(pdf.size()));
    out.flush();
    if (!out.good()) {
        write_result.ok = false;
        write_result.error_message = errno != 0 ? std::strerror(errno) : "I/O write failure";
        return write_result;
    }

    write_result.ok = true;
    write_result.page_count = total_pages;
    return write_result;
}

}  // namespace gtest2pdf
