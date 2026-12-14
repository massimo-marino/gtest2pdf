// pdf.hpp - a tiny, dependency-free PDF 1.4 writer (text, lines and rectangles).
//
// Only what the report needs: A4-style pages, the two standard Helvetica fonts
// (not embedded, WinAnsi encoded), filled/stroked rectangles and text runs.
#pragma once

#include <ctime>
#include <deque>
#include <string>
#include <string_view>

namespace gtest2pdf::pdf {

enum class Font { Regular, Bold };  // Helvetica, Helvetica-Bold

struct Color {
    double r{0}, g{0}, b{0};
};

// Converts UTF-8 to the single-byte WinAnsi (Windows-1252) text the PDF fonts use.
// Characters outside that set become '?'; control characters become spaces.
[[nodiscard]] std::string encode(std::string_view utf8);

// Width of WinAnsi-encoded `text` in PDF points (Helvetica AFM metrics).
[[nodiscard]] double text_width(std::string_view encoded, Font font, double size);
// Advance width of one WinAnsi byte, in 1/1000 em.
[[nodiscard]] int glyph_width(unsigned char c, Font font);

class Page {
public:
    Page(double width, double height) : width_(width), height_(height) {}

    [[nodiscard]] double width() const { return width_; }
    [[nodiscard]] double height() const { return height_; }
    [[nodiscard]] const std::string& content() const { return content_; }

    // Coordinates are in points, origin at the bottom-left corner of the page.
    void fill_rect(double x, double y, double w, double h, Color fill);
    void stroke_rect(double x, double y, double w, double h, Color stroke, double line_width);
    // `encoded` must come from encode(); (x, y) is the left end of the text baseline.
    void text(double x, double y, Font font, double size, Color color, std::string_view encoded);

private:
    double width_;
    double height_;
    std::string content_;
};

class Document {
public:
    Page& add_page(double width, double height);
    [[nodiscard]] std::size_t page_count() const { return pages_.size(); }
    [[nodiscard]] Page& page(std::size_t i) { return pages_[i]; }

    void set_title(std::string utf8) { title_ = encode(utf8); }
    void set_producer(std::string utf8) { producer_ = encode(utf8); }
    void set_creation_time(std::time_t t) { created_ = t; }

    // Complete file contents of a PDF-1.4 document.
    [[nodiscard]] std::string serialize() const;

private:
    std::deque<Page> pages_;  // deque: references returned by add_page() stay valid
    std::string title_;
    std::string producer_;
    std::time_t created_{0};
};

}  // namespace gtest2pdf::pdf
