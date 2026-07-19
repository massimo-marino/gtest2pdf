// gtest2pdf.cpp
//
// Reads the console output produced by a GoogleTest binary run and generates
// a PDF report containing a table with: test name, test result (OK/Failed)
// and test time, followed by the total suite run time and a generation
// timestamp. An optional trailing comment may be appended after that line.
//
// This program writes a minimal-but-valid PDF by hand (no external PDF
// library dependency), using only the standard 14 PDF fonts (Helvetica /
// Helvetica-Bold), so it has no third-party build dependencies beyond a
// C++20 compiler and standard library.
//
// Usage:
//   gtest2pdf <input_log_file> [output_pdf_file] [comment]
//
// main.cpp
//
#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Data model
// ---------------------------------------------------------------------------

struct TestResult {
    std::string name;    // e.g. "Suite.TestName"
    std::string result;  // "OK" or "Failed"
    std::string time_ms; // e.g. "12 ms" (raw text kept as-is)
};

struct ParsedSuite {
    std::vector<TestResult> tests;
    std::string total_time; // e.g. "123 ms" (empty if not found)
};

// ---------------------------------------------------------------------------
// Parsing of googletest textual output
// ---------------------------------------------------------------------------
//
// Typical relevant lines look like:
//   [       OK ] Suite.TestName (3 ms)
//   [  FAILED  ] Suite.TestName (1 ms)
//   [==========] 12 tests from 3 test suites ran. (57 ms total)
//
// Note that googletest also prints a failure summary at the end such as:
//   [  FAILED  ] Suite.TestName
// without a "(N ms)" suffix; those lines are intentionally NOT matched
// because they lack the timing information (they are a summary, not a
// per-test run result).

static ParsedSuite parseGtestOutput(const std::string &text) {
    ParsedSuite suite;

    static const std::regex resultLineRe(
        R"(\[\s*(OK|FAILED)\s*\]\s+(\S+)\s*\((\d+)\s*ms\))");

    static const std::regex totalLineRe(
        R"(\[==========\][^\r\n]*ran\.[^\r\n]*\((\d+)\s*ms total\))");

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        std::smatch m;
        if (std::regex_search(line, m, resultLineRe)) {
            TestResult t;
            t.name = m[2].str();
            t.result = (m[1].str() == "OK") ? "OK" : "Failed";
            t.time_ms = m[3].str() + " ms";
            suite.tests.push_back(std::move(t));
            continue;
        }
        if (std::regex_search(line, m, totalLineRe)) {
            suite.total_time = m[1].str() + " ms";
        }
    }

    return suite;
}

// ---------------------------------------------------------------------------
// Minimal PDF writer
// ---------------------------------------------------------------------------
//
// Produces a valid, uncompressed PDF using only standard fonts. Supports
// simple left-aligned text placement and straight lines, plus automatic
// pagination driven by the caller.

class PdfWriter {
public:
    PdfWriter(double pageWidth = 612.0, double pageHeight = 792.0)
        : pageWidth_(pageWidth), pageHeight_(pageHeight) {}

    // Starts a new page; must be called before drawing on it.
    void beginPage() {
        pages_.push_back({});
        currentStream() << "";
    }

    // Draws a line of text at (x, y) in PDF user space (origin bottom-left).
    // Color components are in the 0.0-1.0 range; default is black.
    void drawText(double x, double y, double size, const std::string &font,
                  const std::string &text, double r = 0.0, double g = 0.0,
                  double b = 0.0) {
        std::ostringstream &s = currentStream();
        s << r << " " << g << " " << b << " rg\n";
        s << "BT /" << font << " " << size << " Tf " << x << " " << y
          << " Td (" << escape(text) << ") Tj ET\n";
        // Reset fill color to black so subsequent unrelated drawing (e.g.
        // any future fills) doesn't inherit this color.
        s << "0 0 0 rg\n";
    }

    // Draws a straight line from (x1,y1) to (x2,y2) with the given width.
    void drawLine(double x1, double y1, double x2, double y2,
                  double width = 0.75) {
        std::ostringstream &s = currentStream();
        s << width << " w " << x1 << " " << y1 << " m " << x2 << " " << y2
          << " l S\n";
    }

