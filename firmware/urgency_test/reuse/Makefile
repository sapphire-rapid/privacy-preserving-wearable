# ut_reuse: sources urgency_test reuses, compiled unchanged from their home directories
# (nothing is copied).
#   urgency.c    firmware/common   the urgency state machine under test
#   pipeline.c   firmware/fall_imu ring -> 9 features -> LR (thr 0.835) -> trigger (real-pipeline vector)
MODULE = ut_reuse

COMMON_DIR   := $(abspath $(CURDIR)/../../common)
FALL_IMU_DIR := $(abspath $(CURDIR)/../../fall_imu)

SRC = urgency.c pipeline.c
vpath urgency.c $(COMMON_DIR)
vpath pipeline.c $(FALL_IMU_DIR)

include $(RIOTBASE)/Makefile.base
