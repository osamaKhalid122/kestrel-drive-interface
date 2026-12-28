#ifndef KDI1_DRV_ADC_H
#define KDI1_DRV_ADC_H

#include <stdbool.h>
#include <stdint.h>
#include "vbat.h"

/*
 * KDI-1 WP3 ADC1/ADC2 + TIM6 configuration constants (Phase A: constants and
 * host-testable configuration image; register access lands in Phase B behind drv_adc_hal).
 * All values cited to RM0468 Rev 3 / DS13313 Rev 5.
 */

/* Base addresses, RM0468 Rev 3 section 2.3 memory map. */
#define DRV_ADC1_BASE            (0x40022000u) /* ADC1 (master), ADC1-ADC2 block 0x40022000 */
#define DRV_ADC2_BASE            (0x40022100u) /* ADC2 (slave): master + 0x100 (RM0468 Table 237) */
#define DRV_ADC12_COMMON_BASE    (0x40022300u) /* master + 0x300 (RM0468 section 28.7) */
#define DRV_ADC3_BASE            (0x58026000u) /* ADC3 block 0x58026000 */
#define DRV_ADC3_CCR_OFFSET      (0x308u)      /* RM0468 section 29.7.1 ADC_CCR */
#define DRV_SYSCFG_BASE          (0x58000400u) /* SYSCFG 0x58000400 */
#define DRV_SYSCFG_ADC2ALT_OFFS  (0x30u)       /* RM0468 Rev 3 section 12.4.10 SYSCFG_ADC2ALT, p.537 */
#define DRV_TIM6_BASE            (0x40001000u) /* TIM6 0x40001000 */
#define DRV_VREFINT_CAL_ADDR     (0x1FF1E860u) /* DS13313 Rev 5 Table 18 (p.96) */

/* Channels */
#define DRV_ADC_CH_PA0_VBAT      (16u) /* PA0 = ADC1_INP16 (DS13313 Rev 5 Table 7) */
#define DRV_ADC_CH_PA6_LV_OUT    (3u)  /* PA6 = ADC12_INP3 (DS13313 Rev 5 Table 7) */
#define DRV_ADC2_CH_VREFINT      (17u) /* VREFINT on ADC2 VINP[17] (RM0468 Rev 3 Table 223) */

/* ADC_SMPR2 (offset 0x18): SMP16[2:0] bits 20:18, SMP17[2:0] bits 23:21 (RM0468 section 28.6.7). */
#define DRV_ADC_SMPR2_SMP16_POS  (18u)
#define DRV_ADC_SMPR2_SMP17_POS  (21u)
/* ADC_SMPR1 (offset 0x14): SMP3[2:0] bits 11:9 (RM0468 section 28.6.6). */
#define DRV_ADC_SMPR1_SMP3_POS   (9u)

/* ADC_CFGR (offset 0x0C), RM0468 section 28.6.4 */
#define DRV_ADC_CFGR_RES_POS     (2u)
#define DRV_ADC_CFGR_RES_12B     (6u)  /* RES[2:0] = 110: 12 bits */
#define DRV_ADC_CFGR_EXTSEL_POS  (5u)
#define DRV_ADC_CFGR_EXTSEL_TIM6 (13u) /* EXTSEL = 01101: tim6_trgo (RM0468 Table 226) */
#define DRV_ADC_CFGR_EXTEN_POS   (10u)
#define DRV_ADC_CFGR_EXTEN_RISE  (1u)  /* EXTEN = 01: rising edge */
#define DRV_ADC_CFGR_AWD1CH_POS  (26u)
#define DRV_ADC_CFGR_AWD1EN      (1uL << 23u)
#define DRV_ADC_CFGR_AWD1SGL     (1uL << 22u)

