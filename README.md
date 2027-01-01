## Getting Started
1. Copy `include/ocpp_configuration.def.template` to your include path as `ocpp_configuration.def`.
2. Add or edit entries in the `ocpp_configuration.def` file as needed.
3. Pass in `OCPP_CONFIGURATION_DEFINES=\"ocpp_configuration.def\"` at compile time. Or `ocpp_configuration.def.template` will be used by default.
4. Then, `ocpp_init()`.

See [the examples](examples) for more details.

## Registration

`ocpp_get_registration()` returns `OCPP_REGISTRATION_UNKNOWN` after
`ocpp_init()`. A matching BootNotification result updates it to
`OCPP_REGISTRATION_PENDING`, `OCPP_REGISTRATION_REJECTED`,
`OCPP_REGISTRATION_ACCEPTED`, or `OCPP_REGISTRATION_UNKNOWN` for an unknown
status. The new value is available in the event callback for that result.
Timeouts and CALLERRORs leave the value unchanged. Heartbeat still uses its
existing acceptance flag.
