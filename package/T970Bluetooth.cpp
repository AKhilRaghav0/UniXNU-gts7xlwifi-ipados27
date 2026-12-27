/* SPDX-License-Identifier: BSD-2-Clause-Patent */
// gts7xlwifi: the QCA6390's Bluetooth side for iPadOS 27 (t970-bt=1; bit 1: log every library line). After UniXNU-sheng's
// package/BluetoothProbe.cpp (WCN7850 on SM8550), with this tablet's board facts:
//   UART    QUPv3_0 SE6 0x998000, GIC SPI 607 (INTID 639), wrapper 0x9c0000 (the tablet's DTB qupv3_se6_4uart, Linux sm8250.dtsi uart6)
//   clocks  GCC votes 0x52008: 6 m-ahb, 7 s-ahb, 8 core, 9 core-2x, 16 s6; branch 0x1772c; RCG 0x17730 (Linux gcc-sm8250.c)
//   pins    TLMM north 16 CTS, 17 RTS, 18 TX, 19 RX (function 1), south 76 BT_EN. Only these five pins are mapped: 20-23, 28-31 and
//           40-43 belong to TrustZone and reset the SoC when touched.
//   rails   those of the Wi-Fi side (DTB bt_qca6390): smpa6 0.95 V, smpa5 2.04 V, smpc8 1.35 V, smpa4 1.8 V; voted again with the
//           same values, never dropped, because Wi-Fi shares them.
//   DMA     SMMU stream 0x5a3 through a translation-off bank and a buffer below 4 GiB, the route the sound DMA uses on this tablet.
// The UART clock stays on while the controller is powered (no RX wake source is armed), so clock(false) is always refused.
// 3 Mbaud: 48 MHz / 16 is exact and the rate Linux uses for this chip. Nothing here runs without the boot argument.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include "qbt.h"
#include "qbt_geni.h"
#include "qbt_transport.h"

extern "C" int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *);
extern "C" int t970_rpmh_write(const char *name, uint32_t word, uint32_t value) __attribute__((weak_import));
extern "C" int sheng_fw_open(const char *path, void **handle, uint64_t *size) __attribute__((weak_import));
extern "C" int sheng_fw_read(void *handle, uint64_t offset, void *to, size_t length) __attribute__((weak_import));
extern "C" void sheng_fw_close(void *handle) __attribute__((weak_import));
extern "C" volatile int native_gpu_addon_stage;
extern "C" volatile uint32_t t970_wifi_stats[] __attribute__((weak_import));
extern "C" volatile uint32_t t970_audio_dma[] __attribute__((weak_import));
// [0] state (1 waiting, 2 ready, 3 failed, 0 off), [1] error, [2] step, [3] baud, [4] tx bytes, [5] rx bytes, [6] interrupts,
// [7] timeouts, [8] SMMU slot | bank << 8 | kind << 16, [9] QUP version, [10] SE protocol word, [11] soc, [12] rom << 16 | patch,
// [13] line errors, [14] DMA errors, [15] rail result
extern "C" {volatile uint32_t t970_bt_stats[16];}

