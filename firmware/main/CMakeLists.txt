# The TLS server's certificate, written by measure.sh; a stand-in otherwise.
if(NOT MEASURE_CA)
    set(MEASURE_CA "${CMAKE_CURRENT_LIST_DIR}/no-ca.pem")
endif()
configure_file("${MEASURE_CA}" "${CMAKE_CURRENT_BINARY_DIR}/measure_ca.pem" COPYONLY)

idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_timer esp-tls
    EMBED_TXTFILES "${CMAKE_CURRENT_BINARY_DIR}/measure_ca.pem"
)
