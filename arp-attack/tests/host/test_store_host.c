/* SPDX-License-Identifier: GPL-3.0-only
 * Settings store (port/fm1/aa_fm1_store.c) against a simulated user Flash that
 * behaves like the SDK's: erase sets a 4 KiB sector to 0xFF, writes only
 * clear bits, and a write can be cut short to model a power loss. */
#include "instrument.h"
#include "aa_fm1_store.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define FLASH_BYTES (GROOVE_FLASH_BYTES)
static uint8_t flash[FLASH_BYTES];
static size_t write_limit = (size_t)-1;                  /* bytes a write may store before "power loss" */
static unsigned erases, writes;

uint32_t fm1_flash_size(void) { return FLASH_BYTES; }
int fm1_flash_read(uint32_t o, void *d, size_t n)
{ if (o + n > FLASH_BYTES) return FM1_FLASH_INVALID; memcpy(d, flash + o, n); return FM1_FLASH_OK; }
int fm1_flash_erase(uint32_t o)
{
    if (o % FM1_FLASH_SECTOR_BYTES || o >= FLASH_BYTES) return FM1_FLASH_INVALID;
    memset(flash + o, 0xff, FM1_FLASH_SECTOR_BYTES); ++erases; return FM1_FLASH_OK;
}
int fm1_flash_write(uint32_t o, const void *d, size_t n)
{
    const uint8_t *p = d;
    if (o + n > FLASH_BYTES) return FM1_FLASH_INVALID;
    size_t k = n < write_limit ? n : write_limit;
    for (size_t i = 0; i < k; ++i) flash[o + i] &= p[i];   /* NOR: 1 -> 0 only */
    ++writes;
    return k == n ? FM1_FLASH_OK : FM1_FLASH_IO;
}

int main(void)
{
    struct aa_settings s, t;
    printf("Arp Attack settings store\n");
    memset(flash, 0xff, sizeof flash);
    memset(flash + GROOVE_PROJECT_SLOTS * 4096 - 64, 0x5a, 64);   /* stock data just below */
    memset(flash + GROOVE_LIBRARY_OFFSET, 0x3c, 4 * 4096);        /* DX7 library */

    CHECK(aa_settings_load(&s) == AA_STORE_EMPTY && s.start_blank == 0, "blank Flash: defaults (start with Exploring)");

    s.start_blank = 1;
    CHECK(aa_settings_save(&s) == AA_STORE_OK, "save");
    memset(&t, 0xee, sizeof t);
    CHECK(aa_settings_load(&t) == AA_STORE_OK && t.start_blank == 1, "reload after save: blank start");

    s.start_blank = 0;
    CHECK(aa_settings_save(&s) == AA_STORE_OK, "second save goes to the other sector");
    CHECK(aa_settings_load(&t) == AA_STORE_OK && t.start_blank == 0, "newest generation wins");

    /* Power loss half-way through the next save: the previous settings survive. */
    s.start_blank = 1;
    write_limit = 10;
    CHECK(aa_settings_save(&s) == AA_STORE_IO, "interrupted save reports an error");
    write_limit = (size_t)-1;
    CHECK(aa_settings_load(&t) == AA_STORE_OK && t.start_blank == 0, "interrupted save: previous settings kept");

    /* Many saves keep alternating and stay valid. */
    for (int i = 0; i < 50; ++i) { s.start_blank = (uint8_t)(i & 1); aa_settings_save(&s); }
    CHECK(aa_settings_load(&t) == AA_STORE_OK && t.start_blank == 1, "50 saves later: last value");

    /* A corrupted newest copy falls back to the older one. */
    flash[GROOVE_SAMPLE_OFFSET + 20] ^= 0xff; flash[GROOVE_SAMPLE_OFFSET + 4096 + 20] ^= 0x00;
    int r = aa_settings_load(&t);
    CHECK(r == AA_STORE_OK, "one corrupted copy: the other still loads");

    /* Nothing outside the two settings sectors was touched. */
    int outside = 0;
    for (uint32_t i = 0; i < FLASH_BYTES; ++i) {
        if (i >= GROOVE_SAMPLE_OFFSET && i < GROOVE_SAMPLE_OFFSET + 2 * 4096) continue;
        uint8_t want = (i >= GROOVE_PROJECT_SLOTS * 4096 - 64 && i < GROOVE_PROJECT_SLOTS * 4096) ? 0x5a :
                       (i >= GROOVE_LIBRARY_OFFSET && i < GROOVE_LIBRARY_OFFSET + 4 * 4096) ? 0x3c : 0xff;
        if (flash[i] != want) ++outside;
    }
    CHECK(outside == 0, "projects, DX7 library and the rest of Flash untouched (%d bytes changed)", outside);
    CHECK(aa_crc32("123456789", 9) == 0xcbf43926u, "CRC-32 check value");
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
