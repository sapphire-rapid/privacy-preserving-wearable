# pp_reuse: the fall_imu and mesh_node sources power_profile reuses, compiled
# unchanged from their home directories (nothing is copied).
#   imu.c          fall_imu      LSM6DS3TR-C DRDY sampler, 26 Hz
#   pipeline.c     fall_imu      ring -> 9 features -> LR (thr 0.835) -> trigger
#   max30102_hr.c  mesh_node     MAX30102 SpO2 100 Hz, FIFO drain, HR peaks
MODULE = pp_reuse

FALL_IMU_DIR  := $(abspath $(CURDIR)/../../fall_imu)
MESH_NODE_DIR := $(abspath $(CURDIR)/../../mesh/mesh_node)

SRC = imu.c pipeline.c max30102_hr.c
vpath imu.c $(FALL_IMU_DIR)
vpath pipeline.c $(FALL_IMU_DIR)
vpath max30102_hr.c $(MESH_NODE_DIR)

include $(RIOTBASE)/Makefile.base