extern "C" int pmap_valid_address(uint64_t pa);
namespace {
constexpr uint32_t kIntid = 639, kStream = 0x5a3, kDmaBytes = 32768, kOperBaud = 3000000;
constexpr uint64_t kBufferPa = 0x8de80000;   // T970Audio.cpp: kDefaultPa + kBufferBytes
constexpr uint32_t kVote = 0x52008, kVoteBits = (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 16), kBranch = 0x1772c, kRcg = 0x17730;
constexpr uint32_t kIrqEnable = 0xe1c, kIrqAll = 0x0f;
constexpr uint32_t kEnablePin = (7u << 6) | (1u << 9);   // 16 mA, no pull, output

struct Window {IOMemoryMap *map; volatile uint32_t *va;};
struct State {
    Window vote, rcg, uart, wrapper, pins, enable, smmu, buffer;
    IOService *radio;
    uint8_t *bytes;
    uint64_t pa;
    struct qbt_geni geni;
    struct qbt *core;
    uint32_t pending, request, started;
    unsigned mode, baud;
    uint8_t address[6];
    bool resources, powered, irq, service;
} bt;

void barrier() {__asm__ volatile("dsb sy" ::: "memory");}
bool map(Window &w, uint64_t base, size_t bytes, IOOptionBits cache = kIOMapInhibitCache) {
    if (w.va) return true;
    IODeviceMemory *memory = IODeviceMemory::withRange(base, bytes);
    w.map = memory ? memory->map(kIOMapAnywhere | cache) : nullptr;
    if (memory) memory->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}
uint64_t nowNs(void *) {uint64_t ns; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); return ns;}
void wake(void *) {__atomic_store_n(&bt.pending, 1u, __ATOMIC_RELEASE); thread_wakeup((event_t)&bt.pending);}
void waitUntil(void *, uint64_t deadline) {
    if (__atomic_exchange_n(&bt.pending, 0u, __ATOMIC_ACQ_REL)) return;
    if (deadline == UINT64_MAX) assert_wait((event_t)&bt.pending, THREAD_UNINT);
    else {uint64_t absolute; nanoseconds_to_absolutetime(deadline, &absolute); assert_wait_deadline((event_t)&bt.pending, THREAD_UNINT, absolute);}
    if (__atomic_exchange_n(&bt.pending, 0u, __ATOMIC_ACQ_REL)) clear_wait(current_thread(), THREAD_AWAKENED);
    else thread_block(THREAD_CONTINUE_NULL);
}
uint32_t urd(void *, uint32_t reg) {return bt.uart.va[reg / 4];}
void uwr(void *, uint32_t reg, uint32_t value) {bt.uart.va[reg / 4] = value; barrier();}
void dmaBarrier(void *) {barrier();}
void dmaSync(void *, const struct qbt_dma_buffer *buffer, size_t bytes, bool device, bool tx) {
    if (bytes && (device || !tx)) {
        uint64_t ctr; __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
        const size_t line = 4u << ((ctr >> 16) & 15);
        uintptr_t at = reinterpret_cast<uintptr_t>(buffer->bytes) & ~(line - 1);
        const uintptr_t end = reinterpret_cast<uintptr_t>(buffer->bytes) + bytes;
        for (; at < end; at += line) {
            if (tx) __asm__ volatile("dc cvac, %0" :: "r"(at) : "memory");
            else __asm__ volatile("dc civac, %0" :: "r"(at) : "memory");
        }
    }
    barrier();
}
// The serial engine's own interrupt gate: its clock is on whenever the line can fire.
void irqMask(void *, bool masked) {uwr(nullptr, kIrqEnable, masked ? 0 : kIrqAll);}
void serialIrq(void *) {qbt_geni_irq(&bt.geni);}

// ---- pins, rails, clocks ----
void pin(unsigned gpio, uint32_t cfg) {bt.pins.va[(gpio - 16) * 1024] = cfg; barrier();}   // 16..19 only: the window ends there
void enablePin(bool on) {bt.enable.va[1] = on ? 2 : 0; bt.enable.va[0] = kEnablePin; barrier();}
void uartPins(bool on) {   // GPIO inputs while the controller is in reset, UART (function 1) after; RTS pulled down, TX and RX up
    static const uint32_t pull[4] = {0, 1, 3, 3};
    for (unsigned i = 0; i < 4; ++i) pin(16 + i, (on ? 1u << 2 : 0) | pull[i]);
}
int rails() {
    static const struct {const char *name; uint32_t mv;} rail[] = {{"smpa4", 1800}, {"smpa6", 950}, {"smpa5", 2040}, {"smpc8", 1350}};
    if (!&t970_rpmh_write) return -ENXIO;
    for (unsigned i = 0; i < 4; ++i) {
        int rc = t970_rpmh_write(rail[i].name, 0, rail[i].mv);
        if (!rc) rc = t970_rpmh_write(rail[i].name, 8, 7);
        if (!rc) rc = t970_rpmh_write(rail[i].name, 4, 1);
        if (rc) {t970_bt_stats[15] = i << 16 | (uint32_t(rc) & 0xffff); return -EIO;}
    }
    return 0;
}
int clocksOn() {
    bt.vote.va[(kVote & 4095) / 4] |= kVoteBits; barrier();
    for (unsigned i = 0; i < 1000; ++i) {
        if (!(bt.rcg.va[(kBranch & 4095) / 4] & (1u << 31))) return 0;
        IODelay(1);
    }
    return -ETIMEDOUT;
}
// gcc-sm8250.c ftbl_gcc_qupv3_wrap0_s0_clk_src, parent GPLL0_OUT_EVEN (6), divider 1: 7.3728 MHz = 384/15625, 48 MHz = 4/25 of 300 MHz.
int source(uint32_t hz) {
    const uint32_t m = hz == 48000000 ? 4 : 384, n = hz == 48000000 ? 25 : 15625;
    volatile uint32_t *r = bt.rcg.va + (kRcg & 4095) / 4;
    r[2] = m; r[3] = ~(n - m) & 0xffff; r[4] = ~n & 0xffff;
    r[1] = (2u << 12) | (6u << 8) | 1u;   // dual-edge M/N, source, divider 1
    barrier();
    r[0] = r[0] | 1u; barrier();
    for (unsigned i = 0; i < 500; ++i) {if (!(r[0] & 1u)) return 0; IODelay(1);}
    return -ETIMEDOUT;
}
int rate(uint32_t baud) {
    const uint32_t hz = baud == 115200 ? 7372800 : 48000000;
    int e = source(hz);
    if (!e) e = qbt_geni_set_rate(&bt.geni, baud, hz, 16);
    if (!e) {bt.baud = baud; t970_bt_stats[3] = baud;}
    return e;
}

