#define _GNU_SOURCE

#include "config.h"

#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <net/if.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define APP_NAME "vpn-routerd"
#define DEFAULT_CONFIG "/etc/vpn-router/config.json"
#define RUN_DIR "/var/run/vpn-router"
#define ETC_DIR "/etc/vpn-router"
#define HOSTAPD_CONF ETC_DIR "/hostapd.conf"
#define DNSMASQ_CONF ETC_DIR "/dnsmasq.conf"
#define XRAY_CONF ETC_DIR "/xray-vless.json"
#define XRAY_PID_FILE RUN_DIR "/xray.pid"
#define PID_FILE RUN_DIR "/vpn-routerd.pid"
#define XRAY_REDIR_PORT 12345
#define RU_CIDRS_FILE ETC_DIR "/ru-cidrs.txt"
#define IPSET_RU4 "ru4"

static volatile sig_atomic_t g_running = 1;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void log_line(const char *level, const char *fmt, ...) {
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    char ts[64];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now);

    fprintf(stderr, "[%s] %s: ", ts, level);
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n");
}

static bool ensure_dir(const char *path) {
    if (mkdir(path, 0755) == 0 || errno == EEXIST) {
        return true;
    }
    return false;
}

static int run_cmd(const char *fmt, ...) {
    char cmd[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(cmd, sizeof(cmd), fmt, args);
    va_end(args);

    int rc = system(cmd);
    if (rc != 0) {
        log_line("ERROR", "command failed (%d): %s", rc, cmd);
    } else {
        log_line("INFO", "command ok: %s", cmd);
    }
    return rc;
}

static bool write_text_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        log_line("ERROR", "cannot write file: %s", path);
        return false;
    }
    size_t len = strlen(text);
    if (fwrite(text, 1, len, f) != len) {
        fclose(f);
        log_line("ERROR", "cannot write content to: %s", path);
        return false;
    }
    fclose(f);
    return true;
}

static bool net_iface_exists(const char *ifname) { return if_nametoindex(ifname) != 0; }

static bool wait_for_iface(const char *ifname) {
    for (int i = 0; i < 90; i++) {
        if (net_iface_exists(ifname)) {
            if (i > 0) {
                log_line("INFO", "interface %s appeared after %ds", ifname, i);
            }
            return true;
        }
        if ((i % 5) == 0) {
            log_line("WARN", "waiting for interface %s (%ds)...", ifname, i);
        }
        sleep(1);
    }
    log_line("ERROR", "interface not found: %s", ifname);
    return false;
}

static bool write_hostapd_conf(const app_config_t *cfg) {
    char buf[2048];
    snprintf(buf, sizeof(buf),
             "interface=%s\n"
             "driver=nl80211\n"
             "ssid=%s\n"
             "hw_mode=g\n"
             "channel=%d\n"
             "wmm_enabled=1\n"
             "auth_algs=1\n"
             "ignore_broadcast_ssid=0\n"
             "wpa=2\n"
             "wpa_key_mgmt=WPA-PSK\n"
             "rsn_pairwise=CCMP\n"
             "wpa_passphrase=%s\n",
             cfg->wlan_iface, cfg->ap_ssid, cfg->ap_channel, cfg->ap_password);
    return write_text_file(HOSTAPD_CONF, buf);
}

static bool write_dnsmasq_conf(const app_config_t *cfg) {
    char buf[2048];
    snprintf(buf, sizeof(buf),
             "interface=%s\n"
             "bind-interfaces\n"
             "no-resolv\n"
             "no-hosts\n"
             "user=root\n"
             "group=root\n"
             "dhcp-range=%s,%s,%s\n"
             "dhcp-option=3,%s\n"
             "dhcp-option=6,%s\n"
             "server=1.1.1.1\n"
             "server=8.8.8.8\n",
             cfg->wlan_iface, cfg->dhcp_range_start, cfg->dhcp_range_end, cfg->lease_time,
             cfg->ap_gateway_ip, cfg->ap_gateway_ip);
    return write_text_file(DNSMASQ_CONF, buf);
}

