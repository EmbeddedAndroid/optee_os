global-incdirs-y += .
global-incdirs-y += platform/$(QCOM_SOC)

srcs-y += clk.c
srcs-$(CFG_QCOM_PAS_PTA) += platform/$(QCOM_SOC)/clock-pas.c
srcs-$(CFG_QCOM_PAS_PTA) += qdsp6ss.c
incdirs-$(CFG_QCOM_CLK_HOYA_PAS) += hoya
subdirs-$(CFG_QCOM_CLK_HOYA_PAS) += hoya

ifeq ($(CFG_QCOM_CLK_CFG),y)
srcs-y += platform/$(QCOM_SOC)/clk_cfg.c
srcs-y += clk_ops.c
srcs-$(CFG_QCOM_RPMH_CLIENT) += rail_rpmh.c
endif

incdirs-y += .
incdirs-$(CFG_QCOM_PAS_PTA) += platform/$(QCOM_SOC)
incdirs-$(CFG_QCOM_CLK_CFG) += platform/$(QCOM_SOC)
