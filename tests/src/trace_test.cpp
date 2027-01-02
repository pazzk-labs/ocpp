/* SPDX-License-Identifier: MIT */

#include "CppUTest/TestHarness.h"

#include "ocpp/memory_backend.h"
#include "ocpp/ocpp.h"
#include "ocpp/strconv.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <string>

static time_t now;
static time_t clock_offset; /* how far the wall clock is set off */
static unsigned next_id;
static unsigned send_failures;
static std::string trace;
static struct {
	const char *id;
	ocpp_message_role_t role;
	ocpp_message_t type;
	const void *payload;
	size_t size;
	int result;
} incoming;

static std::string hex(const void *data, size_t size)
{
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	const char digits[] = "0123456789abcdef";
	std::string result;
	for (size_t i = 0; i < size; i++) {
		result += digits[bytes[i] >> 4];
		result += digits[bytes[i] & 0xf];
	}
	return result;
}

static void record(const char *event, ocpp_message_role_t role,
		ocpp_message_t type, const char *id, const void *data,
		size_t size)
{
	char line[128];
	snprintf(line, sizeof(line), "%lld %s %d %s %s",
			static_cast<long long>(now), event, role,
			ocpp_stringify_type(type), id);
	trace += line;
	if (size) {
		trace += ' ';
		trace += hex(data, size);
	}
	trace += '\n';
}

static void record(const char *event, const struct ocpp_message *msg)
{
	uint8_t payload[64];
	const size_t size = ocpp_get_message_payload_size(msg);
	CHECK_TRUE(size <= sizeof(payload));
	LONGS_EQUAL(size, ocpp_read_payload(msg, payload, sizeof(payload)));
	record(event, ocpp_get_message_role(msg), ocpp_get_message_type(msg),
			ocpp_get_message_id(msg), payload, size);
}

time_t time(time_t *out)
{
	if (out) {
		*out = now + clock_offset;
	}
	return now + clock_offset;
}

time_t ocpp_get_interval_time(void)
{
	return now;
}

void ocpp_generate_message_id(void *buf, size_t size)
{
	snprintf(static_cast<char *>(buf), size, "m%u", ++next_id);
}

static ocpp_registration_t registration_when_sending;
static int reason_when_sending;

int ocpp_send(const struct ocpp_message *msg)
{
	if (send_failures) {
		--send_failures;
		record("send-failed", msg);
		return -EIO;
	}
	record("send", msg);
	reason_when_sending = ocpp_get_callerror_reason(msg);
	registration_when_sending = ocpp_get_registration();
	return 0;
}

int ocpp_recv(struct ocpp_message *msg)
{
	if (!incoming.id) {
		return -ENOMSG;
	}
	const char *id = incoming.id;
	incoming.id = NULL;
	CHECK_EQUAL(0, ocpp_set_message_header(msg, incoming.role, incoming.type,
			reinterpret_cast<const uint8_t *>(id), strlen(id)));
	CHECK_EQUAL(0, ocpp_copy_payload(msg, incoming.payload, incoming.size));
	return incoming.result;
}

/* The lock is not recursive in real ports. */
static bool locked;
int ocpp_lock(void) { CHECK_FALSE(locked); locked = true; return 0; }
int ocpp_unlock(void) { CHECK_TRUE(locked); locked = false; return 0; }
int ocpp_configuration_lock(void) { return 0; }
int ocpp_configuration_unlock(void) { return 0; }

static void on_event(ocpp_event_t event, const struct ocpp_message *msg, void *ctx)
{
	if (event == OCPP_EVENT_MESSAGE_FREE) {
		record("free", msg);
		return;
	}

	if (ctx) {
		*static_cast<ocpp_registration_t *>(ctx) = ocpp_get_registration();
	}

	char label[32];
	snprintf(label, sizeof(label), "rx(%d)", event);
	record(label, msg);
	if (event == OCPP_EVENT_MESSAGE_INCOMING &&
			ocpp_get_message_role(msg) == OCPP_MSG_ROLE_CALL) {
		CHECK_EQUAL(0, ocpp_push_response(msg, "ok", 2, false, NULL));
	}
}

