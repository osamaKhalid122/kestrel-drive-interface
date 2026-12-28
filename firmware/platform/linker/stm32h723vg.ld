/*
 * KDI-1 WP1 Linker Script — STM32H723VGT6 (Cortex-M7, FreeRTOS-MPU V11.3.3)
 * Citations: RM0468 Rev 3 Sec 2.4 Table 7 (p.137-138), Lead Ruling L-26 R3/R5,
 * vendored FreeRTOS-Kernel V11.3.3 port.c:459-460, 544-545, 674-675, 1267-1272, 1336, 1416-1419.
 */

ENTRY(Reset_Handler)

MEMORY
{
  FLASH_PRIV (rx)  : ORIGIN = 0x08000000, LENGTH = 32K
  FLASH_APP  (rx)  : ORIGIN = 0x08008000, LENGTH = 480K
  FLASH_CFG  (r)   : ORIGIN = 0x080E0000, LENGTH = 128K
  DTCM       (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
  AXI_SRAM   (rwx) : ORIGIN = 0x24000000, LENGTH = 320K
  SRAM12     (rw)  : ORIGIN = 0x30000000, LENGTH = 32K
  SRAM4      (rw)  : ORIGIN = 0x38000000, LENGTH = 16K
}

PROVIDE(__flash_segment_span__    = 512K);
PROVIDE(__priv_functions_span__   = 32K);
PROVIDE(__privileged_data_base__  = 0x20000000);
PROVIDE(__privileged_data_span__  = 16K);

__msp_stack_size__         = 4K;
__priv_dtcm_size__         = 11K;
__supervision_priv_size__  = 1K;
__safety_ctrl_stack_size__ = 2K;
__safety_ctrl_data_size__  = 2K;
__monitor_stack_size__     = 2K;
__monitor_data_size__      = 1K;
__snapshot_size__          = 512;
__verdict_q_size__         = 512;
__can_inv_stack_size__     = 2K;
__can_inv_data_size__      = 2K;
__eth_net_stack_size__     = 4K;
__service_stack_size__     = 2K;
__idle_stack_size__        = 1K;
__vbat_state_size__        = 512;
__eth_net_axi_size__       = 32K;
__service_axi_size__       = 8K;

__FLASH_segment_start__        = ORIGIN(FLASH_PRIV);
__FLASH_segment_end__          = __FLASH_segment_start__ + __flash_segment_span__;
__privileged_functions_start__ = ORIGIN(FLASH_PRIV);
__privileged_functions_end__   = __privileged_functions_start__ + __priv_functions_span__;
__SRAM_segment_start__         = ORIGIN(DTCM);
__SRAM_segment_end__           = ORIGIN(DTCM) + LENGTH(DTCM);

SECTIONS
{
  .isr_vector 0x08000000 : ALIGN(512)
  {
    KEEP(*(.isr_vector))
  } > FLASH_PRIV

  .privileged_functions : ALIGN(32)
  {
    *(.privileged_functions)
    *(.privileged_functions.*)
    *(.freertos_kernel)
    *(.freertos_kernel.*)
    . = ALIGN(32);
  } > FLASH_PRIV

  .freertos_system_calls : ALIGN(32)
  {
    __syscalls_flash_start__ = .;
    KEEP(*(.freertos_system_calls))
    KEEP(*(.freertos_system_calls.*))
    . = ALIGN(32);
    __syscalls_flash_end__ = .;
  } > FLASH_APP

  .text : ALIGN(32)
  {
    __text_start__ = .;
    KEEP(*(.text.bsp_svc_stubs))
    *(.text)
    *(.text.*)
    *(.rodata)
    *(.rodata.*)
    . = ALIGN(32);
    __text_end__ = .;
  } > FLASH_APP

  .flash_cfg 0x080E0000 (NOLOAD) : ALIGN(32)
  {
    __flash_cfg_start__ = .;
    KEEP(*(.flash_cfg))
    __flash_cfg_end__ = .;
  } > FLASH_CFG

  __dtcm_zero_start__ = ORIGIN(DTCM);
  __dtcm_zero_end__   = ORIGIN(DTCM) + LENGTH(DTCM);

  __privileged_data_start__ = __privileged_data_base__;
  __privileged_data_end__   = __privileged_data_start__ + __privileged_data_span__;

  .msp_stack 0x20000000 (NOLOAD) : ALIGN(4096)
  {
    __msp_stack_start__ = .;
    . = __msp_stack_start__ + __msp_stack_size__;
    __msp_stack_end__ = .;
    _estack = .;
  } > DTCM

  .privileged_data 0x20001000 (NOLOAD) : ALIGN(4096)
  {
    __priv_data_section_start__ = .;
    *(.privileged_data)
    *(.privileged_data.*)
    . = ALIGN(32);
    __privileged_data_used_end__ = .;
    . = __priv_data_section_start__ + __priv_dtcm_size__;
    __priv_data_section_end__ = .;
  } > DTCM

  .kdi1_supervision_priv 0x20003C00 (NOLOAD) : ALIGN(1024)
  {
    __supervision_priv_start__ = .;
    KEEP(*(.kdi1_supervision_priv))
    KEEP(*(.kdi1_supervision_priv.*))
    . = __supervision_priv_start__ + __supervision_priv_size__;
    __supervision_priv_end__ = .;
  } > DTCM

  .safety_ctrl_stack 0x20004800 (NOLOAD) : ALIGN(2048)
  {
    __safety_ctrl_stack_start__ = .;
    *(.safety_ctrl_stack)
    . = __safety_ctrl_stack_start__ + __safety_ctrl_stack_size__;
    __safety_ctrl_stack_end__ = .;
  } > DTCM

  .safety_ctrl_data 0x20005000 (NOLOAD) : ALIGN(2048)
  {
    __safety_ctrl_data_start__ = .;
    *(.safety_ctrl_data)
    *(.safety_ctrl_data.*)
    . = __safety_ctrl_data_start__ + __safety_ctrl_data_size__;
    __safety_ctrl_data_end__ = .;
  } > DTCM

  .monitor_stack 0x20005800 (NOLOAD) : ALIGN(2048)
  {
    __monitor_stack_start__ = .;
    *(.monitor_stack)
    . = __monitor_stack_start__ + __monitor_stack_size__;
    __monitor_stack_end__ = .;
  } > DTCM

  .monitor_data 0x20006000 (NOLOAD) : ALIGN(1024)
  {
    __monitor_data_start__ = .;
    *(.monitor_data)
    *(.monitor_data.*)
    . = __monitor_data_start__ + __monitor_data_size__;
    __monitor_data_end__ = .;
  } > DTCM

  .safety_snapshot 0x20006400 (NOLOAD) : ALIGN(512)
  {
    __safety_snapshot_start__ = .;
    *(.safety_snapshot)
    . = __safety_snapshot_start__ + __snapshot_size__;
    __safety_snapshot_end__ = .;
  } > DTCM

  .mon_verdict_queue 0x20006600 (NOLOAD) : ALIGN(512)
  {
    __mon_verdict_queue_start__ = .;
    *(.mon_verdict_queue)
    . = __mon_verdict_queue_start__ + __verdict_q_size__;
    __mon_verdict_queue_end__ = .;
  } > DTCM

  .can_inv_stack 0x20006800 (NOLOAD) : ALIGN(2048)
  {
    __can_inv_stack_start__ = .;
    *(.can_inv_stack)
    . = __can_inv_stack_start__ + __can_inv_stack_size__;
    __can_inv_stack_end__ = .;
  } > DTCM

  .can_inv_data 0x20007000 (NOLOAD) : ALIGN(2048)
  {
    __can_inv_data_start__ = .;
    *(.can_inv_data)
    *(.can_inv_data.*)
    . = __can_inv_data_start__ + __can_inv_data_size__;
    __can_inv_data_end__ = .;
  } > DTCM

  .eth_net_stack 0x20008000 (NOLOAD) : ALIGN(4096)
  {
    __eth_net_stack_start__ = .;
    *(.eth_net_stack)
    . = __eth_net_stack_start__ + __eth_net_stack_size__;
    __eth_net_stack_end__ = .;
  } > DTCM

  .service_stack 0x20009000 (NOLOAD) : ALIGN(2048)
  {
    __service_stack_start__ = .;
    *(.service_stack)
    . = __service_stack_start__ + __service_stack_size__;
    __service_stack_end__ = .;
  } > DTCM

  .idle_stack 0x20009800 (NOLOAD) : ALIGN(1024)
  {
    __idle_stack_start__ = .;
    *(.idle_stack)
    . = __idle_stack_start__ + __idle_stack_size__;
    __idle_stack_end__ = .;
  } > DTCM

  .kdi1_vbat_state 0x20009C00 (NOLOAD) : ALIGN(512)
  {
    __vbat_state_start__ = .;
    KEEP(*(.kdi1_vbat_state))
    KEEP(*(.kdi1_vbat_state.*))
    . = __vbat_state_start__ + __vbat_state_size__;
    __vbat_state_end__ = .;
  } > DTCM

  .eth_net_axi_buf 0x24000000 (NOLOAD) : ALIGN(32768)
  {
    __eth_net_axi_start__ = .;
    *(.eth_net_axi_buf)
    *(.eth_net_axi_buf.*)
    . = __eth_net_axi_start__ + __eth_net_axi_size__;
    __eth_net_axi_end__ = .;
  } > AXI_SRAM

  .service_axi_buf 0x24008000 (NOLOAD) : ALIGN(8192)
  {
    __service_axi_start__ = .;
    *(.service_axi_buf)
    *(.service_axi_buf.*)
    . = __service_axi_start__ + __service_axi_size__;
    __service_axi_end__ = .;
  } > AXI_SRAM

  .data : ALIGN(4)
  {
    _sidata = LOADADDR(.data);
    _sdata = .;
    *(.data)
    *(.data.*)
    . = ALIGN(4);
    _edata = .;
  } > AXI_SRAM AT > FLASH_APP

  .bss (NOLOAD) : ALIGN(4)
  {
    _sbss = .;
    *(.bss)
    *(.bss.*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
  } > AXI_SRAM

  .eth_dma 0x30000000 (NOLOAD) : ALIGN(32768)
  {
    __eth_dma_start__ = .;
    *(.eth_dma)
    *(.eth_dma.*)
    __eth_dma_end__ = .;
  } > SRAM12

  .usb_sram4 0x38000000 (NOLOAD) : ALIGN(16384)
  {
    __usb_sram4_start__ = .;
    *(.usb_sram4)
    *(.usb_sram4.*)
    *(.usb_cdc_buf)
    *(.usb_cdc_buf.*)
    __usb_sram4_end__ = .;
  } > SRAM4

  /DISCARD/ :
  {
    *(.ARM.exidx*)
    *(.ARM.extab*)
    *(.comment)
  }
}

__flash_seg_sz__ = __FLASH_segment_end__ - __FLASH_segment_start__;
ASSERT((__flash_seg_sz__ >= 32) && ((__flash_seg_sz__ & (__flash_seg_sz__ - 1)) == 0),
       "L-26 R5: __FLASH_segment__ size must be power-of-two >= 32 B")
ASSERT((__FLASH_segment_start__ & (__flash_seg_sz__ - 1)) == 0,
       "L-26 R5: __FLASH_segment_start__ must be aligned to its size")
ASSERT(__FLASH_segment_end__ <= ORIGIN(FLASH_CFG),
       "L-26 R5: R13 unprivileged Flash must exclude Sector 7 FLASH_CFG")

__priv_fn_sz__ = __privileged_functions_end__ - __privileged_functions_start__;
ASSERT((__priv_fn_sz__ >= 32) && ((__priv_fn_sz__ & (__priv_fn_sz__ - 1)) == 0),
       "L-26 R5: __privileged_functions__ size must be power-of-two >= 32 B")
ASSERT((__privileged_functions_start__ & (__priv_fn_sz__ - 1)) == 0,
       "L-26 R5: __privileged_functions_start__ must be aligned to its size")

__priv_data_sz__ = __privileged_data_end__ - __privileged_data_start__;
ASSERT((__priv_data_sz__ >= 32) && ((__priv_data_sz__ & (__priv_data_sz__ - 1)) == 0),
       "L-26 R5: __privileged_data__ size must be power-of-two >= 32 B")
ASSERT((__privileged_data_start__ & (__priv_data_sz__ - 1)) == 0,
       "L-26 R5: __privileged_data_start__ must be aligned to its size")
ASSERT((__supervision_priv_start__ >= __privileged_data_start__) && (__supervision_priv_end__ <= __privileged_data_end__),
       "L-26 R5: .kdi1_supervision_priv must reside inside R15 __privileged_data__ span")

__sram_seg_sz__ = __SRAM_segment_end__ - __SRAM_segment_start__;
ASSERT((__sram_seg_sz__ >= 32) && ((__sram_seg_sz__ & (__sram_seg_sz__ - 1)) == 0),
       "L-26 R5: __SRAM_segment__ size must be power-of-two >= 32 B")
ASSERT((__SRAM_segment_start__ & (__sram_seg_sz__ - 1)) == 0,
       "L-26 R5: __SRAM_segment_start__ must be aligned to its size")

ASSERT((__syscalls_flash_start__ >= __FLASH_segment_start__) && (__syscalls_flash_end__ <= __FLASH_segment_end__),
       "L-26 R5: __syscalls_flash__ must lie within R13 unprivileged Flash")

ASSERT(__supervision_priv_start__ == 0x20003C00, ".kdi1_supervision_priv must start at 0x20003C00")
ASSERT((__supervision_priv_end__ - __supervision_priv_start__) == 0x400, ".kdi1_supervision_priv must be 1 KB")
ASSERT(__vbat_state_start__ == 0x20009C00, ".kdi1_vbat_state must start at 0x20009C00")
ASSERT((__vbat_state_end__ - __vbat_state_start__) == 0x200, ".kdi1_vbat_state must be 512 B")

/* Non-reserved C-accessible linker symbol aliases (MISRA Rule 21.2 / CERT DCL37-C clean) */
kdi1_ld_estack          = _estack;
kdi1_ld_sidata          = _sidata;
kdi1_ld_sdata           = _sdata;
kdi1_ld_edata           = _edata;
kdi1_ld_sbss            = _sbss;
kdi1_ld_ebss            = _ebss;
kdi1_ld_dtcm_zero_start = __dtcm_zero_start__;
kdi1_ld_dtcm_zero_end   = __dtcm_zero_end__;
