# The folders of the player's files (port/tools/oschannel.py: sessions, logs, player_save), joined to launcher_core.
target_sources(launcher_core PRIVATE paths.cpp)
target_include_directories(launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
