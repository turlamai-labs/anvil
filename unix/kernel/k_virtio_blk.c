/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The virtio-blk driver in one file, in the order a driver is written:
 *
 *   1. the bus: virtio-mmio, version 2 (modern). A device is a block of
 *      registers in memory; the first four words say "virt" (0x74726976),
 *      version 2, the device type (2: a block device) and the vendor.
 *      The initialization is the same for every virtio device: reset,
 *      acknowledge, say which features the driver takes, set up the
 *      queues, say the driver is done.
 *   2. the queue: a split virtqueue of 8 descriptors in memory whose
 *      physical addresses the device is told (the kernel runs in the high
 *      half, so a kernel address is the physical one with bit 31 set,
 *      hal/mmu.h). A request is a chain of descriptors: the request
 *      header, the sector's bytes and one status byte the device writes.
 *      The driver publishes the chain in the available ring and notifies
 *      the device; the device answers in the used ring.
 *   3. the device: what the bytes mean. A request is a type (0 read,
 *      1 write), a reserved word and the sector number; the status byte
 *      is 0 when it went well. The capacity is in the device's
 *      configuration space: a 64-bit count of 512-byte sectors.
 *
 * One request at a time, and the driver waits for it by reading the used
 * ring's index until the device changes it (polling) rather than by
 * taking an interrupt: simpler, and the disk of a virtual machine answers
 * in microseconds. The device's interrupt line is never enabled, so the
 * interrupt it raises anyway stops at the interrupt controller.
 */

#include <inttypes.h>

#include <hal/hal.h>

#include <unix/kernel/k_blk.h>
#include <unix/kernel/k_virtio_blk.h>

/* The registers, at these offsets from the device's base (virtio 1.x,
 * "Virtio Over MMIO", register layout). Read or write, 32 bits each. */
#define REG_MAGIC 0x000u
#define REG_VERSION 0x004u
#define REG_DEVICE_ID 0x008u
#define REG_DEVICE_FEATURES 0x010u
#define REG_DEVICE_FEATURES_SEL 0x014u
#define REG_DRIVER_FEATURES 0x020u
#define REG_DRIVER_FEATURES_SEL 0x024u
#define REG_QUEUE_SEL 0x030u
#define REG_QUEUE_SIZE_MAX 0x034u
#define REG_QUEUE_SIZE 0x038u
#define REG_QUEUE_READY 0x044u
#define REG_QUEUE_NOTIFY 0x050u
#define REG_INTERRUPT_STATUS 0x060u
#define REG_INTERRUPT_ACK 0x064u
#define REG_STATUS 0x070u
#define REG_QUEUE_DESC_LOW 0x080u
#define REG_QUEUE_DESC_HIGH 0x084u
#define REG_QUEUE_DRIVER_LOW 0x090u
#define REG_QUEUE_DRIVER_HIGH 0x094u
#define REG_QUEUE_DEVICE_LOW 0x0a0u
#define REG_QUEUE_DEVICE_HIGH 0x0a4u
#define REG_CONFIG 0x100u

#define VIRTIO_MAGIC 0x74726976u
#define VIRTIO_VERSION_2 2u
#define VIRTIO_DEVICE_BLK 2u

/* Status bits: the driver's progress. */
#define STATUS_ACKNOWLEDGE 1u
#define STATUS_DRIVER 2u
#define STATUS_DRIVER_OK 4u
#define STATUS_FEATURES_OK 8u

/* The one feature taken: the version 1 interface (bit 32 of the feature
 * space, which is bit 0 of the second word). */
#define FEATURE_VERSION_1 (1u << 0)

/* Descriptor flags. */
#define DESC_NEXT 1u
#define DESC_WRITE 2u

/* Block request types, and the status byte's values. */
#define BLK_IN 0u
#define BLK_OUT 1u
#define BLK_OK 0u

/* The queue: 8 entries is the smallest a device must take. */
#define VQ_SIZE 8u

