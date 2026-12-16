#include "cli.hpp"
#include "gtest_parser.hpp"
#include "pdf_writer.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

[[nodiscard]] std::string read_file_bytes(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    assert(ifs.is_open());
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void write_file_bytes(const fs::path& p, const std::string& content) {
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    assert(ofs.is_open());
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.close();
}

[[nodiscard]] int run_shell(const std::string& cmd, std::string* stdout_out = nullptr, std::string* stderr_out = nullptr) {
    const fs::path tmp_dir = fs::temp_directory_path();
    const fs::path out_file = tmp_dir / "gtest2pdf_cmd_stdout.txt";
    const fs::path err_file = tmp_dir / "gtest2pdf_cmd_stderr.txt";

    const std::string full_cmd = cmd + " >" + out_file.string() + " 2>" + err_file.string();
    const int status = std::system(full_cmd.c_str());

    if (stdout_out) {
        *stdout_out = read_file_bytes(out_file);
    }
    if (stderr_out) {
        *stderr_out = read_file_bytes(err_file);
    }
    std::error_code ec;
    fs::remove(out_file, ec);
    fs::remove(err_file, ec);
    return status;
}

void verify_pdf_xref_and_structure(const std::string& pdf) {
    assert(pdf.starts_with("%PDF-1.4\n"));
    const std::size_t startxref_pos = pdf.rfind("startxref\n");
    assert(startxref_pos != std::string::npos);
    const std::size_t eof_pos = pdf.rfind("%%EOF\n");
    assert(eof_pos != std::string::npos);
    assert(eof_pos > startxref_pos);

    const std::size_t xref_offset = std::stoull(pdf.substr(startxref_pos + 10, eof_pos - (startxref_pos + 10)));
    assert(xref_offset < pdf.size());
    assert(pdf.compare(xref_offset, 5, "xref\n") == 0);

    // Verify every object offset points to "<id> 0 obj\n"
    std::istringstream iss(pdf.substr(xref_offset));
    std::string line;
    std::getline(iss, line);  // "xref"
    std::getline(iss, line);  // "0 N"
    std::size_t count = 0;
    {
        std::istringstream hdr(line);
        std::size_t start_id = 0;
        hdr >> start_id >> count;
        assert(start_id == 0 && count > 5);
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::getline(iss, line);
        assert(line.size() >= 18);
        if (i == 0) {
            assert(line.starts_with("0000000000 65535 f"));
        } else {
            const std::size_t obj_off = std::stoull(line.substr(0, 10));
            const std::string expected_prefix = std::to_string(i) + " 0 obj\n";
            assert(obj_off + expected_prefix.size() <= pdf.size());
            assert(pdf.compare(obj_off, expected_prefix.size(), expected_prefix) == 0);
        }
    }
}

void test_cli_parsing_and_output_resolution() {
    using namespace gtest2pdf;

    // 1. Positional file + flags
    {
        const char* argv[] = {
            "gtest2pdf", "suite.log", "--out", "custom.pdf", "--orientation", "landscape", "--comment", "Nightly run"
        };
        auto res = parse_cli(8, const_cast<char**>(argv));
        assert(res.ok);
        assert(res.options.input_file.has_value() && *res.options.input_file == "suite.log");
        assert(!res.options.read_from_stdin);
        assert(res.options.output_file.has_value() && *res.options.output_file == "custom.pdf");
        assert(res.options.orientation == Orientation::Landscape);
        assert(res.options.comment.has_value() && *res.options.comment == "Nightly run");
        assert(resolve_output_path(res.options) == "custom.pdf");
    }

    // 2. Output derivation and numeric collision indexing
    {
        const fs::path work = fs::temp_directory_path() / "gtest2pdf_collision_test";
        std::error_code ec;
        fs::remove_all(work, ec);
        fs::create_directories(work);

        const fs::path log_with_ext = work / "results.log";
        const fs::path log_no_ext = work / "raw_output";

        CliOptions opts1;
        opts1.input_file = log_with_ext.string();
        assert(resolve_output_path(opts1) == (work / "results.pdf").string());
        write_file_bytes(work / "results.pdf", "dummy");
        assert(resolve_output_path(opts1) == (work / "results_1.pdf").string());
        write_file_bytes(work / "results_1.pdf", "dummy");
        assert(resolve_output_path(opts1) == (work / "results_2.pdf").string());

        CliOptions opts2;
        opts2.input_file = log_no_ext.string();
        assert(resolve_output_path(opts2) == (work / "raw_output.pdf").string());

        fs::remove_all(work, ec);
    }

    // 3. Invalid orientation fails cleanly
    {
        const char* argv[] = {"gtest2pdf", "suite.log", "--orientation", "upside_down"};
        auto res = parse_cli(4, const_cast<char**>(argv));
        assert(!res.ok);
    }

    std::cout << "[PASS] test_cli_parsing_and_output_resolution\n";
}

void test_gtest_log_parser() {
    using namespace gtest2pdf;

    const std::string sample_log =
        "\x1b[0;32m[==========]\x1b[m Running 4 tests from 2 test suites.\n"
        "[----------] 2 tests from MathTest\n"
        "[ RUN      ] MathTest.Add\n"
        "\x1b[0;32m[       OK ]\x1b[m MathTest.Add (3 ms)\n"
        "[ RUN      ] MathTest.DivideByZero\n"
        "math_test.cpp:25: Failure\n"
        "Expected: 1, Actual: 0\n"
        "\x1b[0;31m[  FAILED  ]\x1b[m MathTest.DivideByZero (7 ms)\n"
        "[----------] 2 tests from StringTest\n"
        "[ RUN      ] StringTest.Concat\n"
        "[  SKIPPED ] StringTest.Concat (1 ms)\n"
        "[ RUN      ] Typed/0.Check  # TypeParam = int\n"
        "[       OK ] Typed/0.Check (4 ms)\n"
        "[==========] 4 tests from 2 test suites ran. (20 ms total)\n"
        "[  PASSED  ] 2 tests.\n"
        "[  SKIPPED ] 1 test, listed below:\n"
        "[  SKIPPED ] StringTest.Concat\n"
        "[  FAILED  ] 1 test, listed below:\n"
        "[  FAILED  ] MathTest.DivideByZero\n";

    const TestSuiteReport rep = parse_gtest_log_string(sample_log);
    assert(rep.tests.size() == 4);
    assert(rep.ok_count == 2);
    assert(rep.failed_count == 1);
    assert(rep.skipped_count == 1);
    assert(rep.has_suite_total_time);
    assert(rep.total_suite_time_ms == 20);

    assert(rep.tests[0].name == "MathTest.Add" && rep.tests[0].status == TestStatus::Ok && rep.tests[0].time_display == "3 ms");
    assert(rep.tests[1].name == "MathTest.DivideByZero" && rep.tests[1].status == TestStatus::Failed && rep.tests[1].time_display == "7 ms");
    assert(rep.tests[2].name == "StringTest.Concat" && rep.tests[2].status == TestStatus::Skipped && rep.tests[2].time_display == "1 ms");
    assert(rep.tests[3].name == "Typed/0.Check" && rep.tests[3].status == TestStatus::Ok && rep.tests[3].time_display == "4 ms");

    std::cout << "[PASS] test_gtest_log_parser\n";
}

void test_multipage_pdf_generation() {
    using namespace gtest2pdf;

    TestSuiteReport report;
    for (int i = 1; i <= 55; ++i) {
        TestCaseResult tc;
        tc.name = "LongSuiteName.TestCaseNumber_" + std::to_string(i);
        if (i % 10 == 0) {
            tc.status = TestStatus::Failed;
        } else if (i % 7 == 0) {
            tc.status = TestStatus::Skipped;
        } else {
            tc.status = TestStatus::Ok;
        }
        tc.duration_ms = i;
        tc.time_display = std::to_string(i) + " ms";
        report.tests.push_back(tc);
        if (tc.status == TestStatus::Ok) ++report.ok_count;
        else if (tc.status == TestStatus::Failed) ++report.failed_count;
        else ++report.skipped_count;
    }
    report.total_suite_time_ms = 1540;
    report.has_suite_total_time = true;

    const fs::path pdf_path = fs::temp_directory_path() / "gtest2pdf_multipage_test.pdf";
    PdfReportMetadata meta;
    meta.source_label = "ci_suite.log";
    meta.orientation = Orientation::Portrait;
    meta.comment = "Verified release candidate";
    meta.generated_timestamp_override = "2026-12-16 08:00:00";

    const PdfWriteResult res = write_gtest_pdf_report(pdf_path.string(), report, meta);
    assert(res.ok);
    assert(res.page_count >= 2);

    const std::string pdf = read_file_bytes(pdf_path);
    verify_pdf_xref_and_structure(pdf);

    assert(pdf.find("(Googletest Report) Tj") != std::string::npos);
    assert(pdf.find("(Source: ci_suite.log) Tj") != std::string::npos);
    assert(pdf.find("(Test Name) Tj") != std::string::npos);
    assert(pdf.find("(Test Result) Tj") != std::string::npos);
    assert(pdf.find("(Test Time) Tj") != std::string::npos);
    assert(pdf.find("(OK) Tj") != std::string::npos);
    assert(pdf.find("(Failed) Tj") != std::string::npos);
    assert(pdf.find("(Skipped) Tj") != std::string::npos);
    assert(pdf.find("Total tests: 55 \\(43 OK, 5 Failed, 7 Skipped\\) | Total test suite time: 1540 ms \\(1.540 s\\)") != std::string::npos);
    assert(pdf.find("Googletest Report Generated on: 2026-12-16 08:00:00") != std::string::npos);
    assert(pdf.find("Comment: Verified release candidate") != std::string::npos);

    for (std::size_t p = 1; p <= res.page_count; ++p) {
        const std::string footer = "page " + std::to_string(p) + " of " + std::to_string(res.page_count);
        assert(pdf.find(footer) != std::string::npos);
    }

    // Verify repeated header count matches page_count (every page has table rows here)
    std::size_t header_occurrences = 0;
    std::size_t pos = 0;
    while ((pos = pdf.find("(Test Name) Tj", pos)) != std::string::npos) {
        ++header_occurrences;
        pos += 14;
    }
    assert(header_occurrences == res.page_count);

    std::error_code ec;
    fs::remove(pdf_path, ec);
    std::cout << "[PASS] test_multipage_pdf_generation (pages=" << res.page_count << ")\n";
}

void test_cli_binary_e2e(const std::string& bin_path) {
    const fs::path work = fs::temp_directory_path() / "gtest2pdf_e2e_work";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);

    const fs::path log_file = work / "sample_run.log";
    const fs::path pipe_file = work / "other_pipe.log";
    write_file_bytes(
        log_file,
        "[==========] Running 2 tests from 1 test suite.\n"
        "[ RUN      ] Alpha.One\n"
        "[       OK ] Alpha.One (5 ms)\n"
        "[ RUN      ] Alpha.Two\n"
        "[  FAILED  ] Alpha.Two (10 ms)\n"
        "[==========] 2 tests from 1 test suite ran. (16 ms total)\n");

    write_file_bytes(
        pipe_file,
        "[==========] Running 1 test from 1 test suite.\n"
        "[ RUN      ] PipeOnly.Ignored\n"
        "[       OK ] PipeOnly.Ignored (1 ms)\n"
        "[==========] 1 test from 1 test suite ran. (1 ms total)\n");

    std::string out, err;

    // 1. --help and --version
    assert(run_shell(bin_path + " --help", &out, &err) == 0);
    assert(out.find("gtest2pdf") != std::string::npos && out.find("--orientation") != std::string::npos);

    assert(run_shell(bin_path + " --version", &out, &err) == 0);
    assert(out.find("3.0.0") != std::string::npos);

    // 2. Pipe ignored when input-log-file is provided; auto-derived output + collision suffix
    assert(run_shell("cat " + pipe_file.string() + " | " + bin_path + " " + log_file.string(), &out, &err) == 0);
    assert(out.find("Googletest report written to: " + (work / "sample_run.pdf").string()) != std::string::npos);
    const std::string pdf1 = read_file_bytes(work / "sample_run.pdf");
    verify_pdf_xref_and_structure(pdf1);
    assert(pdf1.find("Alpha.One") != std::string::npos);
    assert(pdf1.find("PipeOnly.Ignored") == std::string::npos);

    // Second run without --out must create sample_run_1.pdf
    assert(run_shell(bin_path + " " + log_file.string(), &out, &err) == 0);
    assert(out.find("Googletest report written to: " + (work / "sample_run_1.pdf").string()) != std::string::npos);
    assert(fs::exists(work / "sample_run_1.pdf"));

    // 3. Stdin via pipe with landscape + comment
    const fs::path landscape_pdf = work / "landscape_out.pdf";
    assert(run_shell(
               "cat " + pipe_file.string() + " | " + bin_path +
                   " --out " + landscape_pdf.string() +
                   " --orientation landscape --comment \"Piped suite\"",
               &out,
               &err) == 0);
    const std::string pdf_land = read_file_bytes(landscape_pdf);
    verify_pdf_xref_and_structure(pdf_land);
    assert(pdf_land.find("/MediaBox [0 0 841.89 595.28]") != std::string::npos);
    assert(pdf_land.find("(Source: stdin) Tj") != std::string::npos);
    assert(pdf_land.find("(PipeOnly.Ignored) Tj") != std::string::npos);
    assert(pdf_land.find("(Comment: Piped suite) Tj") != std::string::npos);

    // 4. Error when output file cannot be written
    const int fail_code = run_shell(
        bin_path + " " + log_file.string() + " --out " + (work / "nonexistent_subdir" / "fail.pdf").string(),
        &out,
        &err);
    assert(fail_code != 0);
    assert(err.find("Googletest report could not be written") != std::string::npos);

    fs::remove_all(work, ec);
    std::cout << "[PASS] test_cli_binary_e2e\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    assert(argc >= 2 && "Pass path to gtest2pdf binary as argv[1]");
    test_cli_parsing_and_output_resolution();
    test_gtest_log_parser();
    test_multipage_pdf_generation();
    test_cli_binary_e2e(argv[1]);
    std::cout << "All gtest2pdf tests passed.\n";
    return 0;
}
