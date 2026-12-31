################################################################################
# Automatically-generated file. Do not edit!
################################################################################

SHELL = cmd.exe

# Each subdirectory must supply rules for building sources it contributes
%.o: ../%.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ccs2110/ccs/tools/compiler/ti-cgt-armllvm_5.1.1.LTS/bin/tiarmclang.exe" -c @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -O3 -ffast-math -DSNTP_SUPPORT -DMBEDTLS_CONFIG_FILE=\"config-hsm.h\" -DNVOCMP_SPS_USE_CBC -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"config-psa-crypto-hsm.h\" -DCC35XX -DDeviceFamily_CC35XX -DNVOCMP_POSIX_MUTEX -g -Wall -MMD -MP -MF"$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/Eitan/workspace_ccstheia/network_terminal_LP_EM_CC35X1_freertos_ticlang/Debug/syscfg"  $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '

build-592572634: ../network_terminal.syscfg
	@echo 'SysConfig - building file: "$<"'
	"C:/ti/sysconfig_1.29.2/sysconfig_cli.bat" -s "C:/ti/simplelink_wifi_sdk_10_30_00_18/.metadata/product.json" -s "C:/ti/simplelink_wifi_toolbox_win_4_4_14/.metadata/product.json" -s "C:/ti/simplelink_wifi_toolbox_win_4_4_14/.metadata/product.json" --script "C:/Users/Eitan/workspace_ccstheia/network_terminal_LP_EM_CC35X1_freertos_ticlang/network_terminal.syscfg" -o "syscfg" --compiler ticlang
	@echo 'Finished building: "$<"'
	@echo ' '

syscfg/ti_drivers_config.c: build-592572634 ../network_terminal.syscfg
syscfg/ti_drivers_config.h: build-592572634
syscfg/ti_utils_build_linker.cmd.genlibs: build-592572634
syscfg/ti_utils_build_linker.cmd.genmap: build-592572634
syscfg/ti_utils_build_compiler.opt: build-592572634
syscfg/syscfg_c.rov.xs: build-592572634
syscfg/FreeRTOSConfig.h: build-592572634
syscfg/ti_freertos_config.c: build-592572634
syscfg/ti_freertos_portable_config.c: build-592572634
syscfg/external_memory_configurator.json: build-592572634
syscfg/ti_build_linker.cmd.toolbox: build-592572634
syscfg/ti_flash_map_config.h: build-592572634
syscfg/ti_flash_map_config.c: build-592572634
syscfg/mem_cfg_extra.txt: build-592572634
syscfg/action_params.json: build-592572634
syscfg/action_request_extra.txt: build-592572634
syscfg/cc35xx-conf.ini: build-592572634
syscfg: build-592572634

syscfg/%.o: ./syscfg/%.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ccs2110/ccs/tools/compiler/ti-cgt-armllvm_5.1.1.LTS/bin/tiarmclang.exe" -c @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -O3 -ffast-math -DSNTP_SUPPORT -DMBEDTLS_CONFIG_FILE=\"config-hsm.h\" -DNVOCMP_SPS_USE_CBC -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"config-psa-crypto-hsm.h\" -DCC35XX -DDeviceFamily_CC35XX -DNVOCMP_POSIX_MUTEX -g -Wall -MMD -MP -MF"syscfg/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/Eitan/workspace_ccstheia/network_terminal_LP_EM_CC35X1_freertos_ticlang/Debug/syscfg"  $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '


