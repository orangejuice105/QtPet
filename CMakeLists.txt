cmake_minimum_required(VERSION 3.19)
project(QtPet LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # 强制 MSVC 按 UTF-8 解析源码与执行字符集，保证中文字符串在各区域设置下表现一致
    add_compile_options(/utf-8)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Sql Test)

qt_standard_project_setup()

set(CMAKE_AUTORCC ON)

qt_add_executable(QtPet
    WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/core/screenbounds.h
    src/core/screenbounds.cpp
    src/pet/petcontroller.h
    src/pet/petcontroller.cpp
    src/assistant/focustimer.h
    src/assistant/focustimer.cpp
    src/tasks/taskitem.h
    src/tasks/taskservice.h
    src/tasks/taskservice.cpp
    src/storage/taskrepository.h
    src/storage/taskrepository.cpp
    src/settings/preferences.h
    src/settings/preferences.cpp
    src/animation/frameplayer.h
    src/animation/frameplayer.cpp
    src/assets/characterpackloader.h
    src/assets/characterpackloader.cpp
    src/ui/petwindow.h
    src/ui/petwindow.cpp
    src/ui/assistantpanel.h
    src/ui/assistantpanel.cpp
    src/ui/tasklistmodel.h
    src/ui/tasklistmodel.cpp
    resources/resource.qrc
)

target_include_directories(QtPet
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(QtPet
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::Sql
)

include(CTest)
if(BUILD_TESTING)
    qt_add_executable(test_screenbounds
        tests/test_screenbounds.cpp
        src/core/screenbounds.h
        src/core/screenbounds.cpp
    )

    target_include_directories(test_screenbounds
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_screenbounds
        PRIVATE
            Qt::Core
            Qt::Test
    )

    add_test(NAME test_screenbounds COMMAND test_screenbounds)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_screenbounds PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_petcontroller
        tests/test_petcontroller.cpp
        src/pet/petcontroller.h
        src/pet/petcontroller.cpp
        src/core/screenbounds.h
        src/core/screenbounds.cpp
    )

    target_include_directories(test_petcontroller
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_petcontroller
        PRIVATE
            Qt::Core
            Qt::Test
    )

    add_test(NAME test_petcontroller COMMAND test_petcontroller)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_petcontroller PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_preferences
        tests/test_preferences.cpp
        src/settings/preferences.h
        src/settings/preferences.cpp
    )

    target_include_directories(test_preferences
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_preferences
        PRIVATE
            Qt::Core
            Qt::Test
    )

    add_test(NAME test_preferences COMMAND test_preferences)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_preferences PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_focustimer
        tests/test_focustimer.cpp
        src/assistant/focustimer.h
        src/assistant/focustimer.cpp
    )

    target_include_directories(test_focustimer
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_focustimer
        PRIVATE
            Qt::Core
            Qt::Test
    )

    add_test(NAME test_focustimer COMMAND test_focustimer)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_focustimer PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_tasks
        tests/test_tasks.cpp
        src/tasks/taskitem.h
        src/storage/taskrepository.h
        src/storage/taskrepository.cpp
        src/tasks/taskservice.h
        src/tasks/taskservice.cpp
    )

    target_include_directories(test_tasks
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_tasks
        PRIVATE
            Qt::Core
            Qt::Sql
            Qt::Test
    )

    add_test(NAME test_tasks COMMAND test_tasks)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_tasks PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_tasklistmodel
        tests/test_tasklistmodel.cpp
        src/tasks/taskitem.h
        src/storage/taskrepository.h
        src/storage/taskrepository.cpp
        src/tasks/taskservice.h
        src/tasks/taskservice.cpp
        src/ui/tasklistmodel.h
        src/ui/tasklistmodel.cpp
    )

    target_include_directories(test_tasklistmodel
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_tasklistmodel
        PRIVATE
            Qt::Core
            Qt::Sql
            Qt::Test
    )

    add_test(NAME test_tasklistmodel COMMAND test_tasklistmodel)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_tasklistmodel PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    qt_add_executable(test_characterpack
        tests/test_characterpack.cpp
        src/assets/characterpackloader.h
        src/assets/characterpackloader.cpp
        resources/resource.qrc
    )

    target_include_directories(test_characterpack
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_definitions(test_characterpack
        PRIVATE
            QTPET_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    target_link_libraries(test_characterpack
        PRIVATE
            Qt::Core
            Qt::Gui
            Qt::Test
    )

    add_test(NAME test_characterpack COMMAND test_characterpack)

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
        set_tests_properties(test_characterpack PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()
endif()

install(TARGETS QtPet
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/pets")
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/pets"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()

qt_generate_deploy_app_script(
    TARGET QtPet
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
