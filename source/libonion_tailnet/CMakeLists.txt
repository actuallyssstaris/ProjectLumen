# The Tailscale node from ps5upload (third_party/tailnet) with the libraries
# it needs, as one static library. The code is upstream's, unchanged, so it is
# built with upstream's defines and its warnings are not ours to fix.
cmake_minimum_required(VERSION 3.20)
set(basename "onion_tailnet")
project(${basename} C)

onion_module_prologue(C_STANDARD 11)

set(TP "${ONIONHEN_THIRD_PARTY_DIR}")
file(GLOB TAILNET_SRCS CONFIGURE_DEPENDS "${TP}/tailnet/src/*.c")
file(GLOB_RECURSE BEARSSL_SRCS CONFIGURE_DEPENDS "${TP}/bearssl/src/*.c")
set(LWIP_SRCS
  init.c def.c inet_chksum.c ip.c mem.c memp.c netif.c pbuf.c
  tcp.c tcp_in.c tcp_out.c timeouts.c ipv4/ip4.c ipv4/ip4_addr.c)
list(TRANSFORM LWIP_SRCS PREPEND "${TP}/lwip/src/core/")

add_library(${PROJECT_NAME} STATIC
  ${TAILNET_SRCS} ${BEARSSL_SRCS} ${LWIP_SRCS} "${TP}/monocypher/monocypher.c")
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")

# No /dev/urandom on the console: tailnet seeds BearSSL from kern.arandom.
# lwIP asserts abort(), which would take util down with them.
target_compile_definitions(${PROJECT_NAME} PRIVATE
  _DEFAULT_SOURCE BR_USE_URANDOM=0 BR_USE_GETENTROPY=0 LWIP_NOASSERT)
set(CMAKE_C_FLAGS "${ONION_PS5_TARGET_FLAGS_MARCH} -fPIC -fstack-protector-all -O2 -w")

target_include_directories(${PROJECT_NAME}
  PUBLIC "${TP}/tailnet/include"
  PRIVATE
    "${TP}/tailnet/src"
    "${TP}/tailnet/lwip-port"
    "${TP}/lwip/src/include"
    "${TP}/bearssl/inc"
    "${TP}/bearssl/src"
    "${TP}/monocypher")
