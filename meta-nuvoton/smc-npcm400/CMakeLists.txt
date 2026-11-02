#SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.13.1)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(smc-npcm400-obmf)

set(common_path ../../common)
set(nuvoton_common_path ../common)

FILE(GLOB app_sources CONFIGURE_DEPENDS src/ipmi/*.c src/platform/*.c src/lib/*.c src/shell/*.c)
FILE(GLOB common_sources CONFIGURE_DEPENDS ${common_path}/service/*.c ${common_path}/service/*/*.c ${common_path}/hal/*.c ${common_path}/shell/*.c ${common_path}/shell/commands/*.c)
FILE(GLOB nuvoton_common_sources CONFIGURE_DEPENDS ${nuvoton_common_path}/service/*/*.c)
# No IPMI service on this platform; sensor service only with CONFIG_SMC_PLDM_SENSOR
list(FILTER common_sources EXCLUDE REGEX "/service/ipmi/")
if(CONFIG_SMC_PLDM_SENSOR)
    FILE(GLOB sensor_sources CONFIGURE_DEPENDS src/sensor/*.c)
    target_sources(app PRIVATE ${sensor_sources})
    target_sources(app PRIVATE ${common_path}/dev/npcm4xx_adc.c)
    target_include_directories(app PRIVATE src/sensor)
else()
    list(FILTER common_sources EXCLUDE REGEX "/service/sensor/")
    list(FILTER common_sources EXCLUDE REGEX "/shell/commands/sensor_shell\\.c$")
endif()

target_sources(app PRIVATE ${common_path}/dev/snoop_npcm.c)
target_sources(app PRIVATE ${common_path}/dev/fru.c)
target_sources(app PRIVATE ${common_path}/dev/eeprom.c)
target_sources(app PRIVATE ${common_path}/dev/guid.c)
target_sources(app PRIVATE ${app_sources})
target_sources(app PRIVATE ${common_sources})
target_sources(app PRIVATE ${nuvoton_common_sources})

# Common Lib
target_sources(app PRIVATE ${common_path}/lib/libutil.c)
target_sources(app PRIVATE ${common_path}/lib/power_status.c)
target_sources(app PRIVATE ${common_path}/lib/timer.c)
target_sources(app PRIVATE ${common_path}/lib/util_pmbus.c)
target_sources(app PRIVATE ${common_path}/lib/util_spi.c)
target_sources(app PRIVATE ${common_path}/lib/util_sys.c)
target_sources(app PRIVATE ${common_path}/lib/util_worker.c)

target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/portability)

# Common Includes
target_include_directories(app PRIVATE ${common_path})
target_include_directories(app PRIVATE ${common_path}/include)
target_include_directories(app PRIVATE ${common_path}/dev/include)
target_include_directories(app PRIVATE ${common_path}/hal)
target_include_directories(app PRIVATE ${common_path}/lib)
target_include_directories(app PRIVATE ${common_path}/service/host)
target_include_directories(app PRIVATE ${common_path}/service/ipmb)
target_include_directories(app PRIVATE ${common_path}/service/ipmi/include)
target_include_directories(app PRIVATE ${common_path}/service/logging)
target_include_directories(app PRIVATE ${common_path}/service/mctp)
target_include_directories(app PRIVATE ${nuvoton_common_path}/service/obmf)
target_include_directories(app PRIVATE ${common_path}/service/pldm)
target_include_directories(app PRIVATE ${common_path}/service/cci)
target_include_directories(app PRIVATE ${common_path}/service/sensor)
target_include_directories(app PRIVATE ${common_path}/service/usb)
target_include_directories(app PRIVATE ${common_path}/shell/commands)
target_include_directories(app PRIVATE ${common_path}/shell)

# Platform Specific Includes
target_include_directories(app PRIVATE src/lib)
target_include_directories(app PRIVATE src/platform)

# Fail build if there are any warnings
# MCTP UUID of this device. mctpd identifies an endpoint by its UUID, so every
# SMC on the same BMC needs a different node id, e.g.
#   west build ... -- -DOBMF_MCTP_UUID_NODE=2
if(NOT DEFINED OBMF_MCTP_UUID_NODE)
    if(CONFIG_SMC_MCTP_I2C OR CONFIG_SMC_MCTP_I3C)
        set(OBMF_MCTP_UUID_NODE 2)
    else()
        set(OBMF_MCTP_UUID_NODE 1)
    endif()
endif()
target_compile_definitions(app PRIVATE OBMF_MCTP_UUID_NODE=${OBMF_MCTP_UUID_NODE})

target_compile_options(app PRIVATE -Werror)
