/*
 * Copyright (c) 2026 Intel Corporation
 * SPDX-License-Identifier: Apache-2.0
 *
 * Agilex5 USB3.1 device-mode SoC bring-up (clocks/reset/sysmgr).
 * Mirrors drivers/usb/uhc/dwc3_intel_socfpga.c used by the host path.
 */

#ifndef ZEPHYR_DRIVERS_USB_UDC_DWC3_AGILEX5_H
#define ZEPHYR_DRIVERS_USB_UDC_DWC3_AGILEX5_H

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/reset.h>
#include <zephyr/dt-bindings/reset/intel_socfpga_reset.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#define SOCFPGA_SYSMGR_USB3_MISC_CTRL_REG0      0x1f0U
#define SYSMGR_USB3_MISC_RESET_PUL_OVR          BIT(12)
#define SYSMGR_USB3_MISC_PORT_OVR_CURR_PIPE_PWR BIT(14)

#define SOCFPGA_SYSMGR_FPGA_CONFIG              0x0dcU
#define SYSMGR_FPGA_CONFIG_FPGA_COMPLETE        BIT(0)

#define SOCFPGA_SYSMGR_BOOT_SCRATCH_COLD_1      0x204U
#define AGILEX5_DEFAULT_OSC_HZ                  25000000U

#define CLKMGR_PERPLL_OFFSET                    0x7cU
#define CLKMGR_PERPLL_EN                        0x00U
#define CLKMGR_PERPLL_ENS                       0x04U
#define CLKMGR_USB31_GATE_BIT                   25U
#define CLKMGR_PERPLL_BYPASS                    0x0cU
#define CLKMGR_PERPLL_BYPASS_USB31              BIT(7)
#define CLKMGR_ALTERA_OFFSET                    0xd0U
#define CLKMGR_ALTERA_EXTCNTRST                 0x24U
#define CLKMGR_ALTERA_USB31CTR                  0x28U
#define CLKMGR_ALTERA_EXTCNTRST_USB31REFCNTRST  BIT(8)
#define CLKMGR_CLKSRC_OSC1                      2U
#define CLKMGR_CLKSRC_SHIFT                     16U

#define UDC_DWC3_GUCTL_REFCLKPER_MASK           GENMASK(31, 22)
#define UDC_DWC3_GFLADJ                         0xc630
#define UDC_DWC3_GFLADJ_30MHZ_SDBND_SEL         BIT(7)
#define UDC_DWC3_GFLADJ_30MHZ_MASK              GENMASK(5, 0)
#define UDC_DWC3_GFLADJ_REFCLK_FLADJ_MASK       GENMASK(21, 8)
#define UDC_DWC3_GFLADJ_240MHZDECR_MASK         GENMASK(30, 24)
#define UDC_DWC3_GFLADJ_240MHZDECR_PLS1         BIT(31)

static void agilex5_udc_sysmgr_usb3_misc(void)
{
	mem_addr_t addr = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(sysmgr)) +
			  SOCFPGA_SYSMGR_USB3_MISC_CTRL_REG0;
	uint32_t reg = sys_read32(addr);

	reg |= SYSMGR_USB3_MISC_RESET_PUL_OVR | SYSMGR_USB3_MISC_PORT_OVR_CURR_PIPE_PWR;
	sys_write32(reg, addr);
	LOG_WRN("Agilex5 SYSMGR USB3_MISC=0x%08x", sys_read32(addr));
}

static uint32_t agilex5_udc_osc_hz(void)
{
	mem_addr_t scratch = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(sysmgr)) +
			     SOCFPGA_SYSMGR_BOOT_SCRATCH_COLD_1;
	uint32_t hz = sys_read32(scratch);

	if (hz < 1000000U || hz > 100000000U) {
		hz = AGILEX5_DEFAULT_OSC_HZ;
	}
	return hz;
}