// ---- the stream's route (package/T970Audio.cpp routeStream) ----
uint32_t sr(uint64_t off) {return bt.smmu.va[off / 4];}
void sw(uint64_t off, uint32_t v) {bt.smmu.va[off / 4] = v; barrier();}
int route() {
    const uint32_t cr0 = sr(0), id0 = sr(0x20), id1 = sr(0x24);
    if (cr0 & (1u << 3)) return -2;
    const uint32_t streams = id0 & 0xff, banks = id1 & 0xff, ns2 = (id1 >> 16) & 0xff;
    const uint32_t shift = (id1 >> 31) ? 16 : 12, pages = 2u << ((id1 >> 28) & 7);
    const uint64_t global = 1ull << shift;
    auto cb = [&](uint32_t i) {return (uint64_t(pages) + i) << shift;};
    if (!streams || streams > 128 || !banks || banks > 128 || cb(banks) > 0x100000) return -3;
    bool used[128] = {};
    uint32_t slot = 0xffff, bank = 0xffff;
    auto open = [&](uint32_t b) {return sr(global + 4 * b) == 0x10000 && !(sr(cb(b)) & 1);};   // translation off, stage 2 bypassed
    for (uint32_t i = 0; i < streams; ++i) {
        const uint32_t smr = sr(0x800 + 4 * i), s2cr = sr(0xc00 + 4 * i);
        if (!(smr & (1u << 31))) {if (slot == 0xffff) slot = i; continue;}
        const uint32_t id = smr & 0x7fff, mask = (smr >> 16) & 0x7fff;
        const bool translate = ((s2cr >> 16) & 3) == 0 && (s2cr & 0xff) < banks;
        if (translate) used[s2cr & 0xff] = true;
        if (((kStream ^ id) & ~mask & 0x7fff) == 0) {
            t970_bt_stats[8] = i | (s2cr & 0xff) << 8 | 1u << 16;
            printf("t970 bt: stream %x already at slot %u, smr %x s2cr %x\n", kStream, i, smr, s2cr);
            return translate && open(s2cr & 0xff) ? 0 : -4;   // a mapping with its own page tables cannot be shared
        }
        if (translate && bank == 0xffff && open(s2cr & 0xff)) bank = s2cr & 0xff;
    }
    if (slot == 0xffff) return -5;
    uint32_t kind = 2;
    if (bank == 0xffff) {
        for (uint32_t i = ns2; i < banks && bank == 0xffff; ++i)
            if (!used[i] && !(sr(cb(i)) & 1) && !(sr(cb(i) + 0x58) & 0xc00001feu)) bank = i;
        if (bank == 0xffff) return -6;
        sw(cb(bank), 0); sw(global + 0x800 + 4 * bank, 1); sw(global + 4 * bank, 0x10000);
        if (!open(bank)) return -7;
        kind = 3;
    }
    sw(0xc00 + 4 * slot, bank);
    if ((sr(0xc00 + 4 * slot) & 0x300ff) != bank) return -8;
    sw(0x800 + 4 * slot, 0x80000000u | kStream);
    t970_bt_stats[8] = slot | bank << 8 | kind << 16;
    return sr(0x800 + 4 * slot) == (0x80000000u | kStream) ? 0 : -9;
}

