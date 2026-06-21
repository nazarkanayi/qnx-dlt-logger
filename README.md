# QNX DLT Logger

This repository contains a small QNX logging pipeline that sends application
logs to an external DLT Viewer over UDP.

## Projects

```text
qnx_dlt_logger_client_library_app/
  Producer-side static library and sample client.
  Each client log record carries DLT APP ID and CTX ID.

qnx_dlt_log_gateway/
  QNX gateway daemon.
  Defines the ECU ID, reads client shared-memory rings, builds DLT packets,
  and sends them as UDP datagrams to a PC.
```

The QNX name service endpoint used by both projects is:

```text
qnx_dlt_log_gateway
```

## Build

Build both projects on QNX:

```sh
cd qnx_dlt_log_gateway
make clean
make

cd ../qnx_dlt_logger_client_library_app
make clean
make
```

## Run

Start the gateway first:

```sh
cd qnx_dlt_log_gateway
./qnx_dlt_log_gateway --host <PC_IP> --port 3490 --ecu QNX1
```

Then start the sample client:

```sh
cd ../qnx_dlt_logger_client_library_app
./dlt_logger_client_sample
```

In DLT Viewer on the PC, listen for UDP DLT traffic on port `3490`.

## Client API

```cpp
#include "logger_client.h"

int main()
{
    qnx_logger::LoggerClient logger("HMI", "MAIN");
    logger.log("hello from QNX");
    return 0;
}
```

The gateway owns the ECU ID. Each client logger owns the APP ID and CTX ID.
