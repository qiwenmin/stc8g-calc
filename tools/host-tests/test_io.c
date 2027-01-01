/* Compile src/io.c on the host to test its character-to-segment mapping.
 * Hardware registers are stubs in stc15.h; get_segment() remains the firmware code. */
#include <stdint.h>
#include <stdio.h>

/* The IO register declarations use tentative definitions; -fcommon links them. */
uint8_t get_segment(uint8_t ch);

/* FW_VER 49 table: '-' (0x2D) through 'b' (0x62), blank for unused entries. */
static const uint8_t old_table[0x63 - 0x2D] = {
    0x40, 0x00, 0x00,
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00,
    0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71,
    0x7D,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00,
    0x50,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00,
    0x00, 0x00, 0x00, 0x00, 0x00,
    0x00,
    0x7C
};

static uint8_t old_segment(uint8_t ch) {
    if (ch < '-' || ch > 'b') return 0x00;
    return old_table[ch - '-'];
}

int main(void) {
    unsigned int ch, failures = 0;
    for (ch = 0; ch < 256; ch++) {
        uint8_t got = get_segment((uint8_t)ch);
        uint8_t want = old_segment((uint8_t)ch);
        if (got != want) {
            fprintf(stderr, "FAIL segment 0x%02X got 0x%02X want 0x%02X\n",
                    ch, got, want);
            failures++;
        }
    }
    if (failures) return 1;
    puts("256 segment mappings, 0 failures");
    return 0;
}