// ---- identity: a stable private address from the tablet's chip id, as MobileGestalt and bluetoothd look for it ----
bool identity() {
    if (bt.radio) return true;
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    OSData *id = chosen ? OSDynamicCast(OSData, chosen->getProperty("unique-chip-id")) : nullptr;
    uint64_t hash = 0xcbf29ce484222325ULL;
    bool nonzero = false;
    if (id && id->getLength() >= 8) {
        static const char domain[] = "unixnu-bluetooth";
        for (unsigned i = 0; i < sizeof(domain) - 1; ++i) hash = (hash ^ uint8_t(domain[i])) * 0x100000001b3ULL;
        const uint8_t *seed = static_cast<const uint8_t *>(id->getBytesNoCopy());
        for (unsigned i = 0; i < id->getLength(); ++i) {nonzero |= seed[i] != 0; hash = (hash ^ seed[i]) * 0x100000001b3ULL;}
    }
    if (!nonzero) {if (chosen) chosen->release(); return false;}
    for (unsigned i = 0; i < 6; ++i) bt.address[i] = uint8_t(hash >> (i * 8));
    bt.address[0] = (bt.address[0] & 0xfe) | 2;
    uint32_t encoding = 1, speed = kOperBaud;
    bool ok = chosen->setProperty("mac-address-bluetooth0", bt.address, 6);
    chosen->release();
    IORegistryEntry *node = IORegistryEntry::fromPath("/arm-io/bluetooth", gIODTPlane);
    if (node) {
        ok = ok && node->setProperty("transport-encoding", &encoding, 4) && node->setProperty("transport-speed", &speed, 4) &&
             node->setProperty("local-mac-address", bt.address, 6);
        node->release();
    } else printf("t970 bt: no /arm-io/bluetooth\n");
    IOService *radio = new IOService, *provider = IOService::getPlatform();
    if (radio && !radio->init()) {radio->release(); radio = nullptr;}
    if (!ok || !radio || !provider) {if (radio) radio->release(); return false;}
    radio->setName("bluetooth");
    ok = radio->setProperty("device_type", "bluetooth") && radio->setProperty("transport-encoding", &encoding, 4) &&
         radio->setProperty("transport-speed", &speed, 4) && radio->setProperty("local-mac-address", bt.address, 6) && radio->attach(provider);
    if (!ok) {radio->release(); return false;}
    bt.radio = radio;
    radio->registerService();
    return true;
}

int resources() {
    if (bt.resources) return 0;
    if (!map(bt.vote, 0x100000 + (kVote & ~4095u), 4096) || !map(bt.rcg, 0x100000 + (kRcg & ~4095u), 4096) ||
        !map(bt.uart, 0x998000, 0x4000) || !map(bt.wrapper, 0x9c0000, 0x1000) || !map(bt.pins, 0xf910000, 0x4000) ||
        !map(bt.enable, 0xf54c000, 0x1000) || !map(bt.smmu, 0x15000000, 0x100000)) return -ENOMEM;
    // Every page this kernel owns lies above 4 GiB on the 6 GB tablet (vm_page_find_contiguous found none, 2026-12-26), so the
    // buffer is the 32 KiB after the audio driver's 512 KiB in pil_cvp_region, mapped the way audio maps its own.
    for (uint64_t at = kBufferPa; at < kBufferPa + kDmaBytes; at += 4096)
        if (pmap_valid_address(at)) {printf("t970 bt: %llx belongs to the kernel, not started\n", at); return -EADDRNOTAVAIL;}
    if (!map(bt.buffer, kBufferPa, kDmaBytes, kIOMapWriteCombineCache)) return -ENOMEM;
    bt.bytes = reinterpret_cast<uint8_t *>(const_cast<uint32_t *>(bt.buffer.va));
    bt.pa = kBufferPa;
    memset(bt.bytes, 0, kDmaBytes);
    const int rc = route();
    printf("t970 bt: stream %x route %d slot/bank %x buffer %llx\n", kStream, rc, t970_bt_stats[8], bt.pa);
    if (rc) return -EADDRNOTAVAIL;
    bt.resources = true;
    return 0;
}