/* The three parts of a split virtqueue, as the device reads them. */
struct vring_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
};
struct vring_avail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[VQ_SIZE];
    uint16_t used_event;
};
struct vring_used_elem {
    uint32_t id;
    uint32_t len;
};
struct vring_used {
    uint16_t flags;
    uint16_t idx;
    struct vring_used_elem ring[VQ_SIZE];
    uint16_t avail_event;
};

/* The block request header: 16 bytes. */
struct blk_req {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
};

static struct vring_desc s_desc[VQ_SIZE] __attribute__((aligned(16)));
static struct vring_avail s_avail __attribute__((aligned(2)));
static struct vring_used s_used __attribute__((aligned(4)));
static struct blk_req s_req __attribute__((aligned(8)));
static uint8_t s_status_byte;

static uintptr_t s_base;
/* The driver's side of the queue: the next slot in the available ring and
 * the last entry of the used ring seen. */
static uint16_t s_avail_idx;
static uint16_t s_last_used;

static struct k_blk s_vblk;

static uint32_t reg_read(uint32_t off)
{
    return *(volatile uint32_t *)(s_base + off);
}

static void reg_write(uint32_t off, uint32_t value)
{
    *(volatile uint32_t *)(s_base + off) = value;
}

/* The device's address of a kernel address: the physical one. */
static uint32_t to_pa(const void *p)
{
    return (uint32_t)((uintptr_t)p & ~0x80000000u);
}

/* Orders the driver's writes before the notification, and the device's
 * writes before the driver's reads after the wait. The shareable domain
 * is the one a device's DMA belongs to; the load-only variant exists on
 * ARMv8 only, so the full barrier serves both here. */
#define barrier_store() __asm__ volatile("dmb ishst" ::: "memory")
#define barrier_load() __asm__ volatile("dmb ish" ::: "memory")

/* Writes a 64-bit address to a low/high pair of registers. */
static void write_addr(uint32_t low_reg, uint32_t pa)
{
    reg_write(low_reg, pa);
    reg_write(low_reg + 4u, 0u);
}

/* The initialization every virtio device goes through (virtio 1.x, "Device
 * Initialization"), then the queue. False when the device does not accept
 * the feature or the queue. */
static bool bring_up(void)
{
    reg_write(REG_STATUS, 0u);   /* reset: the status bits say the driver's progress */
    reg_write(REG_STATUS, STATUS_ACKNOWLEDGE | STATUS_DRIVER);

    /* The features: the device's second word must offer the version 1
     * interface; the driver takes that one and nothing else. */
    reg_write(REG_DEVICE_FEATURES_SEL, 1u);
    if ((reg_read(REG_DEVICE_FEATURES) & FEATURE_VERSION_1) == 0u) {
        return false;
    }
    reg_write(REG_DRIVER_FEATURES_SEL, 0u);
    reg_write(REG_DRIVER_FEATURES, 0u);
    reg_write(REG_DRIVER_FEATURES_SEL, 1u);
    reg_write(REG_DRIVER_FEATURES, FEATURE_VERSION_1);
    reg_write(REG_STATUS, reg_read(REG_STATUS) | STATUS_FEATURES_OK);
    if ((reg_read(REG_STATUS) & STATUS_FEATURES_OK) == 0u) {
        return false;   /* the device did not accept what the driver took */
    }

    /* The queue: its size, then where its three parts are. */
    reg_write(REG_QUEUE_SEL, 0u);
    uint32_t max = reg_read(REG_QUEUE_SIZE_MAX);
    if (max < VQ_SIZE || (max & (max - 1u)) != 0u) {
        return false;
    }
    reg_write(REG_QUEUE_SIZE, VQ_SIZE);
    write_addr(REG_QUEUE_DESC_LOW, to_pa(s_desc));
    write_addr(REG_QUEUE_DRIVER_LOW, to_pa(&s_avail));
    write_addr(REG_QUEUE_DEVICE_LOW, to_pa(&s_used));
    reg_write(REG_QUEUE_READY, 1u);

    reg_write(REG_STATUS, reg_read(REG_STATUS) | STATUS_DRIVER_OK);
    return (reg_read(REG_STATUS) & STATUS_DRIVER_OK) != 0u;
}