    double pageWidth() const { return pageWidth_; }
    double pageHeight() const { return pageHeight_; }
    size_t pageCount() const { return pages_.size(); }

    // Serializes the whole document to a PDF byte stream and writes it out.
    void save(const std::string &path) const {
        std::vector<std::string> objects; // object bodies, 1-indexed by position+1

        // Object 1: Catalog, Object 2: Pages, Object 3/4: fonts.
        objects.push_back("<< /Type /Catalog /Pages 2 0 R >>");

        std::ostringstream kids;
        kids << "[ ";
        int firstPageObjId = 5; // pages start at object id 5 (see loop below)
        for (size_t i = 0; i < pages_.size(); ++i) {
            int pageObjId = firstPageObjId + static_cast<int>(i) * 2;
            kids << pageObjId << " 0 R ";
        }
        kids << "]";

        std::ostringstream pagesObj;
        pagesObj << "<< /Type /Pages /Kids " << kids.str() << " /Count "
                  << pages_.size() << " >>";
        objects.push_back(pagesObj.str());

        objects.push_back(
            "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
        objects.push_back(
            "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >>");

        // Page + content stream object pairs.
        for (size_t i = 0; i < pages_.size(); ++i) {
            int pageObjId = firstPageObjId + static_cast<int>(i) * 2;
            int contentObjId = pageObjId + 1;

            std::ostringstream pageObj;
            pageObj << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                    << pageWidth_ << " " << pageHeight_
                    << "] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> "
                       "/Contents "
                    << contentObjId << " 0 R >>";
            objects.push_back(pageObj.str());

            const std::string &content = pages_[i].str();
            std::ostringstream contentObj;
            contentObj << "<< /Length " << content.size() << " >>\nstream\n"
                       << content << "endstream";
            objects.push_back(contentObj.str());
        }

        // Serialize with xref table.
        std::ostringstream out;
        out << "%PDF-1.4\n";
        std::vector<size_t> offsets(objects.size() + 1, 0);
        for (size_t i = 0; i < objects.size(); ++i) {
            offsets[i + 1] = out.str().size();
            out << (i + 1) << " 0 obj\n" << objects[i] << "\nendobj\n";
        }

        size_t xrefOffset = out.str().size();
        out << "xref\n0 " << (objects.size() + 1) << "\n";
        out << "0000000000 65535 f \n";
        for (size_t i = 1; i <= objects.size(); ++i) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
            out << buf;
        }
        out << "trailer\n<< /Size " << (objects.size() + 1)
            << " /Root 1 0 R >>\n";
        out << "startxref\n" << xrefOffset << "\n%%EOF";

        std::ofstream ofs(path, std::ios::binary);
        ofs << out.str();
    }

private:
    std::ostringstream &currentStream() { return pages_.back(); }

