################################################################################
# Automatically-generated file. Do not edit!
################################################################################

SHELL = cmd.exe

# Each subdirectory must supply rules for building sources it contributes
adaptation/%.o: ../adaptation/%.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ccs2110/ccs/tools/compiler/ti-cgt-armllvm_5.1.1.LTS/bin/tiarmclang.exe" -c @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -O3 -ffast-math -DSNTP_SUPPORT -DMBEDTLS_CONFIG_FILE=\"config-hsm.h\" -DNVOCMP_SPS_USE_CBC -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"config-psa-crypto-hsm.h\" -DCC35XX -DDeviceFamily_CC35XX -DNVOCMP_POSIX_MUTEX -g -Wall -MMD -MP -MF"adaptation/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/Eitan/workspace_ccstheia/network_terminal_LP_EM_CC35X1_freertos_ticlang/Debug/syscfg"  $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '


