# vpn-routerd (C, Raspberry Pi OS)

Легкий Linux-демон на C для Raspberry Pi OS:
- поднимает Wi-Fi точку доступа (hostapd);
- раздает DHCP/DNS (dnsmasq);
- включает маршрутизацию/NAT;
- направляет клиентский трафик через VLESS (Xray) через TPROXY.

## 1) Зависимости на Raspberry Pi

```bash
sudo apt update
sudo apt install -y build-essential hostapd dnsmasq iptables iproute2
```

Установите `xray` (бинарь должен быть в `/usr/local/bin/xray`, либо укажите путь в JSON).

### Установка xray
```bash
curl -L https://github.com/XTLS/Xray-install/raw/main/install-release.sh -o /tmp/install-xray.sh
sudo bash /tmp/install-xray.sh install
/usr/local/bin/xray version
```

## 2) Сборка

```bash
make
```

## 3) Конфигурация VLESS (JSON)

Скопируйте шаблон:

```bash
sudo mkdir -p /etc/vpn-router
sudo cp examples/config.example.json /etc/vpn-router/config.json
sudo nano /etc/vpn-router/config.json
```

Обязательные поля:
- `vless_server`
- `vless_uuid`
- `vless_public_key`

## 4) Установка как systemd-сервиса

```bash
sudo make install
sudo systemctl start vpn-routerd
sudo systemctl status vpn-routerd
```

Автозапуск уже включается в `make install` (`systemctl enable`).

## 5) Быстрый запуск без systemd (для теста)

```bash
sudo ./vpn-routerd --config /etc/vpn-router/config.json --no-daemon
```

## 6) Логи и диагностика

```bash
journalctl -u vpn-routerd -f
sudo cat /var/log/xray-vless.log
```

Если WAN интерфейс не `eth0`, поправьте `wan_iface` в JSON.

## 7) Важно по безопасности

- Используйте сильный пароль Wi-Fi.
- Ограничьте SSH и смените стандартные пароли.
- Проверьте, что `vless_short_id`, `vless_public_key` и `uuid` корректны.
