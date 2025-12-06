# GlitchPedal - Multi-Effects Guitar Pedal for Daisy Seed
TARGET = GlitchPedal

# Sources
CPP_SOURCES = src/GlitchPedal.cpp

# ARM DSP FFT sources (needed for arm_rfft_fast functions)
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_rfft_fast_init_f32.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_rfft_fast_f32.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_cfft_f32.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_cfft_radix8_f32.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_bitreversal.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/CommonTables/arm_common_tables.c
C_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/CommonTables/arm_const_structs.c

# ARM DSP assembly sources (note: .S files need lowercase .s in ASM_SOURCES)
ASM_SOURCES += $(LIBDAISY_DIR)/Drivers/CMSIS/DSP/Source/TransformFunctions/arm_bitreversal2.s

# Library Locations
# Use environment variables if set, otherwise use default paths
ifndef LIBDAISY_DIR
LIBDAISY_DIR = $(HOME)/DaisyExamples/libDaisy
endif

ifndef DAISYSP_DIR
DAISYSP_DIR = $(HOME)/DaisyExamples/DaisySP
endif

# Additional include paths for DaisySP-LGPL
C_INCLUDES += -I$(DAISYSP_DIR)/DaisySP-LGPL/Source

# Optimization for audio (maximum performance)
OPT = -O3

# Boot from QSPI flash (required for larger applications)
APP_TYPE = BOOT_QSPI

# Core location
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core

include $(SYSTEM_FILES_DIR)/Makefile

# Link additional libraries (after including core Makefile which sets up LIBS)
# DaisySP-LGPL library for ReverbSc
LIBDIR += -L$(DAISYSP_DIR)/DaisySP-LGPL/build
LIBS += -ldaisysp-lgpl

# ARM CMSIS DSP functions are header-only and compile with -DARM_MATH_CM7
