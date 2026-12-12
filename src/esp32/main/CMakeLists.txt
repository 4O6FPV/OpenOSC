set(common_sources "http_origin.cpp" "local_name.cpp" "network_identity.cpp" "ota/boot.cpp" "ota/upload.cpp" "ota/web_network.cpp")
set(common_requires esp_driver_gpio esp_http_server esp_hw_support esp_wifi esp_event
                    esp_netif esp_timer nvs_flash lwip bootloader_support app_update)
if(OPENOSC_COMPANION_RECOVERY)
    idf_component_register(SRCS ${common_sources} "ota/recovery.cpp" "ota/partition_migration.cpp"
        INCLUDE_DIRS "." "../../../include" REQUIRES ${common_requires})
else()
    idf_component_register(
        SRCS ${common_sources} "main.cpp" "network.cpp" "portal.cpp" "file_portal.cpp" "bluetooth.cpp" "buzzer.cpp"
             "scpi_websocket.cpp" "scpi_trusted_hosts.cpp" "remote_scpi.cpp"
             "swd/dap_probe.cpp" "swd/swd_service.cpp" "swd/arm/DAP.c" "swd/arm/SW_DP.c"
        INCLUDE_DIRS "." "../../../include" "swd" "swd/arm"
        REQUIRES ${common_requires} esp_driver_uart bt PRIV_REQUIRES tcp_transport mbedtls http_parser esp_driver_ledc)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OPENOSC_WEB_I18N=1)
    if(DEFINED OPENOSC_PANEL_BUNDLE_FILE)
        # The path is relative to the PlatformIO project, as in board_build.embed_files.
        get_filename_component(panel "${OPENOSC_PANEL_BUNDLE_FILE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
        # PlatformIO generates <build>/openosc-panel.html.gz.S from board_build.embed_files
        # and compiles it as the source this call adds; panel_bundle.py checks the input.
        target_add_binary_data(${COMPONENT_LIB} "${panel}" BINARY)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE OPENOSC_PANEL_BUNDLE=1)
    endif()
endif()
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
