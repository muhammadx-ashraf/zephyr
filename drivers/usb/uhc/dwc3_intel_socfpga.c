/*
 * Copyright (c) 2026 Intel Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Agilex5 USB3.1 SoC bring-up for ATF → Zephyr. Assumes GHRD/FPGA is already
 * configured and SMMU is bypassed or programmed for USB DMA before the host
 * sample runs. Preserves ATF fabric USB31CTR (~20 MHz), programs GUCTL to
 * match, and deasserts RSTMGR USB1 (no OSC1 / U-Boot handoff paths).
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/reset.h>
#include <zephyr/dt-bindings/reset/intel_socfpga_reset.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#include "dwc3_intel_socfpga.h"
#include "dwc3_regs.h"
#include "xhci_dwc3_priv.h"

LOG_MODULE_DECLARE(uhc_dwc3, CONFIG_UHC_DRIVER_LOG_LEVEL);

/*
 * ATF bl2_plat_setup sets PIPE power (bit 14) only. U-Boot also sets
 * RESET_PUL_OVR (bit 12). Set both before any RSTMGR USB1 edge.
 */
#define SOCFPGA_SYSMGR_USB3_MISC_CTRL_REG0      0x1f0U
#define SYSMGR_USB3_MISC_RESET_PUL_OVR          BIT(12)
#define SYSMGR_USB3_MISC_PORT_OVR_CURR_PIPE_PWR BIT(14)

/* CLKMGR: PERPLL @ +0x7C, Altera group @ +0xD0 (ATF agilex5_clock_manager.h). */
#define CLKMGR_PERPLL_OFFSET                    0x7cU
#define CLKMGR_PERPLL_ENS                       0x04U
#define CLKMGR_USB31_GATE_BIT                   25U
#define CLKMGR_PERPLL_BYPASS                    0x0cU
#define CLKMGR_PERPLL_BYPASS_USB31              BIT(7)

/*
 * With GHRD loaded, ATF clock manager leaves USB31CTR on a PLL slice
 * (typically 0x13 → ~20 MHz). Do not replace with OSC1.
 */
#define AGILEX5_FABRIC_USB_REF_HZ               20000000U

static void agilex5_sysmgr_usb3_misc(void)
{
	mem_addr_t addr = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(sysmgr)) +
			  SOCFPGA_SYSMGR_USB3_MISC_CTRL_REG0;
	uint32_t reg = sys_read32(addr);

	reg |= SYSMGR_USB3_MISC_RESET_PUL_OVR | SYSMGR_USB3_MISC_PORT_OVR_CURR_PIPE_PWR;
	sys_write32(reg, addr);
}

/* Keep ATF fabric USB31CTR; ungated PERPLL USB31 and clear bypass if set. */
static void agilex5_usb31_clk_gate_on(void)
{
	mem_addr_t clk = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(clock));
	mem_addr_t ens = clk + CLKMGR_PERPLL_OFFSET + CLKMGR_PERPLL_ENS;
	mem_addr_t bypass = clk + CLKMGR_PERPLL_OFFSET + CLKMGR_PERPLL_BYPASS;
	uint32_t bypass_val = sys_read32(bypass);

	if ((bypass_val & CLKMGR_PERPLL_BYPASS_USB31) != 0U) {
		sys_write32(bypass_val & ~CLKMGR_PERPLL_BYPASS_USB31, bypass);
	}

	sys_write32(BIT(CLKMGR_USB31_GATE_BIT), ens);
	k_busy_wait(100);
}

/* Fabric path: deassert only (assert/deassert pulse breaks a live PHY clock). */
static int agilex5_usb31_reset(void)
{
	const struct device *rst = DEVICE_DT_GET(DT_NODELABEL(reset));
	int ret;

	if (!device_is_ready(rst)) {
		LOG_ERR("Agilex5 USB31: reset controller not ready");
		return -ENODEV;
	}

	ret = reset_line_deassert(rst, RSTMGR_USB1_RSTLINE);
	if (ret != 0) {
		LOG_ERR("Agilex5 USB31: USB1 reset deassert failed: %d", ret);
		return ret;
	}
	ret = reset_line_deassert(rst, RSTMGR_USB1ECC_RSTLINE);
	if (ret != 0) {
		LOG_ERR("Agilex5 USB31: USB1ECC reset deassert failed: %d", ret);
		return ret;
	}

	k_busy_wait(1000);
	return 0;
}

int dwc3_intel_socfpga_pre_host(const struct device *dev)
{
	ARG_UNUSED(dev);

	agilex5_sysmgr_usb3_misc();
	agilex5_usb31_clk_gate_on();

	return agilex5_usb31_reset();
}

