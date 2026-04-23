# vpn-routerd (C, Raspberry Pi OS)

Легкий Linux-демон на C для Raspberry Pi OS:
- поднимает Wi-Fi точку доступа (hostapd);
- раздает DHCP/DNS (dnsmasq);
- включает маршрутизацию/NAT;
- прозрачно направляет клиентский TCP-трафик через VLESS (Xray) через REDIRECT + dokodemo-door.

Для обхода российских IP без редиректа в Xray используется опциональный `ipset`-bypass
по файлу `/etc/vpn-router/ru-cidrs.txt`. Если файла нет — весь TCP клиента идет через VLESS.

## 1) Зависимости на Raspberry Pi

```bash
sudo apt update
sudo apt install -y build-essential hostapd dnsmasq iptables iproute2 curl ipset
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

## 6.1) Авто-обновление списка RU CIDR (для bypass без редиректа в xray)

Демон умеет **не редиректить TCP на российские IP** на уровне iptables/ipset, если существует файл:
- `/etc/vpn-router/ru-cidrs.txt` (IPv4 CIDR по строке)

В `make install` ставится `systemd`-таймер, который сам обновляет этот файл из `ipdeny`:

```bash
sudo systemctl start vpn-router-ru-cidrs.service
sudo systemctl status vpn-router-ru-cidrs.service
sudo systemctl list-timers | grep vpn-router-ru-cidrs
```

Если хотите обновить вручную:

```bash
sudo /usr/local/sbin/vpn-router-update-ru-cidrs
```

Если WAN интерфейс не `eth0`, поправьте `wan_iface` в JSON.

## 7) Важно по безопасности

- Используйте сильный пароль Wi-Fi.
- Ограничьте SSH и смените стандартные пароли.
- Проверьте, что `vless_short_id`, `vless_public_key` и `uuid` корректны.
