# Solarman LSW-3: the app starts at 0x1800C000, behind the Hi-Flying bootloader.
.DEFAULT_GOAL := all

LSW3_DIR = $(OBK_DIR)/platforms/RDA5981/boards/lsw3

SRC_C := $(filter-out %/hal_ota_rda5981.c,$(SRC_C))
SRC_C += $(LSW3_DIR)/lsw3_board.c
SRC_C += $(LSW3_DIR)/lsw3_flash.c
SRC_C += $(LSW3_DIR)/lsw3_rescue.c
SRC_C += $(LSW3_DIR)/lsw3_ota.c
SRC_C += $(LSW3_DIR)/lsw3_leds.c
SRC_C += $(LSW3_DIR)/lsw3_button.c
SRC_C += $(LSW3_DIR)/lsw3_spiflash.c
SRC_C += $(LSW3_DIR)/lsw3_guard.c
SRC_C += $(LSW3_DIR)/lsw3_guard_http.c
SRC_C += $(LSW3_DIR)/lsw3_restart.c
SRC_C += $(LSW3_DIR)/lsw3_watch.c
SRC_C += $(LSW3_DIR)/lsw3_threads.c
SRC_C += $(LSW3_DIR)/lsw3_wifi_wait.c
SRC_C += $(LSW3_DIR)/lsw3_log.c

# lwIP's lock for OpenBeken's MQTT, see the header
LSW3_MQTT := $(OBK_DIR)/src/mqtt/new_mqtt
$(if $(filter $(LSW3_MQTT).c,$(SRC_C)),,$(error $(LSW3_MQTT).c is not built any more: is the lock still there?))
$(LSW3_MQTT).o: CC_FLAGS += -include $(LSW3_DIR)/lsw3_mqtt_lock.h

INVERTER_SRC := $(OBK_DIR)/src/driver/drv_inverter.cpp
INVERTER_SRC += $(OBK_DIR)/src/driver/drv_inverter_net.cpp $(OBK_DIR)/src/driver/drv_inverter_web.cpp
INVERTER_SRC += $(OBK_DIR)/src/driver/drv_inverter_control.cpp $(OBK_DIR)/src/driver/drv_inverter_file.cpp
INVERTER_SRC += $(OBK_DIR)/src/driver/inverter_server.cpp $(OBK_DIR)/src/driver/drv_inverter_storage.cpp $(OBK_DIR)/src/driver/drv_inverter_messages.cpp
INVERTER_SRC += $(wildcard $(OBK_DIR)/src/driver/inverter/*.cpp $(OBK_DIR)/src/driver/inverter/profiles/*/*.cpp \
	$(OBK_DIR)/src/driver/inverter/definitions/*.cpp $(OBK_DIR)/src/driver/inverter/gateway/*.cpp $(OBK_DIR)/src/driver/inverter/control/*.cpp \
	$(OBK_DIR)/src/driver/inverter/storage/*.cpp)
SRC_CPP += $(INVERTER_SRC)
CC_FLAGS += -DENABLE_DRIVER_INVERTER=1
CPPC_FLAGS += -DENABLE_DRIVER_INVERTER=1
$(INVERTER_SRC:.cpp=.o): CPPC_FLAGS += -std=gnu++14 -fno-rtti -fno-threadsafe-statics
INCLUDE_PATHS += -I$(OBK_DIR)
INCLUDE_PATHS += -I$(OBK_DIR)/src/driver

# lwIP: more sockets so the HTTP server and the inverter network server can run at once.
CC_FLAGS += -DMBED_CONF_LWIP_SOCKET_MAX=13 -DMBED_CONF_LWIP_TCP_SOCKET_MAX=10 -DMAX_SOCKETS_TCP=5
CPPC_FLAGS += -DMBED_CONF_LWIP_SOCKET_MAX=13 -DMBED_CONF_LWIP_TCP_SOCKET_MAX=10 -DMAX_SOCKETS_TCP=5

# The time, for what is recorded
CC_FLAGS += -DENABLE_NTP=1
CPPC_FLAGS += -DENABLE_NTP=1

CC_FLAGS += -DRDA_PADDR_OFST=0x0000C000UL
CPPC_FLAGS += -DRDA_PADDR_OFST=0x0000C000UL
# Turns on OpenBeken's own upload page at /ota
CC_FLAGS += -DOBK_OTA_EXTENSION='".bin"'
# No other website may show our pages in a frame, or read them (OpenBeken's own choice allows reading)
CC_FLAGS += -DHTTP_COMMON_HEADERS='"X-Frame-Options: SAMEORIGIN"'
LD_FLAGS += -Wl,--wrap,HAL_Run_WDT -Wl,--wrap,HAL_UART_SendByte -Wl,--wrap,http_fn_empty_url -Wl,--wrap,HTTP_ProcessPacket -Wl,-Map,OpenBeken.map
LD_FLAGS += -Wl,--wrap,LOG_SetCommandHTTPRedirectReply
LD_FLAGS += -Wl,--wrap,error -Wl,--wrap,mbed_die -Wl,--wrap,HAL_RebootModule -Wl,--wrap,rtos_create_thread -Wl,--wrap,rtos_delete_thread
LD_FLAGS += -Wl,--wrap,HAL_ConnectToWiFi -Wl,--wrap,HAL_DisconnectFromWifi -Wl,--wrap,HAL_SetupWiFiOpenAccessPoint

# The SDK's own linker script with the flash region changed, and a place in memory that a restart does not clear: 128 bytes
# right in front of the stack for interrupts, so that it is the same in every version
override LINKER_SCRIPT := lsw3.ld
LSW3_FLASH := ORIGIN = 0x1800C000, LENGTH = 800K
LSW3_KEPT := .kept 0x0011F780 (NOLOAD) : { KEEP(*(.kept)) . = 0x80; } > IRAM
lsw3.ld: ../hal/targets/cmsis/TARGET_RDA/TARGET_UNO_91H/TOOLCHAIN_GCC_ARM/TARGET_UNO_81AM/RDA5981AM.ld
	sed -e 's/ORIGIN = 0x18004000, LENGTH = 580K/$(LSW3_FLASH)/' -e 's/^    \.stack_dummy :/    $(LSW3_KEPT)\n&/' $< > $@
	@test "$$(grep -c '$(LSW3_FLASH)' $@)$$(grep -cF '$(LSW3_KEPT)' $@)" = 11 || { echo "unexpected linker script $<"; rm $@; exit 1; }
