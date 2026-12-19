# Full-system simulator: the unmodified app/, middleware/ and drivers/ code on
# the FreeRTOS POSIX port, with bsp/host providing virtual hardware.
set(RTOS ${PROJECT_SOURCE_DIR}/third_party/FreeRTOS-Kernel)
find_package(Threads REQUIRED)

add_library(freertos_posix STATIC
    ${RTOS}/tasks.c ${RTOS}/queue.c ${RTOS}/list.c ${RTOS}/timers.c ${RTOS}/event_groups.c
    ${RTOS}/portable/ThirdParty/GCC/Posix/port.c
    ${RTOS}/portable/ThirdParty/GCC/Posix/utils/wait_for_event.c
)
target_include_directories(freertos_posix PUBLIC
    ${PROJECT_SOURCE_DIR}/config
    ${RTOS}/include
    ${RTOS}/portable/ThirdParty/GCC/Posix
    ${RTOS}/portable/ThirdParty/GCC/Posix/utils
)
target_compile_definitions(freertos_posix PUBLIC SIM_HOST=1)
target_compile_options(freertos_posix PRIVATE -w)
target_link_libraries(freertos_posix PUBLIC Threads::Threads)

add_executable(logger_sim
    ${PROJECT_SOURCE_DIR}/app/app_main.c
    ${PROJECT_SOURCE_DIR}/app/sensor_task.c
    ${PROJECT_SOURCE_DIR}/app/storage_task.c
    ${PROJECT_SOURCE_DIR}/app/cli_task.c
    ${PROJECT_SOURCE_DIR}/app/monitor_task.c
    ${PROJECT_SOURCE_DIR}/app/fault_log.c
    ${PROJECT_SOURCE_DIR}/app/rtos_hooks.c
    ${PROJECT_SOURCE_DIR}/bsp/host/sim_board.c
    ${PROJECT_SOURCE_DIR}/bsp/host/bsp_host.c
    ${PROJECT_SOURCE_DIR}/bsp/host/sim_sht31.c
    ${PROJECT_SOURCE_DIR}/bsp/host/sim_w25q.c
)
target_include_directories(logger_sim PRIVATE
    ${PROJECT_SOURCE_DIR}/app
    ${PROJECT_SOURCE_DIR}/bsp
    ${PROJECT_SOURCE_DIR}/bsp/host
)
target_compile_options(logger_sim PRIVATE ${LOGGER_WARNINGS})
target_link_libraries(logger_sim PRIVATE logger_core freertos_posix m)
