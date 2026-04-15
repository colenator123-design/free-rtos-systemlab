cmake_minimum_required(VERSION 3.15)
project(maintenance_aware_rtos_scheduler C)

set(FREERTOS_KERNEL_PATH "../../FreeRTOS-Kernel")

add_library(freertos_config INTERFACE)
target_include_directories(freertos_config
    INTERFACE
    "${CMAKE_CURRENT_LIST_DIR}"
)

set(FREERTOS_HEAP "4" CACHE STRING "" FORCE)
set(FREERTOS_PORT "GCC_POSIX" CACHE STRING "" FORCE)

add_subdirectory(${FREERTOS_KERNEL_PATH} FreeRTOS-Kernel)

add_executable(${PROJECT_NAME}
    main.c
)

target_link_libraries(${PROJECT_NAME}
    freertos_kernel
    freertos_config
)

set_property(TARGET ${PROJECT_NAME} PROPERTY C_STANDARD 11)
target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Werror)
