# power_profile - per-state current measurement firmware (multimeter in series
# with the battery). See README.md for the procedure.
#
#   make                 serial build: one summary line per phase on USB CDC-ACM
#   make BATTERY=1       battery build: stdio_null, no USB stack at all
#
# Always flashed with UF2_SOFTDEV=DROP (Adafruit UF2 bootloader, no SoftDevice).
APPLICATION = power_profile

BOARD ?= seeedstudio-xiao-nrf52840-sense
RIOTBASE ?= $(HOME)/riotproject

BATTERY ?= 0

# Separate bin dir per variant so the two builds never mix objects
ifeq (1,$(BATTERY))
  BINDIR ?= $(CURDIR)/bin/$(BOARD)-battery
else
  BINDIR ?= $(CURDIR)/bin/$(BOARD)-serial
endif

# ---- reused code, compiled unchanged from its home directory (reuse/Makefile)
FALL_IMU_DIR  := $(CURDIR)/../fall_imu
MESH_NODE_DIR := $(CURDIR)/../mesh/mesh_node
DIRS += $(CURDIR)/reuse
USEMODULE += pp_reuse
INCLUDES += -I$(FALL_IMU_DIR) -I$(FALL_IMU_DIR)/include -I$(MESH_NODE_DIR)
CFLAGS += -DMESH_ROLE_HR=1          # max30102_hr.c: real driver, not the relay stubs

# +8 dBm TX power (the RPL values in there are inert: no gnrc_rpl here)
include $(CURDIR)/../mesh/rpl_tuning.mk

# ---- sensors -------------------------------------------------------------------
USEMODULE += lsm6dsxx
USEMODULE += periph_i2c
USEMODULE += ztimer_msec
USEMODULE += ztimer_usec

# ---- radio: 6LoWPAN/IPv6 host stack + UDP, NO RPL ------------------------------
USEMODULE += netdev_default
USEMODULE += auto_init_gnrc_netif
USEMODULE += gnrc_ipv6_default
USEMODULE += gnrc_sock_udp
# No router solicitations: a 6LoWPAN host sends RS forever (RFC 6775 backoff,
# up to every 60 s) and every TX leaves the radio in RX, which silently woke it
# in the "radio asleep" phases. Phase 6 only needs link-local multicast.
CFLAGS += -DCONFIG_GNRC_IPV6_NIB_NO_RTR_SOL=1

# ---- stdio ---------------------------------------------------------------------
ifeq (1,$(BATTERY))
  # no USB device stack, no CDC-ACM, no usb_board_reset: nothing on USB
  DISABLE_MODULE += stdio_default
  USEMODULE += stdio_null
  CFLAGS += -DPP_BATTERY=1
else
  # CPU-active % per phase (idle = time not accounted to any thread;
  # cortex-m has no idle thread). Keeps ztimer_usec running - serial build only.
  USEMODULE += schedstatistics
  USEMODULE += printf_float
  CFLAGS += -DPP_BATTERY=0
endif

# pipeline state + float printf in main
CFLAGS += -DTHREAD_STACKSIZE_MAIN=4096

DEVELHELP ?= 1

include $(RIOTBASE)/Makefile.include
include $(RIOTMAKE)/default-radio-settings.inc.mk
