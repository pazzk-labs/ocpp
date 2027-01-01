## Getting Started
1. Copy `include/ocpp_configuration.def.template` to your include path as `ocpp_configuration.def`.
2. Add or edit entries in the `ocpp_configuration.def` file as needed.
3. Pass in `OCPP_CONFIGURATION_DEFINES=\"ocpp_configuration.def\"` at compile time. Or `ocpp_configuration.def.template` will be used by default.
4. Then, `ocpp_init()`.

See [the examples](examples) for more details.

## Registration

`ocpp_get_registration()` tells what the last BootNotification answer said. The
library does not hold back any message because of it.

## Messages of an earlier run

A backend may keep messages over a reboot, but the `ctx` stored with them then
points to nowhere. Push them with `ocpp_push_request_tagged()` and find the
context by `ocpp_get_message_tag()`. The tag is one byte, 0 in messages stored
without one.
