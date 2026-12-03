#!/usr/bin/env python3
"""Std.Reflect across builds and the NeuraIR boundary (docs/design/Reflect030.md,
edge cases 11 and 12, and the gate).

Each `programs/<name>.nra` with `<name>.expected` is built from source,
unoptimized, from a `.nir` module (optimized and not), and without a source
map, and run at the default tier and at tier 0: the output must be the
expected one. An image built from `.nir` must equal the image built from
source byte for byte, and two builds of one program must be identical
(descriptors are deterministic). A tagged record and class compiled to a
`.nir` module are reflected by a program that imports the module: the tags
and the round trip survive the boundary.

Usage: reflect.py <neura>
"""
import pathlib
import subprocess
import sys
import tempfile
import unittest

NEURA = pathlib.Path(sys.argv[1]).resolve()
PROGRAMS = pathlib.Path(__file__).resolve().parent / 'programs'

LIBRARY = '''
export let Accounts = module (
    export let Owner = record (name: string, age: int32);
    export let Account = class (
        export let owner: Owner = nil;
        #SerialName("total")
        export let balance: int64 = 0;
        #Sensitive
        export let pin: string = "0000";
        export let init = func { };
    );
);
'''

APP = '''
let console = import:Std.Io.Console;
let program = import:Std.Program;
let accounts = import:{source};
let bridge = import:Std.Reflect.Codec.JsonBridge;
let types = import:Std.Reflect.Type.TypeDescriptor;
let variants = import:Std.Reflect.Dynamic.Variant;

export let Main = module : program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {{
        let account = new accounts.Account();
        account.owner = new accounts.Owner("Ada", 36);
        account.balance = 12;
        let text = bridge.encode(variants.of(account));
        console.print_line(text);
        let back: accounts.Account = bridge.decode_as<accounts.Account>(text);
        console.print_line(back.owner.to_string() + " " + back.balance.to_string());
        let described = types.of<accounts.Account>();
        console.print_line(described.qualified_name + " " + described.field("pin").attributes[0].name);
        return program.ExitCode.Ok;
    }};
);
'''

APP_EXPECTED = ('{"owner":{"name":"Ada","age":36},"total":12,"pin":"<redacted>"}\n'
                'Accounts.Owner(name: Ada, age: 36) 12\n'
                'Accounts.Account Sensitive\n')


def run(*arguments, cwd=None):
    return subprocess.run([str(NEURA), *arguments], capture_output=True, text=True, timeout=300, cwd=cwd,
                          env={'NEURA_GPU': 'off', 'PATH': '/usr/bin:/bin'})