static int (*backend_drop)(struct ocpp_backend *, size_t);

static int trace_drop(struct ocpp_backend *backend, size_t count)
{
	const struct ocpp_backend_api *api =
		reinterpret_cast<const struct ocpp_backend_api *>(backend);
	struct ocpp_backend_message msg;
	uint8_t payload[64];
	LONGS_EQUAL(1, count);
	CHECK_EQUAL(0, api->peek(backend, &msg, sizeof(msg)));
	CHECK_TRUE(msg.payload_size <= sizeof(payload));
	LONGS_EQUAL(msg.payload_size,
			api->peek_payload(backend, payload, sizeof(payload)));
	record("drop", static_cast<ocpp_message_role_t>(msg.header.role),
			static_cast<ocpp_message_t>(msg.header.type),
			msg.header.id, payload, msg.payload_size);
	return backend_drop(backend, count);
}

TEST_GROUP(Trace) {
	struct ocpp_backend *backend;

	void setup()
	{
		now = 0;
		clock_offset = 0;
		reason_when_sending = 0;
		next_id = 0;
		send_failures = 0;
		incoming.id = NULL;
		trace.clear();
		backend = ocpp_memory_backend_create();
		CHECK_TRUE(backend);
		struct ocpp_backend_api *api =
			reinterpret_cast<struct ocpp_backend_api *>(backend);
		backend_drop = api->drop;
		api->drop = trace_drop;
		CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	}

	void teardown()
	{
		ocpp_deinit();
		ocpp_memory_backend_destroy(backend);
		// Release any capacity acquired during this test.
		std::string().swap(trace);
	}

	void advance(time_t until)
	{
		while (now < until) {
			++now;
			CHECK_EQUAL(0, ocpp_step());
		}
	}

	void receive(time_t at, ocpp_message_role_t role, ocpp_message_t type,
			const char *id, const void *data = NULL, size_t size = 0,
			int result = 0)
	{
		advance(at - 1);
		incoming.id = id;
		incoming.role = role;
		incoming.type = type;
		incoming.payload = data;
		incoming.size = size;
		incoming.result = result;
		advance(at);
		CHECK_TRUE(incoming.id == NULL);
	}

	void boot_answer(time_t at, const char *id, ocpp_boot_status_t status)
	{
		struct ocpp_BootNotification_conf answer;
		memset(&answer, 0, sizeof(answer));
		answer.status = status;
		receive(at, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_BOOTNOTIFICATION,
				id, &answer, sizeof(answer));
	}
};

static std::string boot_bytes(ocpp_boot_status_t status)
{
	struct ocpp_BootNotification_conf answer;
	memset(&answer, 0, sizeof(answer));
	answer.status = status;
	return hex(&answer, sizeof(answer));
}

