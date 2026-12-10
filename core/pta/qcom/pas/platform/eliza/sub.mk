srcs-y += subsys.c q6ss.c socinfo.c cdsp.c lpass.c iris.c
incdirs-y += .
incdirs-y += ../
srcs-$(CFG_QCOM_PAS_FW_SMMU) += fw_smmu.c
srcs-$(CFG_QCOM_PAS_GPU) += gpu.c