/* One request: the sector read into or written from buf. Returns 0, or -1
 * when the device answers with an error or does not answer at all. */
static int request(uint32_t type, uint32_t sector, uint8_t *buf)
{
    s_req.type = type;
    s_req.reserved = 0u;
    s_req.sector = sector;
    s_status_byte = 0xFFu;

    /* The chain: header, the sector, the status byte. The device writes
     * the last two of a read; of a write it reads the sector and writes
     * the status alone. */
    s_desc[0].addr = to_pa(&s_req);
    s_desc[0].len = sizeof(s_req);
    s_desc[0].flags = DESC_NEXT;
    s_desc[0].next = 1u;
    s_desc[1].addr = to_pa(buf);
    s_desc[1].len = K_BLK_SECTOR;
    s_desc[1].flags = DESC_NEXT | (type == BLK_IN ? DESC_WRITE : 0u);
    s_desc[1].next = 2u;
    s_desc[2].addr = to_pa(&s_status_byte);
    s_desc[2].len = 1u;
    s_desc[2].flags = DESC_WRITE;
    s_desc[2].next = 0u;

    s_avail.ring[s_avail_idx % VQ_SIZE] = 0u;
    barrier_store();
    s_avail.idx = ++s_avail_idx;
    barrier_store();
    reg_write(REG_QUEUE_NOTIFY, 0u);

    /* Wait for the device to use the buffer: its index in the used ring
     * moves. Bounded, so that a device that never answers fails the
     * request instead of hanging the kernel. */
    uint32_t waited = 0u;
    /* Volatile: the device changes the index under the kernel, and the
     * compiler must read it every time. */
    while (*(volatile uint16_t *)&s_used.idx == s_last_used) {
        if (++waited > 100000000u) {
            return -1;
        }
    }
    barrier_load();
    s_last_used++;
    /* The interrupt is not taken; say it was seen, so it is not left
     * asserted. */
    if (reg_read(REG_INTERRUPT_STATUS) != 0u) {
        reg_write(REG_INTERRUPT_ACK, reg_read(REG_INTERRUPT_STATUS));
    }
    return s_status_byte == BLK_OK ? 0 : -1;
}

static int vblk_read(uint32_t sector, uint8_t *buf)
{
    return request(BLK_IN, sector, buf);
}

static int vblk_write(uint32_t sector, const uint8_t *buf)
{
    return request(BLK_OUT, sector, (uint8_t *)buf);
}

uint32_t k_virtio_blk_init(void)
{
    /* The board's devices, in order: the first one that is a block device
     * (a region with no device answers 0 as its device id). */
    uintptr_t found = 0u;
    for (unsigned i = 0u; found == 0u; i++) {
        uintptr_t base = hal_board_virtio_mmio(i);
        if (base == 0u) {
            break;
        }
        s_base = base;
        if (reg_read(REG_MAGIC) != VIRTIO_MAGIC || reg_read(REG_VERSION) != VIRTIO_VERSION_2) {
            continue;
        }
        if (reg_read(REG_DEVICE_ID) == VIRTIO_DEVICE_BLK) {
            found = base;
        }
    }
    if (found == 0u || !bring_up()) {
        return 0u;
    }
    /* The capacity: a 64-bit little-endian count of 512-byte sectors, in
     * the configuration space. The kernel keeps the low word: 2 TB is
     * more disk than a 128 MB machine has room to talk about. */
    uint32_t sectors = reg_read(REG_CONFIG);
    if (sectors == 0u || sectors >= 0x80000000u) {
        return 0u;
    }
    s_vblk.name = "vblk";
    s_vblk.sectors = sectors;
    s_vblk.read = vblk_read;
    s_vblk.write = vblk_write;
    if (!k_blk_register(&s_vblk)) {
        return 0u;
    }
    return sectors;
}
