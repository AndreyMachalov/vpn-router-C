CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
LDFLAGS ?=

TARGET = vpn-routerd
SRC = src/main.c src/config.c
OBJ = $(SRC:.c=.o)

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -Iinclude -o $@ $(OBJ) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -Iinclude -c $< -o $@

clean:
	rm -f $(TARGET) $(OBJ)

install: $(TARGET)
	install -d /usr/local/sbin
	install -m 0755 $(TARGET) /usr/local/sbin/$(TARGET)
	install -m 0755 packaging/vpn-router-update-ru-cidrs.sh /usr/local/sbin/vpn-router-update-ru-cidrs
	install -d /etc/vpn-router
	if [ ! -f /etc/vpn-router/config.json ]; then install -m 0644 examples/config.example.json /etc/vpn-router/config.json; fi
	install -d /etc/systemd/system
	install -m 0644 packaging/vpn-routerd.service /etc/systemd/system/vpn-routerd.service
	install -m 0644 packaging/vpn-router-ru-cidrs.service /etc/systemd/system/vpn-router-ru-cidrs.service
	install -m 0644 packaging/vpn-router-ru-cidrs.timer /etc/systemd/system/vpn-router-ru-cidrs.timer
	systemctl daemon-reload
	systemctl enable vpn-routerd.service
	systemctl enable vpn-router-ru-cidrs.timer

uninstall:
	systemctl disable vpn-routerd.service || true
	systemctl stop vpn-routerd.service || true
	systemctl disable vpn-router-ru-cidrs.timer || true
	systemctl stop vpn-router-ru-cidrs.timer || true
	systemctl stop vpn-router-ru-cidrs.service || true
	rm -f /etc/systemd/system/vpn-routerd.service
	rm -f /etc/systemd/system/vpn-router-ru-cidrs.service
	rm -f /etc/systemd/system/vpn-router-ru-cidrs.timer
	rm -f /usr/local/sbin/$(TARGET)
	rm -f /usr/local/sbin/vpn-router-update-ru-cidrs
	systemctl daemon-reload
