CROSS_COMPILE ?= arm-none-eabi-
CC = $(CROSS_COMPILE)gcc
OBJCOPY = $(CROSS_COMPILE)objcopy
SIZE = $(CROSS_COMPILE)size

ifeq ($(OUTPUT),onboard)
BUILD = build_onboard
CPPFLAGS += -DEE186_ONBOARD_DAC
else
BUILD = build_mixer
endif
TARGET = $(BUILD)/ee186_controller
HAL = Drivers/STM32L4xx_HAL_Driver
CMSIS = Drivers/CMSIS
CPU = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
CPPFLAGS += -DEE186_MIXER -DSTM32L4R5xx -DUSE_HAL_DRIVER -ICore/Inc \
           -I../../shared -I$(HAL)/Inc -I$(CMSIS)/Include \
           -I$(CMSIS)/Device/ST/STM32L4xx/Include
CFLAGS = $(CPU) -std=gnu11 -O2 -g -Wall -ffunction-sections -fdata-sections
SOURCES = $(wildcard Core/Src/*.c) $(wildcard $(HAL)/Src/*.c)
STARTUP = Core/Startup/startup_stm32l4r5zitxp.s
OBJECTS = $(addprefix $(BUILD)/,$(SOURCES:.c=.o) $(STARTUP:.s=.o))
LINKER = STM32L4R5ZITXP_FLASH.ld

.PHONY: all clean
all: $(TARGET).elf $(TARGET).hex $(TARGET).bin

$(TARGET).elf: $(OBJECTS) $(LINKER)
	$(CC) $(CPU) --specs=nano.specs --specs=nosys.specs -T$(LINKER) \
		-Wl,--gc-sections,-Map=$(TARGET).map -o $@ $(OBJECTS)
	$(SIZE) $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/%.o: %.c Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.s Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPU) -c $< -o $@

-include $(OBJECTS:.o=.d)

clean:
	rm -rf $(BUILD)
