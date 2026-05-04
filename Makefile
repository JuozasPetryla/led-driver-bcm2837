obj-m += my_led_platform.o

KDIR ?= ../linux
PWD := $(shell pwd)

ARCH ?= arm64
CROSS_COMPILE ?= aarch64-rpi3-linux-musl-

all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) clean

