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
	install -d /etc/vpn-router
	if [ ! -f /etc/vpn-router/config.json ]; then install -m 0644 examples/config.example.json /etc/vpn-router/config.json; fi
	install -d /etc/systemd/system
	install -m 0644 packaging/vpn-routerd.service /etc/systemd/system/vpn-routerd.service
	systemctl daemon-reload
	systemctl enable vpn-routerd.service

uninstall:
	systemctl disable vpn-routerd.service || true
	systemctl stop vpn-routerd.service || true
	rm -f /etc/systemd/system/vpn-routerd.service
	rm -f /usr/local/sbin/$(TARGET)
	systemctl daemon-reload