/* ADC_SQR1 (offset 0x30): L[3:0] = conversions - 1; SQ1 bits 10:6 (RM0468 section 28.6.11). */
/* ADC_PCSEL (offset 0x1C): bit x preselects channel x (RM0468 section 28.6.8). */
/* SYSCFG_ADC2ALT bit 1 ADC2_ROUT1 = 1: VREFINT connected to ADC2 VINP[17] (RM0468 Rev 3 section 12.4.10, p.537). */
#define DRV_SYSCFG_ADC2ALT_ROUT1 (1uL << 1u)
/* ADC3_CCR bit 22 VREFEN (RM0468 section 29.7.1; section 28.4.34 note). Enable path UNVERIFIED on hardware. */
#define DRV_ADC3_CCR_VREFEN      (1uL << 22u)

/* TIM6: kernel clock 200 MHz. WP1: HPRE=/2 -> hclk 200 MHz, APB1=/2 -> pclk1 100 MHz;
 * RM0468 Rev 3 Table 53 / RCC_CFGR TIMPRE=0: D2PPRE1=100 -> timer clock = hclk1 = 200 MHz.
 * 50 Hz: 200e6 / ((PSC+1) * (ARR+1)) = 200e6 / (2000 * 2000) = 50 Hz. */
#define DRV_TIM6_KERNEL_HZ       (200000000u)
#define DRV_TIM6_PSC             (1999u)
#define DRV_TIM6_ARR             (1999u)
#define DRV_TIM6_CR2_MMS_POS     (4u)
#define DRV_TIM6_CR2_MMS_UPDATE  (2u) /* MMS = 010: update event as TRGO (RM0468 TIM6 CR2) */

/* ADC1_2 global interrupt position 18 (RM0468 vector table). */
#define DRV_ADC12_IRQ_POSITION   (18u)

#endif /* KDI1_DRV_ADC_H */

/* ---- Phase B register offsets and bit masks (RM0468 Rev 3) ---- */
/* ADC_ISR 0x00, ADC_IER 0x04, ADC_CR 0x08 (sections 28.6.1-28.6.3). */
#define DRV_ADC_ISR_OFFS        (0x00u)
#define DRV_ADC_IER_OFFS        (0x04u)
#define DRV_ADC_CR_OFFS         (0x08u)
#define DRV_ADC_CFGR_OFFS       (0x0Cu)
#define DRV_ADC_SMPR1_OFFS      (0x14u)
#define DRV_ADC_SMPR2_OFFS      (0x18u)
#define DRV_ADC_PCSEL_OFFS      (0x1Cu)
#define DRV_ADC_LTR1_OFFS       (0x20u) /* section 28.6.9 */
#define DRV_ADC_HTR1_OFFS       (0x24u) /* section 28.6.10 */
#define DRV_ADC_SQR1_OFFS       (0x30u)
#define DRV_ADC_DR_OFFS         (0x40u) /* section 28.6.15 */

#define DRV_ADC_ISR_ADRDY       (1uL << 0u)
#define DRV_ADC_ISR_EOS         (1uL << 3u)
#define DRV_ADC_ISR_OVR         (1uL << 4u)
#define DRV_ADC_ISR_AWD1        (1uL << 7u)
#define DRV_ADC_ISR_LDORDY      (1uL << 12u)
#define DRV_ADC_IER_EOSIE       (1uL << 3u)
#define DRV_ADC_IER_OVRIE       (1uL << 4u)
#define DRV_ADC_IER_AWD1IE      (1uL << 7u)

#define DRV_ADC_CR_ADEN         (1uL << 0u)
#define DRV_ADC_CR_ADSTART      (1uL << 2u)
#define DRV_ADC_CR_BOOST_POS    (8u)
#define DRV_ADC_CR_BOOST_ALL    (3uL << 8u)  /* BOOST=11: ADC clock <= 50 MHz (section 28.6.3) */
#define DRV_ADC_CR_ADCALLIN     (1uL << 16u)
#define DRV_ADC_CR_ADVREGEN     (1uL << 28u)
#define DRV_ADC_CR_DEEPPWD      (1uL << 29u)
#define DRV_ADC_CR_ADCALDIF     (1uL << 30u)
#define DRV_ADC_CR_ADCAL        (1uL << 31u)

/* ADC12 common CCR: master + 0x300 + 0x08 = 0x40022308 (section 28.7.2, p.1092).
 * CKMODE[1:0] bits 17:16. 11: adc_sclk/4. */