    static std::string escape(const std::string &in) {
        std::string out;
        out.reserve(in.size());
        for (char c : in) {
            if (c == '(' || c == ')' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    }

    double pageWidth_;
    double pageHeight_;
    std::vector<std::ostringstream> pages_;
};

// ---------------------------------------------------------------------------
// Report layout
// ---------------------------------------------------------------------------

namespace layout {
constexpr double kMarginLeft = 50.0;
constexpr double kMarginRight = 50.0;
constexpr double kMarginTop = 50.0;
constexpr double kMarginBottom = 60.0;
constexpr double kRowHeight = 18.0;
constexpr double kHeaderFontSize = 10.0;
constexpr double kRowFontSize = 9.0;
constexpr double kTitleFontSize = 16.0;

// Column boundaries (x positions), relative to left margin.
constexpr double kColName = kMarginLeft;
constexpr double kColResult = kMarginLeft + 300.0;
constexpr double kColTime = kMarginLeft + 400.0;
constexpr double kColEnd = kMarginLeft + 500.0;

// x-positions of the table's vertical grid lines. Each sits a few points to
// the left of its column's text (so the text isn't flush against the rule).
constexpr double kGridLeft = kColName - 4.0;
constexpr double kGridBeforeResult = kColResult - 8.0;
constexpr double kGridBeforeTime = kColTime - 8.0;
constexpr double kGridRight = kColEnd;
} // namespace layout

static std::string currentTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmv{};
    localtime_r(&t, &tmv);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%d-%b-%Y %H:%M:%S", &tmv);
    return std::string(buf);
}

// Computes how far below a row's top y-coordinate a text baseline must sit
// to be vertically centered inside that row (height rowHeight).
//
// A baseline doesn't sit at a glyph's visual center: it sits capHeight above
// the bottom of a descender. The offset from baseline to visual center is
// therefore (capHeight - descent) / 2. Helvetica and Helvetica-Bold (the
// only fonts this program uses - see F1/F2 above) share the same published
// Adobe AFM metrics: capHeight = 718/1000 em, descent = 207/1000 em.
static double centerBaselineOffset(double rowHeight, double fontSize) {
    constexpr double kHelveticaCapHeight = 0.718;
    constexpr double kHelveticaDescent = 0.207;
    constexpr double kBaselineToVisualCenter =
        (kHelveticaCapHeight - kHelveticaDescent) / 2.0;
    return rowHeight / 2.0 + kBaselineToVisualCenter * fontSize;
}

// Draws the table header (column titles) at the given row-top y.
static void drawTableHeader(PdfWriter &pdf, double y) {
    using namespace layout;
    double textY = y - centerBaselineOffset(kRowHeight, kHeaderFontSize);
    pdf.drawText(kColName, textY, kHeaderFontSize, "F2", "Test Name");
    pdf.drawText(kColResult, textY, kHeaderFontSize, "F2", "Test Result");
    pdf.drawText(kColTime, textY, kHeaderFontSize, "F2", "Test Time");
}

// Wraps text to fit within maxChars per line (simple char-count wrap).
static std::vector<std::string> wrapText(const std::string &text,
                                          size_t maxChars) {
    std::vector<std::string> lines;
    if (text.size() <= maxChars) {
        lines.push_back(text);
        return lines;
    }
    size_t pos = 0;
    while (pos < text.size()) {
        lines.push_back(text.substr(pos, maxChars));
        pos += maxChars;
    }
    return lines;
}

static void generatePdfReport(const std::string &outputPath,
                               const ParsedSuite &suite,
                               const std::optional<std::string> &comment) {
    using namespace layout;

    PdfWriter pdf;
    double pageTop = pdf.pageHeight() - kMarginTop;
    double pageBottom = kMarginBottom;

    pdf.beginPage();
    double y = pageTop;

    pdf.drawText(kMarginLeft, y, kTitleFontSize, "F2", "GoogleTest Report");
    y -= 30.0;

    double tableTop = 0.0;
    std::vector<double> hLines; // horizontal rule y-positions on current page

    // Draws the header at startY and sets up tableTop / y / hLines for the
    // rows that follow. Used both for the first page (startY = below the
    // title) and for every subsequent page created by a row overflowing
    // (startY = pageTop, since those pages have no title).
    auto startTablePage = [&](double startY) {
        y = startY;
        tableTop = y;
        drawTableHeader(pdf, y);
        y -= kRowHeight;
        hLines = {tableTop, y};
    };

    startTablePage(y);

    auto closeTableGridForPage = [&](double bottomY) {
        // Vertical lines spanning from tableTop down to bottomY.
        pdf.drawLine(kGridLeft, tableTop, kGridLeft, bottomY);
        pdf.drawLine(kGridBeforeResult, tableTop, kGridBeforeResult, bottomY);
        pdf.drawLine(kGridBeforeTime, tableTop, kGridBeforeTime, bottomY);
        pdf.drawLine(kGridRight, tableTop, kGridRight, bottomY);
        // Horizontal lines.
        for (double hy : hLines) {
            pdf.drawLine(kGridLeft, hy, kGridRight, hy);
        }
    };

    for (const auto &t : suite.tests) {
        // Estimate wrapped lines needed for the name column (~48 chars fit).
        auto nameLines = wrapText(t.name, 48);
        double rowHeight = kRowHeight * nameLines.size();

        if (y - rowHeight < pageBottom) {
            // Close current page's table grid, start a new page.
            closeTableGridForPage(y);
            pdf.beginPage();
            startTablePage(pageTop);
        }

        double nameTextY = y - centerBaselineOffset(kRowHeight, kRowFontSize);
        for (size_t i = 0; i < nameLines.size(); ++i) {
            pdf.drawText(kColName, nameTextY - static_cast<double>(i) * kRowHeight,
                         kRowFontSize, "F1", nameLines[i]);
        }
        // Vertically center single-line entries (Result, Time) within the
        // full row height, which may span multiple wrapped name lines.
        double centerTextY = y - centerBaselineOffset(rowHeight, kRowFontSize);
        // Color the result: green for OK, red for Failed.
        if (t.result == "OK") {
            pdf.drawText(kColResult, centerTextY, kRowFontSize, "F1", t.result,
                         0.0, 0.55, 0.0);
        } else {
            pdf.drawText(kColResult, centerTextY, kRowFontSize, "F1", t.result,
                         0.75, 0.0, 0.0);
        }
        pdf.drawText(kColTime, centerTextY, kRowFontSize, "F1", t.time_ms);

        y -= rowHeight;
        hLines.push_back(y);
    }

    closeTableGridForPage(y);

    // Footer: total time + generation timestamp.
    if (y - 30.0 < pageBottom) {
        pdf.beginPage();
        y = pageTop;
    } else {
        y -= 20.0;
    }

    std::string totalTimeLine = "Total suite run time: " +
        (suite.total_time.empty() ? std::string("N/A") : suite.total_time);
    pdf.drawText(kMarginLeft, y, kRowFontSize + 1, "F2", totalTimeLine);
    y -= 16.0;

    std::string generatedLine = "Googletest Report Generated on: " + currentTimestamp();
    pdf.drawText(kMarginLeft, y, kRowFontSize + 1, "F2", generatedLine);
    y -= 16.0;

    if (comment.has_value() && !comment->empty()) {
        if (y - 16.0 < pageBottom) {
            pdf.beginPage();
            y = pageTop;
        }
        pdf.drawText(kMarginLeft, y, kRowFontSize + 1, "F1", *comment);
    }

    pdf.save(outputPath);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

static void printUsage(const char *argv0) {
    std::cerr << "Usage: " << argv0
              << " <gtest_output_file> [output_pdf_file] [comment]\n"
              << "       " << argv0 << " <gtest_output_file> [comment]\n";
}

// True if `arg` looks like a path ending in ".pdf" (case-insensitive).
static bool looksLikePdfPath(const std::string &arg) {
    if (arg.size() < 4) return false;
    std::string ext = arg.substr(arg.size() - 4);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                    [](unsigned char c) { return std::tolower(c); });
    return ext == ".pdf";
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) {
        printUsage(argv[0]);
        return 1;
    }

