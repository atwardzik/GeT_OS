#########################################################################
# This is an example Makefile to show how to compile without GeT OS SDK #
#########################################################################
.PHONY: all clean

CC := arm-none-eabi-gcc
LINKER := arm-none-eabi-gcc

CC_ARGS = -Isdk/include -Wall -Wextra -Werror \
	  -Wno-unused-variable -Wno-unused-parameter \
	  -Wno-discarded-qualifiers -Wno-missing-field-initializers \
	  -Wno-unused-but-set-variable -Wno-sign-compare \
	  -std=c23 -mcpu=cortex-m33 -mfpu=fpv5-sp-d16 -ffreestanding -mthumb -fPIC -c -g -O0
LINK_ARGS = -Lsdk -Wl,-rpath,. -Wl,--dynamic-linker=/get_os/custom/ld.so -Wl,--gc-sections -ffreestanding -nostartfiles -mthumb -mcpu=cortex-m33 -pie

all: gsh

gsh.o: src/shell.c
	$(CC) $(CC_ARGS) -c $< -o $@

gsh: gsh.o
	$(LINKER) $(LINK_ARGS) sdk/crt0.o gsh.o -llibc -o $@


clean:
	@rm *.o gsh
