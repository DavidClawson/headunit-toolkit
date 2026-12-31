/* uboot_shim.h: the few U-Boot helpers third_party/dram/dram_sun20i_d1.c uses,
   mapped onto our own library, plus this board's DRAM settings
   (docs/boot0-handoff.md, "DRAM parameters"). */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "../dram/lib.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define BIT(n)                  (1u << (n))
#define max(a, b)               ((a) > (b) ? (a) : (b))
#define min(a, b)               ((a) < (b) ? (a) : (b))
#define DIV_ROUND_UP(n, d)      (((n) + (d) - 1) / (d))
#define readl(a)                rd32((uintptr_t)(a))
#define writel(v, a)            wr32((uintptr_t)(a), (v))
#define setbits_le32(a, s)      writel(readl(a) | (s), (a))
#define clrbits_le32(a, c)      writel(readl(a) & ~(u32)(c), (a))
#define clrsetbits_le32(a, c, s) writel((readl(a) & ~(u32)(c)) | (s), (a))

/* early log: lives in SRAM (boot0.ld), safe before DRAM is up */
#define printf(...)             logf(__VA_ARGS__)
#define debug(...)              logf(__VA_ARGS__)

/* JOY-W022 / F133, DDR2 in the package (= stock boot0's header, 0x38) */
#define CFG_SYS_SDRAM_BASE         0x40000000u
#define CONFIG_DRAM_CLK            528
#define CONFIG_SUNXI_DRAM_TYPE     2
#define CONFIG_DRAM_ZQ             0x007b7bf9
#define CONFIG_DRAM_SUNXI_ODT_EN   0
#define CONFIG_DRAM_SUNXI_TPR11    0x00030010
#define CONFIG_DRAM_SUNXI_TPR12    0x00000035
#define CONFIG_DRAM_SUNXI_TPR13    0x34000000
#define CONFIG_DRAM_SUNXI_PARA1    0x000000d2

unsigned long sunxi_dram_init(void);   /* bytes, 0 on failure */
