// MicroLink's Kconfig options (upstream/components/microlink/Kconfig), for a
// build without menuconfig: Arduino-ESP32 comes with ESP-IDF prebuilt, so they
// are set here instead and included ahead of every MicroLink source.
//
// Only what ESPTorrent uses: Wi-Fi, an auth key, the hosted control plane (or
// one set at run time), no cellular, no subnet router or exit node, no config
// web page of its own, no OTA hooks. Credentials are never compiled in: the
// auth key comes from the board's settings (src/tailnet.cpp).
#pragma once

#define CONFIG_ML_MAX_PEERS 16
#define CONFIG_ML_NVS_MAX_PEERS 16  // 92 bytes each in NVS
#define CONFIG_ML_H2_BUFFER_SIZE_KB 128  // map responses, in PSRAM: a home tailnet is small
#define CONFIG_ML_JSON_BUFFER_SIZE_KB 128
#define CONFIG_ML_PACKET_FILTER_ENFORCE 1  // the tailnet's ACLs, enforced on the board too
#define CONFIG_ML_FILTER_MAX_ENTRIES 512
#define CONFIG_ML_UDP_RX_TASK_PRIO 7
#define CONFIG_ML_STOP_TIMEOUT_MS 30000
#define CONFIG_ML_PRIORITY_PEER_IP ""

// The home DERP relay, used until a direct path is found. Any region works;
// a near one is faster. -DTAILNET_DERP_REGION=<id> (ids: `tailscale netcheck`).
#ifndef TAILNET_DERP_REGION
#define TAILNET_DERP_REGION 19  // Madrid
#endif
#define CONFIG_ML_DERP_REGION TAILNET_DERP_REGION
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#define CONFIG_ML_DERP_VERIFY_CERT 1
#endif

#define CONFIG_ML_WIFI_SSID ""
#define CONFIG_ML_WIFI_PASSWORD ""
#define CONFIG_ML_TAILSCALE_AUTH_KEY ""
#define CONFIG_ML_DEVICE_NAME ""
#define CONFIG_ML_CTRL_HOST "controlplane.tailscale.com"
#define CONFIG_ML_CTRL_NOISE_PUBKEY_HEX ""
