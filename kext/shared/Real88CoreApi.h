/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
 * Real88CoreApi.h - C interface between the Real88 core Wi-Fi driver
 * (com.tsuchinaka.Real88) and the native Tahoe Wi-Fi front end plugin
 * (com.tsuchinaka.Real88.WiFiMenu).
 *
 * The plugin is a separate kext on purpose: it subclasses private
 * IO80211Family/IOSkywalkFamily classes whose ABI is tied to a macOS build.
 * If its runtime ABI guard declines, the core keeps working through the
 * Ethernet fallback. Plain C only, because the plugin links no C++ symbols
 * from the core: it gets this table through callPlatformFunction().
 */
#ifndef REAL88_CORE_API_H
#define REAL88_CORE_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REAL88_CORE_OPS_V1          "Real88CoreOpsV1"
#define REAL88_CORE_API_V1          1
#define REAL88_CORE_CLAIM_NATIVE    "Real88CoreClaimNative"
#define REAL88_CORE_DECLINE_NATIVE  "Real88CoreDeclineNative"

/* tx_frame result */
enum {
    REAL88_TX_OK = 0,
    REAL88_TX_DROPPED = 1,
    REAL88_TX_STALL = 2,
};

/* join key type */
enum {
    REAL88_KEY_NONE = 0,
    REAL88_KEY_PMK = 1,
};

/* connection state (same numeric values as RTW88State in the core) */
enum {
    REAL88_ST_IDLE = 0,
    REAL88_ST_SCANNING = 1,
    REAL88_ST_AUTHENTICATING = 2,
    REAL88_ST_ASSOCIATING = 3,
    REAL88_ST_HANDSHAKING = 4,
    REAL88_ST_CONNECTED = 5,
    REAL88_ST_DISCONNECTING = 6,
};

/* band values */
enum {
    REAL88_BAND_2G = 0,
    REAL88_BAND_5G = 1,
};

/* PHY modes for real88_rate_info.phy */
enum {
    REAL88_PHY_LEGACY = 0,
    REAL88_PHY_HT = 1,
    REAL88_PHY_VHT = 2,
};

/* channel flags */
enum {
    REAL88_CHAN_F_DFS = 1u << 0,
    REAL88_CHAN_F_PASSIVE = 1u << 1,
};

#define REAL88_BSS_IE_MAX 512

/* What a front end gives the core. Copied by set_callbacks(). Callbacks are
 * invoked from core/network threads and must not sleep or call back into the
 * ops table. */
struct real88_fe_callbacks {
    uint32_t version;
    uint32_t size;
    void    *ctx;
    void   (*rx)(void *ctx, const uint8_t *frame, uint32_t len);
    void   (*link)(void *ctx, int up, uint64_t speed);
    void   (*tx_space)(void *ctx);
    void   (*scan_done)(void *ctx, int status, uint32_t count);
    void   (*join_result)(void *ctx, int result, const uint8_t bssid[6]);
};

struct real88_bss_info {
    uint8_t  ssid[33];
    uint8_t  ssid_len;
    uint8_t  bssid[6];
    int16_t  rssi;
    uint16_t freq;
    uint8_t  channel;
    uint8_t  band;
    uint16_t capability;
    uint16_t beacon_interval;
    uint8_t  probe_resp;
    uint8_t  pad;
    uint32_t age_ms;
    uint16_t ie_len;
    uint16_t reserved;
    uint8_t  ie[REAL88_BSS_IE_MAX];
};

struct real88_join_params {
    uint32_t version;
    uint8_t  ssid[33];
    uint8_t  ssid_len;
    uint8_t  bssid[6];
    uint32_t key_type;
    uint8_t  pmk[32];
};

struct real88_status {
    uint32_t state;
    uint8_t  link_up;
    uint8_t  port_open;
    uint8_t  enabled;
    uint8_t  pad0;
    uint8_t  bssid[6];
    uint8_t  pad1[2];
    uint8_t  ssid[33];
    uint8_t  ssid_len;
    int32_t  rssi;
    uint8_t  channel;
    uint8_t  bw;
    uint8_t  nss;
    uint8_t  pad2;
    uint32_t reserved;
    uint64_t speed;
};

struct real88_link_info {
    uint32_t up;
    uint32_t enabled;
    uint8_t  bssid[6];
    uint8_t  channel;
    uint8_t  bw;       /* 0 = 20 MHz, 1 = 40, 2 = 80 */
    uint8_t  center;
    uint8_t  nss;
    uint8_t  ht;
    uint8_t  vht;
    uint8_t  pad[2];
    uint16_t aid;
    char     ssid[33];
    uint8_t  pad2[7];
    uint64_t speed;    /* bits/s */
};

struct real88_rate_info {
    uint32_t size;
    uint32_t tx_kbps;
    uint8_t  phy;
    uint8_t  mcs;
    uint8_t  nss;
    uint8_t  bw_mhz;
    uint8_t  short_gi;
    uint8_t  pad[3];
};

struct real88_chan {
    uint8_t  band;
    uint8_t  bw;       /* 0 = 20, 1 = 40, 2 = 80 */
    uint8_t  chan;
    uint8_t  center;
    uint32_t flags;
};

struct real88_core_ops {
    uint32_t version;
    uint32_t size;
    /* register (cb != NULL) or remove (cb == NULL) callbacks; 0 ok, -2 busy */
    int (*set_callbacks)(void *core, const struct real88_fe_callbacks *cb);
    /* transmit one Ethernet frame (14-byte header + payload); gate held */
    int (*tx_frame)(void *core, const uint8_t *frame, uint32_t len);
    /* radio / data path enabled; gate held */
    int (*set_enabled)(void *core, int enabled);
    int (*get_mac)(void *core, uint8_t mac[6]);
    int (*get_link_info)(void *core, struct real88_link_info *out);
    int (*scan)(void *core);
    /* copy cached BSS; 0 ok, -1 when index is out of range; gate held */
    int (*get_bss)(void *core, uint32_t index, struct real88_bss_info *out);
    /* join: open or WPA2-PSK with PMK; gate held; 0 accepted */
    int (*join)(void *core, const struct real88_join_params *p);
    int (*disconnect)(void *core);
    int (*get_status)(void *core, struct real88_status *out);
    int (*get_link_chan)(void *core, struct real88_chan *out);
    int (*get_rate_info)(void *core, struct real88_rate_info *out);
    int (*get_channels)(void *core, struct real88_chan *out, uint32_t max, uint32_t *count);
    int (*set_country)(void *core, const char cc[2]);
    /* apply a station MAC. RTL8822CE firmware keeps its factory address in
     * this driver: returns -2 (not supported) so the Family keeps the
     * hardware address rather than configuring a private one. */
    int (*set_mac)(void *core, const uint8_t mac[6]);
};

#ifdef __cplusplus
}
#endif
#endif /* REAL88_CORE_API_H */
