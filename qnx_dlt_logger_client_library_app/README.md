# QNX DLT Logger Client Library App

This project packages the DLT producer-side logger code as a reusable C++
static library. New applications include `logger_client.h`, link
`libqnx_dlt_logger_client.a`, create one `LoggerClient` per DLT
application/context ID pair, and call `LoggerClient::log()` or `operator<<`
from one or many threads. All logger instances in the same process share one
QNX shared-memory ring.

The DLT gateway process runs separately from `qnx_dlt_log_gateway`. It creates
the QNX name service endpoint `qnx_dlt_log_gateway`, accepts client
registrations, maps each process shared-memory ring, converts records to DLT,
and sends them out over UDP. Each log record carries its own DLT app ID and
context ID.

Build on QNX:

```sh
make
```

Run:

```sh
../qnx_dlt_log_gateway/qnx_dlt_log_gateway --host <PC_IP> --ecu QNX1 --port 3490
./dlt_logger_client_sample
```

The sample creates three logger instances with app/context ID pairs
`HMI/MAIN`, `NET/CONN`, and `DIAG/DBG`. They all write to the same process
shared-memory ring. By default each context writes 250 messages:

```sh
./dlt_logger_client_sample 1000
```

Use From Another App

```cpp
#include "logger_client.h"

int main()
{
    qnx_logger::LoggerClient app_logger("HMI", "MAIN");
    qnx_logger::LoggerClient net_logger("NET", "CONN");

    app_logger.log("hello from app context");
    net_logger << "hello from net context";
    return 0;
}
```

Each DLT app ID and context ID must be 1-4 alphanumeric characters. The library
normalizes IDs to uppercase.

Simple single-context use:

```cpp
#include "logger_client.h"

int main()
{
    qnx_logger::LoggerClient logger("HMI", "MAIN");
    logger << "hello from my app";
    return 0;
}
```

Example link command:

```sh
q++ -Vgcc_ntox86_64 -std=c++17 -I. -o my_app my_app.cpp libqnx_dlt_logger_client.a
```

Library Behavior

- `LoggerClient` starts during construction. The first live logger instance in
  a process creates one shared-memory ring and starts one monitor thread that
  registers with `qnx_dlt_log_gateway`.
- A `LoggerClient` instance is single-thread owned. Do not call methods on the
  same logger object concurrently.
- Different logger instances can log concurrently to the same process ring. Slot
  reservation uses `write_sequence.compare_exchange_weak()`.
- Shared process state is held with `std::shared_ptr`, so the process ring stays
  alive while logger instances exist.
- Create a separate `LoggerClient("APP", "CTX")` instance for each DLT
  app/context pair that should label records differently.
- If the ring is full, `log()` returns `false` and increments
  the process ring's drop counter returned by `LoggerClient::dropped()`; it does not
  block or overwrite unread records.
- `LoggerClient` releases during destruction. The shared-memory object, file
  descriptor, and monitor thread are cleaned up when the last live
  `LoggerClient` in the process is destroyed.
- Ensure all threads that call `log()` finish before their `LoggerClient`
  objects go out of scope.

Unit Testing

`logger_client_internal.h` exposes `qnx_logger::internal::LogRingWriter` and
`init_memory()` for focused tests of context validation, slot reservation,
message truncation, context tagging, and full-ring drops without starting the
QNX registration thread.

```cpp
#include "logger_client_internal.h"

LogSharedMemory memory;
qnx_logger::internal::init_memory(&memory, 1234);

qnx_logger::internal::LogRingWriter writer("HMI", "MAIN");
writer.write(&memory, "test message");
```
