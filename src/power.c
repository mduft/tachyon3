/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "power.h"
#include "acpi.h"
#include "cpu.h"
#include "extp.h"
#include "io.h"
#include "ipc.h"
#include "log.h"
#include "paging.h"
#include "tsc.h"
#include "vmem_mgmt.h"

static acpi_power_info_t power;
static bool poweroff_ready, reset_ready, qemu_reset;
static ipc_power_method_t requested;

static bool register_valid(acpi_register_t const* reg) {
    return reg->space == 1 || cpu_physical_range(reg->address, reg->width / 8);
}

static uint32_t register_read(acpi_register_t const* reg) {
    if(reg->space == 1) {
        uint16_t port = reg->address;
        return reg->width == 8 ? inb(port) : reg->width == 16 ? inw(port) : inl(port);
    }
    uintptr_t offset = reg->address & (PAGE_SIZE_4K - 1);
    uint8_t* page = vmem_mgmt_map_io(reg->address - offset);
    uint32_t value = reg->width == 8 ? *(volatile uint8_t*)(page + offset) :
                     reg->width == 16 ? *(volatile uint16_t*)(page + offset) :
                     *(volatile uint32_t*)(page + offset);
    vmem_mgmt_unmap(page);
    return value;
}

static void register_write(acpi_register_t const* reg, uint32_t value) {
    if(reg->space == 1) {
        uint16_t port = reg->address;
        if(reg->width == 8)
            outb(value, port);
        else if(reg->width == 16)
            outw(value, port);
        else
            outl(value, port);
        return;
    }
    uintptr_t offset = reg->address & (PAGE_SIZE_4K - 1);
    uint8_t* page = vmem_mgmt_map_io(reg->address - offset);
    if(reg->width == 8)
        *(volatile uint8_t*)(page + offset) = value;
    else if(reg->width == 16)
        *(volatile uint16_t*)(page + offset) = value;
    else
        *(volatile uint32_t*)(page + offset) = value;
    vmem_mgmt_unmap(page);
}

static bool enable_acpi(void) {
    if(register_read(&power.pm1a) & 1)
        return true;
    if(!power.smi_command || !power.acpi_enable)
        return false;
    outb(power.acpi_enable, power.smi_command);
    uint64_t start = tsc_read();
    for(unsigned int i = 0; i < 50000000; ++i) {
        if(register_read(&power.pm1a) & 1)
            return true;
        if(tsc_read() - start >= tsc_hz() * 3)
            break;
        asm volatile("pause");
    }
    return false;
}

static bool qemu_legacy_reset(void) {
    outw(0, 0x510);
    if(inb(0x511) != 'Q' || inb(0x511) != 'E' ||
       inb(0x511) != 'M' || inb(0x511) != 'U')
        return false;
    outl(0x80000000u, 0xcf8);
    uint32_t bridge = inl(0xcfc);
    return bridge == 0x12378086u || bridge == 0x29c08086u;
}

static void power_wait_for_transition(void) {
    uint64_t start = tsc_read();
    for(unsigned int i = 0; i < 50000000; ++i) {
        if(tsc_read() - start >= tsc_hz() * 3)
            break;
        asm volatile("pause");
    }
}

void power_init(void) {
    acpi_status_t status = acpi_discover_power(cpu_read_firmware, NULL, &power);
    if(status == AcpiOk) {
        info("ACPI FADT: S5 %d, reduced %d, PM1a 0x%lx, reset %d\n",
             power.s5_available, power.hardware_reduced, power.pm1a.address, power.reset_available);
        reset_ready = power.reset_available && register_valid(&power.reset);
        if(power.s5_available) {
            if(power.hardware_reduced)
                poweroff_ready = register_valid(&power.sleep_control) &&
                                 register_valid(&power.sleep_status);
            else if(register_valid(&power.pm1a) &&
                    register_valid(&power.pm1a_status) &&
                    (!power.pm1b.address || register_valid(&power.pm1b)) &&
                    (!power.pm1b_status.address || register_valid(&power.pm1b_status)))
                poweroff_ready = enable_acpi();
        }
    } else {
        warn("ACPI power discovery failed (status %d)\n", status);
    }
    qemu_reset = !reset_ready && qemu_legacy_reset();
    info("ACPI power: shutdown %d, reset %d, QEMU reset fallback %d\n",
         poweroff_ready, reset_ready, qemu_reset);
}

void power_execute(void) {
    if(requested == IpcPowerOff) {
        info("powering off\n");
        if(power.hardware_reduced) {
            register_write(&power.sleep_status, 0x80);
            register_write(&power.sleep_control, (power.sleep_a << 2) | 0x20);
        } else {
            register_write(&power.pm1a_status, 0x8000);
            if(power.pm1b_status.address)
                register_write(&power.pm1b_status, 0x8000);
            uint32_t a = register_read(&power.pm1a) & ~0x3c00u;
            uint32_t b = power.pm1b.address ? register_read(&power.pm1b) & ~0x3c00u : 0;
            a |= (uint32_t)power.sleep_a << 10;
            b |= (uint32_t)power.sleep_b << 10;
            register_write(&power.pm1a, a);
            if(power.pm1b.address) {
                register_write(&power.pm1b, b);
                register_write(&power.pm1b, b | 0x2000);
            }
            register_write(&power.pm1a, a | 0x2000);
        }
        power_wait_for_transition();
        error("power-off failed\n");
    } else if(requested == IpcPowerReboot) {
        info("rebooting\n");
        if(reset_ready)
            register_write(&power.reset, power.reset_value);
        else
            outb(0x06, 0xcf9);
        power_wait_for_transition();
        error("reboot failed\n");
    }
}

static ipc_status_t power_service(ipc_message_t* message) {
    if(message->length || message->value)
        return IpcInvalidMessage;
    if(message->method != IpcPowerOff && message->method != IpcPowerReboot)
        return IpcUnsupported;
    if(message->method == IpcPowerOff ? !poweroff_ready : !(reset_ready || qemu_reset))
        return IpcUnsupported;
    if(requested)
        return IpcBusy;
    requested = message->method;
    return IpcOk;
}

static ipc_service_desc_t const power_desc = {
    .endpoint = IpcEndpointPower,
    .handler = power_service,
};

static ipc_service_desc_t const* power_extp(void) {
    return &power_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, power_extp, "power")