static void agilex5_host_phy_setup(mm_reg_t base)
{
	uint32_t reg;

	reg = sys_read32(base + DWC3_GUSB2PHYCFG(0));
	reg &= ~DWC3_GUSB2PHYCFG_SUSPHY;
	sys_write32(reg, base + DWC3_GUSB2PHYCFG(0));

	reg = sys_read32(base + DWC3_GUSB3PIPECTL(0));
	reg &= ~DWC3_GUSB3PIPECTL_SUSPHY;
	sys_write32(reg, base + DWC3_GUSB3PIPECTL(0));
}

/*
 * U-Boot-like CORESOFTRESET + PHYSOFTRST, then GUCTL/GFLADJ/PWRDNSCALE for
 * fabric ~20 MHz and GCTL host mode.
 */
int dwc3_intel_socfpga_host_core_init(const struct device *dev)
{
	mm_reg_t base = uhc_dwc3_core_mmio(dev);
	uint32_t hwparams1 = sys_read32(base + DWC3_GHWPARAMS1);
	uint32_t scratch_hz = AGILEX5_FABRIC_USB_REF_HZ;
	uint32_t period_ns = 1000000000U / scratch_hz;
	uint32_t scale = (scratch_hz + 15999U) / 16000U;
	uint32_t guctl;
	uint32_t gfladj;
	uint32_t decr;
	uint32_t reg;

	if (period_ns < 1U) {
		period_ns = 1U;
	}
	if (period_ns > 0x3ffU) {
		period_ns = 0x3ffU;
	}

	/* U-Boot dwc3_core_soft_reset: 100 ms assert, 100 ms settle. */
	reg = sys_read32(base + DWC3_GCTL);
	reg |= DWC3_GCTL_CORESOFTRESET;
	sys_write32(reg, base + DWC3_GCTL);

	sys_write32(sys_read32(base + DWC3_GUSB3PIPECTL(0)) | DWC3_GUSB3PIPECTL_PHYSOFTRST,
		    base + DWC3_GUSB3PIPECTL(0));
	sys_write32(sys_read32(base + DWC3_GUSB2PHYCFG(0)) | DWC3_GUSB2PHYCFG_PHYSOFTRST,
		    base + DWC3_GUSB2PHYCFG(0));
	k_busy_wait(100000);

	sys_write32(sys_read32(base + DWC3_GUSB3PIPECTL(0)) & ~DWC3_GUSB3PIPECTL_PHYSOFTRST,
		    base + DWC3_GUSB3PIPECTL(0));
	sys_write32(sys_read32(base + DWC3_GUSB2PHYCFG(0)) & ~DWC3_GUSB2PHYCFG_PHYSOFTRST,
		    base + DWC3_GUSB2PHYCFG(0));
	k_busy_wait(100000);

	reg = sys_read32(base + DWC3_GCTL);
	reg &= ~DWC3_GCTL_CORESOFTRESET;
	sys_write32(reg, base + DWC3_GCTL);
	k_busy_wait(100000);

	guctl = sys_read32(base + DWC3_GUCTL);
	guctl &= ~DWC3_GUCTL_REFCLKPER_MASK;
	guctl |= DWC3_GUCTL_REFCLKPER(period_ns);
	guctl |= DWC3_GUCTL_USBHSTINAUTORETRYEN;
	sys_write32(guctl, base + DWC3_GUCTL);

	decr = 480000000U / scratch_hz;
	gfladj = sys_read32(base + DWC3_GFLADJ);
	gfladj &= ~(DWC3_GFLADJ_REFCLK_FLADJ_MASK | DWC3_GFLADJ_240MHZDECR_MASK |
		    DWC3_GFLADJ_240MHZDECR_PLS1 | DWC3_GFLADJ_30MHZ_MASK);
	gfladj |= DWC3_GFLADJ_REFCLK_FLADJ(0U) | DWC3_GFLADJ_240MHZDECR(decr >> 1) |
		  ((decr & 1U) != 0U ? DWC3_GFLADJ_240MHZDECR_PLS1 : 0U) |
		  DWC3_GFLADJ_30MHZ_SDBND_SEL | 0x20U;
	sys_write32(gfladj, base + DWC3_GFLADJ);

	reg = sys_read32(base + DWC3_GCTL);
	reg &= ~DWC3_GCTL_SCALEDOWN_MASK;
	reg &= ~DWC3_GCTL_DISSCRAMBLE;
	reg &= ~DWC3_GCTL_PRTCAP_MASK;
	reg |= DWC3_GCTL_PRTCAPDIR(DWC3_GCTL_PRTCAP_HOST);
	if (DWC3_GHWPARAMS1_EN_PWROPT(hwparams1) == DWC3_GHWPARAMS1_EN_PWROPT_CLK) {
		reg &= ~DWC3_GCTL_DSBLCLKGTNG;
	}
	reg &= ~DWC3_GCTL_PWRDNSCALE_MASK;
	reg |= DWC3_GCTL_PWRDNSCALE(scale);
	sys_write32(reg, base + DWC3_GCTL);

	agilex5_host_phy_setup(base);
	k_busy_wait(10000);

	return 0;
}