static bool json_escape(const char *in, char *out, size_t out_len) {
    if (!in || !out || out_len == 0) {
        return false;
    }
    size_t oi = 0;
    for (size_t i = 0; in[i] != '\0'; i++) {
        unsigned char c = (unsigned char)in[i];
        const char *rep = NULL;
        char tmp[8];
        if (c == '\"') {
            rep = "\\\"";
        } else if (c == '\\') {
            rep = "\\\\";
        } else if (c == '\b') {
            rep = "\\b";
        } else if (c == '\f') {
            rep = "\\f";
        } else if (c == '\n') {
            rep = "\\n";
        } else if (c == '\r') {
            rep = "\\r";
        } else if (c == '\t') {
            rep = "\\t";
        } else if (c < 0x20) {
            snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned)c);
            rep = tmp;
        }

        const char *to_write = rep ? rep : (const char[]){(char)c, '\0'};
        size_t need = strlen(to_write);
        if (oi + need + 1 > out_len) {
            return false;
        }
        memcpy(out + oi, to_write, need);
        oi += need;
    }
    out[oi] = '\0';
    return true;
}

static bool write_xray_conf(const app_config_t *cfg) {
    char buf[8192];
    char server[256], uuid[128], flow[128], sni[256], fp[64], pk[256], sid[128], spiderx[256];
    if (!json_escape(cfg->vless_server, server, sizeof(server)) ||
        !json_escape(cfg->vless_uuid, uuid, sizeof(uuid)) ||
        !json_escape(cfg->vless_flow, flow, sizeof(flow)) ||
        !json_escape(cfg->vless_sni, sni, sizeof(sni)) ||
        !json_escape(cfg->vless_fingerprint, fp, sizeof(fp)) ||
        !json_escape(cfg->vless_public_key, pk, sizeof(pk)) ||
        !json_escape(cfg->vless_short_id, sid, sizeof(sid)) ||
        !json_escape(cfg->vless_spider_x, spiderx, sizeof(spiderx))) {
        log_line("ERROR", "xray config: cannot JSON-escape one of the strings (too long?)");
        return false;
    }
    bool omit_flow = (cfg->vless_flow[0] == '\0' || strcmp(cfg->vless_flow, "none") == 0);
    if (omit_flow) {
        snprintf(buf, sizeof(buf),
                 "{\n"
                 "  \"log\": {\"loglevel\": \"warning\"},\n"
                 "  \"inbounds\": [\n"
                 "    {\n"
                 "      \"tag\": \"redir-in\",\n"
                 "      \"listen\": \"0.0.0.0\",\n"
                 "      \"port\": %d,\n"
                 "      \"protocol\": \"dokodemo-door\",\n"
                 "      \"settings\": {\"network\": \"tcp\", \"followRedirect\": true},\n"
                 "      \"sniffing\": {\"enabled\": true, \"destOverride\": [\"http\", \"tls\"]}\n"
                 "    },\n"
                 "    {\n"
                 "      \"tag\": \"socks-in\",\n"
                 "      \"listen\": \"127.0.0.1\",\n"
                 "      \"port\": 10808,\n"
                 "      \"protocol\": \"socks\",\n"
                 "      \"settings\": {\"udp\": true}\n"
                 "    }\n"
                 "  ],\n"
                 "  \"outbounds\": [\n"
                 "    {\n"
                 "      \"tag\": \"vless-out\",\n"
                 "      \"protocol\": \"vless\",\n"
                 "      \"settings\": {\n"
                 "        \"vnext\": [\n"
                 "          {\n"
                 "            \"address\": \"%s\",\n"
                 "            \"port\": %d,\n"
                 "            \"users\": [\n"
                 "              {\n"
                 "                \"id\": \"%s\",\n"
                 "                \"encryption\": \"none\"\n"
                 "              }\n"
                 "            ]\n"
                 "          }\n"
                 "        ]\n"
                 "      },\n"
                 "      \"streamSettings\": {\n"
                 "        \"network\": \"tcp\",\n"
                 "        \"security\": \"reality\",\n"
                 "        \"realitySettings\": {\n"
                 "          \"serverName\": \"%s\",\n"
                 "          \"fingerprint\": \"%s\",\n"
                 "          \"publicKey\": \"%s\",\n"
                 "          \"shortId\": \"%s\",\n"
                 "          \"spiderX\": \"%s\"\n"
                 "        }\n"
                 "      }\n"
                 "    },\n"
                 "    {\"tag\": \"direct\", \"protocol\": \"freedom\"},\n"
                 "    {\"tag\": \"block\", \"protocol\": \"blackhole\"}\n"
                 "  ]\n"
                 "}\n",
                 XRAY_REDIR_PORT, server, cfg->vless_port, uuid, sni, fp, pk, sid, spiderx);
    } else {
        snprintf(buf, sizeof(buf),
                 "{\n"
                 "  \"log\": {\"loglevel\": \"warning\"},\n"
                 "  \"inbounds\": [\n"
                 "    {\n"
                 "      \"tag\": \"redir-in\",\n"
                 "      \"listen\": \"0.0.0.0\",\n"
                 "      \"port\": %d,\n"
                 "      \"protocol\": \"dokodemo-door\",\n"
                 "      \"settings\": {\"network\": \"tcp\", \"followRedirect\": true},\n"
                 "      \"sniffing\": {\"enabled\": true, \"destOverride\": [\"http\", \"tls\"]}\n"
                 "    },\n"
                 "    {\n"
                 "      \"tag\": \"socks-in\",\n"
                 "      \"listen\": \"127.0.0.1\",\n"
                 "      \"port\": 10808,\n"
                 "      \"protocol\": \"socks\",\n"
                 "      \"settings\": {\"udp\": true}\n"
                 "    }\n"
                 "  ],\n"
                 "  \"outbounds\": [\n"
                 "    {\n"
                 "      \"tag\": \"vless-out\",\n"
                 "      \"protocol\": \"vless\",\n"
                 "      \"settings\": {\n"
                 "        \"vnext\": [\n"
                 "          {\n"
                 "            \"address\": \"%s\",\n"
                 "            \"port\": %d,\n"
                 "            \"users\": [\n"
                 "              {\n"
                 "                \"id\": \"%s\",\n"
                 "                \"encryption\": \"none\",\n"
                 "                \"flow\": \"%s\"\n"
                 "              }\n"
                 "            ]\n"
                 "          }\n"
                 "        ]\n"
                 "      },\n"
                 "      \"streamSettings\": {\n"
                 "        \"network\": \"tcp\",\n"
                 "        \"security\": \"reality\",\n"
                 "        \"realitySettings\": {\n"
                 "          \"serverName\": \"%s\",\n"
                 "          \"fingerprint\": \"%s\",\n"
                 "          \"publicKey\": \"%s\",\n"
                 "          \"shortId\": \"%s\",\n"
                 "          \"spiderX\": \"%s\"\n"
                 "        }\n"
                 "      }\n"
                 "    },\n"
                 "    {\"tag\": \"direct\", \"protocol\": \"freedom\"},\n"
                 "    {\"tag\": \"block\", \"protocol\": \"blackhole\"}\n"
                 "  ]\n"
                 "}\n",
                 XRAY_REDIR_PORT, server, cfg->vless_port, uuid, flow, sni, fp, pk, sid, spiderx);
    }
    return write_text_file(XRAY_CONF, buf);
}

