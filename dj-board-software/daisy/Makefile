TEST ?= blink
ifeq ($(TEST),blink)
else ifeq ($(TEST),gpio)
C_DEFS += -DEE186_GPIO_TEST
else ifeq ($(TEST),mixer)
USE_FATFS = 1
C_INCLUDES += -I../shared
else
$(error TEST must be blink, gpio, or mixer)
endif

TARGET = ee186_$(TEST)
# libDaisy's core Makefile supplies its own default build directory.
override BUILD_DIR = build_$(TEST)
CPP_SOURCES = $(if $(filter mixer,$(TEST)),src/mixer.cpp,src/main.cpp)
LIBDAISY_DIR = libDaisy
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile

$(BUILD_DIR)/$(TARGET).elf: $(LIBDAISY_DIR)/build/libdaisy.a
