#pragma once

// The single Mongoose configuration point (AD-1, AD-10).
// Build options: https://mongoose.ws/docs/getting-started/build-options/

#define MG_ARCH MG_ARCH_PICOSDK
#define MG_ENABLE_TCPIP 1
#define MG_ENABLE_DRIVER_PICO_W 1
#define MG_ENABLE_LWIP 0
#define MG_TLS MG_TLS_BUILTIN
#define MG_OTA MG_OTA_NONE
#define MG_ENABLE_PACKED_FS 1

#define MG_IO_SIZE 2048
#define MG_MAX_RECV_SIZE 20480

// Do not let mg_mgr_init() start the CYW43 driver with empty credentials.
// Wi-Fi bring-up arrives with ConfigStore credentials in story 1.3.
#define MG_ENABLE_TCPIP_DRIVER_INIT 0
