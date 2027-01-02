/*
 * SPDX-FileCopyrightText: 2024 권경환 Kyunghwan Kwon <k@libmcu.org>
 *
 * SPDX-License-Identifier: MIT
 */

#include "ocpp/overrides.h"
#include <time.h>
#include <stdio.h>

void __attribute__((weak)) ocpp_generate_message_id(void *buf, size_t bufsize)
{
	snprintf(buf, bufsize, "%lu", (unsigned long)time(NULL));
}

bool __attribute__((weak)) ocpp_should_hold(const struct ocpp_message *msg)
{
	(void)msg;
	return false;
}

time_t __attribute__((weak)) ocpp_get_interval_time(void)
{
	return time(NULL);
}
