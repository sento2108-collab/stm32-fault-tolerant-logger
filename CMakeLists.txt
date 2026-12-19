cmake_minimum_required(VERSION 3.20)

# Two build flavours from one source tree:
#   - firmware:  cmake --preset stm32   (arm-none-eabi-gcc, STM32F103C8T6)
#   - host:      cmake --preset host    (unit tests + full-system simulator)
project(fault_tolerant_logger C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)          # GNU C11: inline asm, attributes
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(LOGGER_WARNINGS -Wall -Wextra -Wshadow -Wdouble-promotion -Wundef -Werror)

if(CMAKE_SYSTEM_NAME STREQUAL "Generic")
    include(cmake/firmware.cmake)
else()
    enable_testing()
    add_subdirectory(tests)
    include(cmake/simulator.cmake OPTIONAL)
endif()