TEST(Trace, BootStatusesAndHeartbeatIdle)
{
	const uint32_t interval = 4;
	CHECK_EQUAL(0, ocpp_set_configuration("HeartbeatInterval",
			&interval, sizeof(interval)));

	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_BOOTNOTIFICATION, "p", 1, NULL));
	boot_answer(2, "m1", OCPP_BOOT_STATUS_PENDING);
	advance(7);
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_BOOTNOTIFICATION, "r", 1, NULL));
	boot_answer(9, "m2", OCPP_BOOT_STATUS_REJECTED);
	advance(14);
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_BOOTNOTIFICATION, "a", 1, NULL));
	boot_answer(16, "m3", OCPP_BOOT_STATUS_ACCEPTED);
	receive(19, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv1", "reset", 5);
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_BOOTNOTIFICATION, "r", 1, NULL));
	boot_answer(22, "m4", OCPP_BOOT_STATUS_REJECTED);
	receive(25, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv2", "r", 1);
	receive(30, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_HEARTBEAT, "m5");
	advance(33);

	// Pending and Rejected retire the boot request without retry. A later
	// Rejected also leaves the earlier acceptance latched for Heartbeat.
	const std::string expected =
		"1 send 2 BootNotification m1 70\n"
		"2 rx(0) 3 BootNotification m1 " + boot_bytes(OCPP_BOOT_STATUS_PENDING) + "\n"
		"2 free 2 BootNotification m1 70\n"
		"2 drop 2 BootNotification m1 70\n"
		"8 send 2 BootNotification m2 72\n"
		"9 rx(0) 3 BootNotification m2 " + boot_bytes(OCPP_BOOT_STATUS_REJECTED) + "\n"
		"9 free 2 BootNotification m2 72\n"
		"9 drop 2 BootNotification m2 72\n"
		"15 send 2 BootNotification m3 61\n"
		"16 rx(0) 3 BootNotification m3 " + boot_bytes(OCPP_BOOT_STATUS_ACCEPTED) + "\n"
		"16 free 2 BootNotification m3 61\n"
		"16 drop 2 BootNotification m3 61\n"
		"19 rx(0) 2 Reset srv1 7265736574\n"
		"20 send 3 Reset srv1 6f6b\n"
		"20 free 3 Reset srv1 6f6b\n"
		"21 send 2 BootNotification m4 72\n"
		"22 rx(0) 3 BootNotification m4 " + boot_bytes(OCPP_BOOT_STATUS_REJECTED) + "\n"
		"22 free 2 BootNotification m4 72\n"
		"22 drop 2 BootNotification m4 72\n"
		"25 rx(0) 2 Reset srv2 72\n"
		"26 send 3 Reset srv2 6f6b\n"
		"26 free 3 Reset srv2 6f6b\n"
		"29 send 2 Heartbeat m5\n"
		"30 rx(0) 3 Heartbeat m5\n"
		"30 free 2 Heartbeat m5\n";
	STRCMP_EQUAL(expected.c_str(), trace.c_str());
}

TEST(Trace, BootTimeoutAndFailedSendKeepSameId)
{
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_BOOTNOTIFICATION, "a", 1, NULL));
	send_failures = 1;
	boot_answer(12, "m1", OCPP_BOOT_STATUS_ACCEPTED);
	const std::string expected =
		"1 send-failed 2 BootNotification m1 61\n"
		"6 send 2 BootNotification m1 61\n"
		"11 send 2 BootNotification m1 61\n"
		"12 rx(0) 3 BootNotification m1 " + boot_bytes(OCPP_BOOT_STATUS_ACCEPTED) + "\n"
		"12 free 2 BootNotification m1 61\n"
		"12 drop 2 BootNotification m1 61\n";
	STRCMP_EQUAL(expected.c_str(), trace.c_str());
}

TEST(Trace, SendFailureExhaustion)
{
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "a", 1, NULL));
	send_failures = 2;
	advance(12);

	STRCMP_EQUAL(
		"1 send-failed 2 Authorize m1 61\n"
		"6 send-failed 2 Authorize m1 61\n"
		"6 free 2 Authorize m1 61\n"
		"6 drop 2 Authorize m1 61\n", trace.c_str());
}

TEST(Trace, TimeoutExhaustionAndServerCallsWhileWaiting)
{
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "auth", 4, NULL));
	receive(2, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv1", "r", 1);
	receive(3, OCPP_MSG_ROLE_CALL, OCPP_MSG_REMOTE_START_TRANSACTION,
			"srv2", NULL, 0, -ENOTSUP);
	advance(13);

	// Even replies to inbound CALLs wait behind an unrelated outbound CALL
	// including its retry. This also delays the automatic CALLERROR.
	const std::string expected =
		"1 send 2 Authorize m1 61757468\n"
		"2 rx(0) 2 Reset srv1 72\n"
		"3 rx(" + std::to_string(-ENOTSUP) + ") 2 RemoteStartTransaction srv2\n"
		"6 send 2 Authorize m1 61757468\n"
		"11 free 2 Authorize m1 61757468\n"
		"11 drop 2 Authorize m1 61757468\n"
		"11 send 3 Reset srv1 6f6b\n"
		"11 free 3 Reset srv1 6f6b\n"
		"12 send 4 RemoteStartTransaction srv2\n"
		"12 free 4 RemoteStartTransaction srv2\n";
	STRCMP_EQUAL(expected.c_str(), trace.c_str());
}

