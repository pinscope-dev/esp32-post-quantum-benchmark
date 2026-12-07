# What a connection costs the board: Pinscope (classic or post-quantum) against
# TLS 1.3 and 1.2 with mbedTLS. Built and run by ../measure.sh.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The Pinscope component logs the handshake time and the spare stack of its
# ML-KEM task when PS_MEASURE is set; nothing else changes.
idf_build_set_property(COMPILE_DEFINITIONS "PS_MEASURE" APPEND)
project(pq_benchmark)
