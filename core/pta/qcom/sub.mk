subdirs-$(CFG_QCOM_PAS_PTA) += pas

# Exposes qfprom-backed fuse reads to user TAs.
CFG_QCOM_FUSE_PTA ?= n
subdirs-$(CFG_QCOM_FUSE_PTA) += fuse

# Camera content protection for secure camera sessions (pta_qcom_camsec.h).
CFG_QCOM_CAMSEC ?= n
# Eliza MTP sensor table: filter CCI writes to protected sensors
CFG_QCOM_CAMSEC_CCI_MTP ?= n
subdirs-$(CFG_QCOM_CAMSEC) += camsec
