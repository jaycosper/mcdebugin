
set(GLOBAL_IP
    ${CMAKE_CURRENT_LIST_DIR}/main_pll/main_pll.qip
)

# Board-specific IP, added by src/quartus.cmake: tgt_adc (pod only)
set(TGT_ADC_QIP ${CMAKE_CURRENT_LIST_DIR}/tgt_adc/tgt_adc.qip)
