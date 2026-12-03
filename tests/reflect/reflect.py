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
import platform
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

    def test_dynamic_access_beside_function_types_in_every_tier(self):
        # Before, a class with a function-typed field or a method with a function in its signature made the whole
        # program fail to build ("type ... is not assignable to type ...") once it read a field or invoked a method
        # dynamically, as every program that imports Std.Ui did. The other members read, write and invoke; a read of
        # the function field and an invoke of the method that takes and returns a function trap naming them.
        source = '''let console = import:Std.Io.Console;
let program = import:Std.Program;
let types = import:Std.Reflect.Type.TypeDescriptor;
let variants = import:Std.Reflect.Dynamic.Variant;
{ui}
let Shape = class (
    export let callback: func() -> void = new func {{}};
    export let number: int32 = 1;
    export let apply = func(f: func(int32) -> int32) -> func(int32) -> int32 => f;
    export let twice = func(n: int32) -> int32 => n * 2;
    export let init = func {{}};
);
let App = module:program.Entry (
    export let.override main = func(args: string[]) -> program.ExitCode {{
        last shape = variants.of(new Shape());
        console.print_line("number " + shape.field_named("number").to_string());
        console.print_line("twice " + shape.invoke_named("twice", new([variants.of(3 as int32)])).to_string());
        shape.set_field_named("number", variants.of(5 as int32));
        console.print_line("set " + shape.field_named("number").to_string());
        console.print_line("callback dynamic " + types.of<Shape>().field("callback").dynamic.to_string() +
            ", apply invocable " + types.of<Shape>().method("apply").invocable.to_string());
        if (args.length > 0 && args[0] == "read") {{
            let read = shape.field_named("callback");
        }} else {{
            let result = shape.invoke_named("apply", new);
        }}
        console.print_line("after");
        return program.ExitCode.Ok;
    }};
);
'''
        stdout = 'number 1\ntwice 6\nset 5\ncallback dynamic false, apply invocable false\n'
        traps = {'read': 'reflection: a value of type func() -> void cannot be held dynamically',
                 'invoke': 'reflection: method apply of Shape cannot be invoked dynamically'}
        eager = {'NEURA_TIER_EAGER': '1'}
        verify = {**eager, 'NEURA_TIER3_VERIFY': '1'}
        modes = {'tier 0': (['--tier=0', '--jit=off'], {}),
                 'tier 1': (['--tier=1', '--jit=off'], eager),
                 'tier 2 interpreter': (['--tier=2', '--jit=off'], eager),
                 'tier 3 interpreter': (['--tier=2', '--jit=off'], {**verify, 'NEURA_TIER3': 'interp'})}
        native = sys.platform == 'linux' and platform.machine().lower() in ('x86_64', 'amd64')
        if native:
            modes['tier 2 native'] = (['--tier=2', '--jit=on'], eager)
            modes['tier 3 native'] = (['--tier=2', '--jit=on'], {**verify, 'NEURA_TIER3': 'native'})

        def execute(command, env, cwd):
            return subprocess.run(command, capture_output=True, text=True, timeout=300, cwd=cwd,
                                  env={'NEURA_GPU': 'off', 'NEURA_TIER3': 'off', 'PATH': '/usr/bin:/bin', **env})

        for linked, ui in (('alone', ''), ('with Std.Ui', 'let ui = import:Std.Ui;')):
            with tempfile.TemporaryDirectory() as scratch:
                directory = pathlib.Path(scratch)
                (directory / 'shape.nra').write_text(source.format(ui=ui))
                result = run('build', 'shape.nra', '-o', 'shape.nvr', cwd=directory)
                self.assertEqual(result.returncode, 0, result.stderr)
                commands = {mode: ([str(NEURA), 'run', '--runtime=off', *flags, 'shape.nvr', '--'], env)
                            for mode, (flags, env) in modes.items()}
                if native:
                    result = run('build', '--native', 'shape.nvr', '-o', 'shape', cwd=directory)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    commands['native executable'] = ([str(directory / 'shape')],
                                                     {**verify, 'NEURA_TIER3': 'native'})
                for mode, (command, env) in commands.items():
                    for case, message in traps.items():
                        with self.subTest(program=linked, mode=mode, case=case):
                            result = execute([*command, case], env, directory)
                            self.assertNotEqual(result.returncode, 0, result.stderr)
                            self.assertEqual(result.stdout, stdout)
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
