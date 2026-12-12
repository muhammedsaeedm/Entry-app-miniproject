TARGET = F401_VGA_Computer

CUBE_F4 = /home/saeee/STM32Cube/Repository/STM32Cube_FW_F4_V1.28.3
GCC_DIR = /opt/st/stm32cubeide_1.19.0/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.13.3.rel1.linux64_1.0.0.202410170706/tools/bin

CC      = $(GCC_DIR)/arm-none-eabi-gcc
AS      = $(GCC_DIR)/arm-none-eabi-gcc -x assembler-with-cpp
OBJCOPY = $(GCC_DIR)/arm-none-eabi-objcopy
SIZE    = $(GCC_DIR)/arm-none-eabi-size

BUILD_DIR = build

MCU = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard

DEFS = -DUSE_HAL_DRIVER -DSTM32F401xE -DHSE_VALUE=8000000 -DCFG_TUSB_MCU=OPT_MCU_STM32F4

INCS = \
  -ICore/Inc \
  -IMiddlewares/Third_Party/FatFs/src \
  -IMiddlewares/Third_Party/tinyusb/src \
  -I$(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Inc \
  -I$(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy \
  -I$(CUBE_F4)/Drivers/CMSIS/Device/ST/STM32F4xx/Include \
  -I$(CUBE_F4)/Drivers/CMSIS/Include

CFLAGS = $(MCU) $(DEFS) $(INCS) -O2 -Wall -Wextra -Wno-unused-parameter -ffunction-sections -fdata-sections -std=gnu11
ASFLAGS = $(MCU) -c -Wall -fdata-sections -ffunction-sections
LDFLAGS = $(MCU) -specs=nano.specs -TSTM32F401RETX_FLASH.ld -Wl,--gc-sections -Wl,-Map=$(BUILD_DIR)/$(TARGET).map -lm

C_SRCS = \
  Core/Src/main.c \
  Core/Src/stm32f4xx_it.c \
  Core/Src/stm32f4xx_hal_msp.c \
  Core/Src/system_stm32f4xx.c \
  Core/Src/syscalls.c \
  Core/Src/sysmem.c \
  Core/Src/vga.c \
  Core/Src/sdcard_spi.c \
  Core/Src/diskio_sd.c \
  Core/Src/usb_input.c \
  Core/Src/basic.c \
  Core/Src/bm_i2c.c \
  Core/Src/bm_sensors.c \
  Core/Src/bm_oled.c \
  Core/Src/win101_apps.c \
  Core/Src/os.c \
  Middlewares/Third_Party/FatFs/src/ff.c \
  Middlewares/Third_Party/FatFs/src/option/unicode.c \
  Middlewares/Third_Party/tinyusb/src/tusb.c \
  Middlewares/Third_Party/tinyusb/src/common/tusb_fifo.c \
  Middlewares/Third_Party/tinyusb/src/host/usbh.c \
  Middlewares/Third_Party/tinyusb/src/host/hub.c \
  Middlewares/Third_Party/tinyusb/src/class/hid/hid_host.c \
  Middlewares/Third_Party/tinyusb/src/portable/synopsys/dwc2/dwc2_common.c \
  Middlewares/Third_Party/tinyusb/src/portable/synopsys/dwc2/hcd_dwc2.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma_ex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_exti.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ramfunc.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr_ex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc_ex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_spi.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim_ex.c \
  $(CUBE_F4)/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c

ASM_SRCS = Core/Startup/startup_stm32f401retx.s

OBJS = $(patsubst %.c,$(BUILD_DIR)/%.o,$(notdir $(C_SRCS))) $(BUILD_DIR)/startup_stm32f401retx.o

vpath %.c $(sort $(dir $(C_SRCS)))
vpath %.s Core/Startup

deps:
	./scripts/fetch_deps.sh

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).bin
	$(SIZE) $(BUILD_DIR)/$(TARGET).elf

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.s | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

flash: $(BUILD_DIR)/$(TARGET).bin
	st-flash --reset write $< 0x08000000

clean:
	rm -rf $(BUILD_DIR)
