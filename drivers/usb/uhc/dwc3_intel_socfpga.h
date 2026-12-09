/*
 * Copyright (c) 2026 Intel Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Agilex5 HPS USB3.1 bring-up for ATF → Zephyr. Caller must ensure FPGA/GHRD
 * is configured and SMMU is bypassed or set up for USB DMA before host init.
 */

#ifndef ZEPHYR_DRIVERS_USB_UHC_DWC3_INTEL_SOCFPGA_H
#define ZEPHYR_DRIVERS_USB_UHC_DWC3_INTEL_SOCFPGA_H

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>

#if defined(CONFIG_SOC_AGILEX5)
int dwc3_intel_socfpga_pre_host(const struct device *dev);
/* Soft-reset + GUCTL/PHY for Agilex5. Returns 0 on success. */
int dwc3_intel_socfpga_host_core_init(const struct device *dev);
#else
static inline int dwc3_intel_socfpga_pre_host(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

/* Not this platform — caller keeps the generic DWC3 soft-reset / HCRST path. */
static inline int dwc3_intel_socfpga_host_core_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOTSUP;
}
#endif

#endif /* ZEPHYR_DRIVERS_USB_UHC_DWC3_INTEL_SOCFPGA_H */