// ---- the library's platform ----
size_t rxBytes(void *, const uint8_t *bytes, size_t n) {return qbt_receive(bt.core, bytes, n);}
size_t nativeRx(void *, const uint8_t *bytes, size_t n) {return qbt_transport_receive(bytes, uint32_t(n));}
size_t writeUart(void *, const uint8_t *p, size_t n) {return qbt_geni_write(&bt.geni, p, n);}
bool drained(void *) {return qbt_geni_drained(&bt.geni);}
int flow(void *, bool enabled) {qbt_geni_set_flow(&bt.geni, enabled); return 0;}
int clockVote(void *, bool enabled) {return enabled ? 0 : -EBUSY;}
void pump(void *) {
    if (!bt.powered) return;
    if (qbt_geni_service(&bt.geni)) wake(nullptr);
    if (bt.geni.state == QBT_GENI_FAILED) qbt_fail(bt.core, bt.geni.error);
}
int quiesce() {
    const uint64_t end = nowNs(nullptr) + 40000000ULL;
    for (;;) {
        const int e = qbt_geni_quiesce(&bt.geni);
        if (!e) return 0;
        if (e != -EINPROGRESS && e != -EBUSY) return e;
        pump(nullptr);
        if (bt.geni.state == QBT_GENI_STOPPED) return 0;
        if (nowNs(nullptr) >= end) return -ETIMEDOUT;
        uint64_t next = qbt_geni_deadline(&bt.geni);
        if (next > end) next = end;
        waitUntil(nullptr, next);
    }
}
int setRate(void *, uint32_t baud) {
    int e = quiesce();
    if (!e) e = rate(baud);
    if (!e) e = qbt_geni_resume(&bt.geni);
    return e;
}
void *allocate(void *, size_t n) {return IOMallocData(n);}
void release(void *, void *p, size_t n) {IOFreeData(p, n);}
int firmware(void *, const char *name, const uint8_t **data, size_t *size) {
    *data = nullptr; *size = 0;
    // The two files of this chip, from the addon; any other name (a board variant btqca tries first) is not there.
    if (!name || (strcmp(name, "qca/htbtfw20.tlv") && strcmp(name, "qca/htnv20.bin"))) {printf("t970 bt: no firmware %s\n", name ? name : "?"); return -ENOENT;}
    if (!&sheng_fw_open || !&sheng_fw_read || !&sheng_fw_close) return -ENXIO;
    char path[96];
    snprintf(path, sizeof path, "/private/var/ngpu/firmware/%s", name);
    void *file = nullptr;
    uint64_t length = 0;
    if (sheng_fw_open(path, &file, &length)) return -ENOENT;
    uint8_t *bytes = length && length <= (1u << 20) ? static_cast<uint8_t *>(IOMallocData(size_t(length))) : nullptr;
    const int rc = bytes ? sheng_fw_read(file, 0, bytes, size_t(length)) : ENOMEM;
    sheng_fw_close(file);
    if (rc) {if (bytes) IOFreeData(bytes, size_t(length)); return -EIO;}
    *data = bytes; *size = size_t(length);
    return 0;
}
void firmwarePut(void *, const uint8_t *data, size_t size) {if (data) IOFreeData(const_cast<uint8_t *>(data), size);}
void log(void *, int level, const char *line) {if (level <= 6 || (bt.mode & 2)) printf("t970 bt: %s\n", line);}

