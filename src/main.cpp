#include "cli.hpp"
#include "gtest_parser.hpp"
#include "pdf_writer.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

int main(int argc, char* argv[]) {
    using namespace gtest2pdf;

    const CliParseResult cli = parse_cli(argc, argv);
    if (!cli.ok) {
        std::cerr << "Error: " << cli.error_message << "\n\n" << build_help_text();
        return EXIT_FAILURE;
    }

    if (cli.options.show_help) {
        std::cout << build_help_text();
        return EXIT_SUCCESS;
    }

    if (cli.options.show_version) {
        std::cout << build_version_text();
        return EXIT_SUCCESS;
    }

    TestSuiteReport report;
    std::string source_label;

    if (cli.options.input_file.has_value() && !cli.options.read_from_stdin) {
        source_label = *cli.options.input_file;
        std::ifstream fin(*cli.options.input_file);
        if (!fin.is_open()) {
            std::cerr << "Googletest report could not be written: cannot open input file '"
                      << *cli.options.input_file << "' (" << std::strerror(errno) << ")\n";
            return EXIT_FAILURE;
        }
        report = parse_gtest_log(fin);
    } else {
        if (!cli.options.explicit_stdin && ::isatty(STDIN_FILENO) == 1) {
            std::cerr << "Googletest report could not be written: no input file specified and standard input is a terminal\n";
            return EXIT_FAILURE;
        }
        source_label = "stdin";
        report = parse_gtest_log(std::cin);
    }

    const std::string output_path = resolve_output_path(cli.options);

    PdfReportMetadata metadata;
    metadata.source_label = source_label;
    metadata.orientation = cli.options.orientation;
    metadata.comment = cli.options.comment;

    const PdfWriteResult write_res = write_gtest_pdf_report(output_path, report, metadata);
    if (!write_res.ok) {
        std::cerr << "Googletest report could not be written";
        if (!write_res.error_message.empty()) {
            std::cerr << ": " << write_res.error_message;
        }
        std::cerr << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "Googletest report written to: " << output_path << '\n';
    return EXIT_SUCCESS;
}
