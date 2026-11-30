/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Arp Attack - FM-1 port: persistent device settings.
 *
 * Arp Attack gives up the stock sample storage (Phase 2 section 8.2) and keeps
 * its own records in that region of the user Flash partition. The DX7 library,
 * tuning sectors and the stock project slots are not touched.
 *
 * Settings use two alternating sectors. Each holds one record with a magic,
 * version, generation counter and CRC-32. Load picks the valid record with
 * the highest generation; save writes the other sector, so an interrupted save
 * leaves the previous settings intact. Control task only (SDK rule).
 */
#include "instrument.h"
#include "aa_fm1_store.h"
#include <string.h>

#define AA_STORE_BASE   GROOVE_SAMPLE_OFFSET              /* start of the old sample region */
#define AA_SETTINGS_A   (AA_STORE_BASE)
#define AA_SETTINGS_B   (AA_STORE_BASE + FM1_FLASH_SECTOR_BYTES)
#define AA_SETTINGS_MAGIC 0x31534141u                     /* "AAS1" */
#define AA_SETTINGS_VERSION 1u

struct rec {
    uint32_t magic, generation;
    uint16_t version, bytes;
    struct aa_settings s;
    uint32_t crc;                                         /* CRC-32 of everything before it */
};

volatile uint8_t aa_flash_busy;                           /* read by the test build's wake interrupt */
static uint32_t generation;
static unsigned current_sector;                           /* 0 = A, 1 = B, 2 = none valid */

uint32_t aa_crc32(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint32_t c = 0xffffffffu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

void aa_settings_defaults(struct aa_settings *s)
{
    memset(s, 0, sizeof *s);
    s->start_blank = 0;                                   /* start with "Exploring Arp Attack" */
}

static int read_rec(uint32_t address, struct rec *r)
{
    if (fm1_flash_read(address, r, sizeof *r) != FM1_FLASH_OK) return 0;
    return r->magic == AA_SETTINGS_MAGIC && r->version == AA_SETTINGS_VERSION &&
           r->bytes == sizeof r->s && r->crc == aa_crc32(r, offsetof(struct rec, crc));
}

int aa_settings_load(struct aa_settings *out)
{
    struct rec a, b;
    int va, vb;
    aa_settings_defaults(out);
    current_sector = 2; generation = 0;
    if (fm1_flash_size() < AA_SETTINGS_B + FM1_FLASH_SECTOR_BYTES) return AA_STORE_UNAVAILABLE;
    va = read_rec(AA_SETTINGS_A, &a);
    vb = read_rec(AA_SETTINGS_B, &b);
    if (!va && !vb) return AA_STORE_EMPTY;
    const struct rec *r = (va && (!vb || (int32_t)(a.generation - b.generation) >= 0)) ? &a : &b;
    current_sector = r == &a ? 0u : 1u;
    generation = r->generation;
    *out = r->s;
    return AA_STORE_OK;
}

int aa_settings_save(const struct aa_settings *in)
{
    if (fm1_flash_size() < AA_SETTINGS_B + FM1_FLASH_SECTOR_BYTES) return AA_STORE_UNAVAILABLE;
    static struct rec r;                                  /* static: stable, not on the stack */
    memset(&r, 0, sizeof r);
    r.magic = AA_SETTINGS_MAGIC; r.generation = generation + 1u;
    r.version = AA_SETTINGS_VERSION; r.bytes = sizeof r.s; r.s = *in;
    r.crc = aa_crc32(&r, offsetof(struct rec, crc));
    unsigned target = current_sector == 0 ? 1u : 0u;      /* never overwrite the newest valid copy */
    uint32_t address = target ? AA_SETTINGS_B : AA_SETTINGS_A;
    aa_flash_busy = 1;
    int e = fm1_flash_erase(address);
    if (e == FM1_FLASH_OK) e = fm1_flash_write(address, &r, sizeof r);
    aa_flash_busy = 0;
    if (e != FM1_FLASH_OK) return AA_STORE_IO;
    struct rec check;
    if (!read_rec(address, &check) || check.generation != r.generation) return AA_STORE_IO;
    current_sector = target; generation = r.generation;
    return AA_STORE_OK;
}
