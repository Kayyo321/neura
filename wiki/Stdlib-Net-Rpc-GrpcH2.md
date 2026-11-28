# `Std.Net.Rpc.GrpcH2`

[Standard library index](Stdlib) · [Standard library specification](Stdlib-Design) · [Language status](Status)

Import this module as `Std.Net.Rpc.GrpcH2`. Its [source](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra) defines the shipped declarations. The [declaration reference](#exported-declarations) lists its exported members and links each declaration to its source.

## API and shared contracts

- [Exported declarations for `Std.Net.Rpc.GrpcH2`](#exported-declarations)
- [The `Std.Net` contracts and packages](Stdlib-Design#114-stdnet)
- [Failure, equality, ordering, iteration, and resource contracts](Stdlib-Design#5-core-contracts)
- [Behavior details and verification limits](Stdlib-Design#18-behavior-details)

## Exported declarations

These declarations are extracted from the module source. Notes reproduce adjacent source comments; an absent note does not imply the member has no preconditions or failures. Follow the source links for implementation details. Inherited members are described with their declaring type.

<!-- BEGIN SOURCE API -->
The following public declarations are taken from the module source; each links to its definition. Notes reproduce adjacent source comments where present. Inherited members are documented on their declaring types. Consult the contracts and source for behavior, preconditions, and failures that are not stated here.

- **GrpcH2** · [`export let H2GrpcTransport = class implements Service<calls.WireRequest, calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L24)
  A gRPC transport over one `H2Client`: each call is one stream. Tagged `#Final`, `#NotThreadSafe`.
- **GrpcH2.H2GrpcTransport** · [`export last client: h2.H2Client`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L26)
  The connection.
- **GrpcH2.H2GrpcTransport** · [`export last max_body: int`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L28)
  The largest response body accepted, framing included.
- **GrpcH2.H2GrpcTransport** · [`export let init = func(connection: h2.H2Client, limit: int)`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L31)
  A transport over `connection`, accepting response bodies of at most `limit` octets.
- **GrpcH2.H2GrpcTransport** · [`export let call = func(request: calls.WireRequest) -> Result<calls.WireResponse>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L39)
  Sends the request's headers and body on a new stream and reads the whole response. A response that ends after its headers is Trailers-Only: its status is in the headers. Tagged `#NoDiscard`.
- **GrpcH2.H2GrpcTransport** · [`export let.override to_string = func -> string`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L98)
  "H2GrpcTransport(CLIENT)".
- **GrpcH2** · [`export let channel = func(client: h2.H2Client, subtype: string, max_message_size: int) -> grpc.GrpcChannel`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L103)
  A channel over `client`, for the content subtype `subtype` (such as "proto"). Tagged `#NoDiscard`.
- **GrpcH2** · [`export let serve = func(transport: Transport<uint8[list], uint8[list]>, server: grpc.GrpcServer, settings: h2.H2Settings) -> Result<Unit>`](https://github.com/Kayyo321/neura/blob/main/stdlib/std/net/rpc/grpc-h2.nra#L110)
  Serves gRPC on one HTTP/2 connection: each request goes to `server.handle`, and its answer's status travels in the trailers, or in the headers of a Trailers-Only answer. Returns as `H2.serve_connection`. Tagged `#NoDiscard`.
<!-- END SOURCE API -->

## Detailed contracts

The contract of this module is [section 11.4 `Std.Net`](Stdlib-Design#114-stdnet) of the standard library specification, under its package, together with the module's source comments. This module was added in 0.3.0 and is proposed: it was implemented by autonomous agents and awaits the owner's confirmation. A member marked `@stub` in the source traps as unsupported in 0.3.0. The design note [`docs/design/Net030.md`](https://github.com/Kayyo321/neura/blob/main/docs/design/Net030.md) in the repository records how each item of the networking specification is provided, the tests, and the host service each stub needs. The source and the [language status](Status) identify shipped behavior.
