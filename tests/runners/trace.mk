# SPDX-License-Identifier: MIT

COMPONENT_NAME = Trace

SRC_FILES = \
	../src/ocpp.c \
	../src/overrides.c \
	../src/memory_backend.c \
	../src/strconv.c \
	../src/core/configuration.c

TEST_SRC_FILES = \
	src/trace_test.cpp \
	src/test_all.cpp

INCLUDE_DIRS = \
	$(CPPUTEST_HOME)/include \
	../include

CPPUTEST_CPPFLAGS = -DOCPP_DEFAULT_TX_TIMEOUT_SEC=5 -DOCPP_DEFAULT_TX_RETRIES=2

# Keep objects built with the trace runner's flags separate from core.mk.
override CPPUTEST_OBJS_DIR = $(TEST_BUILDIR)/trace-objs

include runners/MakefileRunner