TEST(Trace, CallErrorsUseTransactionBackoffOnly)
{
	const uint32_t attempts = 3;
	const uint32_t interval = 3;
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageAttempts",
			&attempts, sizeof(attempts)));
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageRetryInterval",
			&interval, sizeof(interval)));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_START_TRANSACTION, "tx", 2, NULL));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "a", 1, NULL));
	receive(2, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_START_TRANSACTION, "m1", "e", 1);
	receive(6, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_START_TRANSACTION, "m1", "e", 1);
	receive(13, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_START_TRANSACTION, "m1", "e", 1);
	receive(15, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_AUTHORIZE, "m2", "e", 1);
	advance(22);

	STRCMP_EQUAL(
		"1 send 2 StartTransaction m1 7478\n"
		"2 rx(0) 4 StartTransaction m1 65\n"
		"5 send 2 StartTransaction m1 7478\n"
		"6 rx(0) 4 StartTransaction m1 65\n"
		"12 send 2 StartTransaction m1 7478\n"
		"13 rx(0) 4 StartTransaction m1 65\n"
		"13 free 2 StartTransaction m1 7478\n"
		"13 drop 2 StartTransaction m1 7478\n"
		"14 send 2 Authorize m2 61\n"
		"15 rx(0) 4 Authorize m2 65\n"
		"15 free 2 Authorize m2 61\n"
		"15 drop 2 Authorize m2 61\n", trace.c_str());
}

TEST(Trace, UnansweredSendsDoNotCountAsErrors)
{
	const uint32_t attempts = 3;
	const uint32_t interval = 3;
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageAttempts",
			&attempts, sizeof(attempts)));
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageRetryInterval",
			&interval, sizeof(interval)));

	const ocpp_message_t types[] = { OCPP_MSG_START_TRANSACTION,
		OCPP_MSG_STOP_TRANSACTION, OCPP_MSG_METER_VALUES };
	for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++) {
		CHECK_EQUAL(0, ocpp_push_request(types[i], "a", 1, NULL));
		send_failures = 5;
		advance(now + 200);
		LONGS_EQUAL(0, send_failures);

		char id[8];
		snprintf(id, sizeof(id), "m%u", next_id);
		for (uint32_t n = 1; n < attempts; n++) {
			trace.clear();
			receive(now + 1, OCPP_MSG_ROLE_CALLERROR, types[i], id);
			CHECK_TRUE(trace.find(" drop ") == std::string::npos);

			/* waits for the interval times the number of errors */
			trace.clear();
			advance(now + (time_t)(interval * n) - 1);
			CHECK_TRUE(trace.find(" send ") == std::string::npos);
			advance(now + 1);
			CHECK_TRUE(trace.find(" send ") != std::string::npos);
		}
		receive(now + 1, OCPP_MSG_ROLE_CALLERROR, types[i], id);
		CHECK_TRUE(trace.find(" drop ") != std::string::npos);
	}
}

TEST(Trace, ErrorsAreCountedPerMessage)
{
	const uint32_t attempts = 2;
	const uint32_t interval = 3;
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageAttempts",
			&attempts, sizeof(attempts)));
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageRetryInterval",
			&interval, sizeof(interval)));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_START_TRANSACTION, "a", 1, NULL));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_STOP_TRANSACTION, "b", 1, NULL));
	receive(2, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_START_TRANSACTION, "m1", "e", 1);
	receive(6, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_START_TRANSACTION, "m1");
	CHECK_TRUE(trace.find("6 drop 2 StartTransaction") != std::string::npos);

	/* the error of the previous message is not inherited */
	trace.clear();
	receive(8, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_STOP_TRANSACTION, "m2", "e", 1);
	CHECK_TRUE(trace.find(" drop ") == std::string::npos);
	receive(12, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_STOP_TRANSACTION, "m2", "e", 1);
	CHECK_TRUE(trace.find("12 drop 2 StopTransaction") != std::string::npos);
}