static int start_xray(const app_config_t *cfg) {
    if (run_cmd("%s run -test -config %s", cfg->xray_binary, XRAY_CONF) != 0) {
        log_line("ERROR", "xray config test failed, not starting");
        return -1;
    }
    return run_cmd("%s run -config %s > /var/log/xray-vless.log 2>&1 & echo $! > %s",
                   cfg->xray_binary, XRAY_CONF, XRAY_PID_FILE);
}

static void stop_xray(void) {
    FILE *f = fopen(XRAY_PID_FILE, "rb");
    if (!f) {
        return;
    }
    int pid = 0;
    fscanf(f, "%d", &pid);
    fclose(f);
    if (pid > 0) {
        kill(pid, SIGTERM);
    }
    unlink(XRAY_PID_FILE);
}

static int setup_network(const app_config_t *cfg) {
    if (run_cmd("ip link set %s up", cfg->wlan_iface) != 0) {
        return -1;
    }
    if (run_cmd("ip addr flush dev %s", cfg->wlan_iface) != 0) {
        return -1;
    }
    if (run_cmd("ip addr add %s/24 dev %s", cfg->ap_gateway_ip, cfg->wlan_iface) != 0) {
        return -1;
    }
    if (run_cmd("sysctl -w net.ipv4.ip_forward=1") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -F") != 0) {
        return -1;
    }
    if (run_cmd("iptables -F FORWARD") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A POSTROUTING -o %s -j MASQUERADE", cfg->wan_iface) != 0) {
        return -1;
    }
    if (run_cmd("iptables -A FORWARD -i %s -o %s -j ACCEPT", cfg->wlan_iface, cfg->wan_iface) != 0) {
        return -1;
    }
    if (run_cmd("iptables -A FORWARD -i %s -o %s -m state --state ESTABLISHED,RELATED -j ACCEPT",
                cfg->wan_iface, cfg->wlan_iface) != 0) {
        return -1;
    }
    return 0;
}

