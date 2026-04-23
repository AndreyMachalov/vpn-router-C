# vpn-routerd (C, Raspberry Pi OS)

Легкий Linux-демон на C для Raspberry Pi OS:
- поднимает Wi-Fi точку доступа (hostapd);
- раздает DHCP/DNS (dnsmasq);
- включает маршрутизацию/NAT;
- направляет клиентский трафик через VLESS (Xray) через TPROXY.