static void agilex5_udc_usb31_clk_gate_on(void)
{
	mem_addr_t clk = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(clock));
	mem_addr_t ens = clk + CLKMGR_PERPLL_OFFSET + CLKMGR_PERPLL_ENS;
	mem_addr_t en = clk + CLKMGR_PERPLL_OFFSET + CLKMGR_PERPLL_EN;
	mem_addr_t bypass = clk + CLKMGR_PERPLL_OFFSET + CLKMGR_PERPLL_BYPASS;
	mem_addr_t ext = clk + CLKMGR_ALTERA_OFFSET + CLKMGR_ALTERA_EXTCNTRST;
	mem_addr_t usb31ctr = clk + CLKMGR_ALTERA_OFFSET + CLKMGR_ALTERA_USB31CTR;
	uint32_t bypass_val;
	uint32_t ext_val;

	/* Cold path: OSC1, divide-by-1 (U-Boot/host glue). */
	sys_write32(CLKMGR_CLKSRC_OSC1 << CLKMGR_CLKSRC_SHIFT, usb31ctr);

	ext_val = sys_read32(ext);
	sys_write32(ext_val | CLKMGR_ALTERA_EXTCNTRST_USB31REFCNTRST, ext);
	k_busy_wait(10);
	sys_write32(ext_val & ~CLKMGR_ALTERA_EXTCNTRST_USB31REFCNTRST, ext);

	bypass_val = sys_read32(bypass);
	if ((bypass_val & CLKMGR_PERPLL_BYPASS_USB31) != 0U) {
		sys_write32(bypass_val & ~CLKMGR_PERPLL_BYPASS_USB31, bypass);
	}

	sys_write32(BIT(CLKMGR_USB31_GATE_BIT), ens);
	k_busy_wait(100);

	LOG_WRN("Agilex5 CLKMGR EN=0x%08x BYPASS=0x%08x USB31CTR=0x%08x EXTCNTRST=0x%08x",
		sys_read32(en), sys_read32(bypass), sys_read32(usb31ctr), sys_read32(ext));
}

static int agilex5_udc_usb31_reset_pulse(void)
{
	const struct device *rst = DEVICE_DT_GET(DT_NODELABEL(reset));
	int ret;

	if (!device_is_ready(rst)) {
		LOG_ERR("Agilex5 USB31: reset controller not ready");
		return -ENODEV;
	}

	ret = reset_line_assert(rst, RSTMGR_USB1_RSTLINE);
	if (ret != 0) {
		return ret;
	}
	ret = reset_line_assert(rst, RSTMGR_USB1ECC_RSTLINE);
	if (ret != 0) {
		return ret;
	}
	k_busy_wait(1000);

	ret = reset_line_deassert(rst, RSTMGR_USB1_RSTLINE);
	if (ret != 0) {
		return ret;
	}
	ret = reset_line_deassert(rst, RSTMGR_USB1ECC_RSTLINE);
	if (ret != 0) {
		return ret;
	}
	k_busy_wait(1000);

	LOG_WRN("Agilex5 USB31: RSTMGR USB1 assert+deassert done");
	return 0;
}

