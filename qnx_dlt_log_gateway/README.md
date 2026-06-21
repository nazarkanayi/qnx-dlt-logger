# QNX DLT Log Gateway

This project is the external-output side of `qnx_dlt_logger_client_library_app`.
Applications link `libqnx_dlt_logger_client.a`; this gateway maps each
registered process shared-memory ring, converts log records to DLT text
packets, and sends them as UDP datagrams to an external PC.

The gateway attaches this QNX name service endpoint:

```text
qnx_dlt_log_gateway
```

## Build

```sh
make
```

## Run

Terminal 1:

```sh
./qnx_dlt_log_gateway --host 192.168.1.25 --ecu QNX1 --port 3490
```

Terminal 2:

```sh
../qnx_dlt_logger_client_library_app/dlt_logger_client_sample
```

Replace `192.168.1.25` with the IP address of the PC running DLT Viewer. The
gateway does not wait for a connection; every log record is sent immediately
with UDP `sendto()`.

## Packet Mapping

Each `LogSlot` is mapped as:

```text
ECU ID       -- --ecu value, default QNX1
Application  -- LogSlot app_id, set by each client app
Context      -- LogSlot context_id, set by each client app
Payload      -- LogSlot message text
Timestamp    -- LogSlot timestamp_ns converted to DLT timestamp fields
```

Version 1 keeps the old non-DLT client project unchanged. The next useful steps
are adding severity to `LogSlot`, optional broadcast or multicast output, and
validating the exact UDP framing expected by your chosen DLT Viewer setup.
