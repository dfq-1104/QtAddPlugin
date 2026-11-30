cmake_minimum_required(VERSION 3.15)
project(ContainerAddQt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT ContainerAddQt)

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Network Widgets)

# 启用 moc 生成 Qt 插件元数据。插件输出路径必须与宿主的运行时查找路径一致。
add_library(ContainerAddHttpPlugin MODULE AddHttpPlugin.cpp AddService.h)
target_link_libraries(ContainerAddHttpPlugin PRIVATE Qt5::Network)
target_compile_definitions(ContainerAddHttpPlugin PRIVATE CONTAINER_ADD_HTTP_PLUGIN)
set_target_properties(ContainerAddHttpPlugin PROPERTIES
    AUTOMOC ON
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins"
)

# 宿主只用 Widgets 和共享接口。构建依赖保证先产出插件，运行时再动态加载。
add_executable(ContainerAddQt WIN32 main.cpp CallWindow.cpp CallWindow.h AddService.h)
target_link_libraries(ContainerAddQt PRIVATE Qt5::Widgets)
add_dependencies(ContainerAddQt ContainerAddHttpPlugin)

if(MSVC)
    target_compile_options(ContainerAddQt PRIVATE /utf-8)
    target_compile_options(ContainerAddHttpPlugin PRIVATE /utf-8)
endif()

if(WIN32)
    target_sources(ContainerAddQt PRIVATE ContainerStartup.cpp ContainerStartup.h)
    set_property(TARGET ContainerAddQt PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS
        "--start-container \"${CMAKE_CURRENT_SOURCE_DIR}/../../linux\"")

    # 使用同一个 Qt 套件部署运行依赖，并按 Debug 或 Release 选择对应库。
    get_target_property(qmake_executable Qt5::qmake IMPORTED_LOCATION)
    get_filename_component(qt_bin "${qmake_executable}" DIRECTORY)
    add_custom_command(TARGET ContainerAddQt POST_BUILD
        COMMAND "${qt_bin}/windeployqt.exe" $<IF:$<CONFIG:Debug>,--debug,--release>
            --network --no-translations --no-compiler-runtime --no-opengl-sw "$<TARGET_FILE:ContainerAddQt>"
        VERBATIM
    )
endif()