TEST(Trace, LongRetryIntervalDoesNotWrapAround)
{
	const uint32_t attempts = 5;
	const uint32_t interval = 0x7fffffff;
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageAttempts",
			&attempts, sizeof(attempts)));
	CHECK_EQUAL(0, ocpp_set_configuration("TransactionMessageRetryInterval",
			&interval, sizeof(interval)));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_STOP_TRANSACTION, "a", 1, NULL));
	for (time_t n = 1; n <= 3; n++) {
		receive(now + 1, OCPP_MSG_ROLE_CALLERROR,
				OCPP_MSG_STOP_TRANSACTION, "m1", "e", 1);
		trace.clear();
		now += (time_t)interval * n - 2;
		ocpp_step();
		CHECK_TRUE(trace.find(" send ") == std::string::npos);
		now += 2;
		ocpp_step();
		CHECK_TRUE(trace.find(" send ") != std::string::npos);
	}
}

TEST(Trace, FailedSendsNeverDropBootAndTransactionMessages)
{
	const ocpp_message_t types[] = { OCPP_MSG_BOOTNOTIFICATION,
		OCPP_MSG_START_TRANSACTION, OCPP_MSG_STOP_TRANSACTION };
	for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++) {
		CHECK_EQUAL(0, ocpp_push_request(types[i], "a", 1, NULL));
		trace.clear();
		send_failures = 5;
		advance(now + 200);
		LONGS_EQUAL(0, send_failures);
		CHECK_TRUE(trace.find(" send 2 ") != std::string::npos);
		CHECK_TRUE(trace.find(" free ") == std::string::npos);
		CHECK_TRUE(trace.find(" drop ") == std::string::npos);

		char id[8];
		snprintf(id, sizeof(id), "m%u", next_id);
		receive(now + 1, OCPP_MSG_ROLE_CALLRESULT, types[i], id);
		CHECK_TRUE(trace.find(" drop ") != std::string::npos);
	}
}

TEST(Trace, NoHeartbeatWhileMessagesAreStored)
{
	const uint32_t interval = 10;
	CHECK_EQUAL(0, ocpp_set_configuration("HeartbeatInterval",
			&interval, sizeof(interval)));
	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, NULL, 0, NULL));
	boot_answer(2, "m1", OCPP_BOOT_STATUS_ACCEPTED);
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_START_TRANSACTION, "a", 1, NULL));
	struct ocpp_backend_api *api =
		reinterpret_cast<struct ocpp_backend_api *>(backend);
	int (*peek)(struct ocpp_backend *, struct ocpp_backend_message *, size_t)
		= api->peek;
	// The record is there but cannot be read for now.
	api->peek = [](struct ocpp_backend *, struct ocpp_backend_message *,
			size_t) { return -EIO; };
	trace.clear();
	advance(100);
	STRCMP_EQUAL("", trace.c_str());
	api->peek = peek;
	advance(now + 1);
	CHECK_TRUE(trace.find("StartTransaction") != std::string::npos);
}

TEST(Trace, StoredRecordKeepsTimeOfPush)
{
	now = 7;
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "a", 1, NULL));
	const struct ocpp_backend_api *api =
		reinterpret_cast<const struct ocpp_backend_api *>(backend);
	struct ocpp_backend_message msg;
	CHECK_EQUAL(0, api->peek(backend, &msg, sizeof(msg)));
	LONGS_EQUAL(7, msg.header.timestamp);
}

TEST(Trace, RetryIsNotDelayed_WhenClockIsSetBack)
{
	clock_offset = 1000000;
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_START_TRANSACTION, "a", 1, NULL));
	advance(1);
	clock_offset = 0;
	advance(5);
	STRCMP_EQUAL("1 send 2 StartTransaction m1 61\n", trace.c_str());
	trace.clear();
	advance(6); /* OCPP_DEFAULT_TX_TIMEOUT_SEC */
	advance(7);
	STRCMP_EQUAL("6 send 2 StartTransaction m1 61\n", trace.c_str());
}