    fs::path inputPath(argv[1]);
    std::optional<fs::path> explicitOutputPath;
    std::optional<std::string> comment;

    // Remaining positional arguments after the (required) input file.
    std::vector<std::string> rest(argv + 2, argv + argc);

    if (rest.size() == 1) {
        // Either "<input> <output.pdf>" or "<input> <comment>".
        if (looksLikePdfPath(rest[0])) {
            explicitOutputPath = fs::path(rest[0]);
        } else {
            comment = rest[0];
        }
    } else if (rest.size() == 2) {
        // "<input> <output_pdf> <comment>" (output file is positional #2).
        explicitOutputPath = fs::path(rest[0]);
        comment = rest[1];
    }

    std::ifstream ifs(inputPath, std::ios::binary);
    if (!ifs) {
        std::cerr << "Error: cannot open input file: " << inputPath << "\n";
        return 1;
    }

    std::ostringstream buf;
    buf << ifs.rdbuf();
    std::string content = buf.str();

    ParsedSuite suite = parseGtestOutput(content);
    if (suite.tests.empty()) {
        std::cerr << "Warning: no googletest result lines found in input "
                     "file. The PDF will contain an empty table.\n";
    }

    fs::path outputPath;
    if (explicitOutputPath.has_value()) {
        outputPath = *explicitOutputPath;
    } else {
        outputPath = inputPath;
        outputPath.replace_extension(".pdf");
        if (outputPath == inputPath) {
            outputPath = fs::path(inputPath.string() + ".pdf");
        }
    }

    generatePdfReport(outputPath.string(), suite, comment);

    std::cout << "PDF report written to: " << outputPath.string() << "\n";
    return 0;
}

