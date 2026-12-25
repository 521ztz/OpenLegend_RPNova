add_library(openlegend_input gamepad_yes_no_controller.cpp isometric_move_controller.cpp key_repeat.cpp legacy_keyboard.cpp speed_boost_controller.cpp)
target_include_directories(openlegend_input PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(
    openlegend_input
    PUBLIC openlegend_compat openlegend_project_options
    PRIVATE openlegend_project_warnings
)