TEST(Trace, RetryIsNotHurried_WhenClockIsSetForward)
{
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_START_TRANSACTION, "a", 1, NULL));
	advance(1);
	clock_offset = 1000000;
	trace.clear();
	advance(5);
	STRCMP_EQUAL("", trace.c_str());
}

TEST(Trace, DeferredRequestAndHeartbeatKeepTheirIntervals_WhenClockIsSet)
{
	const uint32_t interval = 20;
	CHECK_EQUAL(0, ocpp_set_configuration("HeartbeatInterval",
			&interval, sizeof(interval)));
	clock_offset = 1000000;
	CHECK_EQUAL(0, ocpp_push_request_defer(OCPP_MSG_BOOTNOTIFICATION,
			"b", 1, 10, NULL));
	clock_offset = 0;
	advance(10);
	STRCMP_EQUAL("", trace.c_str());
	boot_answer(12, "m1", OCPP_BOOT_STATUS_ACCEPTED);
	CHECK_TRUE(trace.find("11 send 2 BootNotification m1") != std::string::npos);

	trace.clear();
	clock_offset = 1000000;
	advance(31);
	STRCMP_EQUAL("", trace.c_str());
	advance(32);
	STRCMP_EQUAL("32 send 2 Heartbeat m2\n", trace.c_str());
}

TEST(Trace, TimestampsAreOfTheWallClock)
{
	now = 7;
	clock_offset = 1000;
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "a", 1, NULL));
	const struct ocpp_backend_api *api =
		reinterpret_cast<const struct ocpp_backend_api *>(backend);
	struct ocpp_backend_message msg;
	CHECK_EQUAL(0, api->peek(backend, &msg, sizeof(msg)));
	LONGS_EQUAL(1007, msg.header.timestamp);
}

TEST(Trace, CallerrorTellsWhyItIsSent)
{
	receive(1, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv1", NULL, 0, -EBADMSG);
	advance(2);
	CHECK_TRUE(trace.find("2 send 4 Reset srv1") != std::string::npos);
	LONGS_EQUAL(-EBADMSG, reason_when_sending);

	receive(3, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv2", NULL, 0, -ENOTSUP);
	advance(4);
	CHECK_TRUE(trace.find("send 4 Reset srv2") != std::string::npos);
	LONGS_EQUAL(-ENOTSUP, reason_when_sending);

	/* not of the one before */
	receive(5, OCPP_MSG_ROLE_CALL, OCPP_MSG_RESET, "srv3");
	advance(6);
	CHECK_TRUE(trace.find("send 3 Reset srv3") != std::string::npos);
	LONGS_EQUAL(0, reason_when_sending);
	LONGS_EQUAL(0, ocpp_get_callerror_reason(NULL));
}

TEST(Trace, CallerrorOfTheApplicationHasNoReason)
{
	uint8_t buf[sizeof(struct ocpp_backend_message) + sizeof(void *)] = { 0, };
	struct ocpp_message *req = reinterpret_cast<struct ocpp_message *>(buf);
	CHECK_EQUAL(0, ocpp_set_message_header(req, OCPP_MSG_ROLE_CALL,
			OCPP_MSG_RESET, reinterpret_cast<const uint8_t *>("srv1"), 4));
	CHECK_EQUAL(0, ocpp_push_response(req, NULL, 0, true, NULL));
	reason_when_sending = 1;
	advance(1);
	CHECK_TRUE(trace.find("send 4 Reset srv1") != std::string::npos);
	LONGS_EQUAL(0, reason_when_sending);
}

TEST(Trace, EarlierQueueWithDeferredAndFrontRequests)
{
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "old", 3, NULL));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_STATUS_NOTIFICATION, "fifo", 4, NULL));
	// Simulate restart before either record was loaded. Deinit clears the backend.
	now = 10;
	CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	CHECK_EQUAL(0, ocpp_push_request_defer(OCPP_MSG_METER_VALUES,
			"defer", 5, 4, NULL));
	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, "front", 5, NULL));
	boot_answer(12, "m4", OCPP_BOOT_STATUS_ACCEPTED);
	receive(14, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_AUTHORIZE, "m1");
	receive(16, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_METER_VALUES, "m3");
	receive(18, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_STATUS_NOTIFICATION, "m2");

	// Timers move to ready only after the send phase, and then take
	// precedence over the next backend head.
	const std::string expected =
		"11 send 2 BootNotification m4 66726f6e74\n"
		"12 rx(0) 3 BootNotification m4 " + boot_bytes(OCPP_BOOT_STATUS_ACCEPTED) + "\n"
		"12 free 2 BootNotification m4 66726f6e74\n"
		"13 send 2 Authorize m1 6f6c64\n"
		"14 rx(0) 3 Authorize m1\n"
		"14 free 2 Authorize m1 6f6c64\n"
		"14 drop 2 Authorize m1 6f6c64\n"
		"15 send 2 MeterValues m3 6465666572\n"
		"16 rx(0) 3 MeterValues m3\n"
		"16 free 2 MeterValues m3 6465666572\n"
		"17 send 2 StatusNotification m2 6669666f\n"
		"18 rx(0) 3 StatusNotification m2\n"
		"18 free 2 StatusNotification m2 6669666f\n"
		"18 drop 2 StatusNotification m2 6669666f\n";
	STRCMP_EQUAL(expected.c_str(), trace.c_str());
}

