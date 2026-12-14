// pdf.cpp - minimal PDF 1.4 writer.
//
// File layout produced (object numbers are fixed so the xref is trivial):
//   1 Catalog   2 Pages   3 Helvetica   4 Helvetica-Bold   5 Info
//   then, for page i (0-based):  6+2i = Page,  7+2i = its content stream
#include "pdf.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <vector>

namespace gtest2pdf::pdf {

namespace {

// Helvetica / Helvetica-Bold advance widths for ASCII 32..126 (Adobe core-14 AFM, 1/1000 em).
constexpr std::array<std::uint16_t, 95> kRegularWidths{
    //  sp   !   "    #    $    %    &    '    (    )    *    +    ,    -    .    /
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,
    // 0..9
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,
    //  :    ;    <    =    >    ?    @
    278, 278, 584, 584, 584, 556, 1015,
    //  A    B    C    D    E    F    G    H    I    J    K    L    M
    667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833,
    //  N    O    P    Q    R    S    T    U    V    W    X    Y    Z
    722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611,
    //  [    \    ]    ^    _    `
    278, 278, 278, 469, 556, 333,
    //  a    b    c    d    e    f    g    h    i    j    k    l    m
    556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833,
    //  n    o    p    q    r    s    t    u    v    w    x    y    z
    556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500,
    //  {    |    }    ~
    334, 260, 334, 584};

constexpr std::array<std::uint16_t, 95> kBoldWidths{
    278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278,
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,
    333, 333, 584, 584, 584, 611, 975,
    722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833,
    722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611,
    333, 278, 333, 584, 556, 333,
    556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889,
    611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500,
    389, 280, 389, 584};

std::string num(double v) {
    return std::format("{:.2f}", v);  // locale independent
}

std::string color_ops(Color c) {
    return std::format("{:.3f} {:.3f} {:.3f}", c.r, c.g, c.b);
}

// Escapes a WinAnsi byte string for use inside a PDF literal string "( ... )".
std::string literal(std::string_view encoded) {
    std::string out = "(";
    for (const char ch : encoded) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '(' || c == ')' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 32 || c > 126) {
            out += std::format("\\{:03o}", static_cast<unsigned>(c));
        } else {
            out += ch;
        }
    }
    out += ')';
    return out;
}

// PDF date string: D:YYYYMMDDHHmmSS+HH'mm'
std::string pdf_date(std::time_t t) {
    std::tm tm{};
    localtime_r(&t, &tm);
    const long off = tm.tm_gmtoff;
    const long abs_off = off < 0 ? -off : off;
    return std::format("D:{:04}{:02}{:02}{:02}{:02}{:02}{}{:02}'{:02}'", tm.tm_year + 1900, tm.tm_mon + 1,
                       tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, off < 0 ? '-' : '+', abs_off / 3600,
                       (abs_off % 3600) / 60);
}

char32_t decode_error() { return U'?'; }

// Maps a Unicode code point to its Windows-1252 byte ('?' when there is none).
char to_winansi(char32_t cp) {
    if (cp < 32 || cp == 127) return ' ';
    if (cp < 127) return static_cast<char>(cp);
    if (cp >= 160 && cp <= 255) return static_cast<char>(cp);
    switch (cp) {
        case 0x20AC: return static_cast<char>(0x80);  // euro
        case 0x2026: return static_cast<char>(0x85);  // ellipsis
        case 0x2018: return static_cast<char>(0x91);
        case 0x2019: return static_cast<char>(0x92);
        case 0x201C: return static_cast<char>(0x93);
        case 0x201D: return static_cast<char>(0x94);
        case 0x2022: return static_cast<char>(0x95);  // bullet
        case 0x2013: return static_cast<char>(0x96);  // en dash
        case 0x2014: return static_cast<char>(0x97);  // em dash
        default: return '?';
    }
}

}  // namespace

std::string encode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0;
        std::size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F, len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F, len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07, len = 4;
        } else {
            out += to_winansi(decode_error());
            ++i;
            continue;
        }
        bool ok = i + len <= s.size();
        for (std::size_t k = 1; ok && k < len; ++k) {
            const auto cc = static_cast<unsigned char>(s[i + k]);
            ok = (cc & 0xC0) == 0x80;
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) {  // malformed or truncated sequence: replace one byte and resync
            out += to_winansi(decode_error());
            ++i;
            continue;
        }
        out += to_winansi(cp);
        i += len;
    }
    return out;
}

