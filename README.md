# epoll-kvstore

A single-threaded, event-driven TCP key-value store in modern C++, built
on Linux `epoll`. One thread handles thousands of concurrent connections
using non-blocking I/O — no thread-per-client, no blocking on slow peers.

## What it does

A networked in-memory store speaking a simple line-based protocol over TCP:

```
SET <key> <value>    → OK
GET <key>            → value: <value>   |  value: NOT FOUND
DEL <key>            → OK               |  NOT FOUND
```

- `<value>` may contain spaces (everything after the second token is the value).
- Commands are terminated by `\n` and are **case-sensitive** (uppercase).
- Malformed input never crashes the server — it returns an `ERR ...` line.

Example session (`nc localhost 8080`):

```
SET greeting hello world
OK
GET greeting
value: hello world
DEL greeting
OK
GET greeting
value: NOT FOUND
```

## Why non-blocking + epoll

A naive blocking server serves one client at a time: while it waits on
`read()` for a slow or silent client, everyone else is stuck. The fix is
non-blocking sockets plus `epoll`, which lets the kernel report *only* the
file descriptors that are actually ready — one thread multiplexes many
connections without ever busy-polling idle sockets.

## Architecture

**Event loop.** `epoll_wait()` blocks until any watched fd is ready, then
returns only the ready ones. The listening socket is watched like any other
fd; an event on it means "new connections are pending."

**Per-connection state.** Each client owns a `Connection { fd, inbuf, outbuf }`
stored on the heap, with a pointer carried in `epoll_event.data.ptr`. Both
buffers exist for the same reason: non-blocking I/O is partial in both
directions.

**Draining to EAGAIN.** One epoll event does not mean "one unit of work."
Both `accept()` and `read()` are looped until they return `EAGAIN`, so a
single wakeup fully drains whatever the kernel has queued.

**Stream framing.** TCP is a byte stream with no message boundaries — a
single `read()` may return half a command, or several commands glued
together. Incoming bytes are appended to the connection's `inbuf`; complete
commands are then extracted by scanning for `\n`, one at a time, leaving any
partial tail buffered for the next read. This is verified by sending two
commands in one packet:

```
printf 'SET x 1\nGET x\n' | nc localhost 8080   # returns both OK and value: 1
```

**Command handling.** Each framed line is parsed into command/key/value and
executed against a `std::unordered_map<std::string, std::string>`. Responses
are queued in `outbuf` and flushed with a partial-write-aware `write()` loop.

**Memory & correctness.** Connection lifetimes are managed explicitly
(`EPOLL_CTL_DEL` → `close` → free) and the whole thing is validated under
AddressSanitizer and UBSan; the listening socket is owned via `unique_ptr`
so error paths don't leak.

## Build & run

```bash
# server
g++ -std=c++20 -O2 server.cpp -o server && ./server

# correctness build (sanitizer-clean)
g++ -std=c++20 -Wall -Wextra -g -fsanitize=address,undefined server.cpp -o server

# benchmark client
g++ -std=c++20 -O2 bench_client.cpp -o bench_client && ./bench_client
```

## Benchmark

Single-client synchronous round-trip (send one command, wait for the reply),
loopback, `-O2`, median of 5 runs:

| Metric        | Value            |
|---------------|------------------|
| Throughput    | ~51,000 req/sec  |
| Per request   | ~19.5 µs         |

The bottleneck is **syscall and context-switch overhead**, not the key-value
lookup — the workload is I/O-bound, not CPU-bound. Each request crosses the
kernel four times (two `write`, two `read`) plus a client↔server context
switch; the hash-map operation itself is negligible by comparison. This also
measures round-trip *latency* of one connection, not peak throughput under
many concurrent clients.

## Design decisions & known limitations

- **Single-threaded by design.** The workload is I/O-bound, so a second
  thread would mostly contend on a mutex around the shared store rather than
  add throughput. A multi-threaded variant is a separate project.
- **No `EPOLLOUT` / full backpressure.** If a `write()` returns `EAGAIN`
  (kernel send buffer full), the unsent tail is not re-armed for later
  delivery. Under normal load `write()` completes in one call; a production
  version would register `EPOLLOUT` and flush the remainder when the socket
  becomes writable.
- **Level-triggered epoll.** Simpler to reason about; the code already drains
  to `EAGAIN`, so moving to edge-triggered would be straightforward.
- **In-memory only.** No persistence; data is lost on restart.
- **`std::unordered_map` store.** A custom open-addressing hash table would be
  a natural next step for a portfolio piece.
- **Case-sensitive, uppercase commands.** `GET` works, `get` returns `ERR`.

## Notes

Written from scratch as a systems-programming exercise: raw Berkeley sockets,
the `epoll` event loop, non-blocking I/O, stream framing, and manual memory
management — no networking libraries. Built and validated on Linux (Ubuntu,
GCC, `-std=c++20`).