static int setup_transparent_proxy(const app_config_t *cfg) {
    if (run_cmd("iptables -t nat -N XRAY 2>/dev/null || true") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -F XRAY") != 0) {
        return -1;
    }
    if (access(RU_CIDRS_FILE, R_OK) == 0) {
        bool ipset_ok = true;
        if (run_cmd("command -v ipset >/dev/null 2>&1") != 0) {
            ipset_ok = false;
            log_line("WARN", "ipset not found; RU bypass disabled (install package 'ipset')");
        }
        if (ipset_ok && run_cmd("ipset create %s hash:net family inet -exist", IPSET_RU4) != 0) {
            ipset_ok = false;
        }
        if (ipset_ok && run_cmd("ipset flush %s", IPSET_RU4) != 0) {
            ipset_ok = false;
        }
        if (ipset_ok &&
            run_cmd("sh -c 'while IFS= read -r cidr; do "
                    "case \"$cidr\" in \"\"|\\#*) continue;; esac; "
                    "ipset add %s \"$cidr\" -exist; "
                    "done < %s'", IPSET_RU4, RU_CIDRS_FILE) != 0) {
            ipset_ok = false;
        }
        if (ipset_ok && run_cmd("iptables -t nat -A XRAY -m set --match-set %s dst -j RETURN", IPSET_RU4) != 0) {
            ipset_ok = false;
        }
        if (ipset_ok) {
            log_line("INFO", "RU bypass enabled via ipset (%s)", RU_CIDRS_FILE);
        } else {
            log_line("WARN", "RU bypass setup failed; continuing without bypass");
            run_cmd("ipset destroy %s 2>/dev/null || true", IPSET_RU4);
        }
    } else {
        log_line("INFO", "RU bypass ipset disabled (no %s)", RU_CIDRS_FILE);
    }
    if (run_cmd("iptables -t nat -A XRAY -d 0.0.0.0/8 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 10.0.0.0/8 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 127.0.0.0/8 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 169.254.0.0/16 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 172.16.0.0/12 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 192.168.0.0/16 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 224.0.0.0/4 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -d 240.0.0.0/4 -j RETURN") != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A XRAY -p tcp -j REDIRECT --to-ports %d", XRAY_REDIR_PORT) != 0) {
        return -1;
    }
    if (run_cmd("iptables -t nat -A PREROUTING -i %s -p tcp -j XRAY", cfg->wlan_iface) != 0) {
        return -1;
    }
    if (cfg->block_quic) {
        if (run_cmd("iptables -D FORWARD -i %s -p udp --dport 443 -j REJECT 2>/dev/null || true", cfg->wlan_iface) != 0) {
            return -1;
        }
        if (run_cmd("iptables -A FORWARD -i %s -p udp --dport 443 -j REJECT", cfg->wlan_iface) != 0) {
            return -1;
        }
        log_line("INFO", "QUIC blocked for clients (udp/443)");
    }
    return 0;
}

