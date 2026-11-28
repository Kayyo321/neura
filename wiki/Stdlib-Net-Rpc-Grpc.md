# `Std.Net.Rpc.Grpc`

[Standard library index](Stdlib) · [Standard library specification](Stdlib-Design) · [Language status](Status)

Import this module as `Std.Net.Rpc.Grpc`. Its [source](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra) defines the shipped declarations. The [declaration reference](#exported-declarations) lists its exported members and links each declaration to its source.

## API and shared contracts

- [Exported declarations for `Std.Net.Rpc.Grpc`](#exported-declarations)
- [The `Std.Net` contracts and packages](Stdlib-Design#114-stdnet)
- [Failure, equality, ordering, iteration, and resource contracts](Stdlib-Design#5-core-contracts)
- [Behavior details and verification limits](Stdlib-Design#18-behavior-details)

## Exported declarations

These declarations are extracted from the module source. Notes reproduce adjacent source comments; an absent note does not imply the member has no preconditions or failures. Follow the source links for implementation details. Inherited members are described with their declaring type.

<!-- BEGIN SOURCE API -->
The following public declarations are taken from the module source; each links to its definition. Notes reproduce adjacent source comments where present. Inherited members are documented on their declaring types. Consult the contracts and source for behavior, preconditions, and failures that are not stated here.

- **Grpc** · [`export let Protocol = enum (Http2, Http3)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L48)
  The HTTP version a host transport would use.
- **Grpc** · [`export let ServerStream = class`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L52)
  The server's side of one call: the request messages to read and the responses to send. Tagged `#Final`, `#NotThreadSafe`.
- **Grpc.ServerStream** · [`export last request: calls.RpcRequest`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L54)
  The request.
- **Grpc.ServerStream** · [`export last sent: uint8[list][list] = new`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L58)
  The responses sent so far.
- **Grpc.ServerStream** · [`export last headers: meta.Metadata = meta.empty()`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L60)
  Response header metadata.
- **Grpc.ServerStream** · [`export last trailers: meta.Metadata = meta.empty()`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L62)
  Custom trailing metadata.
- **Grpc.ServerStream** · [`export let init = func(call: calls.RpcRequest)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L65)
  A stream over `call`.
- **Grpc.ServerStream** · [`export let receive = func -> optional.Optional<uint8[list]>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L71)
  The next request message, or `None` after the client's last one. Tagged `#NoDiscard`.
- **Grpc.ServerStream** · [`export let send = func(message: uint8[list])`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L80)
  Sends one response message.
- **Grpc.ServerStream** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L85)
  The method and the counts.
- **Grpc** · [`export let StreamHandler = interface`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L91)
  A streaming handler: reads requests from and sends responses to a `ServerStream`, then ends with OK (`Ok`) or with the status of its error.
- **Grpc** · [`export let FunctionStreamHandler = class implements StreamHandler`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L98)
  A streaming handler that runs a function. Tagged `#Final`.
- **Grpc.FunctionStreamHandler** · [`export let init = func(run: func(ServerStream) -> Result<Unit>)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L103)
  Wraps `run`.
- **Grpc.FunctionStreamHandler** · [`export let handle = func(stream: ServerStream) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L108)
  Runs the function.
- **Grpc.FunctionStreamHandler** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L111)
  `FunctionStreamHandler`.
- **Grpc** · [`export let GrpcServer = class`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L121)
  Routes calls to handlers by method path. A unary handler is a `Service<RpcRequest, RpcResponse>` and gets exactly one request message (any other count is UNIMPLEMENTED, statuscodes.md "Request cardinality violation"); a stream handler gets every message. An unknown method is UNIMPLEMENTED; a non-gRPC content type is HTTP 415 (PROTOCOL-HTTP2.md); a handler error ends the call with `Status.of_error` of it. Tagged `#Final`, `#NotThreadSafe`.
- **Grpc.GrpcServer** · [`export let init = func(max_size: int)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L132)
  A server accepting messages up to `max_size` bytes.
- **Grpc.GrpcServer** · [`export let add_unary = func(path: calls.MethodPath, handler: Service<calls.RpcRequest, calls.RpcResponse>)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L137)
  Registers a unary handler for `path`, replacing an earlier one.
- **Grpc.GrpcServer** · [`export let add_streaming = func(path: calls.MethodPath, handler: StreamHandler)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L145)
  Registers a streaming handler for `path`, replacing an earlier one.
- **Grpc.GrpcServer** · [`export let methods = func -> string[list]`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L154)
  The registered method paths in registration order. Tagged `#NoDiscard`.
- **Grpc.GrpcServer** · [`export let handle = func(wire: calls.WireRequest) -> calls.WireResponse`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L166)
  Answers one native gRPC request. Tagged `#NoDiscard`.
- **Grpc.GrpcServer** · [`export let handle_web = func(wire: calls.WireRequest) -> calls.WireResponse`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L176)
  Answers one gRPC-Web request (`application/grpc-web[+fmt]` or `application/grpc-web-text[+fmt]`): the trailers travel as the body's last frame, and the text variant is base64 both ways. Tagged `#NoDiscard`.
- **Grpc.GrpcServer** · [`export let as_transport = func -> Service<calls.WireRequest, calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L203)
  The server as an in-memory transport for a `GrpcChannel`. Tagged `#NoDiscard`.
- **Grpc.GrpcServer** · [`export let serve_connection = func(transport: Transport<uint8[list], uint8[list]>, settings: h2.H2Settings) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L210)
  Serves gRPC on one HTTP/2 connection over `transport`, one call at a time, until the client closes it (`H2.serve_connection`): each request goes to `handle`, and its answer's status travels in the trailers, or in the headers of a Trailers-Only answer. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc.GrpcServer** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L214)
  The number of methods.
- **Grpc** · [`export let ServerTransport = class implements Service<calls.WireRequest, calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L278)
  A transport that calls a server's `handle`. Tagged `#Final`.
- **Grpc.ServerTransport** · [`export let init = func(handle: func(calls.WireRequest) -> calls.WireResponse)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L283)
  Wraps `handle`.
- **Grpc.ServerTransport** · [`export let call = func(request: calls.WireRequest) -> Result<calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L288)
  Runs the handler.
- **Grpc.ServerTransport** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L292)
  `ServerTransport`.
- **Grpc** · [`export let GrpcChannel = class implements Service<calls.RpcRequest, calls.RpcResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L301)
  A client channel to one authority over a transport. `call` sends one request and returns the response whatever its status; `unary` and the streaming helpers turn a non-OK status into a `Status` error. A transport failure that is not a status error becomes UNAVAILABLE (statuscodes.md "Connection failure"). Tagged `#Final`, `#NotThreadSafe`.
- **Grpc.GrpcChannel** · [`export last authority: string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L303)
  The `:authority`.
- **Grpc.GrpcChannel** · [`export last scheme: string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L305)
  The `:scheme`.
- **Grpc.GrpcChannel** · [`export last subtype: string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L307)
  The content subtype sent, such as `proto`.
- **Grpc.GrpcChannel** · [`export let init = func(host: string, uri_scheme: string, content_subtype: string, exchange: Service<calls.WireRequest, calls.WireResponse>, max_size: int)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L314)
  A channel with every part given.
- **Grpc.GrpcChannel** · [`export let call = func(request: calls.RpcRequest) -> Result<calls.RpcResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L324)
  Sends `request` and returns the response with its status.
- **Grpc.GrpcChannel** · [`export let close = func -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L336)
  Closes the channel's connection when it has one of its own (a channel of `connect`, `connect_with` or `channel_over`); an injected transport is left to its owner. Closing again does nothing. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc.GrpcChannel** · [`export let unary = func(path: calls.MethodPath, message: uint8[list], call_metadata: meta.Metadata, budget: optional.Optional<Duration>) -> Result<uint8[list]>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L345)
  A unary call: exactly one response message on OK, otherwise the status as an error. Tagged `#NoDiscard`.
- **Grpc.GrpcChannel** · [`export let stream = func(path: calls.MethodPath, messages: uint8[list][list], call_metadata: meta.Metadata, budget: optional.Optional<Duration>) -> Result<uint8[list][list]>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L358)
  A streaming call of any kind: sends every message of `messages`, then returns every response message on OK, otherwise the status as an error. Tagged `#NoDiscard`.
- **Grpc.GrpcChannel** · [`export let open = func(path: calls.MethodPath, call_metadata: meta.Metadata) -> ClientStream`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L366)
  Opens a client stream to `path`; messages are sent when it is closed. Tagged `#NoDiscard`.
- **Grpc.GrpcChannel** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L370)
  The authority and subtype.
- **Grpc** · [`export let ClientStream = class`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L376)
  The client's side of a streaming call over a whole-body exchange: `send` queues requests, `close_send` performs the call, then `receive` yields the responses and `status` the final status. Tagged `#Final`, `#NotThreadSafe`.
- **Grpc.ClientStream** · [`export last path: calls.MethodPath`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L380)
  The method.
- **Grpc.ClientStream** · [`export let init = func(run: func(calls.RpcRequest) -> Result<calls.RpcResponse>, method_path: calls.MethodPath, request_metadata: meta.Metadata)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L391)
  A stream that calls `run`.
- **Grpc.ClientStream** · [`export let send = func(message: uint8[list])`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L399)
  Queues a request; after `close_send` it traps with "invalid state: stream closed".
- **Grpc.ClientStream** · [`export let close_send = func -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L408)
  Ends the requests and performs the call; fails only when the exchange fails. Tagged `#NoDiscard`.
- **Grpc.ClientStream** · [`export let receive = func -> optional.Optional<uint8[list]>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L416)
  The next response message, or `None` at the end (or before `close_send`). Tagged `#NoDiscard`.
- **Grpc.ClientStream** · [`export let status = func -> optional.Optional<statuses.RpcStatus>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L433)
  The final status, `None` before `close_send`. Tagged `#NoDiscard`.
- **Grpc.ClientStream** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L439)
  The method and queued count.
- **Grpc** · [`export let call_unary = func<Req, Resp>(channel: GrpcChannel, path: calls.MethodPath, request: Req, request_codec: codecs.RpcCodec<Req>, response_codec: codecs.RpcCodec<Resp>, call_metadata: meta.Metadata, budget: optional.Optional<Duration>) -> Result<Resp>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L445)
  A typed unary call through `codec`s for the request and response. Tagged `#NoDiscard`.
- **Grpc** · [`export let unary_handler = func(body: func(uint8[list]) -> Result<uint8[list]>) -> Service<calls.RpcRequest, calls.RpcResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L458)
  A unary handler from a function over message bytes. Tagged `#NoDiscard`.
- **Grpc** · [`export let BytesHandler = class implements Service<calls.RpcRequest, calls.RpcResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L463)
  A unary handler over the request's one message. Tagged `#Final`.
- **Grpc.BytesHandler** · [`export let init = func(run: func(uint8[list]) -> Result<uint8[list]>)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L468)
  Wraps `run`.
- **Grpc.BytesHandler** · [`export let call = func(request: calls.RpcRequest) -> Result<calls.RpcResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L473)
  Runs the function on the first message.
- **Grpc.BytesHandler** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L477)
  `BytesHandler`.
- **Grpc** · [`export let H2Transport = class implements Service<calls.WireRequest, calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L482)
  A gRPC transport over one `H2Client`: each call is one stream. Tagged `#Final`, `#NotThreadSafe`.
- **Grpc.H2Transport** · [`export last client: h2.H2Client`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L484)
  The connection.
- **Grpc.H2Transport** · [`export last max_body: int`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L486)
  The largest response body accepted, framing included.
- **Grpc.H2Transport** · [`export let init = func(connection: h2.H2Client, limit: int)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L489)
  A transport over `connection`, accepting response bodies of at most `limit` octets.
- **Grpc.H2Transport** · [`export let call = func(request: calls.WireRequest) -> Result<calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L497)
  Sends the request's headers and body on a new stream and reads the whole response. A response that ends after its headers is Trailers-Only: its status is in the headers. Tagged `#NoDiscard`.
- **Grpc.H2Transport** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L556)
  "H2Transport(CLIENT)".
- **Grpc** · [`export let channel_over = func(client: h2.H2Client, subtype: string, max_message_size: int) -> GrpcChannel`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L561)
  A channel over `client`, for the content subtype `subtype` (such as "proto"). Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc** · [`export let connect = func(authority: string, protocol: Protocol, tls: bool, subtype: string) -> Result<GrpcChannel>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L569)
  A channel over a new HTTP/2 connection to `authority` (`host:port`, or `[ipv6]:port`): TLS with ALPN h2 and system trust when `tls`, h2c with prior knowledge otherwise, with a thirty-second TCP connect for h2c. `Protocol.Http3` fails with a typed `Unsupported`. Needs the net capability, and the clock for TLS. Tagged `#NoDiscard`.
- **Grpc** · [`export let connect_with = func(authority: string, config: tls_config.TlsConfig, subtype: string) -> Result<GrpcChannel>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L584)
  As `connect` over TLS, with an explicit client configuration offering exactly ALPN h2. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc** · [`export let serve = func(port: int, protocol: Protocol, make_server: func() -> GrpcServer) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L593)
  Serves gRPC on every interface at `port` over h2c, each connection in a task of its own with a server built by `make_server`, until accepting fails. `Protocol.Http3` fails with a typed `Unsupported`. Needs the net capability. Tagged `#NoDiscard`.
- **Grpc** · [`export let serve_on = func(listener: listeners.TcpListener, make_server: func() -> GrpcServer, settings: h2.H2Settings, connections: int) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L611)
  Serves gRPC over h2c on `listener`: accepts `connections` connections (0 for no limit), serves each in a task of its own that adopts it and builds its server with `make_server`, and returns once every connection's task has ended. A connection's own failure ends only that connection. Fails with the error of an accept that fails. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc** · [`export let serve_tls = func(port: int, config: tls_config.TlsConfig, make_server: func() -> GrpcServer) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L636)
  Serves gRPC over TLS with ALPN h2 on every interface at `port`, as `serve` does. `config` is a server configuration that offers h2; each connection's handshake runs in its own task, within the configuration's handshake timeout. Needs the net and fs capabilities. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc** · [`export let serve_tls_on = func(acceptor: acceptors.TlsAcceptor, make_server: func() -> GrpcServer, settings: h2.H2Settings, connections: int) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L646)
  As `serve_on`, over TLS on `acceptor`. Tagged `#NoDiscard`. Since 0.3.1.
- **Grpc** · [`export let as_status_error = func(problem: errors.Error) -> errors.Error`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc.nra#L751)
  The status error of a transport failure: a status error as is, otherwise UNAVAILABLE. Tagged `#NoDiscard`.
<!-- END SOURCE API -->

## Detailed contracts

The contract of this module is [section 11.4 `Std.Net`](Stdlib-Design#114-stdnet) of the standard library specification, under its package, together with the module's source comments. This module was added in 0.3.0 and is proposed: it was implemented by autonomous agents and awaits the owner's confirmation. A member marked `@stub` in the source traps as unsupported in 0.3.0. The design note [`docs/design/Net030.md`](https://github.com/Kayyo321/neura/blob/main/docs/design/Net030.md) in the repository records how each item of the networking specification is provided, the tests, and the host service each stub needs. The source and the [language status](Status) identify shipped behavior.
