#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_defaults(app_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->wan_iface, sizeof(cfg->wan_iface), "eth0");
    snprintf(cfg->wlan_iface, sizeof(cfg->wlan_iface), "wlan0");
    snprintf(cfg->ap_ssid, sizeof(cfg->ap_ssid), "RPI-VPN");
    snprintf(cfg->ap_password, sizeof(cfg->ap_password), "DefaultPass123");
    cfg->ap_channel = 6;
    snprintf(cfg->ap_subnet_cidr, sizeof(cfg->ap_subnet_cidr), "10.88.0.0/24");
    snprintf(cfg->ap_gateway_ip, sizeof(cfg->ap_gateway_ip), "10.88.0.1");
    snprintf(cfg->dhcp_range_start, sizeof(cfg->dhcp_range_start), "10.88.0.10");
    snprintf(cfg->dhcp_range_end, sizeof(cfg->dhcp_range_end), "10.88.0.220");
    snprintf(cfg->lease_time, sizeof(cfg->lease_time), "12h");
    snprintf(cfg->xray_binary, sizeof(cfg->xray_binary), "/usr/local/bin/xray");
    cfg->vless_port = 443;
    snprintf(cfg->vless_flow, sizeof(cfg->vless_flow), "xtls-rprx-vision");
    snprintf(cfg->vless_fingerprint, sizeof(cfg->vless_fingerprint), "chrome");
    snprintf(cfg->vless_spider_x, sizeof(cfg->vless_spider_x), "/");
    cfg->block_quic = true;
}

static char *skip_ws(char *p) {
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

static bool extract_string(const char *json, const char *key, char *out, size_t out_len) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    char *pos = strstr((char *)json, pattern);
    if (!pos) {
        return false;
    }
    pos += strlen(pattern);
    pos = strchr(pos, ':');
    if (!pos) {
        return false;
    }
    pos++;
    pos = skip_ws(pos);
    if (*pos != '"') {
        return false;
    }
    pos++;

    char *end = pos;
    while (*end) {
        if (*end == '"' && *(end - 1) != '\\') {
            break;
        }
        end++;
    }
    if (*end != '"') {
        return false;
    }

    size_t len = (size_t)(end - pos);
    if (len >= out_len) {
        len = out_len - 1;
    }
    memcpy(out, pos, len);
    out[len] = '\0';
    return true;
}

static bool extract_int(const char *json, const char *key, int *out) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    char *pos = strstr((char *)json, pattern);
    if (!pos) {
        return false;
    }
    pos += strlen(pattern);
    pos = strchr(pos, ':');
    if (!pos) {
        return false;
    }
    pos++;
    pos = skip_ws(pos);
    *out = atoi(pos);
    return true;
}

bool load_config(const char *path, app_config_t *cfg, char *err, int err_len) {
    set_defaults(cfg);

    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, err_len, "cannot open config: %s", path);
        return false;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        snprintf(err, err_len, "cannot seek config file");
        return false;
    }
    long sz = ftell(f);
    if (sz <= 0) {
        fclose(f);
        snprintf(err, err_len, "config file is empty");
        return false;
    }
    rewind(f);

    char *buf = calloc((size_t)sz + 1, 1);
    if (!buf) {
        fclose(f);
        snprintf(err, err_len, "out of memory");
        return false;
    }

    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        snprintf(err, err_len, "cannot read config");
        return false;
    }

    extract_string(buf, "wan_iface", cfg->wan_iface, sizeof(cfg->wan_iface));
    extract_string(buf, "wlan_iface", cfg->wlan_iface, sizeof(cfg->wlan_iface));
    extract_string(buf, "ap_ssid", cfg->ap_ssid, sizeof(cfg->ap_ssid));
    extract_string(buf, "ap_password", cfg->ap_password, sizeof(cfg->ap_password));
    extract_int(buf, "ap_channel", &cfg->ap_channel);
    extract_string(buf, "ap_subnet_cidr", cfg->ap_subnet_cidr, sizeof(cfg->ap_subnet_cidr));
    extract_string(buf, "ap_gateway_ip", cfg->ap_gateway_ip, sizeof(cfg->ap_gateway_ip));
    extract_string(buf, "dhcp_range_start", cfg->dhcp_range_start, sizeof(cfg->dhcp_range_start));
    extract_string(buf, "dhcp_range_end", cfg->dhcp_range_end, sizeof(cfg->dhcp_range_end));
    extract_string(buf, "lease_time", cfg->lease_time, sizeof(cfg->lease_time));
    extract_string(buf, "xray_binary", cfg->xray_binary, sizeof(cfg->xray_binary));
    extract_string(buf, "vless_server", cfg->vless_server, sizeof(cfg->vless_server));
    extract_int(buf, "vless_port", &cfg->vless_port);
    extract_string(buf, "vless_uuid", cfg->vless_uuid, sizeof(cfg->vless_uuid));
    extract_string(buf, "vless_flow", cfg->vless_flow, sizeof(cfg->vless_flow));
    extract_string(buf, "vless_sni", cfg->vless_sni, sizeof(cfg->vless_sni));
    extract_string(buf, "vless_public_key", cfg->vless_public_key, sizeof(cfg->vless_public_key));
    extract_string(buf, "vless_short_id", cfg->vless_short_id, sizeof(cfg->vless_short_id));
    extract_string(buf, "vless_fingerprint", cfg->vless_fingerprint, sizeof(cfg->vless_fingerprint));
    extract_string(buf, "vless_spider_x", cfg->vless_spider_x, sizeof(cfg->vless_spider_x));
    int block_quic = (cfg->block_quic ? 1 : 0);
    if (extract_int(buf, "block_quic", &block_quic)) {
        cfg->block_quic = (block_quic != 0);
    }
    free(buf);

    if (cfg->vless_server[0] == '\0' || cfg->vless_uuid[0] == '\0' || cfg->vless_public_key[0] == '\0') {
        snprintf(err, err_len, "required fields: vless_server, vless_uuid, vless_public_key");
        return false;
    }
    if ((int)strlen(cfg->ap_password) < 8) {
        snprintf(err, err_len, "ap_password must be at least 8 chars");
        return false;
    }

    return true;
}