class ReflectBoundaryTests(unittest.TestCase):
    def test_programs_in_every_build(self):
        programs = sorted(PROGRAMS.glob('*.expected'))
        self.assertGreaterEqual(len(programs), 3)
        with tempfile.TemporaryDirectory() as scratch:
            for expected in programs:
                source = expected.with_suffix('.nra')
                module = pathlib.Path(scratch) / (source.name + '.nir')
                result = run('emit-ir', str(source), '-o', str(module))
                self.assertEqual(result.returncode, 0, result.stderr)
                builds = {'source': [str(source)], 'unoptimized': ['--no-optimize', str(source)],
                          'nir': [str(module)], 'nir-unoptimized': ['--no-optimize', str(module)],
                          'stripped': ['--no-source-map', str(source)]}
                for build, arguments in builds.items():
                    image = pathlib.Path(scratch) / (source.name + '.' + build + '.nvr')
                    result = run('build', *arguments, '-o', str(image))
                    self.assertEqual(result.returncode, 0, result.stderr)
                    if build in ('nir', 'nir-unoptimized'):
                        source_build = 'source' if build == 'nir' else 'unoptimized'
                        source_image = image.with_name(source.name + '.' + source_build + '.nvr')
                        self.assertEqual(source_image.read_bytes(), image.read_bytes(), source.name)
                    for tier in ([], ['--tier=0']):
                        with self.subTest(program=source.name, build=build, tier=tier):
                            result = run('run', *tier, str(image))
                            self.assertEqual(result.returncode, 0, result.stderr)
                            self.assertEqual(result.stdout, expected.read_text())

    def test_reading_a_function_value_dynamically_traps(self):
        # Before, a program whose universe had a function-typed field or element did not build when it read any
        # field or element dynamically; now it builds, and only the read of the function value traps.
        source = '''let console = import:Std.Io.Console;
let program = import:Std.Program;
let variants = import:Std.Reflect.Dynamic.Variant;
let Button = class (
    export last press: func() -> int32;
    export let init = func(press: func() -> int32) => set;
);
let App = module:program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {
        console.print_line("before");
        let read = variants.of(new Button(func -> int32 => 1)).field_named("press");
        console.print_line("after");
        return program.ExitCode.Ok;
    };
);
'''
        with tempfile.TemporaryDirectory() as scratch:
            directory = pathlib.Path(scratch)
            (directory / 'press.nra').write_text(source)
            result = run('build', 'press.nra', '-o', 'press.nvr', cwd=directory)
            self.assertEqual(result.returncode, 0, result.stderr)
            for tier in ([], ['--tier=0']):
                with self.subTest(tier=tier):
                    result = run('run', *tier, 'press.nvr', cwd=directory)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(result.stdout, 'before\n')
                    self.assertIn('reflection: a value of type func() -> int32 cannot be held dynamically',
                                  result.stderr)

    def test_calls_that_take_or_give_a_function_value_trap(self):
        # A method that returns a function is not invocable, and an interface method that takes one cannot be
        # called through a proxy: each call traps naming the method, as the descriptor says.
        cases = {
            'invoke': ('''let console = import:Std.Io.Console;
let program = import:Std.Program;
let variants = import:Std.Reflect.Dynamic.Variant;
let Button = class (
    export last press: func() -> int32;
    export let init = func(press: func() -> int32) => set;
    export let handler = func -> func() -> int32 => press;
);
let App = module:program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {
        console.print_line("before");
        let result = variants.of(new Button(func -> int32 => 1)).invoke_named("handler", new);
        console.print_line("after");
        return program.ExitCode.Ok;
    };
);
''', 'reflection: method handler of Button cannot be invoked dynamically'),
            'proxy': ('''let console = import:Std.Io.Console;
let program = import:Std.Program;
let proxies = import:Std.Reflect.Proxy.DynamicProxy;
let variants = import:Std.Reflect.Dynamic.Variant;
let Clicks = interface (
    export let on_click = func(handler: func() -> int32) -> int32;
);
let Recorder = class implements proxies.InvocationHandler (
    export let invoke = func(context: proxies.MethodCallContext) -> variants.Variant => variants.of(1 as int32);
);
let App = module:program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {
        let clicks: Clicks = proxies.create<Clicks>(new Recorder());
        console.print_line("before");
        let result = clicks.on_click(func -> int32 => 1);
        console.print_line("after");
        return program.ExitCode.Ok;
    };
);
''', 'reflection: Clicks.on_click cannot be called through a proxy'),
        }
        for name, (source, message) in cases.items():
            with self.subTest(case=name), tempfile.TemporaryDirectory() as scratch:
                directory = pathlib.Path(scratch)
                (directory / 'call.nra').write_text(source)
                result = run('build', 'call.nra', '-o', 'call.nvr', cwd=directory)
                self.assertEqual(result.returncode, 0, result.stderr)
                for tier in ([], ['--tier=0']):
                    with self.subTest(tier=tier):
                        result = run('run', *tier, 'call.nvr', cwd=directory)
                        self.assertNotEqual(result.returncode, 0)
                        self.assertEqual(result.stdout, 'before\n')
                        self.assertIn(message, result.stderr)

    def test_builds_are_deterministic(self):
        with tempfile.TemporaryDirectory() as scratch:
            for source in sorted(PROGRAMS.glob('*.nra')):
                images = []
                for attempt in range(2):
                    image = pathlib.Path(scratch) / f'{source.stem}.{attempt}.nvr'
                    result = run('build', str(source), '-o', str(image))
                    self.assertEqual(result.returncode, 0, result.stderr)
                    images.append(image.read_bytes())
                self.assertEqual(images[0], images[1], source.name)

    def test_reflection_across_a_nir_module(self):
        with tempfile.TemporaryDirectory() as scratch:
            directory = pathlib.Path(scratch)
            (directory / 'accounts.nra').write_text(LIBRARY)
            result = run('emit-ir', 'accounts.nra', '-o', 'accounts.nir', cwd=directory)
            self.assertEqual(result.returncode, 0, result.stderr)
            for name, source, inputs in (('source', 'Accounts', ['accounts.nra']),
                                         ('nir', '"accounts.nir".Accounts', [])):
                with self.subTest(module=name):
                    app = directory / ('app-' + name + '.nra')
                    app.write_text(APP.format(source=source))
                    image = directory / (app.stem + '.nvr')
                    result = run('build', app.name, *inputs, '-o', image.name, cwd=directory)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    result = run('run', image.name, cwd=directory)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout, APP_EXPECTED)


if __name__ == '__main__':
    sys.argv = sys.argv[:1]
    unittest.main()