TEST(Trace, RegistrationTracksMatchingBootResults)
{
	ocpp_registration_t observed = OCPP_REGISTRATION_UNKNOWN;
	CHECK_EQUAL(0, ocpp_init(backend, on_event, &observed));
	LONGS_EQUAL(OCPP_REGISTRATION_UNKNOWN, ocpp_get_registration());

	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, NULL, 0, NULL));
	boot_answer(2, "m1", OCPP_BOOT_STATUS_PENDING);
	LONGS_EQUAL(OCPP_REGISTRATION_PENDING, observed);

	boot_answer(3, "m1", OCPP_BOOT_STATUS_ACCEPTED);
	LONGS_EQUAL(OCPP_REGISTRATION_PENDING, observed);

	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, NULL, 0, NULL));
	receive(5, OCPP_MSG_ROLE_CALLERROR, OCPP_MSG_BOOTNOTIFICATION, "m2");
	LONGS_EQUAL(OCPP_REGISTRATION_PENDING, observed);

	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, NULL, 0, NULL));
	boot_answer(7, "m3", OCPP_BOOT_STATUS_ACCEPTED);
	LONGS_EQUAL(OCPP_REGISTRATION_ACCEPTED, observed);

	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_BOOTNOTIFICATION, NULL, 0, NULL));
	boot_answer(9, "m4", OCPP_BOOT_STATUS_REJECTED);
	LONGS_EQUAL(OCPP_REGISTRATION_REJECTED, observed);
	LONGS_EQUAL(OCPP_REGISTRATION_REJECTED, ocpp_get_registration());

	CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	LONGS_EQUAL(OCPP_REGISTRATION_UNKNOWN, ocpp_get_registration());
}

static_assert(offsetof(struct ocpp_backend_message_header, tag) == 39,
		"the tag takes the padding byte of older records");
static_assert(offsetof(struct ocpp_backend_message_header, timestamp) == 40,
		"legacy timestamp offset");
static_assert(offsetof(struct ocpp_backend_message_header, custom) == 48,
		"legacy context offset");
static_assert(offsetof(struct ocpp_backend_message, payload) == 52 + sizeof(void *),
		"legacy payload offset");

static void check_identity(const struct ocpp_message *msg,
		uint8_t tag, const void *ctx)
{
	CHECK_TRUE(msg);
	LONGS_EQUAL(tag, ocpp_get_message_tag(msg));
	POINTERS_EQUAL(ctx, ocpp_get_message_user_ctx(msg));
}

