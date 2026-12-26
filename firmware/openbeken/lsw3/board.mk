# Solarman LSW-3: the app starts at 0x1800C000, behind the Hi-Flying bootloader.
.DEFAULT_GOAL := all

LSW3_DIR = $(OBK_DIR)/platforms/RDA5981/boards/lsw3

SRC_C := $(filter-out %/hal_ota_rda5981.c,$(SRC_C))
SRC_C += $(LSW3_DIR)/lsw3_board.c
SRC_C += $(LSW3_DIR)/lsw3_flash.c
SRC_C += $(LSW3_DIR)/lsw3_ota.c
INCLUDE_PATHS += -I$(OBK_DIR)

CC_FLAGS += -DRDA_PADDR_OFST=0x0000C000UL
CPPC_FLAGS += -DRDA_PADDR_OFST=0x0000C000UL
# Turns on OpenBeken's own upload page at /ota
CC_FLAGS += -DOBK_OTA_EXTENSION='".bin"'
LD_FLAGS += -Wl,--wrap,HAL_Run_WDT -Wl,-Map,OpenBeken.map

# The SDK's own linker script with only the flash region changed
override LINKER_SCRIPT := lsw3.ld
LSW3_FLASH := ORIGIN = 0x1800C000, LENGTH = 800K
lsw3.ld: ../hal/targets/cmsis/TARGET_RDA/TARGET_UNO_91H/TOOLCHAIN_GCC_ARM/TARGET_UNO_81AM/RDA5981AM.ld
	sed 's/ORIGIN = 0x18004000, LENGTH = 580K/$(LSW3_FLASH)/' $< > $@
	@test "$$(grep -c '$(LSW3_FLASH)' $@)" = 1 || { echo "unexpected linker script $<"; rm $@; exit 1; }
