#ifndef VPN_ROUTER_CONFIG_H
#define VPN_ROUTER_CONFIG_H

#include <stdbool.h>

typedef struct {
    char wan_iface[32];
    char wlan_iface[32];
    char ap_ssid[64];
    char ap_password[64];
    int ap_channel;
    char ap_subnet_cidr[32];
    char ap_gateway_ip[32];
    char dhcp_range_start[32];
    char dhcp_range_end[32];
    char lease_time[32];
    char xray_binary[128];
    char vless_server[128];
    int vless_port;
    char vless_uuid[64];
    char vless_flow[64];
    char vless_sni[128];
    char vless_public_key[128];
    char vless_short_id[64];
    char vless_fingerprint[32];
    char vless_spider_x[128];
    bool block_quic;
} app_config_t;

bool load_config(const char *path, app_config_t *cfg, char *err, int err_len);

#endif