TEST(Trace, TaggedIdentitySurvivesReinitAndRetry)
{
	int old_ctx;
	int fresh_ctx;
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "old", 3, &old_ctx));
	CHECK_EQUAL(0, ocpp_push_request_tagged(OCPP_MSG_METER_VALUES,
			"tagged", 6, &old_ctx, 255));

	CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	CHECK_EQUAL(0, ocpp_push_request_tagged(OCPP_MSG_STATUS_NOTIFICATION,
			"fresh", 5, &fresh_ctx, 42));
	CHECK_EQUAL(0, ocpp_push_request_front(OCPP_MSG_HEARTBEAT, NULL, 0, NULL));

	advance(1);
	check_identity(ocpp_get_message_by_id("m4"), 0, NULL);
	receive(2, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_HEARTBEAT, "m4");
	advance(3);
	check_identity(ocpp_get_message_by_id("m1"), 0, &old_ctx);
	receive(4, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_AUTHORIZE, "m1");
	advance(5);
	check_identity(ocpp_get_message_by_id("m2"), 255, &old_ctx);
	advance(10);
	check_identity(ocpp_get_message_by_id("m2"), 255, &old_ctx);
	receive(11, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_METER_VALUES, "m2");
	advance(12);
	check_identity(ocpp_get_message_by_id("m3"), 42, &fresh_ctx);
	receive(13, OCPP_MSG_ROLE_CALLRESULT, OCPP_MSG_STATUS_NOTIFICATION, "m3");
}

static bool check_stored_tag(const struct ocpp_message *msg, void *ctx)
{
	check_identity(msg, 200, ctx);
	STRCMP_EQUAL("m1", ocpp_get_message_id(msg));
	LONGS_EQUAL(3, ocpp_get_message_payload_size(msg));
	return true;
}

TEST(Trace, TaggedRecordWithNoBackendCountRemainsStored)
{
	struct ocpp_backend_api *api =
		reinterpret_cast<struct ocpp_backend_api *>(backend);
	api->count = NULL;
	int ctx;
	CHECK_EQUAL(0, ocpp_push_request_tagged(OCPP_MSG_AUTHORIZE,
			"tag", 3, &ctx, 200));
	CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	advance(10);
	STRCMP_EQUAL("", trace.c_str());
	LONGS_EQUAL(0, ocpp_iterate_stored_requests(check_stored_tag, &ctx));
	LONGS_EQUAL(0, ocpp_get_message_tag(NULL));
}

static bool count_stored(const struct ocpp_message *msg, void *ctx)
{
	(void)msg;
	unsigned *left = (unsigned *)ctx;
	*left -= 1;
	return *left != 0;
}

static int fail_foreach(struct ocpp_backend *self,
		ocpp_backend_foreach_cb_t cb, void *cb_ctx)
{
	struct ocpp_backend_message msg;
	memset(&msg, 0, sizeof(msg));
	(void)self;
	(*cb)(&msg, cb_ctx);
	return -EIO;
}

TEST(Trace, ShouldTellWhetherAllStoredRequestsWereGiven)
{
	struct ocpp_backend_api *api =
		reinterpret_cast<struct ocpp_backend_api *>(backend);
	CHECK_EQUAL(0, ocpp_init(backend, on_event, NULL));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "a", 1, NULL));
	CHECK_EQUAL(0, ocpp_push_request(OCPP_MSG_AUTHORIZE, "b", 1, NULL));

	unsigned left = 10;
	LONGS_EQUAL(0, ocpp_iterate_stored_requests(count_stored, &left));
	UNSIGNED_LONGS_EQUAL(8, left);
	left = 1; /* stopped after the first one, which is not an error */
	LONGS_EQUAL(0, ocpp_iterate_stored_requests(count_stored, &left));
	UNSIGNED_LONGS_EQUAL(0, left);

	api->foreach = fail_foreach;
	left = 10;
	LONGS_EQUAL(-EIO, ocpp_iterate_stored_requests(count_stored, &left));
	UNSIGNED_LONGS_EQUAL(9, left);

	api->foreach = NULL;
	LONGS_EQUAL(-ENOTSUP, ocpp_iterate_stored_requests(count_stored, &left));
}
