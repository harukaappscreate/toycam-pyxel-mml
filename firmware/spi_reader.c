#include "ax3295b_hw.h"

/* Read-only SPI Flash callback invoked via USB 0xCD IN (r3=dst, r4=len, r5=param).
 * - param == 0x00FFFFFFu: returns 16-byte info {magic='SPID', jedec_id, flash_size, spi_read_addr}
 * - otherwise: reads `len` bytes from SPI flash offset `param` into `dst` and flushes D-cache.
 * Contains ZERO flash write/erase references.
 */
__attribute__((section(".text.entry")))
void _start(void *dst, uint32_t len, uint32_t param) {
  if (param == 0x00FFFFFFu) {
    uint32_t jedec = HW_SPI_JEDEC_ID();
    uint32_t cap = jedec & 0xFFu;
    uint32_t size = (cap >= 16u && cap <= 24u) ? (1u << cap) : 0x100000u;
    volatile uint32_t *out = (volatile uint32_t *)dst;
    out[0] = 0x53504944u; /* 'SPID' */
    out[1] = jedec;
    out[2] = size;
    out[3] = 0x0202aef8u;
    HW_DCACHE_WB(dst, len);
    return;
  }
  HW_SPI_READ(param, dst, len);
  HW_DCACHE_WB(dst, len);
}
