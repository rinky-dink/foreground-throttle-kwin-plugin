cmake_minimum_required(VERSION 3.16)
project(foreground-throttle-kwin-plugin)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Qt6
find_package(Qt6 REQUIRED COMPONENTS Core DBus Gui Widgets)

# KF6
find_package(KF6Config REQUIRED)
find_package(KF6CoreAddons REQUIRED)

# KWin headers
find_path(KWIN_EFFECT_INCLUDE_DIR
    NAMES effect/effect.h
    PATHS /usr/include/kwin
    NO_DEFAULT_PATH
)

# D-Bus interfaces for KCM
find_file(KWIN_EFFECTS_INTERFACE
    NAMES org.kde.kwin.Effects.xml
    PATHS /usr/share/dbus-1/interfaces
    NO_DEFAULT_PATH
)

# Generate D-Bus interface for KCM
qt_add_dbus_interface(kwin_effects_interface_SRCS
    ${KWIN_EFFECTS_INTERFACE}
    kwineffects_interface
)

# ------------------------------------------------------------------
# Effect plugin
# ------------------------------------------------------------------
add_library(foreground_throttle MODULE
    src/main.cpp
    src/main.h
    src/foreground_throttle.json
)

set_target_properties(foreground_throttle PROPERTIES PREFIX "")

target_include_directories(foreground_throttle PRIVATE
    ${KWIN_EFFECT_INCLUDE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(foreground_throttle
    Qt6::Core
    Qt6::Gui
    KF6::CoreAddons
    KF6::ConfigCore
)

install(TARGETS foreground_throttle
    DESTINATION /usr/lib/qt6/plugins/kwin/effects/plugins
)

install(FILES src/foreground_throttle.json
    DESTINATION /usr/share/kwin/effects
)

install(FILES src/foregroundthrottle.kcfg
    DESTINATION /usr/share/kconfig
)

# ------------------------------------------------------------------
# KCM (System Settings page)
# ------------------------------------------------------------------
option(BUILD_KCM "Build the KCM config module" ON)

if(BUILD_KCM)
    find_package(KF6ConfigWidgets REQUIRED)
    find_package(KF6KCMUtils REQUIRED)
    find_package(KF6I18n REQUIRED)

    add_library(kcm_foreground_throttle MODULE
        src/kcm.cpp
        src/kcm_foreground_throttle.json
        ${kwin_effects_interface_SRCS}
    )

    set_target_properties(kcm_foreground_throttle PROPERTIES PREFIX "")

    target_include_directories(kcm_foreground_throttle PRIVATE
        ${KWIN_EFFECT_INCLUDE_DIR}
        ${CMAKE_CURRENT_BINARY_DIR}
    )

    target_link_libraries(kcm_foreground_throttle
        Qt6::Core
        Qt6::DBus
        Qt6::Widgets
        KF6::CoreAddons
        KF6::ConfigCore
        KF6::ConfigWidgets
        KF6::KCMUtils
        KF6::I18n
    )

    install(TARGETS kcm_foreground_throttle
        DESTINATION /usr/lib/qt6/plugins/kwin/effects/configs
    )

    install(FILES src/kcm_foreground_throttle.json
        DESTINATION /usr/lib/qt6/plugins/kf6/kcm
    )
endif()

# ------------------------------------------------------------------
# Translations
# ------------------------------------------------------------------
file(GLOB PO_FILES po/*.po)
if(PO_FILES)
    find_package(Gettext QUIET)
    if(Gettext_FOUND)
        foreach(po ${PO_FILES})
            get_filename_component(lang ${po} NAME_WE)
            set(mo_dir ${CMAKE_BINARY_DIR}/mo/${lang}/LC_MESSAGES)
            set(mo ${mo_dir}/foreground_throttle.mo)
            add_custom_command(
                OUTPUT ${mo}
                COMMAND ${CMAKE_COMMAND} -E make_directory ${mo_dir}
                COMMAND ${GETTEXT_MSGFMT_EXECUTABLE} -o ${mo} ${po}
                DEPENDS ${po}
            )
            list(APPEND MO_FILES ${mo})
        endforeach()

        if(MO_FILES)
            add_custom_target(translations ALL DEPENDS ${MO_FILES})
            foreach(po ${PO_FILES})
                get_filename_component(lang ${po} NAME_WE)
                set(mo ${CMAKE_BINARY_DIR}/mo/${lang}/LC_MESSAGES/foreground_throttle.mo)
                install(FILES ${mo} DESTINATION share/locale/${lang}/LC_MESSAGES/)
            endforeach()
        endif()
    endif()
endif()

# ------------------------------------------------------------------
# Uninstall target
# ------------------------------------------------------------------
if(NOT TARGET uninstall)
    add_custom_target(uninstall
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake_uninstall.cmake.in
    )
endif()
