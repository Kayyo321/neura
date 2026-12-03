# `Std.Ui.ModelHost`

[Standard library index](Stdlib) · [Standard library specification](Stdlib-Design) · [Language status](Status)

Import this module as `Std.Ui.ModelHost`. Its [source](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra) defines the shipped declarations. The [declaration reference](#exported-declarations) lists its exported members and links each declaration to its source.

## API and shared contracts

- [Exported declarations for `Std.Ui.ModelHost`](#exported-declarations)
- [State and components](https://github.com/Kayyo321/neura/blob/main/docs/apps/Components.md)

## Exported declarations

These declarations are extracted from the module source. Notes reproduce adjacent source comments; an absent note does not imply the member has no preconditions or failures. Follow the source links for implementation details. Inherited members are described with their declaring type.

<!-- BEGIN SOURCE API -->
The following public declarations are taken from the module source; each links to its definition. Notes reproduce adjacent source comments where present. Inherited members are documented on their declaring types. Consult the contracts and source for behavior, preconditions, and failures that are not stated here.

- **ModelHost** · [`export let modifiers = func(alt: bool, ctrl: bool, meta: bool, shift: bool) -> ui.Modifiers`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L50)
  The modifier keys held during a scripted event: a test passes them to `click`, `pointer_move` and `key`, which give events without one no key held. Since 0.3.1.
- **ModelHost** · [`export let Host = class implements ui.Host, ui.TaskHost, ui.HistoryHost, ui.FocusHost`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L63)
  A host whose document is memory and whose events are scripted. Tagged `#Final`, `#NotThreadSafe`.
- **ModelHost.Host** · [`export let focused: string = ""`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L79)
  The `id` of the element last focused through `focus`, or empty.
- **ModelHost.Host** · [`export last log: string[list] = new`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L81)
  One line per host request, in order.
- **ModelHost.Host** · [`export let refused: int = 0`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L85)
  How many events `post` refused.
- **ModelHost.Host** · [`export let reconcile_commits = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L89)
  Reconciles the commits of the roots opened after this call as the browser host does, and logs their operations, one line each.
- **ModelHost.Host** · [`export let set_root_limit = func(limit: int)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L94)
  Sets the number of live roots (U-9, default 16).
- **ModelHost.Host** · [`export let click = func(listener: uint64, target: ui.Component, handler: func(ui.ClickEvent) -> void, button: uint8 = 0, x: float64 = 1.0, y: float64 = 2.0, keys: ui.Modifiers = nil, detail: int32 = 1)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L100)
  Adds a click on `target`'s listener `listener` to the batch being scripted: by default button 0 at (1.0, 2.0), no key held, detail 1.
- **ModelHost.Host** · [`export let pointer_move = func(listener: uint64, target: ui.Component, handler: func(ui.PointerEvent) -> void, x: float64, y: float64, keys: ui.Modifiers = nil)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L110)
  Adds a pointer move, which a root coalesces per listener, to the batch being scripted: a mouse with button 0, and by default no key held.
- **ModelHost.Host** · [`export let input = func(listener: uint64, target: ui.Component, handler: func(ui.InputEvent) -> void, value: string)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L119)
  Adds an input event with `value` to the batch being scripted.
- **ModelHost.Host** · [`export let change = func(listener: uint64, target: ui.Component, handler: func(ui.ChangeEvent) -> void, value: string, checked: bool)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L128)
  Adds a change event with `value` and `checked` to the batch being scripted.
- **ModelHost.Host** · [`export let submit = func(listener: uint64, target: ui.Component, handler: func(ui.SubmitEvent) -> void, submitter: string = "")`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L138)
  Adds a submit event to the batch being scripted, by the element whose name is `submitter` (by default none).
- **ModelHost.Host** · [`export let key = func(listener: uint64, target: ui.Component, handler: func(ui.KeyEvent) -> void, key: string, code: string, keys: ui.Modifiers = nil, repeat: bool = false)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L150)
  Adds a key event with the key's value `key` and physical `code` (as the browser names them, such as "a" and "KeyA") to the batch being scripted; by default no modifier key is held and it is not a repeat. Since 0.3.1.
- **ModelHost.Host** · [`export let scroll = func(listener: uint64, target: ui.Component, handler: func(ui.ScrollEvent) -> void, top: float64, left: float64)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L161)
  Adds a scroll to the offsets `top` and `left`, which a root coalesces per listener, to the batch being scripted. Since 0.3.1.
- **ModelHost.Host** · [`export let blur = func(listener: uint64, target: ui.Component, handler: func(ui.FocusEvent) -> void)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L170)
  Adds a blur event to the batch being scripted.
- **ModelHost.Host** · [`export let input_on_resynchronize = func(listener: uint64, target: ui.Component, handler: func(ui.InputEvent) -> void, value: string)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L178)
  Adds an input event that the host posts when a root resynchronizes after an overflow.
- **ModelHost.Host** · [`export let end_batch = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L187)
  Ends the batch being scripted; the next `wait` of a root posts it.
- **ModelHost.Host** · [`export let await_completion = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L194)
  Ends the batch being scripted, if it has steps, and adds a barrier: a root running commands waits there until one completes, before it takes the next batch.
- **ModelHost.Host** · [`export let start_at = func(path: string)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L204)
  Starts the history at `path`, as a page loaded at that address (a deep link).
- **ModelHost.Host** · [`export let use_history_routing = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L213)
  Makes links use history routing (`/parts/7`) instead of hash routing (`#/parts/7`).
- **ModelHost.Host** · [`export let back = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L218)
  Adds a press of the browser's back button to the batch being scripted.
- **ModelHost.Host** · [`export let forward = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L223)
  Adds a press of the browser's forward button to the batch being scripted.
- **ModelHost.Host** · [`export let navigate_externally = func(path: string)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L228)
  Adds a navigation the program did not make, such as an edited address, to the batch being scripted.
- **ModelHost.Host** · [`export let history_text = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L233)
  The history entries, oldest first, with the current one in brackets.
- **ModelHost.Host** · [`export let navigate_now = func(root: ui.Root, direction: int, path: string)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L260)
- **ModelHost.Host** · [`export let location = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L291)
- **ModelHost.Host** · [`export let push_location = func(path: string) -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L296)
- **ModelHost.Host** · [`export let replace_location = func(path: string) -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L303)
- **ModelHost.Host** · [`export let link = func(path: string) -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L310)
- **ModelHost.Host** · [`export let focus = func(root: uint64, element_id: string) -> bool`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L314)
- **ModelHost.Host** · [`export let wait_with = func(root: ui.Root, completions: channels.Receiver<uint64>) -> ui.Wake`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L320)
- **ModelHost.Host** · [`export let stop_logging = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L337)
  Stops recording the lines of opens, commits that the host neither refuses nor reconciles, and closes, which a long measurement such as budget B-W9 does not read: building each line copies text byte by byte and dominated the cost of a turn. Other requests are still recorded.
- **ModelHost.Host** · [`export let clear_log = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L342)
  Forgets the recorded lines.
- **ModelHost.Host** · [`export let fail_next_commit = func`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L349)
  Makes the next commit fail as a host failure while applying.
- **ModelHost.Host** · [`export let refuse_next_commit = func(kind: ui.DiagnosticKind)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L354)
  Makes the next commit be refused with a diagnostic of `kind`.
- **ModelHost.Host** · [`export let open = func(target: string) -> result.Result<uint64>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L359)
- **ModelHost.Host** · [`export let commit = func(root: uint64, batch: ui.Commit) -> result.Result<ui.RenderOutcome>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L399)
- **ModelHost.Host** · [`export let dispatch_click = func(root: ui.Root, handler: uint64, event: ui.ClickEvent) -> bool`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L438)
  Delivers `event` to the listener `handler` of the reconciled tree of `root`, through the root's queue, as the browser host does. False when no mounted listener has that handler.
- **ModelHost.Host** · [`export let stats = func(root: uint64) -> ui.HostStats`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L449)
- **ModelHost.Host** · [`export let wait = func(root: ui.Root) -> bool`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L459)
- **ModelHost.Host** · [`export let resynchronize = func(root: ui.Root)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L469)
- **ModelHost.Host** · [`export let reset = func(root: uint64)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L476)
- **ModelHost.Host** · [`export let close = func(root: uint64)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L483)
- **ModelHost.Host** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/ui/model-host.nra#L506)
  `ModelHost(` the number of roots opened `)`.
<!-- END SOURCE API -->

## Detailed contracts

- An in-memory `ui.Host` for tests. Each `wait` posts the next scripted batch of events; a root's `run` returns when the script is exhausted.
- Every host request is a line of `log`. `fail_next_commit` and `refuse_next_commit` make the next commit a host failure or a refusal.
- It does not interpret views or reconcile them against a document.