static void cleanup(const app_config_t *cfg) {
    run_cmd("iptables -t nat -F XRAY 2>/dev/null || true");
    run_cmd("iptables -t nat -D PREROUTING -i %s -p tcp -j XRAY 2>/dev/null || true", cfg->wlan_iface);
    run_cmd("iptables -D FORWARD -i %s -p udp --dport 443 -j REJECT 2>/dev/null || true", cfg->wlan_iface);
    run_cmd("iptables -t nat -F");
    run_cmd("iptables -F FORWARD");
    run_cmd("ipset destroy %s 2>/dev/null || true", IPSET_RU4);
    run_cmd("pkill -TERM hostapd 2>/dev/null || true");
    run_cmd("pkill -TERM dnsmasq 2>/dev/null || true");
    stop_xray();
}

static int write_pid(void) {
    FILE *f = fopen(PID_FILE, "wb");
    if (!f) {
        return -1;
    }
    fprintf(f, "%d\n", getpid());
    fclose(f);
    return 0;
}

static void daemonize_if_needed(bool no_daemon) {
    if (no_daemon) {
        return;
    }
    if (daemon(0, 0) != 0) {
        log_line("ERROR", "daemonize failed");
        exit(1);
    }
}

int main(int argc, char **argv) {
    const char *config_path = DEFAULT_CONFIG;
    bool no_daemon = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && (i + 1) < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--no-daemon") == 0) {
            no_daemon = true;
        } else {
            fprintf(stderr, "Usage: %s [--config PATH] [--no-daemon]\n", argv[0]);
            return 1;
        }
    }

    if (!ensure_dir(ETC_DIR) || !ensure_dir(RUN_DIR)) {
        log_line("ERROR", "failed to create runtime dirs");
        return 1;
    }

    app_config_t cfg;
    char err[256] = {0};
    if (!load_config(config_path, &cfg, err, sizeof(err))) {
        log_line("ERROR", "config error: %s", err);
        return 1;
    }
    if (!wait_for_iface(cfg.wlan_iface)) {
        return 1;
    }

    daemonize_if_needed(no_daemon);
    if (write_pid() != 0) {
        log_line("ERROR", "cannot write pid file");
        return 1;
    }

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    if (!write_hostapd_conf(&cfg) || !write_dnsmasq_conf(&cfg) || !write_xray_conf(&cfg)) {
        log_line("ERROR", "failed to write generated configs");
        unlink(PID_FILE);
        return 1;
    }

    if (setup_network(&cfg) != 0 || setup_transparent_proxy(&cfg) != 0) {
        log_line("ERROR", "network setup failed");
        cleanup(&cfg);
        unlink(PID_FILE);
        return 1;
    }

    if (start_xray(&cfg) != 0) {
        log_line("ERROR", "failed to start xray");
        cleanup(&cfg);
        unlink(PID_FILE);
        return 1;
    }
    if (run_cmd("hostapd -B %s", HOSTAPD_CONF) != 0 || run_cmd("dnsmasq -C %s", DNSMASQ_CONF) != 0) {
        log_line("ERROR", "failed to start hostapd or dnsmasq");
        cleanup(&cfg);
        unlink(PID_FILE);
        return 1;
    }

    log_line("INFO", APP_NAME " started");
    while (g_running) {
        sleep(1);
    }

    log_line("INFO", "stopping...");
    cleanup(&cfg);
    unlink(PID_FILE);
    return 0;
}
