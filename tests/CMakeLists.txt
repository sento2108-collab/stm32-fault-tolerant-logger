# Host unit tests (clang/gcc + Unity). Only hardware-independent code is
# compiled here; drivers are exercised against fakes or the simulator models.
set(UNITY_DIR ${PROJECT_SOURCE_DIR}/third_party/unity)

add_library(unity STATIC ${UNITY_DIR}/unity.c)
target_include_directories(unity PUBLIC ${UNITY_DIR})
target_compile_options(unity PRIVATE -w)

add_library(logger_core STATIC
    ${PROJECT_SOURCE_DIR}/middleware/crc.c
    ${PROJECT_SOURCE_DIR}/middleware/ring_buffer.c
    ${PROJECT_SOURCE_DIR}/middleware/protocol.c
    ${PROJECT_SOURCE_DIR}/middleware/log_store.c
    ${PROJECT_SOURCE_DIR}/middleware/supervisor.c
    ${PROJECT_SOURCE_DIR}/middleware/i2c_recovery.c
    ${PROJECT_SOURCE_DIR}/drivers/sht31.c
    ${PROJECT_SOURCE_DIR}/drivers/w25q.c
)
target_include_directories(logger_core PUBLIC
    ${PROJECT_SOURCE_DIR}/middleware
    ${PROJECT_SOURCE_DIR}/drivers
)
target_compile_options(logger_core PRIVATE ${LOGGER_WARNINGS})

function(logger_unit_test name)
    add_executable(${name} unit/${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE logger_core unity)
    target_include_directories(${name} PRIVATE unit)
    target_compile_options(${name} PRIVATE ${LOGGER_WARNINGS})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

logger_unit_test(test_crc)
logger_unit_test(test_ring_buffer)
logger_unit_test(test_protocol)
logger_unit_test(test_log_store unit/ram_flash.c)
logger_unit_test(test_supervisor)
logger_unit_test(test_i2c_recovery)
logger_unit_test(test_sht31)
