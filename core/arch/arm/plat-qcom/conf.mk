# Qualcomm platform support

PLATFORM_FLAVOR ?= kodiak

# The default value CFG_INSECURE ?= y is assigned in mk/config.mk.
# But mk/config.mk is included after $(platform-dir)/conf.mk from
# core/core.mk.
# Since we are making decision based on CFG_INSECURE for enabling
# certain platform features, we need to set it early here also.
CFG_INSECURE ?= y

$(call force,CFG_GIC,y)
$(call force,CFG_SECURE_TIME_SOURCE_CNTPCT,y)
$(call force,CFG_ARM64_core,y)
$(call force,CFG_WITH_ARM_TRUSTED_FW,y)
$(call force,CFG_CORE_ARM64_PA_BITS,40)
$(call force,CFG_CORE_LARGE_PHYS_ADDR,y)
$(call force,CFG_CORE_RESERVED_SHM,n)
$(call force,CFG_CRYPTO_WITH_CE,y)
$(call force,CFG_HW_UNIQUE_KEY_LENGTH,32)

CFG_QCOM_GENI_UART ?= y
# Size of the block lent at the first secure video playback allocation
CFG_QCOM_PROTMEM_SIZE ?= 0x100000
# The same for the secure video record use case (secure camera capture)
CFG_QCOM_PROTMEM_RECORD_SIZE ?= 0x100000
# The same for secure compute: a cDSP process in the content protection
# zone moves its 9 MiB heap there
CFG_QCOM_PROTMEM_COMPUTE_SIZE ?= 0x2000000
# The same for secure audio playback: a few ALSA rings of 100 ms periods
CFG_QCOM_PROTMEM_AUDIO_SIZE ?= 0x100000

# The GENI UART is shared with the Linux kernel and an excessively long
# wait period may lead to RCU stall warnings depending on system load.
# Make this value configurable per platform.
CFG_QCOM_GENI_UART_RDY_WAIT_USEC ?= 1000

ta-targets = ta_arm64
supported-ta-targets ?= ta_arm64

# Architecture family mapping
HOYA_ARCH_CHIPSETS := kodiak lemans monaco
BOBCAT_ARCH_CHIPSETS := ipq96xx ipq52xx
WILDCAT_ARCH_CHIPSETS := nord cacao eliza
BRUIN_ARCH_CHIPSETS := shikra agatti

ifneq (,$(filter $(PLATFORM_FLAVOR),$(HOYA_ARCH_CHIPSETS)))
QCOM_ARCH_FAMILY := hoya
else ifneq (,$(filter $(PLATFORM_FLAVOR),$(BOBCAT_ARCH_CHIPSETS)))
QCOM_ARCH_FAMILY := bobcat
else ifneq (,$(filter $(PLATFORM_FLAVOR),$(WILDCAT_ARCH_CHIPSETS)))
QCOM_ARCH_FAMILY := wildcat
else ifneq (,$(filter $(PLATFORM_FLAVOR),$(BRUIN_ARCH_CHIPSETS)))
QCOM_ARCH_FAMILY := bruin
else
$(error Unsupported PLATFORM_FLAVOR: $(PLATFORM_FLAVOR))
endif

# Include arch/target specific configurations if present
-include core/arch/arm/plat-qcom/$(QCOM_ARCH_FAMILY)/qcom-arch.mk
-include core/arch/arm/plat-qcom/$(QCOM_ARCH_FAMILY)/$(PLATFORM_FLAVOR)/target.mk

# Secure streams of devices on the apps SMMU, from the embedded DT, and
# the device permissions PTA that maps protected buffers into them
CFG_QCOM_SMMU_VMID_FIRST ?= 0xf0
ifeq ($(CFG_QCOM_PAS_FW_SMMU),y)
# The firmware stage 2 tables share the pool with the device streams:
# 76 pages on Eliza with every firmware running. A pool this size no
# longer fits the 1 MiB default of the core's dynamic VA space next to
# the thread stacks.
CFG_QCOM_SMMU_POOL_PAGES ?= 256
CFG_TEE_DYN_VASPACE_SIZE ?= (2 * 1024 * 1024)
ifneq ($(CFG_QCOM_SMMU_DEVPERM),y)
$(error CFG_QCOM_PAS_FW_SMMU claims its streams with CFG_QCOM_SMMU_DEVPERM)
endif
endif
CFG_QCOM_SMMU_POOL_PAGES ?= 128
ifeq ($(CFG_QCOM_SMMU_DEVPERM),y)
$(call force,CFG_QCOM_SMMU,y)
$(call force,CFG_DEVICE_PERMISSIONS_PTA,y)
ifeq ($(CFG_EMBED_DTB_SOURCE_FILE),)
$(error CFG_QCOM_SMMU_DEVPERM needs an embedded DT)
endif
endif

ifeq ($(CFG_QCOM_PAS_AUTH),y)
# Authentication flow needs larger temporary allocations.
# Override any arch/target defaults when PAS auth is enabled.
CFG_PAS_TA_HEAP_SIZE := (1024 * 1024)
endif

# CFG_QCOM_DEVICE_OWNER: only the FF-A endpoint that owns the devices may
# open the device services (PAS, camsec, device permissions). The owner is
# CFG_QCOM_DEVICE_OWNER_ENDPOINT until the hypervisor (endpoint 0) names
# another with OPTEE_FFA_SET_DEVICE_OWNER.
CFG_QCOM_DEVICE_OWNER ?= n
CFG_QCOM_DEVICE_OWNER_ENDPOINT ?= 0
