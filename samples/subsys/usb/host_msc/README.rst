.. zephyr:code-sample:: usb-host-msc
   :name: USB Host Mass Storage
   :relevant-api: usb_host_core_api

   Mount USB flash drives via the host MSC class (DWC2 or DWC3).

Overview
********

This sample demonstrates USB host enumeration, MSC Bulk-Only transport bring-up,
FatFs ``disk_access`` binding, and an interactive ``fs`` shell. Supported
controllers include ``snps,dwc3`` xHCI (Versal APU, Agilex5 USB3.1) and
``snps,dwc2`` (Agilex5 USB 2.0 OTG).

Requirements
************

This sample uses the USB host stack and a board with a DWC2 or DWC3 host
controller enabled in the sample board overlay. A USB MSC stick (optionally
behind a hub) is required for runtime testing.

Building and Running
********************

Versal APU (DWC3)
=================

.. zephyr-app-commands::
   :zephyr-app: samples/subsys/usb/host_msc
   :board: versal_apu
   :goals: build flash
   :gen-args: -DDTC_OVERLAY_FILE=boards/versal_apu.overlay
   :compact:

The USB host node is added under ``&soc`` (see ``boards/versal_apu.overlay``,
mirrored in ``boards/amd/versal_apu/usb_host.overlay``).

Agilex5 SoCDK (DWC2 or DWC3)
============================

Default board conf/overlay enable DWC3/xHCI on ``uart0`` (including the
xHCI second-reset enum quirk). ``UHC_DWC2`` / ``UHC_DWC3`` follow the enabled
compatible. For DWC2 (USB 2.0 OTG on ``uart1``), set ``FILE_SUFFIX=dwc2`` so
``boards/intel_socfpga_agilex5_socdk_dwc2.overlay`` replaces the default
overlay (avoids enabling both controllers):

.. zephyr-app-commands::
   :zephyr-app: samples/subsys/usb/host_msc
   :board: intel_socfpga_agilex5_socdk/agilex5
   :goals: build
   :compact:

.. zephyr-app-commands::
   :zephyr-app: samples/subsys/usb/host_msc
   :board: intel_socfpga_agilex5_socdk/agilex5
   :goals: build
   :gen-args: -DFILE_SUFFIX=dwc2
   :compact:

Real Versal hardware needs a **PDI from your Vivado/Vitis design** (not shipped
with Zephyr). When using the ``xsdb`` runner, pass your PDI explicitly if the
board runner does not supply one::

  west flash --runner xsdb --pdi /path/to/your.pdi

If PDI programming fails (``ROM failed to handle config data``), power-cycle the
board, confirm JTAG boot mode, and verify the PDI matches your silicon.

Runtime
*******

After boot, plug a USB MSC stick and wait for::

  USB MSC ready - msc mount USB  (then fs ls /USB:)

Then at the shell::

  msc mount USB
  fs ls /USB:

With several MSC devices (e.g. on a hub), mount each volume independently::

  msc mount USB
  msc mount USB1
  fs ls /USB:
  fs ls /USB1:

Use ``msc umount USB`` to drop one mount without affecting the other. The stock
``fs mount fat`` command only supports one FAT mount at a time.

MSC bringup runs from the sample ``main()`` after enumeration
(``CONFIG_USBH_MSC_AUTO_BRINGUP=n`` in ``boards/versal_apu.conf``).

Hot-unplug
**********

When the stick is removed, the sample unmounts FatFs by mount-point path
(``fs_unmount_path()``), detaches ``scsi_disk`` volumes, then frees the USB
device. Replug enumerates again without rebooting.

Large file write (10 MiB stress test)
*************************************

Enable ``CONFIG_USB_HOST_MSC_SAMPLE_LARGE_FILE_WRITE`` in ``prj.conf`` or a
board fragment. After MSC bring-up the sample writes ``large10m.txt`` (default
10 MiB of text) to the stick, then continues with the interactive ``fs`` shell
if enabled.
