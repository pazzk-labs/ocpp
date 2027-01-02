## Getting Started
1. Copy `include/ocpp_configuration.def.template` to your include path as `ocpp_configuration.def`.
2. Add or edit entries in the `ocpp_configuration.def` file as needed.
3. Pass in `OCPP_CONFIGURATION_DEFINES=\"ocpp_configuration.def\"` at compile time. Or `ocpp_configuration.def.template` will be used by default.
4. Then, `ocpp_init()`.

See [the examples](examples) for more details.

## Registration

`ocpp_get_registration()` tells what the last BootNotification answer said. The
library does not hold back any message because of it by itself. Override
`ocpp_should_hold()` to keep stored messages until the charge point is accepted.
`ocpp_cancel_deferred()` removes a BootNotification that is still scheduled when
it is not needed any more.

## Clock

Retries, timeouts and Heartbeat are measured with `time()` by default, so they
are late or early when the clock is set. Override `ocpp_get_interval_time()`
with the time since boot to keep them apart from it.

## Error responses

When `ocpp_recv()` fails for a request, the library answers with a CALLERROR.
`ocpp_get_callerror_reason()` tells `ocpp_send()` the error, to choose the error
code by.

## Messages of an earlier run

A backend may keep messages over a reboot, but the `ctx` stored with them then
points to nowhere. Push them with `ocpp_push_request_tagged()` and find the
context by `ocpp_get_message_tag()`. The tag is one byte, 0 in messages stored
without one.