static void agilex5_udc_program_refclk(const struct device *const dev)
{
	const mm_reg_t base = DEVICE_MMIO_NAMED_GET(dev, base);
	uint32_t hz = agilex5_udc_osc_hz();
	uint32_t period_ns = 1000000000U / hz;
	uint32_t scale = (hz + 15999U) / 16000U;
	uint32_t decr = 480000000U / hz;
	uint32_t reg;

	if (period_ns < 1U) {
		period_ns = 1U;
	}
	if (period_ns > 0x3ffU) {
		period_ns = 0x3ffU;
	}

	reg = sys_read32(base + UDC_DWC3_GUCTL);
	reg &= ~UDC_DWC3_GUCTL_REFCLKPER_MASK;
	reg |= FIELD_PREP(UDC_DWC3_GUCTL_REFCLKPER_MASK, period_ns);
	sys_write32(reg, base + UDC_DWC3_GUCTL);

	reg = sys_read32(base + UDC_DWC3_GFLADJ);
	reg &= ~(UDC_DWC3_GFLADJ_REFCLK_FLADJ_MASK | UDC_DWC3_GFLADJ_240MHZDECR_MASK |
		 UDC_DWC3_GFLADJ_240MHZDECR_PLS1 | UDC_DWC3_GFLADJ_30MHZ_MASK);
	reg |= FIELD_PREP(UDC_DWC3_GFLADJ_240MHZDECR_MASK, decr >> 1);
	if ((decr & 1U) != 0U) {
		reg |= UDC_DWC3_GFLADJ_240MHZDECR_PLS1;
	}
	reg |= UDC_DWC3_GFLADJ_30MHZ_SDBND_SEL | 0x20U;
	sys_write32(reg, base + UDC_DWC3_GFLADJ);

	reg = sys_read32(base + UDC_DWC3_GCTL);
	reg &= ~UDC_DWC3_GCTL_PWRDNSCALE_MASK;
	reg &= ~UDC_DWC3_GCTL_PRTCAPDIR_MASK;
	reg &= ~UDC_DWC3_GCTL_SCALEDOWN_MASK;
	reg |= FIELD_PREP(UDC_DWC3_GCTL_PWRDNSCALE_MASK, scale);
	reg |= FIELD_PREP(UDC_DWC3_GCTL_PRTCAPDIR_MASK, UDC_DWC3_GCTL_PRTCAP_DEVICE);
	sys_write32(reg, base + UDC_DWC3_GCTL);

	/* USB2 PHY out of suspend for D+ pull-up */
	reg = sys_read32(base + UDC_DWC3_GUSB2PHYCFG);
	reg &= ~UDC_DWC3_GUSB2PHYCFG_SUSPHY;
	sys_write32(reg, base + UDC_DWC3_GUSB2PHYCFG);

	LOG_WRN("Agilex5 refclk hz=%u per=%u scale=%u GCTL=0x%08x GUCTL=0x%08x GSNPSID=0x%08x",
		hz, period_ns, scale,
		sys_read32(base + UDC_DWC3_GCTL),
		sys_read32(base + UDC_DWC3_GUCTL),
		sys_read32(base + UDC_DWC3_GCOREID));
}

static int udc_dwc3_agilex5_init(const struct device *const dev)
{
	mem_addr_t fpga = (mem_addr_t)DT_REG_ADDR(DT_NODELABEL(sysmgr)) +
			  SOCFPGA_SYSMGR_FPGA_CONFIG;
	uint32_t fpga_cfg = sys_read32(fpga);
	int ret;

	LOG_WRN("Agilex5 FPGA_CONFIG=0x%08x COMPLETE=%u", fpga_cfg,
		(fpga_cfg & SYSMGR_FPGA_CONFIG_FPGA_COMPLETE) ? 1U : 0U);

	agilex5_udc_sysmgr_usb3_misc();
	agilex5_udc_usb31_clk_gate_on();

	ret = agilex5_udc_usb31_reset_pulse();
	if (ret != 0) {
		return ret;
	}

	agilex5_udc_program_refclk(dev);
	return 0;
}

const struct udc_dwc3_vendor_quirks_api udc_dwc3_vendor_quirks = {
	.init = udc_dwc3_agilex5_init,
	/* RSTMGR USB1 pulse already reset the core; a second soft-reset breaks the clock. */
	.skip_core_soft_reset = true,
	/* GUCTL2.Rst_actbitlater is not available on DWC_usb31. */
	.skip_rst_actbitlater = true,
};

#define UDC_DWC3_QUIRK_DEFINE(n)						\
	static uint32_t udc_dwc3_quirk_config_##n;				\
	static uint32_t udc_dwc3_quirk_data_##n;

#endif /* ZEPHYR_DRIVERS_USB_UDC_DWC3_AGILEX5_H */
