/*
 * SPDX-FileCopyrightText: 2024 권경환 Kyunghwan Kwon <k@libmcu.org>
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LIBMCU_OCPP_OVERRIDES_H
#define LIBMCU_OCPP_OVERRIDES_H

#if defined(__cplusplus)
extern "C" {
#endif

#include <stddef.h>
#include <stdbool.h>
#include <time.h>

struct ocpp_message;

/**
 * @brief Sends an OCPP message.
 *
 * @param[in] msg A pointer to the OCPP message to be sent.
 * @return An integer indicating the status of the operation. A return value
 *         of 0 indicates success, while any other value indicates an error.
 *
 * @note On an error the message is sent again later. Return -ENODATA if there
 *       is nothing to send for it any more. The message is then discarded, and
 *       the next one goes on. OCPP_EVENT_MESSAGE_FREE is dispatched as usual.
 */
int ocpp_send(const struct ocpp_message *msg);

/**
 * @brief Receives an OCPP message.
 *
 * This function receives an OCPP message from the server. The received message
 * is stored in the provided ocpp_message structure.
 *
 * If the function returns -ENOTSUP, it sends an error response message. In the
 * case of an ENOTSUP error, the last received message time is recorded. For
 * other errors, the time is not recorded.
 *
 * An error response is also sent for other errors than -ENOMSG and -ENOENT if
 * the header was set to that of a CALL. ocpp_get_callerror_reason() tells
 * ocpp_send() then which error it was.
 *
 * @param[out] msg A pointer to the ocpp_message structure where the received
 *             message will be stored.
 * @return An integer indicating the status of the operation. A return value
 *         of 0 indicates success, while any other value indicates an error.
 */
int ocpp_recv(struct ocpp_message *msg);

/**
 * @brief Generates a unique message ID.
 *
 * This function generates a unique message ID for an OCPP message. The
 * generated ID is stored in the provided buffer.
 *
 * @param[in] buf A pointer to the buffer where the generated ID will be stored.
 * @param[in] bufsize The size of the buffer.
 */
void ocpp_generate_message_id(void *buf, size_t bufsize);

/**
 * @brief Returns the time that intervals are measured with.
 *
 * Retries, timeouts, deferred requests and Heartbeat follow it. Timestamps of
 * messages do not, they are of time().
 *
 * The default is time(), so that setting the clock back delays what is waiting
 * and setting it forward hurries it. Override it with a clock that is never
 * set, such as the time since boot, to avoid that.
 *
 * @return Seconds since any point of time. It must not go back or wrap around.
 */
time_t ocpp_get_interval_time(void);

/**
 * @brief Tells whether to keep a stored message from being sent for now.
 *
 * It is asked for the oldest message in the backend each time it is about to be
 * sent, until it returns false. The messages behind it wait as well, so that
 * the order is kept. What is not stored in the backend is not asked for:
 * responses, deferred requests and those of ocpp_push_request_front().
 *
 * It is for an application that has to hold messages back, for example while
 * the server has not accepted the charge point, see ocpp_get_registration().
 * The default is to hold nothing.
 *
 * @note It is called without the lock. The payload can not be read.
 *
 * @param[in] msg The stored message. Its type, role, ID, user context and tag
 *            can be read.
 *
 * @return true to hold it.
 */
bool ocpp_should_hold(const struct ocpp_message *msg);

/**
 * @brief Acquires a lock for OCPP operations.
 *
 * @return An integer indicating the status of the operation. A return value
 *         of 0 indicates that the lock was successfully acquired, while any
 *         other value indicates an error.
 */
int ocpp_lock(void);
int ocpp_unlock(void);

/**
 * @brief Acquires a lock for OCPP configuration operations.
 *
 * @return An integer indicating the status of the operation. A return value
 *         of 0 indicates that the lock was successfully acquired, while any
 *         other value indicates an error.
 */
int ocpp_configuration_lock(void);
int ocpp_configuration_unlock(void);

#if defined(__cplusplus)
}
#endif

#endif /* LIBMCU_OCPP_OVERRIDES_H */
