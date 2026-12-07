#ifndef AX3295B_HW_H
#define AX3295B_HW_H

#include <stdint.h>

/* Verified resident firmware addresses for AX3295B JPY-V3.0-0730-030A
 * From offline analysis of ram_02000000.bin (Step 1 & Step 3 prep).
 */

/* Cache and watchdog operations */
typedef void (*fn_dcache_range_t)(void *addr, uint32_t len);
typedef void (*fn_void_t)(void);
#define HW_DCACHE_WB        ((fn_dcache_range_t)0x0201a784u)
#define HW_DCACHE_INV       ((fn_dcache_range_t)0x0201a800u)
#define HW_ICACHE_INV_ALL   ((fn_void_t)0x0201a740u)
#define HW_WDT_CLEAR        ((fn_void_t)0x0201b3bcu)

/* SPI Flash (READ-ONLY ONLY - never add erase/write wrappers here) */
typedef uint32_t (*fn_spi_jedec_t)(void);
typedef void (*fn_spi_read_t)(uint32_t flash_off, void *dst, uint32_t len);
#define HW_SPI_JEDEC_ID     ((fn_spi_jedec_t)0x0202ad68u)
#define HW_SPI_READ         ((fn_spi_read_t)0x0202aef8u)

/* Speaker DAC (SPR 0x9140..0x9158, IRQ 0x06, sample rates at 0x0205191c) */
typedef int (*fn_dac_set_vol_t)(uint8_t vol_0_100);
typedef int (*fn_dac_play_t)(uint32_t sample_rate, void *buf, uint32_t bytes);
typedef int (*fn_dac_reload_t)(void *buf, uint32_t bytes);
typedef void (*fn_dac_set_cnt_t)(uint32_t bytes);
typedef int (*fn_dac_stop_t)(void);
typedef void (*dac_user_cb_t)(uint8_t flag);

#define HW_DAC_INIT         ((fn_void_t)0x02026a94u)
#define HW_DAC_SET_VOL      ((fn_dac_set_vol_t)0x02026bc4u)
#define HW_DAC_PLAY_START   ((fn_dac_play_t)0x02026aecu)
#define HW_DAC_RELOAD_BUF   ((fn_dac_reload_t)0x02026c28u)
#define HW_DAC_SET_CNT      ((fn_dac_set_cnt_t)0x0201f574u)
#define HW_DAC_STOP         ((fn_dac_stop_t)0x02026b98u)
#define HW_DAC_ISR_ADDR     0x02026a4cu
#define HW_DAC_HAL_ISR_SLOT (*(volatile uint32_t *)0x02075544u)
#define HW_DAC_USER_CB_SLOT (*(volatile uint32_t *)0x020755d8u)

/* LCD / OSD (JD9853 240x240, 8-bit indexed layer) */
typedef uint8_t *(*fn_osd_get_draw_t)(void);
typedef void *(*fn_osd_get_free_t)(uint8_t layer);
typedef void (*fn_de_dma_copy_t)(void *dst, const void *src, uint32_t len);
typedef int (*fn_osd_swap_t)(uint8_t layer, void *buf);
typedef int (*fn_osd_enable_t)(uint8_t layer, uint8_t en);
typedef int (*fn_osd_set_pal_t)(uint8_t layer, const uint32_t *pal256);
typedef int (*fn_dev_ioctl_t)(int fd, uint32_t cmd, void *arg);

#define HW_OSD_GET_DRAW_BUF ((fn_osd_get_draw_t)0x0203d5d8u)
#define HW_OSD_GET_FREE_BUF ((fn_osd_get_free_t)0x02003c48u)
#define HW_DE_DMA_COPY      ((fn_de_dma_copy_t)0x0201ac94u)
#define HW_OSD_SWAP_BUF     ((fn_osd_swap_t)0x02003d00u)
#define HW_OSD_ENABLE       ((fn_osd_enable_t)0x02029274u)
#define HW_OSD_SET_PAL      ((fn_osd_set_pal_t)0x020224a0u)
#define HW_LCD_COMMIT       ((fn_void_t)0x02021b6cu)
#define HW_DEV_IOCTL        ((fn_dev_ioctl_t)0x0200228cu)
#define HW_BOARD_FDS        ((volatile const int8_t *)0x02077f90u)
#define HW_FD_OFF_LED       0x13
#define HW_FD_OFF_LCD       0x14
#define HW_FD_OFF_ADKEY     0x15
#define HW_IOCTL_LCD_BL     0x20000004u
#define HW_IOCTL_LED_PB5    0x20000015u

static inline uint32_t hw_mfspr(uint16_t spr) {
  uint32_t val;
  __asm__ volatile("l.mfspr %0, %1, 0" : "=r"(val) : "r"((uint32_t)spr));
  return val;
}

/* AD-KEY & Power button */
typedef uint32_t (*fn_adc_read_t)(uint32_t ch);
typedef uint32_t (*fn_key_poll_t)(void);
typedef uint32_t (*fn_pwr_gpio_t)(uint32_t a, uint32_t b);

#define HW_ADC_READ         ((fn_adc_read_t)0x02026900u)
#define HW_ADKEY_POLL       ((fn_key_poll_t)0x02002ba0u)
#define HW_KEY_POLL_PWR     ((fn_key_poll_t)0x02002c8cu)
#define HW_PWR_GPIO         ((fn_pwr_gpio_t)0x02026eecu)

#endif /* AX3295B_HW_H */
