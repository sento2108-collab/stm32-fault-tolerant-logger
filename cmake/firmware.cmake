# Firmware image for STM32F103C8T6 (Blue Pill).
set(RTOS ${PROJECT_SOURCE_DIR}/third_party/FreeRTOS-Kernel)
set(LINKER_SCRIPT ${PROJECT_SOURCE_DIR}/bsp/stm32f103/STM32F103C8Tx.ld)

set(MCU_FLAGS -mcpu=cortex-m3 -mthumb -mfloat-abi=soft)
set(CMAKE_C_FLAGS_RELEASE "")
set(CMAKE_C_FLAGS_DEBUG "")

add_library(freertos_cm3 STATIC
    ${RTOS}/tasks.c ${RTOS}/queue.c ${RTOS}/list.c ${RTOS}/timers.c ${RTOS}/event_groups.c
    ${RTOS}/portable/GCC/ARM_CM3/port.c
)
target_include_directories(freertos_cm3 PUBLIC
    ${PROJECT_SOURCE_DIR}/config ${RTOS}/include ${RTOS}/portable/GCC/ARM_CM3)
target_compile_options(freertos_cm3 PRIVATE ${MCU_FLAGS} -Os -g3 -ffunction-sections -fdata-sections -w)

add_executable(logger.elf
    app/app_main.c app/sensor_task.c app/storage_task.c app/cli_task.c
    app/monitor_task.c app/fault_log.c app/rtos_hooks.c
    middleware/crc.c middleware/ring_buffer.c middleware/protocol.c
    middleware/log_store.c middleware/supervisor.c middleware/i2c_recovery.c
    drivers/sht31.c drivers/w25q.c
    bsp/stm32f103/startup_stm32f103.c
    bsp/stm32f103/bsp_stm32f103.c
)
target_include_directories(logger.elf PRIVATE app middleware drivers bsp bsp/stm32f103)
target_compile_options(logger.elf PRIVATE
    ${MCU_FLAGS} -Os -g3 -ffunction-sections -fdata-sections -fno-common -fstack-usage
    ${LOGGER_WARNINGS})
target_link_libraries(logger.elf PRIVATE freertos_cm3)
target_link_options(logger.elf PRIVATE
    ${MCU_FLAGS} -T${LINKER_SCRIPT} -nostartfiles --specs=nano.specs --specs=nosys.specs
    -Wl,--gc-sections -Wl,-Map=${CMAKE_BINARY_DIR}/logger.map -Wl,--print-memory-usage)
set_target_properties(logger.elf PROPERTIES LINK_DEPENDS ${LINKER_SCRIPT})

add_custom_command(TARGET logger.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary logger.elf logger.bin
    COMMAND ${CMAKE_OBJCOPY} -O ihex logger.elf logger.hex
    COMMAND ${CMAKE_SIZE} -A -d logger.elf > logger.size.txt
    COMMAND ${CMAKE_SIZE} logger.elf
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# make flash: ST-Link V2 + OpenOCD. Many Blue Pill clones carry a CKS32/GD32
# with a different SWD IDCODE: add -c "set CPUTAPID 0x2ba01477" if probe fails.
add_custom_target(flash
    COMMAND openocd -f interface/stlink.cfg -f target/stm32f1x.cfg
            -c "program ${CMAKE_BINARY_DIR}/logger.elf verify reset exit"
    DEPENDS logger.elf)