#define DRV_ADC12_CCR_OFFS      (0x08u)
#define DRV_ADC_CCR_CKMODE_POS  (16u)
#define DRV_ADC_CCR_CKMODE_MSK  (3uL << 16u)
#define DRV_ADC_CCR_CKMODE_DIV4 (3uL)

/* RCC (base 0x58024400, bsp_clock.h). Offsets: AHB1ENR 0x0D8 (Table 63), AHB4ENR 0x0E0 (Table 65),
 * APB1LENR 0x0E8 (Table 67), APB4ENR 0x0F4 (Table 70). */
#define DRV_RCC_BASE            (0x58024400u)
#define DRV_RCC_AHB1ENR_OFFS    (0x0D8u)
#define DRV_RCC_AHB4ENR_OFFS    (0x0E0u)
#define DRV_RCC_APB1LENR_OFFS   (0x0E8u)
#define DRV_RCC_APB4ENR_OFFS    (0x0F4u)
#define DRV_RCC_AHB1ENR_ADC12EN (1uL << 5u)
#define DRV_RCC_AHB4ENR_GPIOAEN (1uL << 0u)
#define DRV_RCC_AHB4ENR_GPIODEN (1uL << 3u)
#define DRV_RCC_AHB4ENR_ADC3EN  (1uL << 24u)
#define DRV_RCC_APB1LENR_TIM6EN (1uL << 4u)
#define DRV_RCC_APB4ENR_SYSCFGEN (1uL << 1u)

/* GPIO (section 11.4). GPIOA 0x58020000, GPIOD 0x58020C00 (RM0468 Table 7 boundary addresses).
 * MODER offset 0x00, 11 = analog, 00 = input (section 11.4.1). IDR offset 0x10 (section 11.4.5). */
#define DRV_GPIOA_BASE          (0x58020000u)
#define DRV_GPIOD_BASE          (0x58020C00u)
#define DRV_GPIO_MODER_OFFS     (0x00u)
#define DRV_GPIO_IDR_OFFS       (0x10u)
#define DRV_GPIO_MODER_ANALOG   (3uL)
#define DRV_PIN_PA0             (0u)
#define DRV_PIN_PA6             (6u)
#define DRV_PIN_PD5             (5u)

/* TIM6 (section 47.4): CR1 0x00 CEN bit 0; CR2 0x04; EGR 0x14 UG bit 0; PSC 0x28; ARR 0x2C. */
#define DRV_TIM6_CR1_OFFS       (0x00u)
#define DRV_TIM6_CR2_OFFS       (0x04u)
#define DRV_TIM6_EGR_OFFS       (0x14u)
#define DRV_TIM6_PSC_OFFS       (0x28u)
#define DRV_TIM6_ARR_OFFS       (0x2Cu)
#define DRV_TIM6_CR1_CEN        (1uL << 0u)
#define DRV_TIM6_EGR_UG         (1uL << 0u)

/* NVIC ISER0 0xE000E100 (PM0253 Rev 6); ADC1/ADC2 IRQ position 18. */
#define DRV_NVIC_ISER0          (0xE000E100u)

/* Startup waits. DS13313 Rev 5 Table 80 p.164: tADCVREG_STUP max 10 us.
 * DS13313 Rev 5 Table 17 p.95: tstart_vrefint max 4.4 us. Delays use 2x margin. */
#define DRV_ADC_VREG_DELAY_US   (20u)
#define DRV_ADC_VREFINT_DELAY_US (10u)
/* WP3-07: bounded wait for ADC2 EOS after ADC1 EOS (loop counts). UNVERIFIED bound. */
#define DRV_ADC2_EOS_WAIT_LIMIT (2000u)
/* Bounded polls (loop counts, not time). UNVERIFIED bound; sized well above calibration length. */
#define DRV_ADC_POLL_LIMIT      (1000000u)

/* Phase B driver entry points (src/drv_adc_run.c). */
bool drv_adc_init(void);
void drv_adc_irq_handler(void);
uint32_t drv_adc_vrefint_cal(void);