// ---- power ----
int stopEngine() {
    uwr(nullptr, kIrqEnable, 0);
    if ((urd(nullptr, 0x40) & 0x1001) || (urd(nullptr, 0xe40) & 3)) {
        uwr(nullptr, 0x604, 2); uwr(nullptr, 0x634, 2);
        unsigned i = 0;
        for (; i < 1000 && (urd(nullptr, 0x40) & 0x1001); ++i) IODelay(1);
        if (i == 1000) return -ETIMEDOUT;
        uwr(nullptr, 0xc58, 1); uwr(nullptr, 0xd58, 1);
        for (i = 0; i < 1000 && (urd(nullptr, 0xe40) & 3); ++i) IODelay(1);
        if (i == 1000) return -ETIMEDOUT;
    }
    uwr(nullptr, 0x618, UINT32_MAX); uwr(nullptr, 0x648, UINT32_MAX);
    uwr(nullptr, 0xc44, UINT32_MAX); uwr(nullptr, 0xd44, UINT32_MAX);
    bt.geni.state = QBT_GENI_OFF;
    bt.geni.rx_busy = bt.geni.tx_busy = false;
    return 0;
}
void step(unsigned n) {t970_bt_stats[2] = n;}
int powerOn() {
    if (bt.powered) return 0;
    step(1); int e = resources(); if (e) return e;
    step(2); e = rails(); if (e) return e;
    step(3); uartPins(false); enablePin(false); IOSleep(100);
    step(4); e = clocksOn(); if (e) return e;
    t970_bt_stats[9] = bt.wrapper.va[1]; t970_bt_stats[10] = urd(nullptr, 0x68);
    if (bt.wrapper.va[1] < 0x20050000) return -ENOTSUP;           // 16x oversampling needs QUP 2.5
    if (((urd(nullptr, 0x68) >> 8) & 255) != 2) return -ENXIO;    // the engine's microcode is not the UART's
    step(5); e = stopEngine(); if (e) return e;
    struct qbt_dma_buffer tx = {bt.bytes, bt.pa, QBT_GENI_TX_SIZE}, rx[QBT_GENI_RX_COUNT];
    for (unsigned i = 0; i < QBT_GENI_RX_COUNT; ++i)
        rx[i] = {bt.bytes + 4096 + i * QBT_GENI_RX_SIZE, bt.pa + 4096 + i * QBT_GENI_RX_SIZE, QBT_GENI_RX_SIZE};
    struct qbt_geni_ops ops = {nullptr, urd, uwr, dmaBarrier, dmaSync, nowNs, irqMask, wake, rxBytes};
    e = qbt_geni_prepare(&bt.geni, &ops, &tx, rx); if (e) return e;
    step(6); e = rate(115200); if (e) return e;
    if (!bt.irq) {if (armcpu_spi_attach(kIntid, false, serialIrq, nullptr, nullptr, nullptr)) return -EIO; bt.irq = true;}
    step(7); bt.powered = true; enablePin(true); IOSleep(100); uartPins(true); IOSleep(5);
    e = qbt_geni_start(&bt.geni); if (e) return e;
    step(8); e = qbt_boot(bt.core, kOperBaud, bt.address); if (e) return e;
    step(9);
    return 0;
}
int powerOff() {
    if (!bt.powered) return 0;
    qbt_set_service(bt.core, false); bt.service = false;
    int e = 0;
    if (bt.geni.state == QBT_GENI_RUN) {e = qbt_shutdown(bt.core); const int q = quiesce(); if (!e) e = q;}
    enablePin(false); uartPins(false); IOSleep(100);
    const int stopped = stopEngine();
    if (!e) e = stopped;
    bt.powered = false;   // votes and rails stay: Wi-Fi shares them
    return e;
}
int requestPower(void *, bool enabled) {
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&bt.request, &expected, enabled ? 1u : 2u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return EBUSY;
    wake(nullptr);
    return 0;
}
void powerResult(bool enabled, int error) {
    struct qbt_info info;
    qbt_get_info(bt.core, &info);
    t970_bt_stats[11] = info.soc; t970_bt_stats[12] = uint32_t(info.rom) << 16 | info.patch;
    t970_bt_stats[0] = error ? 3 : enabled ? 2 : 0; t970_bt_stats[1] = uint32_t(error);
    qbt_transport_power_result(enabled, error < 0 ? -error : error, info.firmware, info.baud);
    printf("t970 bt: power %u result %d step %u baud %u soc %x rom %x patch %x qup %x se %x uart error %d irq %x/%x/%x/%x\n", enabled, error,
           t970_bt_stats[2], info.baud, info.soc, info.rom, info.patch, t970_bt_stats[9], t970_bt_stats[10], bt.geni.error,
           bt.geni.fault_irq[0], bt.geni.fault_irq[1], bt.geni.fault_irq[2], bt.geni.fault_irq[3]);
}
void worker(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "t970-bluetooth");
    struct qbt_platform ops = {nullptr, allocate, release, nowNs, writeUart, drained, setRate, flow, clockVote, pump, waitUntil, nativeRx,
                               firmware, firmwarePut, log, nullptr};
    struct qbt_transport_ops transport = {nullptr, wake, requestPower};
    bt.core = qbt_create(&ops);
    if (!bt.core || qbt_transport_init(&transport)) {t970_bt_stats[0] = 3; return;}
    while (native_gpu_addon_stage < 1) waitUntil(nullptr, nowNs(nullptr) + 100000000ULL);
    // Wi-Fi settles the shared rails first, and it and sound pick their SMMU banks first (nothing locks that table): up to 40 s.
    unsigned wifi = 0, audio = 0;
    PE_parse_boot_argn("t970-wifi", &wifi, sizeof wifi); PE_parse_boot_argn("t970-audio", &audio, sizeof audio);
    const uint64_t end = nowNs(nullptr) + 40000000000ULL;
    while (nowNs(nullptr) < end) {
        const int32_t stage = &t970_wifi_stats ? int32_t(t970_wifi_stats[0]) : -1;
        const bool wifiDone = !wifi || stage < 0 || stage >= 20, audioDone = !audio || !&t970_audio_dma || t970_audio_dma[0];
        if (wifiDone && audioDone) break;
        IOSleep(200);
    }
    IOSleep(3000);
    int e = powerOn();
    if (e) (void)powerOff();
    powerResult(true, e);
    uint64_t health = 0, closeAt = 0;
    for (;;) {
        const uint32_t command = __atomic_exchange_n(&bt.request, 0u, __ATOMIC_ACQ_REL);
        if (command) {
            e = command == 1 ? powerOn() : powerOff();
            if (e && command == 1) (void)powerOff();
            powerResult(command == 1, e);
            closeAt = 0;
        }
        if (bt.powered) {
            pump(nullptr);
            const bool active = qbt_transport_active();
            if (active != bt.service) {qbt_set_service(bt.core, active); bt.service = active; closeAt = active ? 0 : nowNs(nullptr) + 500000000ULL;}
            static uint8_t tx[1024];
            size_t room = qbt_transmit_capacity(bt.core);
            if (room > sizeof tx) room = sizeof tx;
            if (room) {
                const uint32_t n = qbt_transport_tx_take(tx, uint32_t(room));
                if (n && qbt_transmit(bt.core, tx, n)) printf("t970 bt: a command was refused\n");
            }
            qbt_step(bt.core);
            struct qbt_info info;
            qbt_get_info(bt.core, &info);
            if (info.state == 3 || bt.geni.state == QBT_GENI_FAILED || (closeAt && nowNs(nullptr) >= closeAt)) {
                const int error = info.state == 3 ? info.error : bt.geni.error;
                (void)powerOff(); powerResult(false, error); closeAt = 0;
            }
        }
        const uint64_t t = nowNs(nullptr);
        if (t >= health) {
            struct qbt_stats stats;
            qbt_get_stats(bt.core, &stats);
            t970_bt_stats[4] = uint32_t(stats.tx_bytes); t970_bt_stats[5] = uint32_t(stats.rx_bytes);
            t970_bt_stats[6] = uint32_t(bt.geni.stats.interrupts); t970_bt_stats[7] = uint32_t(stats.timeouts);
            t970_bt_stats[13] = uint32_t(bt.geni.stats.line_errors); t970_bt_stats[14] = uint32_t(bt.geni.stats.dma_errors);
            health = t + 1000000000ULL;
        }
        uint64_t deadline = bt.powered ? qbt_deadline(bt.core) : UINT64_MAX;
        const uint64_t geni = bt.powered ? qbt_geni_deadline(&bt.geni) : UINT64_MAX;
        if (geni < deadline) deadline = geni;
        if (health < deadline) deadline = health;
        if (closeAt && closeAt < deadline) deadline = closeAt;
        if (!deadline) {IOSleep(1); continue;}
        waitUntil(nullptr, deadline);
    }
}
}  // namespace

extern "C" void t970_bluetooth_start(void) {
    if (!PE_parse_boot_argn("t970-bt", &bt.mode, sizeof bt.mode) || !(bt.mode & 1)) return;
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&bt.started, &expected, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    t970_bt_stats[0] = 1;
    if (!identity()) {t970_bt_stats[0] = 3; t970_bt_stats[1] = uint32_t(-ENOENT); printf("t970 bt: no chip id, not started\n"); return;}
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else t970_bt_stats[0] = 3;
}
