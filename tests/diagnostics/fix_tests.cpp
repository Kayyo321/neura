// Tests of the fix-it machinery that need the compiler's commands: lowering
// going on after a retired form (report_retired_form), and what `neura
// check --fix` does with what it reports. The commands run in this process
// through the same driver as `neura`, so the program finds the standard
// library beside this executable in the build directory.
//
// No language rule is retired yet, so a test probe stands for one
// (set_lowering_probe_for_testing): every use of the name `retired_value`
// is reported as a retired form whose machine-applicable fix writes
// `current_value`, and lowering goes on with the old meaning.
//
// Usage: neura_fix_tests <retired>

#include "cli/commands.hpp"
#include "cli/driver.hpp"
#include "cli/source_loader.hpp"
#include "cli/tool.hpp"
#include "neura-ir/ir.hpp"
#include "parser/syntax.hpp"
#include "util/diagnostic.hpp"
#include "util/source_map.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool condition, const std::string& what, int line) {
    if (condition) return;
    ++failures;
    std::cout << "FAIL line " << line << ": " << what << '\n';
}

#define CHECK(condition) check((condition), #condition, __LINE__)

constexpr std::string_view retired_message = "retired test form 'retired_value'";

void probe(const neura::Expr& expr) {
    if (expr.kind != neura::Expr::Kind::Name || expr.text != "retired_value") return;
    neura::report_retired_form(
        // The code is any code: the probe is not a language rule.
        neura::Diagnostic(expr.span, std::string(retired_message)).with_code("E0201")
            .suggest("write 'current_value'", expr.span, "current_value", neura::Applicability::MachineApplicable));
}

// Four uses of `retired_value`: an argument of an overloaded call (ranked
// speculatively, then lowered again), an argument of a generic call, a
// closure body passed to an overloaded call (lowered for each candidate),
// and a plain operand.
constexpr std::string_view program = R"(let program = import:Std.Program;

let pick = func(a: int) -> int => a
    or func(a: string) -> int => 0;
let identity = func<T>(value: T) -> T => value;
let apply = func(f: func(int) -> int) -> int => f(1)
    or func(f: func(int, int) -> int) -> int => f(1, 2);

let Main = module:program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {
        let retired_value = 2;
        let current_value = 2;
        let a = pick(retired_value);
        let b = identity(retired_value);
        let c = apply(func(x) => x + retired_value);
        if (a + b + c + retired_value == current_value) { return program.ExitCode.Ok; }
        AFTER
        return program.ExitCode.Ok;
    };
);
)";

std::string source(std::string_view after) {
    std::string text(program);
    text.replace(text.find("AFTER"), 5, after);
    return text;
}

struct Result {
    int status;
    std::string err;
};

Result run(std::vector<std::string> arguments, neura::cli::OptionsCommand command) {
    std::ostringstream captured;
    auto* previous = std::cerr.rdbuf(captured.rdbuf());
    arguments.insert(arguments.begin(), "neura");
    const int status = neura::cli::sdk_options_main(std::move(arguments), command);
    std::cerr.rdbuf(previous);
    neura::SourceMap::global().clear();
    return {status, captured.str()};
}

std::size_t count(const std::string& text, std::string_view what) {
    std::size_t found = 0;
    for (auto at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++found;
    return found;
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

int retired_suite(const fs::path& directory, const fs::path& library) {
    neura::set_lowering_probe_for_testing(probe);
    const auto file = directory / "retired.nra";
    write(file, source(""));
    const auto name = file.string();

    // One run reports every site, each once, although the overloaded call
    // and the closure lower their operands more than once.
    const auto checked = run({"check", "--color=never", name}, neura::cli::check);
    CHECK(checked.status == 1);
    CHECK(count(checked.err, retired_message) == 4);
    for (const auto* line : {":13:", ":14:", ":15:", ":16:"}) CHECK(count(checked.err, std::string("retired.nra") + line) == 1);

    // A build with a retired form fails and writes no artifact.
    const auto image = directory / "retired.nvr";
    const auto built = run({"build", name, "-o", image.string()}, neura::cli::build);
    CHECK(built.status == 1 && count(built.err, retired_message) == 4 && !fs::exists(image));
    const auto nir = directory / "retired.nir";
    const auto emitted = run({"emit-ir", name, "-o", nir.string()}, neura::cli::emit_ir);
    CHECK(emitted.status == 1 && count(emitted.err, retired_message) == 4 && !fs::exists(nir));
    const auto native = directory / "retired-native";
    const auto packaged = run({"build", "--native", name, "-o", native.string()}, neura::cli::build);
    CHECK(packaged.status == 1 && count(packaged.err, retired_message) == 4 && !fs::exists(native));

    // Lowering itself throws: no program exists for optimization or
    // conversion to run on.
    {
        neura::DiagnosticSink sink;
        const neura::DiagnosticSinkScope scope(sink);
        bool thrown = false;
        try {
            (void)neura::lower_sources({fs::canonical(file)}, {directory}, library);
        } catch (const neura::Diagnostic& error) {
            thrown = std::string_view(error.what()) == retired_message && error.following().size() == 3;
        }
        CHECK(thrown);
        CHECK(sink.size() == 0);
        neura::SourceMap::global().clear();
    }
    // With no sink installed, the first site stops lowering, as any error.
    {
        bool first_only = false;
        try {
            (void)neura::lower_sources({fs::canonical(file)}, {directory}, library);
        } catch (const neura::Diagnostic& error) {
            first_only = std::string_view(error.what()) == retired_message && error.following().empty();
        }
        CHECK(first_only);
        neura::SourceMap::global().clear();
    }

    // An ordinary error after the retired forms is still reported, once,
    // and so is each retired form.
    write(file, source("let wrong: int = \"text\";"));
    const auto mixed = run({"check", "--color=never", name}, neura::cli::check);
    CHECK(mixed.status == 1);
    CHECK(count(mixed.err, retired_message) == 4);
    CHECK(count(mixed.err, "retired.nra:17:") == 1);

    // check --fix applies every site's fix in one round and the result checks.
    write(file, source(""));
    const auto fixed = run({"check", "--fix", name}, neura::cli::check);
    CHECK(fixed.status == 0);
    CHECK(count(fixed.err, "applied 4 edits to 1 file") == 1);
    const auto text = read(file);
    CHECK(count(text, "retired_value") == 1 && count(text, "current_value") == 6);

    neura::set_lowering_probe_for_testing(nullptr);
    return failures;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: neura_fix_tests <retired>\n";
        return 2;
    }
    const std::string_view suite = argv[1];
    const auto directory = fs::temp_directory_path() / ("neura-fix-tests-" + std::string(suite));
    fs::remove_all(directory);
    fs::create_directories(directory);
    int result;
    const auto library = neura::cli::standard_library(neura::tool::executable_path(argv[0]));
    if (suite == "retired") result = retired_suite(fs::canonical(directory), library);
    else {
        std::cerr << "unknown suite " << suite << '\n';
        return 2;
    }
    fs::remove_all(directory);
    if (result == 0) std::cout << "ok " << suite << '\n';
    return result == 0 ? 0 : 1;
}
