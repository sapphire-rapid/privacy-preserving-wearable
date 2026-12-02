# urgency_test - runs the urgency state machine (firmware/common/urgency.c) on the XIAO through
# the SAME vectors as the host test (vectors.h), prints PASS/FAIL per vector and the worst-case
# time of one urgency_update(). Flash: double-tap reset, then `UF2_SOFTDEV=DROP make flash`.
#
#   host test:   gcc -std=c99 -Wall -Wextra -Werror -pedantic -I../common -I. host/test_urgency.c \
#                    ../common/urgency.c -o /tmp/test_urgency && /tmp/test_urgency
APPLICATION = urgency_test

BOARD ?= seeedstudio-xiao-nrf52840-sense
RIOTBASE ?= $(HOME)/riotproject

# ---- reused code, compiled unchanged from its home directory (reuse/Makefile)
FALL_IMU_DIR := $(CURDIR)/../fall_imu
COMMON_DIR   := $(CURDIR)/../common
DIRS += $(CURDIR)/reuse
USEMODULE += ut_reuse
INCLUDES += -I$(COMMON_DIR) -I$(FALL_IMU_DIR) -I$(FALL_IMU_DIR)/include

USEMODULE += ztimer_msec
USEMODULE += ztimer_usec

# the real-pipeline vector runs fall_pipe_push (features: ~350 B stack) from main, and the report
# uses newlib printf with %f: the default ~1.5 kB main stack overflowed (same setting as power_profile)
USEMODULE += printf_float
CFLAGS += -DTHREAD_STACKSIZE_MAIN=4096

# everything (app, reuse module, RIOT) builds with -Werror
CFLAGS += -Werror

# build id printed in the report
APP_GIT_REV := $(shell git -C $(CURDIR) describe --always --dirty 2>/dev/null || echo unknown)
CFLAGS += -DAPP_GIT_REV=\"$(APP_GIT_REV)\"

DEVELHELP ?= 1

include $(RIOTBASE)/Makefile.include