int glyph_width(unsigned char c, Font font) {
    if (c >= 32 && c <= 126) {
        return font == Font::Bold ? kBoldWidths[c - 32] : kRegularWidths[c - 32];
    }
    return 556;  // approximation for the Latin-1 / WinAnsi extras
}

double text_width(std::string_view encoded, Font font, double size) {
    long units = 0;
    for (const char ch : encoded) units += glyph_width(static_cast<unsigned char>(ch), font);
    return static_cast<double>(units) * size / 1000.0;
}

void Page::fill_rect(double x, double y, double w, double h, Color fill) {
    content_ += std::format("{} rg\n{} {} {} {} re f\n", color_ops(fill), num(x), num(y), num(w), num(h));
}

void Page::stroke_rect(double x, double y, double w, double h, Color stroke, double line_width) {
    content_ += std::format("{} w\n{} RG\n{} {} {} {} re S\n", num(line_width), color_ops(stroke), num(x),
                            num(y), num(w), num(h));
}

void Page::text(double x, double y, Font font, double size, Color color, std::string_view encoded) {
    content_ += std::format("BT\n{} rg\n/{} {} Tf\n{} {} Td\n{} Tj\nET\n", color_ops(color),
                            font == Font::Bold ? "F2" : "F1", num(size), num(x), num(y), literal(encoded));
}

Page& Document::add_page(double width, double height) {
    pages_.emplace_back(width, height);
    return pages_.back();
}

std::string Document::serialize() const {
    std::string out;
    std::vector<std::size_t> offsets;  // offsets[n-1] = byte offset of object n

    const auto begin_object = [&] {
        offsets.push_back(out.size());
        out += std::format("{} 0 obj\n", offsets.size());
    };
    const auto end_object = [&] { out += "endobj\n"; };

    out += "%PDF-1.4\n";
    out += "%\xE2\xE3\xCF\xD3\n";  // binary marker: tells transfer tools this is a binary file

    // 1: catalog
    begin_object();
    out += "<< /Type /Catalog /Pages 2 0 R >>\n";
    end_object();

    // 2: page tree
    begin_object();
    out += "<< /Type /Pages /Kids [";
    for (std::size_t i = 0; i < pages_.size(); ++i) out += std::format("{} 0 R ", 6 + 2 * i);
    out += std::format("] /Count {} >>\n", pages_.size());
    end_object();

    // 3, 4: the two standard fonts (no embedding needed for the base-14 fonts)
    begin_object();
    out += "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>\n";
    end_object();
    begin_object();
    out += "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>\n";
    end_object();

    // 5: document information
    begin_object();
    out += "<< ";
    if (!title_.empty()) out += "/Title " + literal(title_) + " ";
    if (!producer_.empty()) out += "/Producer " + literal(producer_) + " /Creator " + literal(producer_) + " ";
    if (created_ != 0) out += "/CreationDate " + literal(pdf_date(created_)) + " ";
    out += ">>\n";
    end_object();

    // 6...: pages and their content streams
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        const Page& p = pages_[i];
        begin_object();
        out += std::format(
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {} {}] "
            "/Resources << /Font << /F1 3 0 R /F2 4 0 R >> /ProcSet [/PDF /Text] >> "
            "/Contents {} 0 R >>\n",
            num(p.width()), num(p.height()), 7 + 2 * i);
        end_object();

        begin_object();
        out += std::format("<< /Length {} >>\nstream\n", p.content().size());
        out += p.content();
        out += "endstream\n";
        end_object();
    }

    // cross-reference table: every entry is exactly 20 bytes
    const std::size_t xref_pos = out.size();
    out += std::format("xref\n0 {}\n", offsets.size() + 1);
    out += "0000000000 65535 f \n";
    for (const std::size_t off : offsets) out += std::format("{:010} 00000 n \n", off);
    out += std::format("trailer\n<< /Size {} /Root 1 0 R /Info 5 0 R >>\nstartxref\n{}\n%%EOF\n",
                       offsets.size() + 1, xref_pos);
    return out;
}

}  // namespace gtest2pdf::pdf
