# Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
# This file is part of the 'tachyon' operating system.

CC				:= x86_64-pc-elf-gcc
CXX				:= x86_64-pc-elf-g++
LD				:= x86_64-pc-elf-ld
CPP				:= x86_64-pc-elf-cpp
OBJCOPY         := x86_64-pc-elf-objcopy
NM				:= x86_64-pc-elf-nm
AR				:= x86_64-pc-elf-ar
RD				:= tools/apps/rd/.build/$(ARCH)/rd

KERNEL_CPPFLAGS := -D__X86_64__
KERNEL_CFLAGS	:= -O0 -g -mcmodel=large -mno-red-zone -mno-sse $(KERNEL_CPPFLAGS)
KERNEL_CXXFLAGS	:= $(KERNEL_CFLAGS)
KERNEL_LDFLAGS	:= -z max-page-size=0x1000

KERNEL			= $(BUILDDIR)/$(ARCH)-tachyon

KERNEL_ADD		=
