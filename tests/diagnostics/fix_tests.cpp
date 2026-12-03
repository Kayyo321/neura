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
// Usage: neura_fix_tests <retired|choose|library|report|options>

#include "cli/commands.hpp"
#include "cli/driver.hpp"
#include "cli/fix.hpp"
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
    std::string out;
};

// Runs a command as `neura` would, with `input` on standard input.
Result run(std::vector<std::string> arguments, neura::cli::OptionsCommand command, const std::string& input = {}) {
    std::ostringstream captured;
    std::ostringstream printed;
    std::istringstream given(input);
    auto* previous = std::cerr.rdbuf(captured.rdbuf());
    auto* previous_out = std::cout.rdbuf(printed.rdbuf());
    auto* previous_in = std::cin.rdbuf(given.rdbuf());
    arguments.insert(arguments.begin(), "neura");
    const int status = neura::cli::sdk_options_main(std::move(arguments), command);
    std::cerr.rdbuf(previous);
    std::cout.rdbuf(previous_out);
    std::cin.rdbuf(previous_in);
    neura::SourceMap::global().clear();
    return {status, captured.str(), printed.str()};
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


neura::Span at(std::string file, std::size_t offset, std::size_t length) {
    return {std::move(file), 1, offset + 1, offset, length};
}

neura::cli::fix::Candidate candidate(std::string code, std::vector<neura::DiagnosticEdit> edits) {
    return {std::move(code), {"fix", std::move(edits), neura::Applicability::MachineApplicable}};
}

// A round takes whole suggestions that do not conflict, in file and offset
// order, and leaves the rest for the next round.
int choose_suite() {
    using neura::cli::fix::choose;
    using neura::cli::fix::conflicts;
    CHECK(conflicts({at("f", 1, 3), "x"}, {at("f", 2, 3), "y"}));
    CHECK(!conflicts({at("f", 1, 3), "x"}, {at("f", 4, 1), "y"}));
    CHECK(!conflicts({at("f", 1, 3), "x"}, {at("g", 1, 3), "y"}));
    CHECK(!conflicts({at("f", 1, 3), "x"}, {at("f", 1, 3), "x"}));
    CHECK(conflicts({at("f", 2, 0), "x"}, {at("f", 2, 0), "y"}));
    CHECK(!conflicts({at("f", 2, 0), "x"}, {at("f", 2, 0), "x"}));
    CHECK(conflicts({at("f", 2, 0), "x"}, {at("f", 1, 3), "y"}));
    CHECK(!conflicts({at("f", 1, 0), "x"}, {at("f", 1, 3), "y"}));
    CHECK(!conflicts({at("f", 4, 0), "x"}, {at("f", 1, 3), "y"}));

    // The two-edit suggestion B overlaps A at its first edit, so it waits
    // whole: its second edit, which overlaps nothing, does not apply either.
    // C is independent; D repeats C.
    const auto chosen = choose({candidate("E0002", {{at("f", 20, 1), "b"}, {at("f", 6, 1), "b"}}),
                                candidate("E0001", {{at("f", 5, 2), "a"}}),
                                candidate("E0003", {{at("g", 0, 1), "c"}}),
                                candidate("E0003", {{at("g", 0, 1), "c"}})});
    CHECK(chosen.size() == 2);
    if (chosen.size() == 2) CHECK(chosen[0].code == "E0001" && chosen[1].code == "E0003");
    // In the opposite order of offsets, B comes first and A waits.
    const auto other = choose({candidate("E0001", {{at("f", 9, 2), "a"}}),
                               candidate("E0002", {{at("f", 8, 0), "b"}, {at("f", 10, 2), "b"}})});
    CHECK(other.size() == 1 && other.front().code == "E0002");
    return failures;
}

// --fix-library only for the stdlib/ of the source tree that holds the
// executable's build directory, run from inside that tree.
int library_suite(const fs::path& directory) {
    using neura::cli::fix::library_refusal;
    const auto tree = directory / "tree";
    fs::create_directories(tree / "build");
    fs::create_directories(tree / "stdlib" / "std");
    fs::create_directories(tree / "src");
    fs::create_directories(directory / "prefix" / "bin");
    fs::create_directories(directory / "prefix" / "share" / "neura" / "stdlib" / "std");
    const auto executable = tree / "build" / "neura";
    CHECK(library_refusal(executable, tree / "stdlib", tree).value_or("").find("not a source checkout") != std::string::npos);
    fs::create_directories(tree / ".git");
    CHECK(!library_refusal(executable, tree / "stdlib", tree));
    CHECK(!library_refusal(executable, tree / "stdlib", tree / "src"));
    fs::remove(tree / ".git");
    write(tree / ".git", "gitdir: elsewhere\n");
    CHECK(!library_refusal(executable, tree / "stdlib", tree / "src"));
    CHECK(library_refusal(executable, tree / "stdlib", directory).value_or("").find("current directory") != std::string::npos);
    CHECK(library_refusal(executable, tree / "stdlib", directory / "treehouse").value_or("").find("current directory") !=
          std::string::npos);
    const auto installed = directory / "prefix" / "share" / "neura" / "stdlib";
    CHECK(library_refusal(directory / "prefix" / "bin" / "neura", installed, directory / "prefix")
              .value_or("").find("installed") != std::string::npos);
    // Another tree's build cannot edit this tree's library.
    CHECK(library_refusal(directory / "other" / "build" / "neura", tree / "stdlib", tree).value_or("").find("installed") !=
          std::string::npos);
    CHECK(library_refusal(executable, {}, tree).has_value());
    return failures;
}

// The --dry-run report is sorted, whatever the order of the records, and
// the reasons name what a site needs.
int report_suite() {
    using neura::cli::fix::Record;
    // Absolute paths of this host, so that the test holds on Windows too.
    const auto root = fs::temp_directory_path();
    const auto current = root / "work";
    const auto inside = [&](std::string_view name) { return (current / name).generic_string(); };
    const auto elsewhere = (root / "elsewhere" / "c.nra").generic_string();
    const std::vector<Record> records{
        {Record::Kind::Refused, {}, inside("stdlib/std/a.nra"), 0, 0, 0, 0, "it is a standard library file", 0},
        {Record::Kind::NoFix, "E0284", inside("b.nra"), 7, 5, 60, 0, "needs a hand: a name", 1},
        {Record::Kind::Edit, "E0272", inside("b.nra"), 3, 1, 20, 1, ".", 1},
        {Record::Kind::Edit, "E0201", inside("b.nra"), 1, 10, 9, 0, ";\n\"", 2},
        {Record::Kind::Edit, "E0272", elsewhere, 1, 1, 0, 1, ".", 1},
        {Record::Kind::Error, "E0101", inside("b.nra"), 2, 1, 15, 0, "invalid source character", 1},
        {Record::Kind::Edit, "E0272", inside("b.nra"), 3, 1, 20, 1, ".", 1},
    };
    const auto text = neura::cli::fix::report(records, 2, current);
    const std::string expected =
        "edit E0272 " + elsewhere + ":1:1 0+1 \".\"\n"
        "edit E0272 b.nra:3:1 20+1 \".\"\n"
        "edit E0201 b.nra:1:10 9+0 \";\\n\\\"\" round=2\n"
        "nofix E0284 b.nra:7:5 needs a hand: a name\n"
        "error E0101 b.nra:2:1 invalid source character\n"
        "refused stdlib/std/a.nra it is a standard library file\n"
        "summary: 3 edits in 2 files, 1 site without a fix, 1 other error, 1 file refused, 2 rounds\n";
    CHECK(text == expected);
    if (text != expected) std::cout << text;

    auto typed = neura::Diagnostic(at("f", 0, 1), "retired").with_code("E0201").arg("fix", "typed");
    CHECK(neura::cli::fix::reason_without_fix(typed, true) == "needs a typed fix, which --syntax-only cannot make");
    CHECK(neura::cli::fix::reason_without_fix(typed, false).starts_with("no machine-applicable fix"));
    auto judged = neura::Diagnostic(at("f", 0, 1), "reserved").with_code("E0201").arg("no-fix", "choose a name");
    CHECK(neura::cli::fix::reason_without_fix(judged, false) == "needs a hand: choose a name");
    auto maybe = neura::Diagnostic(at("f", 0, 1), "typo").with_code("E0201")
        .suggest("did you mean", at("f", 0, 1), "x", neura::Applicability::MaybeIncorrect);
    CHECK(neura::cli::fix::reason_without_fix(maybe, false) == "its suggestion is MaybeIncorrect: did you mean");
    return failures;
}

// The options of check --fix through the command line: --dry-run writes
// nothing, --fix-only keeps to its codes, --syntax-only fixes a fragment
// from standard input, and --fix-library is refused outside the source
// tree. The lexer's E0101 (a no-break space) and the parser's E0201 (a
// missing ';') are the machine-applicable fixes the language has today.
int options_suite(const fs::path& directory, const fs::path& executable) {
    const auto previous = fs::current_path();
    fs::current_path(directory);
    const std::string broken = "let a = 1\nlet b = 2\nlet c = a  +\xc2\xa0" "b;\n";
    const auto file = directory / "broken.nra";
    write(file, broken);

    const auto dry = run({"check", "--fix", "--dry-run", "broken.nra"}, neura::cli::check);
    CHECK(dry.status == 0);
    CHECK(read(file) == broken);
    CHECK(dry.out == "edit E0101 broken.nra:3:13 32+2 \" \"\n"
                     "edit E0201 broken.nra:1:10 9+0 \";\" round=2\n"
                     "edit E0201 broken.nra:2:10 19+0 \";\" round=2\n"
                     "summary: 3 edits in 1 file, 0 sites without a fix, 0 other errors, 0 files refused, 2 rounds\n");
    CHECK(dry.err.empty());

    // E0201 alone: the lexer's error stops the check before the parser, so
    // the report names it as the error that hides the other sites.
    const auto only = run({"check", "--fix", "--dry-run", "--fix-only=E0201", "broken.nra"}, neura::cli::check);
    CHECK(only.status == 1);
    CHECK(only.out == "error E0101 broken.nra:3:13 invalid source character\n"
                      "summary: 0 edits in 0 files, 0 sites without a fix, 1 other error, 0 files refused, 0 rounds\n");
    const auto space = run({"check", "--fix", "--fix-only=E0101", "broken.nra"}, neura::cli::check);
    CHECK(space.status == 1);
    CHECK(read(file) == "let a = 1\nlet b = 2\nlet c = a  + b;\n");
    CHECK(count(space.err, "applied 1 edit to 1 file") == 1);
    const auto rest = run({"check", "--fix", "broken.nra"}, neura::cli::check);
    CHECK(rest.status == 0 && read(file) == "let a = 1;\nlet b = 2;\nlet c = a  + b;\n");
    const auto unknown = run({"check", "--fix", "--fix-only=E9999", "broken.nra"}, neura::cli::check);
    CHECK(unknown.status == 1 && count(unknown.err, "'E9999' is not a diagnostic code") == 1);
    const auto alone = run({"check", "--dry-run", "broken.nra"}, neura::cli::check);
    CHECK(alone.status == 1 && count(alone.err, "apply only with --fix") == 1);

    // A fragment: parser fixes only, the result on standard output, and a
    // site without a fix on standard error.
    const auto fragment = run({"check", "--fix", "--syntax-only", "--stdin-filepath", "doc.nra"}, neura::cli::check,
                              "let a = 1\nlet b = ) 2;\n");
    CHECK(fragment.status == 1);
    CHECK(fragment.out == "let a = 1;\nlet b = ) 2;\n");
    CHECK(fragment.err == "neura: doc.nra:2:9: E0204: no machine-applicable fix: expected an expression\n");
    if (fragment.err != "neura: doc.nra:2:9: E0204: no machine-applicable fix: expected an expression\n") std::cout << fragment.err;
    const auto clean = run({"check", "--fix", "--syntax-only", "--stdin-filepath", "doc.nra"}, neura::cli::check,
                           "x.y = 3\n");
    CHECK(clean.status == 0 && clean.out == "x.y = 3;\n" && clean.err.empty());
    const auto listed = run({"check", "--fix", "--syntax-only", "--dry-run", "--stdin-filepath", "doc.nra"},
                            neura::cli::check, "let a = 1\n");
    CHECK(listed.out == "edit E0201 doc.nra:1:10 9+0 \";\"\n"
                        "summary: 1 edit in 1 file, 0 sites without a fix, 0 other errors, 0 files refused, 1 round\n");
    const auto file_too = run({"check", "--fix", "--syntax-only", "--stdin-filepath", "doc.nra", "broken.nra"},
                              neura::cli::check, "let a = 1;\n");
    CHECK(file_too.status == 1 && count(file_too.err, "reads its fragment from standard input") == 1);

    // --fix-library outside the source tree is refused before anything is
    // checked; inside it, it is accepted.
    const auto outside = run({"check", "--fix", "--fix-library", "broken.nra"}, neura::cli::check);
    CHECK(outside.status == 1 && count(outside.err, "--fix-library: ") == 1);
    const auto tree = neura::cli::standard_library(executable).parent_path();
    if (fs::exists(tree / ".git")) {
        fs::current_path(tree);
        const auto inside = run({"check", "--fix", "--fix-library", "--dry-run", (tree / "stdlib/std/app.nra").string()},
                                neura::cli::check);
        CHECK(inside.status == 0 && count(inside.err, "--fix-library") == 0);
        CHECK(inside.out.ends_with("0 files refused, 0 rounds\n"));
    }
    fs::current_path(previous);
    return failures;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: neura_fix_tests <retired|choose|library|report|options>\n";
        return 2;
    }
    const std::string_view suite = argv[1];
    const auto directory = fs::temp_directory_path() / ("neura-fix-tests-" + std::string(suite));
    fs::remove_all(directory);
    fs::create_directories(directory);
    int result;
    const auto library = neura::cli::standard_library(neura::tool::executable_path(argv[0]));
    if (suite == "retired") result = retired_suite(fs::canonical(directory), library);
    else if (suite == "choose") result = choose_suite();
    else if (suite == "library") result = library_suite(fs::canonical(directory));
    else if (suite == "report") result = report_suite();
    else if (suite == "options") result = options_suite(fs::canonical(directory), neura::tool::executable_path(argv[0]));
    else {
        std::cerr << "unknown suite " << suite << '\n';
        return 2;
    }
    fs::remove_all(directory);
    if (result == 0) std::cout << "ok " << suite << '\n';
    return result == 0 ? 0 : 1;
}
